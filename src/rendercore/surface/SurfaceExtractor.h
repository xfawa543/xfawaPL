#pragma once
// SurfaceExtractor.h — CPU Dual Contouring + Surface Nets surface extraction (P3).
//
// Header-only (no .cpp / no CMake change, per DEVELOPMENT_CONSTRAINTS §3.2):
// every method is inline, so the whole extractor is available wherever this
// header is included. Consumes the shared SDF field via SDFLocalField
// (SDFScene.h) and emits a Mesh.
//
// Algorithm (docs/design/NEXT_GEN_ARCHITECTURE.md §3):
//   - Sample signed distances at every cell corner.
//   - For each sign-changing cell edge: intersection point + analytic-gradient
//     normal (Hermite data).
//   - Per cell with crossings: one vertex. DualContouring = QEF least squares
//     (3x3 normal equations, degenerate → intersection centroid); SurfaceNets
//     = intersection centroid. Vertex normal = SDF gradient at the vertex.
//   - Topology: one quad per crossed interior grid edge, connecting the four
//     cell vertices of the four cells around that edge (standard MC-lookup
//     dual topology); each quad triangulated. Chunk-boundary edges are skipped
//     (seams are the caller's chunk-margin concern).
//
// Chunk margin / interior culling (design §3.2) is the caller's concern (Scene
// level, P6); this extractor works on the exact ChunkRange it is given.

#include "../scene/SDFScene.h"
#include <vector>
#include <array>
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <chrono>

