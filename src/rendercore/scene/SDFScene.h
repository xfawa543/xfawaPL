#pragma once
// SDFScene.h — Xraphics P2 scene data structures.
//
// Persistent SDF model, spatial index, mesh, and scene containers. Pure data
// plus small helpers: no runtime globals, no backend dependency, so this header
// can be unit-tested and reused by the CPU/OpenCL extractors (P3/P4) and by the
// next-generation main path (P6). See docs/design/NEXT_GEN_ARCHITECTURE.md §4.
//
// The SDF primitive formulas themselves are NOT duplicated here: they come from
// the single shared source renderer/opencl/kernels/sd_primitives.cl (embedded on
// the OpenCL side via SDFPrimitivesSource.h, included as C++ here).

#include "../math/Vec3.h"
#include <cstdint>
#include <cstddef>
#include <cmath>
#include <vector>
#include <unordered_map>
#if defined(_MSC_VER) && !defined(XR_DISABLE_SSE)
#include <immintrin.h>
#define XR_HAS_SSE 1
#else
#define XR_HAS_SSE 0
#endif

// ---- Axis-aligned bounding box ----
struct Bounds {
    Vec3 min, max;

    Bounds() : min{1e30f, 1e30f, 1e30f}, max{-1e30f, -1e30f, -1e30f} {}

    bool IsValid() const { return min.x <= max.x && min.y <= max.y && min.z <= max.z; }

    void Reset() { *this = Bounds(); }

    void Include(Vec3 p) {
        if (p.x < min.x) min.x = p.x; if (p.y < min.y) min.y = p.y; if (p.z < min.z) min.z = p.z;
        if (p.x > max.x) max.x = p.x; if (p.y > max.y) max.y = p.y; if (p.z > max.z) max.z = p.z;
    }

    void IncludeSphere(Vec3 c, float r) {
        Include({c.x - r, c.y - r, c.z - r});
        Include({c.x + r, c.y + r, c.z + r});
    }

    Vec3 Center() const { return {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f, (min.z + max.z) * 0.5f}; }

    Vec3 Extent() const { return {max.x - min.x, max.y - min.y, max.z - min.z}; }

    bool Intersects(const Bounds& o) const {
        return min.x <= o.max.x && max.x >= o.min.x &&
               min.y <= o.max.y && max.y >= o.min.y &&
               min.z <= o.max.z && max.z >= o.min.z;
    }
};

// ---- SDF primitive (language-side x3d object → here) ----
// sceneType 2..9 reuses the existing mapping (9 = mesh placeholder = box).
struct SDFPrimitive {
    int      sceneType = 2;
    Vec3     position{0.0f, 0.0f, 0.0f};
    Vec3     size{1.0f, 1.0f, 1.0f};
    uint32_t color = 0xFFFFFFFF;
    float    rotation = 0.0f;              // degrees around Y
    float    boundRadius = 1.0f;           // precomputed
    // Precomputed per-object constants (mirrors UploadObjects / sdSceneMulti build)
    float    cosRot = 1.0f, sinRot = 0.0f;
    float    invSx = 1.0f, invSy = 1.0f, invSz = 1.0f;
    float    scaleMin = 1.0f;

    // Recompute boundRadius + transform constants from the raw params.
    void Prepare() {
        boundRadius = fmaxf(size.x, fmaxf(size.y, size.z)) * 1.2f;
        float rotRad = rotation * 3.14159265f / 180.0f;
        cosRot = cosf(rotRad);
        sinRot = sinf(rotRad);
        invSx = 1.0f / fmaxf(size.x, 0.001f);
        invSy = 1.0f / fmaxf(size.y, 0.001f);
        invSz = 1.0f / fmaxf(size.z, 0.001f);
        scaleMin = fminf(size.x, fminf(size.y, size.z));
    }

    bool SameParams(const SDFPrimitive& o) const {
        return sceneType == o.sceneType &&
               position.x == o.position.x && position.y == o.position.y && position.z == o.position.z &&
               size.x == o.size.x && size.y == o.size.y && size.z == o.size.z &&
               color == o.color && rotation == o.rotation;
    }
};

// ---- Spatial acceleration: uniform grid over primitive AABBs ----
struct SpatialHashGrid {
    float cellSize = 1.0f;
    std::unordered_map<int64_t, std::vector<uint32_t>> cells;  // cell key → primitive indices

    static int64_t CellKey(int cx, int cy, int cz) {
        return ((int64_t)(uint32_t)cx << 42) ^ ((int64_t)(uint32_t)cy << 21) ^ (int64_t)(uint32_t)cz;
    }

    void Clear() { cells.clear(); }