namespace xraphics_surface {

// Hash for the bit-exact vertex key (three float bit patterns widened to
// int64). std::map -> std::unordered_map: the dedup container is used purely
// for lookup (find/insert), never iterated, so replacing it with a hash map is
// output-identical while cutting the log-factor lookup cost for large meshes.
struct VertexKeyHash {
    size_t operator()(const std::array<int64_t, 3>& k) const noexcept {
        uint64_t h = 0x9E3779B97F4A7C15ull;
        for (int i = 0; i < 3; i++) {
            uint64_t v = (uint64_t)k[i];
            v ^= v >> 33;
            v *= 0xff51afd7ed558ccdULL;
            v ^= v >> 33;
            v *= 0xc4ceb9fe1a85ec53ULL;
            v ^= v >> 33;
            h ^= v;
            h *= 0x94D049BB133111EBull;
        }
        return (size_t)h;
    }
};

// Per-extraction profiling. Set g_activeProfile (thread-local) before calling
// extract() to collect stage timings + counters. All counters/timings are
// additive across chunks within one extraction run.
struct ExtractProfile {
    SDFEvalStats eval;
    double buildFieldMs = 0;    // corner field sampling
    double cellVertexMs = 0;    // edge intersection + QEF + vertex + vertex normal
    double topologyMs = 0;      // quad/index generation
    double orientMs = 0;        // triangle orientation
    double dedupMs = 0;         // vertex dedup
    double chunkFieldMs = 0;    // chunk-local field build outside Extract() (QueryCell+sort+copy+cull), summed across workers
    double storeQueryMs = 0;    // store construction: QueryCell neighbors + idxs sort/unique + copy
    double storeSortMs = 0;     // near-first store ordering sort (Optimization A)
    double storeCullMs = 0;     // PrepareCull SoA cull-array build
    long long cornerEvals = 0;  // corners sampled in buildField
    long long edgeTests = 0;    // edgeIntersect invocations (unique computes)
    long long crossingEdges = 0;// sign-changing edges found
    long long edgeCacheLookups = 0; // edgeHermite() cache lookups
    long long edgeCacheHits = 0;    // lookups that reused a computed Hermite
    long long crossingCells = 0;// cells that produced a vertex
    long long vertices = 0;     // emitted vertices (pre-dedup)
    long long triangles = 0;    // emitted triangles (pre-dedup)
    void reset() { *this = ExtractProfile(); }
};

// Thread-local active profile. Defaults to null (zero overhead). The main
// render thread sets it per extraction; worker threads set their own and the
// caller sums them.
static thread_local ExtractProfile* g_activeProfile = nullptr;

static inline double chronoMs(std::chrono::steady_clock::time_point a,
                              std::chrono::steady_clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

namespace detail {

struct HermitePoint {
    float px, py, pz;
    float nx, ny, nz;
};

// Dense corner field for a chunk.
struct Field {
    const SDFLocalField* f = nullptr;
    ExtractProfile* prof = nullptr;      // optional profiling (thread-local)
    int nx = 0, ny = 0, nz = 0;      // corner counts (size+1 per axis)
    std::vector<float> cx, cy, cz;   // corner world coords per axis
    std::vector<float> d;            // signed distances per corner
    std::vector<uint8_t> inside;     // d < 0 per corner

    float cornerDist(int i, int j, int k) const { return d[((size_t)i * ny + j) * nz + k]; }
    bool cornerInside(int i, int j, int k) const { return inside[((size_t)i * ny + j) * nz + k] != 0; }
};

static inline Field buildField(const SDFLocalField& field, const ChunkRange& r) {
    Field g;
    g.f = &field;
    g.prof = g_activeProfile;
    g.nx = r.sizeX + 1;
    g.ny = r.sizeY + 1;
    g.nz = r.sizeZ + 1;
    g.cx.resize(g.nx);
    g.cy.resize(g.ny);
    g.cz.resize(g.nz);
    for (int i = 0; i < g.nx; i++) g.cx[i] = r.origin.x + (r.minX + i) * r.cellSize;
    for (int j = 0; j < g.ny; j++) g.cy[j] = r.origin.y + (r.minY + j) * r.cellSize;
    for (int k = 0; k < g.nz; k++) g.cz[k] = r.origin.z + (r.minZ + k) * r.cellSize;
    g.d.resize((size_t)g.nx * g.ny * g.nz);
    g.inside.resize((size_t)g.nx * g.ny * g.nz);
    for (int i = 0; i < g.nx; i++)
        for (int j = 0; j < g.ny; j++)
            for (int k = 0; k < g.nz; k++) {
                size_t idx = ((size_t)i * g.ny + j) * g.nz + k;
                g.d[idx] = field.Eval({g.cx[i], g.cy[j], g.cz[k]});
                g.inside[idx] = g.d[idx] < 0.0f ? 1 : 0;
                if (g.prof) g.prof->cornerEvals++;
            }
    return g;
}

// Edge intersection between two corners; returns false if no sign change.
static inline bool edgeIntersect(const Field& g, int ia, int ja, int ka,
                                 int ib, int jb, int kb, HermitePoint& out) {
    if (g.prof) g.prof->edgeTests++;
    if (g.cornerInside(ia, ja, ka) == g.cornerInside(ib, jb, kb)) return false;
    if (g.prof) g.prof->crossingEdges++;
    float da = g.cornerDist(ia, ja, ka);
    float db = g.cornerDist(ib, jb, kb);
    float t = (da != db) ? (da / (da - db)) : 0.5f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    out.px = g.cx[ia] + t * (g.cx[ib] - g.cx[ia]);
    out.py = g.cy[ja] + t * (g.cy[jb] - g.cy[ja]);
    out.pz = g.cz[ka] + t * (g.cz[kb] - g.cz[ka]);
    Vec3 n = g.f->Gradient({out.px, out.py, out.pz});
    out.nx = n.x; out.ny = n.y; out.nz = n.z;
    return true;
}

// Per-chunk cache of grid-edge Hermite results. Every interior grid edge is
// shared by up to 4 cells (each tests it once) plus the topology pass (a 5th
// test); without caching that means up to 5 redundant Gradient() evaluations
// per edge. The Hermite of an edge depends only on its two corners, so all
// consumers can share one exact result. Thread-local (one per worker).
struct EdgeCache {
    int sx = 0, sy = 0, sz = 0;
    int sy1 = 0, sz1 = 0;             // corner counts per axis (size+1)
    std::vector<uint8_t> flag;        // 0=uncached, 1=crossing, 2=clear
    std::vector<HermitePoint> hp;     // valid where flag==1

    void init(int a, int b, int c) {
        sx = a; sy = b; sz = c;
        sy1 = sy + 1; sz1 = sz + 1;
        const size_t n = (size_t)3 * (sx + 1) * sy1 * sz1;
        flag.assign(n, 0);
        hp.resize(n);
    }
    void clear() { if (!flag.empty()) flag.assign(flag.size(), 0); }
    size_t idx(int f, int i, int j, int k) const {
        return (size_t)f * (sx + 1) * sy1 * sz1 + ((size_t)i * sy1 + j) * sz1 + k;
    }
    const HermitePoint* get(int f, int i, int j, int k) const {
        size_t q = idx(f, i, j, k);
        return flag[q] == 1 ? &hp[q] : nullptr;
    }
    bool cached(int f, int i, int j, int k) const { return flag[idx(f, i, j, k)] != 0; }
    void store(int f, int i, int j, int k, bool crossed, const HermitePoint& h) {
        size_t q = idx(f, i, j, k);
        flag[q] = crossed ? 1 : 2;
        if (crossed) hp[q] = h;
    }
};

// Edge Hermite with on-demand caching. Returns the Hermite for the grid edge
// (i,j,k)->(i+di,j+dj,k+dk), computing + caching it on first request.
static inline const HermitePoint* edgeHermite(const Field& g, EdgeCache& ec,
                                              int i, int j, int k,
                                              int di, int dj, int dk) {
    const int f = di ? 0 : (dj ? 1 : 2);
    if (g.prof) g.prof->edgeCacheLookups++;
    if (ec.cached(f, i, j, k)) {
        if (g.prof) g.prof->edgeCacheHits++;
        return ec.get(f, i, j, k);
    }
    HermitePoint h;
    const bool crossed = edgeIntersect(g, i, j, k, i + di, j + dj, k + dk, h);
    ec.store(f, i, j, k, crossed, h);
    return crossed ? ec.get(f, i, j, k) : nullptr;
}

// Solve 3x3 A x = b with partial pivoting. Returns false if singular.
static inline bool solve3x3(float a00, float a01, float a02, float b0,
                            float a10, float a11, float a12, float b1,
                            float a20, float a21, float a22, float b2,
                            float& x, float& y, float& z) {
    float m[3][4] = {
        {a00, a01, a02, b0},
        {a10, a11, a12, b1},
        {a20, a21, a22, b2},
    };
    for (int c = 0; c < 3; c++) {
        int piv = c;
        float best = fabsf(m[c][c]);
        for (int r = c + 1; r < 3; r++) {
            float v = fabsf(m[r][c]);
            if (v > best) { best = v; piv = r; }
        }
        if (best < 1e-12f) return false;
        if (piv != c) std::swap(m[c], m[piv]);
        float dv = m[c][c];
        for (int j = c; j < 4; j++) m[c][j] /= dv;
        for (int r = 0; r < 3; r++) {
            if (r == c) continue;
            float f = m[r][c];
            if (f == 0.0f) continue;
            for (int j = c; j < 4; j++) m[r][j] -= f * m[c][j];
        }
    }
    x = m[0][3]; y = m[1][3]; z = m[2][3];
    return true;
}

// Per-cell vertex from crossing Hermite data. On QEF failure falls back to centroid.
static inline void cellVertex(const HermitePoint* hp, int count, ExtractAlgo algo,
                              float& vx, float& vy, float& vz) {
    if (count == 0) { vx = 0; vy = 0; vz = 0; return; }
    if (algo == ExtractAlgo::DualContouring) {
        float a00 = 0, a01 = 0, a02 = 0, a11 = 0, a12 = 0, a22 = 0;
        float b0 = 0, b1 = 0, b2 = 0;
        for (int q = 0; q < count; q++) {
            float n0 = hp[q].nx, n1 = hp[q].ny, n2 = hp[q].nz;
            float p0 = hp[q].px, p1 = hp[q].py, p2 = hp[q].pz;
            float np = n0 * p0 + n1 * p1 + n2 * p2;
            a00 += n0 * n0; a01 += n0 * n1; a02 += n0 * n2;
            a11 += n1 * n1; a12 += n1 * n2;
            a22 += n2 * n2;
            b0 += n0 * np; b1 += n1 * np; b2 += n2 * np;
        }
        if (!solve3x3(a00, a01, a02, b0, a01, a11, a12, b1, a02, a12, a22, b2, vx, vy, vz)) {
            float sx = 0, sy = 0, sz = 0;
            for (int q = 0; q < count; q++) { sx += hp[q].px; sy += hp[q].py; sz += hp[q].pz; }
            vx = sx / count; vy = sy / count; vz = sz / count;
        }
    } else {
        float sx = 0, sy = 0, sz = 0;
        for (int q = 0; q < count; q++) { sx += hp[q].px; sy += hp[q].py; sz += hp[q].pz; }
        vx = sx / count; vy = sy / count; vz = sz / count;
    }
}

} // namespace detail

// ---- Raw (slot-indexed) extraction for CPU/OpenCL comparison (P4) ----
// Cell slots: cid = (i*sy + j)*sz + k for cell (i,j,k). Raw vertices are NOT
// compacted or deduped: slot arrays hold one entry per cell and present[]
// marks the crossing cells. The OpenCL kernels produce exactly this layout, so
// CPU and GPU raw results can be compared 1:1 (see test_dc_gpu.cpp).

struct RawExtract {
    int sx = 0, sy = 0, sz = 0;
    int minX = 0, minY = 0, minZ = 0;
    float cellSize = 0.25f;
    std::vector<float> cornerD;     // (sx+1)(sy+1)(sz+1), row-major i,j,k
    std::vector<uint8_t> cornerIn;  // cornerD < 0
    std::vector<uint8_t> present;   // sx*sy*sz: 1 = crossing cell
    std::vector<float> vpos;        // 3*sx*sy*sz (valid where present)
    std::vector<float> vnorm;       // 3*sx*sy*sz
    std::vector<uint8_t> crossed;   // rawEdgeCount: 1 = crossed interior edge
    std::vector<uint32_t> indices;  // triangles referencing cell slots
};

inline int rawCellCount(int sx, int sy, int sz) { return sx * sy * sz; }

inline int rawEdgeCount(int sx, int sy, int sz) {
    return sx * (sy - 1) * (sz - 1) + (sx - 1) * sy * (sz - 1) + (sx - 1) * (sy - 1) * sz;
}

// Edge enumeration (must match the OpenCL dc_edge_quad decode and extract()'s
// topology loops exactly): x-edges first, then y-edges, then z-edges, each in
// row-major (i,j,k). r.i/r.j/r.k is the edge's starting corner and fa is the
// axis the edge spans.
struct RawEdge { int fa, i, j, k; };

inline bool decodeRawEdge(int e, int sx, int sy, int sz, RawEdge& r) {
    int ex = sx * (sy - 1) * (sz - 1);
    int ey = (sx - 1) * sy * (sz - 1);
    int ez = (sx - 1) * (sy - 1) * sz;
    if (e < 0 || e >= ex + ey + ez) return false;
    int li, x, y, z;
    if (e < ex)            { r.fa = 0; li = e; x = sx; y = sy - 1; z = sz - 1; }
    else if (e < ex + ey)  { r.fa = 1; li = e - ex; x = sx - 1; y = sy; z = sz - 1; }
    else                   { r.fa = 2; li = e - ex - ey; x = sx - 1; y = sy - 1; z = sz; }
    int k = li % z;
    int t = li / z;
    int j = t % y;
    int i = t / y;
    if (r.fa == 0)      { r.i = i;     r.j = j + 1; r.k = k + 1; }
    else if (r.fa == 1) { r.i = i + 1; r.j = j;     r.k = k + 1; }
    else                { r.i = i + 1; r.j = j + 1; r.k = k; }
    return true;
}

inline int rawCellSlot(int i, int j, int k, int sy, int sz) {
    return (i * sy + j) * sz + k;
}

// The four cell slots around edge (fa, i, j, k) in cyclic order — identical
// mapping to quadAroundEdge.
inline void rawEdgeQuadCells(int fa, int i, int j, int k, int sy, int sz, int c[4]) {
    int a[4][3];
    if (fa == 0) {
        a[0][0] = i;     a[0][1] = j - 1; a[0][2] = k - 1;
        a[1][0] = i;     a[1][1] = j - 1; a[1][2] = k;
        a[2][0] = i;     a[2][1] = j;     a[2][2] = k;
        a[3][0] = i;     a[3][1] = j;     a[3][2] = k - 1;
    } else if (fa == 1) {
        a[0][0] = i - 1; a[0][1] = j;     a[0][2] = k - 1;
        a[1][0] = i - 1; a[1][1] = j;     a[1][2] = k;
        a[2][0] = i;     a[2][1] = j;     a[2][2] = k;
        a[3][0] = i;     a[3][1] = j;     a[3][2] = k - 1;
    } else {
        a[0][0] = i - 1; a[0][1] = j - 1; a[0][2] = k;
        a[1][0] = i - 1; a[1][1] = j;     a[1][2] = k;
        a[2][0] = i;     a[2][1] = j;     a[2][2] = k;
        a[3][0] = i;     a[3][1] = j - 1; a[3][2] = k;
    }
    for (int q = 0; q < 4; q++) c[q] = rawCellSlot(a[q][0], a[q][1], a[q][2], sy, sz);
}

// Rebuild the triangle index list (cell-slot references) from crossed-edge
// flags. Shared by the CPU raw path and the GPU test host so both derive the
// exact same topology from the same crossed[] bits.
inline void buildRawIndices(const std::vector<uint8_t>& crossed, int sx, int sy, int sz,
                            std::vector<uint32_t>& out) {
    out.clear();
    int E = rawEdgeCount(sx, sy, sz);
    for (int e = 0; e < E; e++) {
        if (!crossed[e]) continue;
        RawEdge r;
        decodeRawEdge(e, sx, sy, sz, r);
        int c[4];
        rawEdgeQuadCells(r.fa, r.i, r.j, r.k, sy, sz, c);
        out.push_back((uint32_t)c[0]);
        out.push_back((uint32_t)c[1]);
        out.push_back((uint32_t)c[2]);
        out.push_back((uint32_t)c[0]);
        out.push_back((uint32_t)c[2]);
        out.push_back((uint32_t)c[3]);
    }
}

// ---- Concrete extractors ----

class DualContouringExtractor final : public ISurfaceExtractor {
public:
    bool Extract(const SDFLocalField& field, const ChunkRange& range, Mesh& out) override {
        return extract(field, range, out, ExtractAlgo::DualContouring);
    }

    static bool extract(const SDFLocalField& field, const ChunkRange& range, Mesh& out,
                        ExtractAlgo algo) {
        out.Clear();
        out.algo = algo;
        out.chunkX = range.minX; out.chunkY = range.minY; out.chunkZ = range.minZ;
        out.version = 1;

        ExtractProfile* prof = g_activeProfile;
        auto tB0 = std::chrono::steady_clock::now();
        detail::Field g = detail::buildField(field, range);
        auto tB1 = std::chrono::steady_clock::now();
        if (prof) prof->buildFieldMs += chronoMs(tB0, tB1);
        const int sx = range.sizeX, sy = range.sizeY, sz = range.sizeZ;

        // ---- per-cell vertices ----
        detail::EdgeCache ec;
        ec.init(sx, sy, sz);
        std::vector<int32_t> cellVert((size_t)sx * sy * sz, -1);
        for (int i = 0; i < sx; i++) {
            for (int j = 0; j < sy; j++) {
                for (int k = 0; k < sz; k++) {
                    float vx, vy, vz;
                    Vec3 vn;
                    uint32_t vcolor;
                    if (!cellVertexCompute(g, ec, i, j, k, algo, vx, vy, vz, vn, vcolor)) continue;
                    size_t cellIdx = ((size_t)i * sy + j) * sz + k;
                    cellVert[cellIdx] = (int32_t)out.vertices.size();
                    out.vertices.push_back({vx, vy, vz, vn.x, vn.y, vn.z, vcolor});
                    out.bounds.Include({vx, vy, vz});
                    if (prof) prof->crossingCells++;
                }
            }
        }
        auto tB2 = std::chrono::steady_clock::now();
        if (prof) prof->cellVertexMs += chronoMs(tB1, tB2);

        // ---- topology: one quad per crossed interior grid edge ----
        // The four cells around a crossed edge form the dual quad. Interior
        // edges only: chunk-boundary quads would hang off the mesh (the
        // caller adds a margin when chunk seams matter, see §3.2). Edges were
        // already classified + Hermite-cached by the cell pass, so this is
        // pure cache lookups.
        for (int i = 0; i < sx; i++)
            for (int j = 1; j < sy; j++)
                for (int k = 1; k < sz; k++) {
                    if (detail::edgeHermite(g, ec, i, j, k, 1, 0, 0))
                        quadAroundEdge(cellVert, i, j, k, sx, sy, sz, 0, out);
                }
        for (int i = 1; i < sx; i++)
            for (int j = 0; j < sy; j++)
                for (int k = 1; k < sz; k++) {
                    if (detail::edgeHermite(g, ec, i, j, k, 0, 1, 0))
                        quadAroundEdge(cellVert, i, j, k, sx, sy, sz, 1, out);
                }
        for (int i = 1; i < sx; i++)
            for (int j = 1; j < sy; j++)
                for (int k = 0; k < sz; k++) {
                    if (detail::edgeHermite(g, ec, i, j, k, 0, 0, 1))
                        quadAroundEdge(cellVert, i, j, k, sx, sy, sz, 2, out);
                }
        auto tB3 = std::chrono::steady_clock::now();
        if (prof) prof->topologyMs += chronoMs(tB2, tB3);

        orient(out);
        auto tB4 = std::chrono::steady_clock::now();
        if (prof) prof->orientMs += chronoMs(tB3, tB4);

        dedup(out);
        auto tB5 = std::chrono::steady_clock::now();
        if (prof) prof->dedupMs += chronoMs(tB4, tB5);
        if (prof) {
            prof->vertices += out.vertices.size();
            prof->triangles += out.indices.size() / 3;
        }
        return !out.vertices.empty();
    }

    // Raw slot-indexed extraction (no compaction, no orient, no dedup) for
    // 1:1 comparison against the OpenCL kernels (P4). See RawExtract.
    static bool extractRaw(const SDFLocalField& field, const ChunkRange& range,
                           ExtractAlgo algo, RawExtract& out) {
        out.sx = range.sizeX; out.sy = range.sizeY; out.sz = range.sizeZ;
        out.minX = range.minX; out.minY = range.minY; out.minZ = range.minZ;
        out.cellSize = range.cellSize;
        detail::Field g = detail::buildField(field, range);
        const int sx = range.sizeX, sy = range.sizeY, sz = range.sizeZ;
        out.cornerD = g.d;
        out.cornerIn = g.inside;
        const int nc = rawCellCount(sx, sy, sz);
        out.present.assign(nc, 0);
        out.vpos.assign(nc * 3, 0.0f);
        out.vnorm.assign(nc * 3, 0.0f);
        detail::EdgeCache ec;
        ec.init(sx, sy, sz);
        for (int i = 0; i < sx; i++)
            for (int j = 0; j < sy; j++)
                for (int k = 0; k < sz; k++) {
                    float vx, vy, vz;
                    Vec3 vn;
                    uint32_t vcolor;
                    if (!cellVertexCompute(g, ec, i, j, k, algo, vx, vy, vz, vn, vcolor)) continue;
                    size_t cid = ((size_t)i * sy + j) * sz + k;
                    out.present[cid] = 1;
                    out.vpos[cid * 3 + 0] = vx;
                    out.vpos[cid * 3 + 1] = vy;
                    out.vpos[cid * 3 + 2] = vz;
                    out.vnorm[cid * 3 + 0] = vn.x;
                    out.vnorm[cid * 3 + 1] = vn.y;
                    out.vnorm[cid * 3 + 2] = vn.z;
                }
        const int E = rawEdgeCount(sx, sy, sz);
        out.crossed.assign(E, 0);
        for (int e = 0; e < E; e++) {
            RawEdge r;
            decodeRawEdge(e, sx, sy, sz, r);
            int di = (r.fa == 0) ? 1 : 0;
            int dj = (r.fa == 1) ? 1 : 0;
            int dk = (r.fa == 2) ? 1 : 0;
            if (detail::edgeHermite(g, ec, r.i, r.j, r.k, di, dj, dk))
                out.crossed[e] = 1;
        }
        buildRawIndices(out.crossed, sx, sy, sz, out.indices);
        return true;
    }

private:
    // Per-cell Hermite collection + QEF/centroid vertex + gradient normal.
    // Returns false when the cell has no crossings. Shared by the compacted
    // path (extract) and the raw path (extractRaw) so both stay identical.
    static bool cellVertexCompute(const detail::Field& g, detail::EdgeCache& ec,
                                  int i, int j, int k,
                                  ExtractAlgo algo, float& vx, float& vy, float& vz,
                                  Vec3& vn, uint32_t& vcolor) {
        detail::HermitePoint hp[12];
        int cnt = 0;
        // 12 cell edges: 4 along x, 4 along y, 4 along z. Edge Hermite results
        // are cached per unique grid edge (shared by 4 cells) so the analytic
        // gradient runs once per edge instead of once per adjacent cell.
        for (int q = 0; q < 4; q++) {
            int dj = (q >> 1) & 1, dk = q & 1;
            if (const detail::HermitePoint* h =
                    detail::edgeHermite(g, ec, i, j + dj, k + dk, 1, 0, 0))
                hp[cnt++] = *h;
            if (const detail::HermitePoint* h =
                    detail::edgeHermite(g, ec, i + dj, j, k + dk, 0, 1, 0))
                hp[cnt++] = *h;
            if (const detail::HermitePoint* h =
                    detail::edgeHermite(g, ec, i + dj, j + dk, k, 0, 0, 1))
                hp[cnt++] = *h;
        }
        if (cnt == 0) return false;
        detail::cellVertex(hp, cnt, algo, vx, vy, vz);
        vx = std::max(g.cx[i], std::min(g.cx[i + 1], vx));
        vy = std::max(g.cy[j], std::min(g.cy[j + 1], vy));
        vz = std::max(g.cz[k], std::min(g.cz[k + 1], vz));
        vn = g.f->Gradient({vx, vy, vz});  // vertex normal = analytic gradient
        vcolor = g.f ? g.f->ColorAt({vx, vy, vz}) : 0xFFFFFFFFu;
        return true;
    }

    // Quad of the four cells around the grid edge starting at corner
    // (i,j,k), spanning axis fa (0=x,1=y,2=z). If any surrounding cell is a
    // non-crossing cell the quad is dropped (defensive: cannot happen for a
    // valid sign-change edge, since every cell sharing the edge contains it).
    static void quadAroundEdge(const std::vector<int32_t>& cv, int i, int j, int k,
                               int sx, int sy, int sz, int fa, Mesh& out) {
        int32_t c[4];
        if (fa == 0) {  // x-edge: cells ordered in the (y,z) plane
            c[0] = cellIdx(cv, i, j - 1, k - 1, sx, sy, sz);
            c[1] = cellIdx(cv, i, j - 1, k, sx, sy, sz);
            c[2] = cellIdx(cv, i, j, k, sx, sy, sz);
            c[3] = cellIdx(cv, i, j, k - 1, sx, sy, sz);
        } else if (fa == 1) {  // y-edge: cells ordered in the (x,z) plane
            c[0] = cellIdx(cv, i - 1, j, k - 1, sx, sy, sz);
            c[1] = cellIdx(cv, i - 1, j, k, sx, sy, sz);
            c[2] = cellIdx(cv, i, j, k, sx, sy, sz);
            c[3] = cellIdx(cv, i, j, k - 1, sx, sy, sz);
        } else {  // z-edge: cells ordered in the (x,y) plane
            c[0] = cellIdx(cv, i - 1, j - 1, k, sx, sy, sz);
            c[1] = cellIdx(cv, i - 1, j, k, sx, sy, sz);
            c[2] = cellIdx(cv, i, j, k, sx, sy, sz);
            c[3] = cellIdx(cv, i, j - 1, k, sx, sy, sz);
        }
        if (c[0] < 0 || c[1] < 0 || c[2] < 0 || c[3] < 0) return;
        out.indices.push_back((uint32_t)c[0]);
        out.indices.push_back((uint32_t)c[1]);
        out.indices.push_back((uint32_t)c[2]);
        out.indices.push_back((uint32_t)c[0]);
        out.indices.push_back((uint32_t)c[2]);
        out.indices.push_back((uint32_t)c[3]);
    }

    static int32_t cellIdx(const std::vector<int32_t>& cv, int i, int j, int k,
                           int sx, int sy, int sz) {
        if (i < 0 || j < 0 || k < 0 || i >= sx || j >= sy || k >= sz) return -1;
        return cv[((size_t)i * sy + j) * sz + k];
    }

    // Orient every triangle outward w.r.t. the average of its vertex normals.
    static void orient(Mesh& out) {
        for (size_t t = 0; t + 2 < out.indices.size(); t += 3) {
            uint32_t a = out.indices[t], b = out.indices[t + 1], c = out.indices[t + 2];
            const MeshVertex& va = out.vertices[a];
            const MeshVertex& vb = out.vertices[b];
            const MeshVertex& vc = out.vertices[c];
            float e1x = vb.px - va.px, e1y = vb.py - va.py, e1z = vb.pz - va.pz;
            float e2x = vc.px - va.px, e2y = vc.py - va.py, e2z = vc.pz - va.pz;
            float tx = e1y * e2z - e1z * e2y;
            float ty = e1z * e2x - e1x * e2z;
            float tz = e1x * e2y - e1y * e2x;
            float anx = va.nx + vb.nx + vc.nx;
            float any = va.ny + vb.ny + vc.ny;
            float anz = va.nz + vb.nz + vc.nz;
            if (tx * anx + ty * any + tz * anz < 0.0f) {
                std::swap(out.indices[t + 1], out.indices[t + 2]);
            }
        }
    }

    // Merge bit-identical vertices (grid edges / face points are computed
    // multiple times across adjacent faces). Restores a watertight index
    // topology; duplicates keep the exact same position + normal.
    static void dedup(Mesh& out) {
        std::unordered_map<std::array<int64_t, 3>, uint32_t, VertexKeyHash> seen;
        seen.reserve(out.vertices.size() / 2 + 1);
        std::vector<uint32_t> remap(out.vertices.size());
        std::vector<MeshVertex> vnew;
        vnew.reserve(out.vertices.size());
        for (size_t vi = 0; vi < out.vertices.size(); vi++) {
            const MeshVertex& v = out.vertices[vi];
            uint32_t bx, by, bz;
            std::memcpy(&bx, &v.px, 4);   // bit-exact float keys
            std::memcpy(&by, &v.py, 4);
            std::memcpy(&bz, &v.pz, 4);
            auto key = std::array<int64_t, 3>{ (int64_t)bx, (int64_t)by, (int64_t)bz };
            auto it = seen.find(key);
            if (it == seen.end()) {
                uint32_t ni = (uint32_t)vnew.size();
                seen[key] = ni;
                vnew.push_back(v);
                remap[vi] = ni;
            } else {
                remap[vi] = it->second;
            }
        }
        for (size_t t = 0; t < out.indices.size(); t++) {
            out.indices[t] = remap[out.indices[t]];
        }
        out.vertices.swap(vnew);
    }
};

class SurfaceNetsExtractor final : public ISurfaceExtractor {
public:
    bool Extract(const SDFLocalField& field, const ChunkRange& range, Mesh& out) override {
        return DualContouringExtractor::extract(field, range, out, ExtractAlgo::SurfaceNets);
    }
};

} // namespace xraphics_surface