    // Insert primIndex into every cell overlapping its AABB.
    void Insert(const Bounds& aabb, uint32_t primIndex) {
        if (!aabb.IsValid()) return;
        int minCx = (int)floorf(aabb.min.x / cellSize), maxCx = (int)floorf(aabb.max.x / cellSize);
        int minCy = (int)floorf(aabb.min.y / cellSize), maxCy = (int)floorf(aabb.max.y / cellSize);
        int minCz = (int)floorf(aabb.min.z / cellSize), maxCz = (int)floorf(aabb.max.z / cellSize);
        if (maxCx - minCx > 64 || maxCy - minCy > 64 || maxCz - minCz > 64) return;  // degenerate guard
        for (int cx = minCx; cx <= maxCx; cx++)
            for (int cy = minCy; cy <= maxCy; cy++)
                for (int cz = minCz; cz <= maxCz; cz++)
                    cells[CellKey(cx, cy, cz)].push_back(primIndex);
    }

    // Appends indices of primitives overlapping the given cell to out.
    void QueryCell(int cx, int cy, int cz, std::vector<uint32_t>& out) const {
        auto it = cells.find(CellKey(cx, cy, cz));
        if (it != cells.end()) out.insert(out.end(), it->second.begin(), it->second.end());
    }
};

// ---- Local SDF field (per-chunk evaluator used by the extractors) ----
// Includes the single shared SDF formula source. The OpenCL-style math names
// are mapped to their float C++ versions for the duration of the include.
#define fmax fmaxf
#define fmin fminf
#define fabs fabsf
#define sqrt sqrtf
#define cos cosf
#define sin sinf
#include "../renderer/opencl/kernels/sd_primitives.cl"
#undef fmax
#undef fmin
#undef fabs
#undef sqrt
#undef cos
#undef sin

// Optional profiling counters attached to a field (nullptr = disabled).
// Pure counters: no timing, no win32 dependency, negligible when disabled.
struct SDFEvalStats {
    long long evalCalls = 0;      // Eval() invocations (incl. gradient samples)
    long long gradientCalls = 0;  // Gradient() invocations (6 Evals each)
    long long primIterations = 0; // total primitives scanned inside Eval()
    long long fullPrimEvals = 0;  // primitives passing the culling test (full eval)
    void reset() { *this = SDFEvalStats(); }
};

struct SDFLocalField {
    const SDFPrimitive* prims = nullptr;   // only primitives overlapping the chunk
    int count = 0;
    Bounds worldBounds;
    SDFEvalStats* stats = nullptr;         // optional profiling (default disabled)
    // Optional SoA cull prefilter (X/Y/Z position + boundRadius). Built once per
    // chunk via PrepareCull(); when empty, Eval falls back to the scalar loop.
    // Results are bit-identical either way (same per-prim math, same order).
    std::vector<float> cullX, cullY, cullZ, cullR;

    void PrepareCull() {
        cullX.resize(count);
        cullY.resize(count);
        cullZ.resize(count);
        cullR.resize(count);
        for (int i = 0; i < count; i++) {
            cullX[i] = prims[i].position.x;
            cullY[i] = prims[i].position.y;
            cullZ[i] = prims[i].position.z;
            cullR[i] = prims[i].boundRadius;
        }
    }

    // Aggregated signed distance, identical to sdSceneMulti/sdSceneMultiImpl.
    float Eval(Vec3 p) const {
        SDFEvalStats* st = stats;
        if (st) st->evalCalls++;
        if (count == 0) return 1000.0f;
        float d = 1000.0f;
#if XR_HAS_SSE
        if (!cullX.empty() && (int)cullX.size() >= count) {
            const float* cx = cullX.data(), *cy = cullY.data();
            const float* cz = cullZ.data(), *cr = cullR.data();
            const __m128 pxv = _mm_set1_ps(p.x);
            const __m128 pyv = _mm_set1_ps(p.y);
            const __m128 pzv = _mm_set1_ps(p.z);
            for (int i = 0; i < count; i += 4) {
                const int n = count - i;
                // Wide conservative prefilter against the batch-start d. This
                // is a superset of the scalar-passing set (d only shrinks, so a
                // prim culled here is culled for any later d too); each lane is
                // then re-checked with the exact scalar cull + current d below,
                // so results are bit-identical to the scalar loop.
                __m128 dxv = _mm_sub_ps(pxv, _mm_loadu_ps(cx + i));
                __m128 dyv = _mm_sub_ps(pyv, _mm_loadu_ps(cy + i));
                __m128 dzv = _mm_sub_ps(pzv, _mm_loadu_ps(cz + i));
                __m128 distSqv = _mm_add_ps(_mm_mul_ps(dxv, dxv),
                                            _mm_add_ps(_mm_mul_ps(dyv, dyv), _mm_mul_ps(dzv, dzv)));
                __m128 brv = _mm_add_ps(_mm_loadu_ps(cr + i), _mm_set1_ps(d));
                __m128 thresh = _mm_mul_ps(brv, brv);
                int mask = _mm_movemask_ps(_mm_cmple_ps(distSqv, thresh));
                if (n < 4) mask &= (1 << n) - 1;
                while (mask) {
                    unsigned long bit = 0;
                    _BitScanForward(&bit, (unsigned long)mask);
                    mask &= mask - 1;
                    const SDFPrimitive& o = prims[i + (int)bit];
                    float dx = p.x - o.position.x;
                    float dy = p.y - o.position.y;
                    float dz = p.z - o.position.z;
                    float distSq = dx*dx + dy*dy + dz*dz;
                    float br = o.boundRadius + d;
                    if (distSq > br * br) continue;
                    if (st) st->fullPrimEvals++;
                    float opx = dx, opy = dy, opz = dz;
                    if (o.cosRot != 1.0f) {
                        float rx = opx * o.cosRot - opz * o.sinRot;
                        float rz = opx * o.sinRot + opz * o.cosRot;
                        opx = rx; opz = rz;
                    }
                    float dObj = sdPrimitiveScene(o.sceneType, opx * o.invSx, opy * o.invSy, opz * o.invSz) * o.scaleMin;
                    d = opSmoothUnion(d, dObj, 0.15f);
                }
            }
            if (st) st->primIterations += count;
            return d;
        }
#endif
        for (int i = 0; i < count; i++) {
            const SDFPrimitive& o = prims[i];
            float dx = p.x - o.position.x, dy = p.y - o.position.y, dz = p.z - o.position.z;
            float distSq = dx*dx + dy*dy + dz*dz;
            float br = o.boundRadius + d;
            if (distSq > br * br) continue;
            if (st) st->fullPrimEvals++;
            float opx = dx, opy = dy, opz = dz;
            if (o.cosRot != 1.0f) {
                float rx = opx * o.cosRot - opz * o.sinRot;
                float rz = opx * o.sinRot + opz * o.cosRot;
                opx = rx; opz = rz;
            }
            float dObj = sdPrimitiveScene(o.sceneType, opx * o.invSx, opy * o.invSy, opz * o.invSz) * o.scaleMin;
            d = opSmoothUnion(d, dObj, 0.15f);
        }
        if (st) st->primIterations += count;
        return d;
    }

    // Normalized gradient via central differences (DC normal source).
    Vec3 Gradient(Vec3 p) const {
        SDFEvalStats* st = stats;
        if (st) st->gradientCalls++;
        const float h = 0.01f;
        float dx = (Eval({p.x + h, p.y, p.z}) - Eval({p.x - h, p.y, p.z})) / (2.0f * h);
        float dy = (Eval({p.x, p.y + h, p.z}) - Eval({p.x, p.y - h, p.z})) / (2.0f * h);
        float dz = (Eval({p.x, p.y, p.z + h}) - Eval({p.x, p.y, p.z - h})) / (2.0f * h);
        return vec3_norm({dx, dy, dz});
    }

    // Color of the primitive with the minimum exact SDF distance at p (the
    // march path's "closest object wins" rule), used to bake per-vertex object
    // colors during surface extraction so the mesh rasterizer shows scene
    // colors. No distance prefilter here: the isosurface can extend beyond a
    // primitive's boundRadius (sdPrimitiveScene hardcodes primitive dimensions
    // that ignore size, e.g. the radius-0.8 sphere), and coarse DC cells place
    // vertices off the exact surface, so a boundRadius-based reject colored
    // valid extracted vertices with the 0xFFFFFFFF fallback (white geometry;
    // dc_color_fix, validated in test_results\dc_color_fix_20261024_003824).
    // Exact evaluation of every primitive keeps the march's closest-object
    // semantics; ColorAt runs once per extracted vertex so the cost is
    // negligible. Near-black colors are clamped to grey (same 0.7 rule as the
    // march reference) so lit mesh pixels stay well above the cleared
    // background.
    uint32_t ColorAt(Vec3 p) const {
        if (count == 0) return 0xFFFFFFFFu;
        int best = -1;
        float bestD = 1000.0f;
        for (int i = 0; i < count; i++) {
            const SDFPrimitive& o = prims[i];
            float dx = p.x - o.position.x, dy = p.y - o.position.y, dz = p.z - o.position.z;
            float opx = dx, opy = dy, opz = dz;
            if (o.cosRot != 1.0f) {
                float rx = opx * o.cosRot - opz * o.sinRot;
                float rz = opx * o.sinRot + opz * o.cosRot;
                opx = rx; opz = rz;
            }
            float dObj = sdPrimitiveScene(o.sceneType, opx * o.invSx, opy * o.invSy, opz * o.invSz) * o.scaleMin;
            if (dObj < bestD) { bestD = dObj; best = i; }
        }
        if (best < 0) return 0xFFFFFFFFu;
        uint32_t c = prims[best].color;
        if (((c >> 16) & 0xFF) < 13 && ((c >> 8) & 0xFF) < 13 && (c & 0xFF) < 13)
            c = 0xB2B2B2u;   // near-black clamp (march reference rule: 0.7 grey)
        return 0xFF000000u | (c & 0x00FFFFFFu);
    }
};

// ---- Surface extraction ----
enum class ExtractAlgo {
    DualContouring,   // primary (keeps sharp edges)
    SurfaceNets,      // fallback (smooth / low-quality LOD)
};

struct ChunkRange {
    int minX = 0, minY = 0, minZ = 0;   // inclusive cell start
    int sizeX = 16, sizeY = 16, sizeZ = 16;  // cell counts per axis
    Vec3 origin{0.0f, 0.0f, 0.0f};      // world origin of chunk grid
    float cellSize = 0.25f;

    Bounds ToWorldBounds() const {
        Bounds b;
        b.min = {origin.x + minX * cellSize, origin.y + minY * cellSize, origin.z + minZ * cellSize};
        b.max = {origin.x + (minX + sizeX) * cellSize, origin.y + (minY + sizeY) * cellSize, origin.z + (minZ + sizeZ) * cellSize};
        return b;
    }

    static uint64_t ChunkId(int cx, int cy, int cz) {
        return ((uint64_t)(uint32_t)cx << 42) ^ ((uint64_t)(uint32_t)cy << 21) ^ (uint64_t)(uint32_t)cz;
    }
};

// ---- Mesh ----
struct MeshVertex {
    float px, py, pz;
    float nx, ny, nz;
    uint32_t color;
};

struct Mesh {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    Bounds bounds;
    int chunkX = 0, chunkY = 0, chunkZ = 0;  // owning chunk
    uint64_t version = 0;                    // rebuild version
    uint64_t cookie = 0;                     // P6: GPU buffer cache identity
    ExtractAlgo algo = ExtractAlgo::DualContouring;

    void Clear() { vertices.clear(); indices.clear(); bounds.Reset(); }
    bool IsEmpty() const { return vertices.empty() || indices.empty(); }
};

class ISurfaceExtractor {
public:
    virtual ~ISurfaceExtractor() = default;
    // field: chunk-local evaluator (only primitives overlapping the chunk)
    // out:   extracted mesh (vertices / indices / bounds / version)
    virtual bool Extract(const SDFLocalField& field, const ChunkRange& range, Mesh& out) = 0;
};

// ---- Persistent SDF model ----
struct SDFModel {
    std::vector<SDFPrimitive> primitives;
    uint64_t version = 0;          // bumped on any actual change
    SpatialHashGrid grid;
    Bounds worldBounds;

    // Slot-based update matching the per-frame declaration semantics:
    // same slot → same logical object, updated in place. Returns true (and
    // bumps version) only when a parameter actually changed or a slot was added.
    bool Put(size_t slot, const SDFPrimitive& prim) {
        if (slot < primitives.size()) {
            if (primitives[slot].SameParams(prim)) return false;
            primitives[slot] = prim;
        } else {
            primitives.push_back(prim);
        }
        version++;
        return true;
    }

    // Truncate to count (used when a frame declares fewer objects than before).
    void Resize(size_t count) {
        if (count >= primitives.size()) return;
        primitives.resize(count);
        version++;
    }

    void Clear() {
        if (primitives.empty()) return;
        primitives.clear();
        version++;
    }

    // Recompute per-primitive constants + spatial index + world bounds.
    // O(N); call only when version changed.
    void RebuildAcceleration() {
        worldBounds.Reset();
        grid.Clear();
        grid.cellSize = 1.0f;
        for (size_t i = 0; i < primitives.size(); i++) {
            SDFPrimitive& pr = primitives[i];
            pr.Prepare();
            Bounds aabb;
            aabb.IncludeSphere(pr.position, pr.boundRadius);
            worldBounds.IncludeSphere(pr.position, pr.boundRadius);
            grid.Insert(aabb, (uint32_t)i);
        }
    }

    SDFLocalField MakeField() const {
        SDFLocalField f;
        f.prims = primitives.data();
        f.count = (int)primitives.size();
        f.worldBounds = worldBounds;
        return f;
    }
};

// ---- Scene (persistent model + chunk mesh cache + dirty tracking) ----
struct Scene {
    SDFModel model;
    std::unordered_map<uint64_t, Mesh> chunkMeshes;  // key = packed 3D chunk id
    std::vector<uint64_t> dirtyChunks;               // awaiting rebuild / re-upload
    uint64_t extractionVersion = 0;                  // last model.version consumed by extraction

    void MarkChunkDirty(uint64_t chunkId) {
        for (uint64_t id : dirtyChunks) {
            if (id == chunkId) return;
        }
        dirtyChunks.push_back(chunkId);
    }
};
