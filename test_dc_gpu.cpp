// test_dc_gpu.cpp — P4: OpenCL DC extraction vs CPU reference consistency.
//
// Verifies "CPU vs OpenCL 提取结果一致" (NEXT_GEN_ARCHITECTURE.md P4): the OpenCL
// kernels in kernels/dc_extract.cl (embedded via DCExtractSource.h) must
// reproduce the CPU extractor's raw slot-indexed output (SurfaceExtractor.h
// extractRaw) for the same shared SDF field.
//
// Checks per scene (sphere / box / two-sphere composite):
//   [1] corner signed distances within tolerance, inside bits EXACT
//   [2] present flags EXACT (identical crossing cells)
//   [3] vertex positions / normals slot-by-slot within tolerance
//   [4] crossed-edge flags EXACT  ->  identical triangle topology
//   [5] triangle index lists EXACT
//   [6] raw mesh watertight + GPU silhouette vs CPU mesh and vs ray march
//
// Build (no CMake change, per DEVELOPMENT_CONSTRAINTS §3.2):
//   cl /std:c++17 /O2 /EHsc /I src/runtime /I D:/opencl/include test_dc_gpu.cpp
//      /Fe:test_dc_gpu.exe D:/opencl/lib/OpenCL.lib
//
// NOTE: the program is built WITHOUT -cl-fast-relaxed-math so the GPU math
// stays IEEE-comparable with the CPU reference.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdio>
#include <cstring>
#include <cmath>
#include <vector>
#include <map>
#include <windows.h>
#include <CL/cl.h>

#include "xraphics/scene/SDFScene.h"
#include "xraphics/surface/SurfaceExtractor.h"
#include "xraphics/renderer/opencl/SDFPrimitivesSource.h"
#include "xraphics/renderer/opencl/DCExtractSource.h"

using namespace xraphics_surface;

static int g_fail = 0;

static void check(bool ok, const char* what, const char* scene) {
    if (ok) printf("[PASS] [%s] %s\n", scene, what);
    else { printf("[FAIL] [%s] %s\n", scene, what); g_fail++; }
}

// ---- minimal OpenCL context (mirror of OpenCLBackend::InitCL) ----
static cl_device_id g_dev = nullptr;
static cl_context   g_ctx = nullptr;
static cl_command_queue g_q = nullptr;
static cl_program   g_prog = nullptr;

static bool clInit() {
    cl_int err;
    cl_platform_id platforms[4];
    cl_uint nPlatforms = 0;
    err = clGetPlatformIDs(4, platforms, &nPlatforms);
    if (err != CL_SUCCESS || nPlatforms == 0) { printf("[cl] no platform\n"); return false; }
    cl_platform_id platform = platforms[0];
    err = clGetDeviceIDs(platform, CL_DEVICE_TYPE_GPU, 1, &g_dev, nullptr);
    if (err != CL_SUCCESS) {
        err = clGetDeviceIDs(platform, CL_DEVICE_TYPE_CPU, 1, &g_dev, nullptr);
        if (err != CL_SUCCESS) { printf("[cl] no device\n"); return false; }
    }
    char dname[256] = {0};
    clGetDeviceInfo(g_dev, CL_DEVICE_NAME, sizeof(dname), dname, nullptr);
    printf("[cl] device: %s\n", dname);
    g_ctx = clCreateContext(nullptr, 1, &g_dev, nullptr, nullptr, &err);
    if (!g_ctx) { printf("[cl] context failed\n"); return false; }
    g_q = clCreateCommandQueue(g_ctx, g_dev, 0, &err);
    if (!g_q) { printf("[cl] queue failed\n"); return false; }

    const char* srcs[] = { SDF_PRIMITIVES_SOURCE, DC_EXTRACT_SOURCE };
    const size_t lens[] = { strlen(SDF_PRIMITIVES_SOURCE), strlen(DC_EXTRACT_SOURCE) };
    g_prog = clCreateProgramWithSource(g_ctx, 2, srcs, lens, &err);
    if (!g_prog) { printf("[cl] program source failed\n"); return false; }
    err = clBuildProgram(g_prog, 1, &g_dev, nullptr, nullptr, nullptr);
    if (err != CL_SUCCESS) {
        size_t sz = 0;
        clGetProgramBuildInfo(g_prog, g_dev, CL_PROGRAM_BUILD_LOG, 0, nullptr, &sz);
        std::vector<char> log(sz + 1);
        clGetProgramBuildInfo(g_prog, g_dev, CL_PROGRAM_BUILD_LOG, sz, log.data(), nullptr);
        printf("[cl] build failed:\n%s\n", log.data());
        return false;
    }
    return true;
}

static void clShutdown() {
    if (g_prog) clReleaseProgram(g_prog);
    if (g_q) clReleaseCommandQueue(g_q);
    if (g_ctx) clReleaseContext(g_ctx);
}

static cl_kernel makeKernel(const char* name) {
    cl_int err;
    cl_kernel k = clCreateKernel(g_prog, name, &err);
    if (!k) printf("[cl] kernel '%s' failed (%d)\n", name, err);
    return k;
}

// ---- objects buffer from prepared SDFPrimitive constants ----
static void buildObjects(const SDFModel& m, std::vector<float>& out) {
    out.assign(m.primitives.size() * 16, 0.0f);
    for (size_t i = 0; i < m.primitives.size(); i++) {
        const SDFPrimitive& p = m.primitives[i];
        float* o = out.data() + i * 16;
        o[0] = (float)p.sceneType;
        o[1] = p.position.x; o[2] = p.position.y; o[3] = p.position.z;
        o[4] = p.size.x; o[5] = p.size.y; o[6] = p.size.z;
        uint32_t col = p.color; memcpy(&o[7], &col, 4);
        o[8] = 0.0f;
        o[9] = p.boundRadius;
        o[10] = p.cosRot; o[11] = p.sinRot;
        o[12] = p.invSx; o[13] = p.invSy; o[14] = p.invSz;
        o[15] = p.scaleMin;
    }
}

// ---- GPU extraction into a RawExtract ----
static bool gpuExtract(const RawExtract& cpu, const std::vector<float>& objects,
                       int algo, RawExtract& out) {
    const int sx = cpu.sx, sy = cpu.sy, sz = cpu.sz;
    const int nCorners = (sx + 1) * (sy + 1) * (sz + 1);
    const int nCells = sx * sy * sz;
    const int nEdges = rawEdgeCount(sx, sy, sz);
    cl_int err;

    cl_mem objBuf = clCreateBuffer(g_ctx, CL_MEM_READ_ONLY, objects.size() * sizeof(float), nullptr, &err);
    cl_mem dBuf = clCreateBuffer(g_ctx, CL_MEM_READ_WRITE, nCorners * sizeof(float), nullptr, &err);
    cl_mem inBuf = clCreateBuffer(g_ctx, CL_MEM_READ_WRITE, nCorners, nullptr, &err);
    cl_mem presBuf = clCreateBuffer(g_ctx, CL_MEM_WRITE_ONLY, nCells, nullptr, &err);
    cl_mem vposBuf = clCreateBuffer(g_ctx, CL_MEM_WRITE_ONLY, nCells * 3 * sizeof(float), nullptr, &err);
    cl_mem vnormBuf = clCreateBuffer(g_ctx, CL_MEM_WRITE_ONLY, nCells * 3 * sizeof(float), nullptr, &err);
    cl_mem crossBuf = clCreateBuffer(g_ctx, CL_MEM_WRITE_ONLY, nEdges, nullptr, &err);
    if (!objBuf || !dBuf || !inBuf || !presBuf || !vposBuf || !vnormBuf || !crossBuf) return false;

    clEnqueueWriteBuffer(g_q, objBuf, CL_TRUE, 0, objects.size() * sizeof(float), objects.data(), 0, nullptr, nullptr);

    cl_kernel kField = makeKernel("dc_field_eval");
    cl_kernel kCell = makeKernel("dc_cell_vertex");
    cl_kernel kEdge = makeKernel("dc_edge_quad");
    if (!kField || !kCell || !kEdge) return false;

    auto setF = [&](cl_kernel k, cl_uint i, float v) { clSetKernelArg(k, i, sizeof(float), &v); };
    auto setI = [&](cl_kernel k, cl_uint i, int v) { clSetKernelArg(k, i, sizeof(int), &v); };
    auto setB = [&](cl_kernel k, cl_uint i, cl_mem m) { clSetKernelArg(k, i, sizeof(cl_mem), &m); };

    int objCount = (int)objects.size() / 16;
    // dc_field_eval(objects, objCount, sx, sy, sz, cellSize, ox, oy, oz, minX, minY, minZ, d, inside)
    int ai = 0;
    setB(kField, ai++, objBuf); setI(kField, ai++, objCount);
    setI(kField, ai++, sx); setI(kField, ai++, sy); setI(kField, ai++, sz);
    setF(kField, ai++, cpu.cellSize);
    setF(kField, ai++, 0.0f); setF(kField, ai++, 0.0f); setF(kField, ai++, 0.0f);
    setI(kField, ai++, cpu.minX); setI(kField, ai++, cpu.minY); setI(kField, ai++, cpu.minZ);
    setB(kField, ai++, dBuf); setB(kField, ai++, inBuf);
    size_t nCor = (size_t)nCorners;
    err = clEnqueueNDRangeKernel(g_q, kField, 1, nullptr, &nCor, nullptr, 0, nullptr, nullptr);

    // dc_cell_vertex(objects, objCount, sx, sy, sz, cellSize, ox, oy, oz, minX, minY, minZ, d, inside, algo, present, vpos, vnorm)
    ai = 0;
    setB(kCell, ai++, objBuf); setI(kCell, ai++, objCount);
    setI(kCell, ai++, sx); setI(kCell, ai++, sy); setI(kCell, ai++, sz);
    setF(kCell, ai++, cpu.cellSize);
    setF(kCell, ai++, 0.0f); setF(kCell, ai++, 0.0f); setF(kCell, ai++, 0.0f);
    setI(kCell, ai++, cpu.minX); setI(kCell, ai++, cpu.minY); setI(kCell, ai++, cpu.minZ);
    setB(kCell, ai++, dBuf); setB(kCell, ai++, inBuf);
    setI(kCell, ai++, algo);
    setB(kCell, ai++, presBuf); setB(kCell, ai++, vposBuf); setB(kCell, ai++, vnormBuf);
    size_t nCel = (size_t)nCells;
    err = clEnqueueNDRangeKernel(g_q, kCell, 1, nullptr, &nCel, nullptr, 0, nullptr, nullptr);

    // dc_edge_quad(objects, objCount, sx, sy, sz, cellSize, ox, oy, oz, minX, minY, minZ, d, inside, crossed)
    ai = 0;
    setB(kEdge, ai++, objBuf); setI(kEdge, ai++, objCount);
    setI(kEdge, ai++, sx); setI(kEdge, ai++, sy); setI(kEdge, ai++, sz);
    setF(kEdge, ai++, cpu.cellSize);
    setF(kEdge, ai++, 0.0f); setF(kEdge, ai++, 0.0f); setF(kEdge, ai++, 0.0f);
    setI(kEdge, ai++, cpu.minX); setI(kEdge, ai++, cpu.minY); setI(kEdge, ai++, cpu.minZ);
    setB(kEdge, ai++, dBuf); setB(kEdge, ai++, inBuf);
    setB(kEdge, ai++, crossBuf);
    size_t nEdg = (size_t)nEdges;
    err = clEnqueueNDRangeKernel(g_q, kEdge, 1, nullptr, &nEdg, nullptr, 0, nullptr, nullptr);

    out.sx = sx; out.sy = sy; out.sz = sz;
    out.minX = cpu.minX; out.minY = cpu.minY; out.minZ = cpu.minZ;
    out.cellSize = cpu.cellSize;
    out.cornerD.resize(nCorners); out.cornerIn.resize(nCorners);
    out.present.resize(nCells); out.vpos.resize(nCells * 3); out.vnorm.resize(nCells * 3);
    out.crossed.resize(nEdges);
    clEnqueueReadBuffer(g_q, dBuf, CL_TRUE, 0, nCorners * sizeof(float), out.cornerD.data(), 0, nullptr, nullptr);
    clEnqueueReadBuffer(g_q, inBuf, CL_TRUE, 0, nCorners, out.cornerIn.data(), 0, nullptr, nullptr);
    clEnqueueReadBuffer(g_q, presBuf, CL_TRUE, 0, nCells, out.present.data(), 0, nullptr, nullptr);
    clEnqueueReadBuffer(g_q, vposBuf, CL_TRUE, 0, nCells * 3 * sizeof(float), out.vpos.data(), 0, nullptr, nullptr);
    clEnqueueReadBuffer(g_q, vnormBuf, CL_TRUE, 0, nCells * 3 * sizeof(float), out.vnorm.data(), 0, nullptr, nullptr);
    clEnqueueReadBuffer(g_q, crossBuf, CL_TRUE, 0, nEdges, out.crossed.data(), 0, nullptr, nullptr);
    buildRawIndices(out.crossed, sx, sy, sz, out.indices);

    clReleaseKernel(kField); clReleaseKernel(kCell); clReleaseKernel(kEdge);
    clReleaseMemObject(objBuf); clReleaseMemObject(dBuf); clReleaseMemObject(inBuf);
    clReleaseMemObject(presBuf); clReleaseMemObject(vposBuf); clReleaseMemObject(vnormBuf);
    clReleaseMemObject(crossBuf);
    return true;
}

// ---- watertightness on a raw (slot-indexed) mesh ----
static bool checkWatertightRaw(const RawExtract& raw) {
    std::map<std::pair<uint32_t, uint32_t>, int> edges;
    for (size_t t = 0; t + 2 < raw.indices.size(); t += 3) {
        uint32_t a = raw.indices[t], b = raw.indices[t + 1], c = raw.indices[t + 2];
        if (a >= raw.present.size() || b >= raw.present.size() || c >= raw.present.size()) return false;
        if (!raw.present[a] || !raw.present[b] || !raw.present[c]) return false;
        uint32_t e[3][2] = {{a, b}, {b, c}, {c, a}};
        for (int q = 0; q < 3; q++) {
            uint32_t lo = e[q][0] < e[q][1] ? e[q][0] : e[q][1];
            uint32_t hi = e[q][0] < e[q][1] ? e[q][1] : e[q][0];
            edges[{lo, hi}]++;
        }
    }
    for (auto& kv : edges) if (kv.second != 2) return false;
    return true;
}

static double rawArea(const RawExtract& raw) {
    double a = 0;
    for (size_t t = 0; t + 2 < raw.indices.size(); t += 3) {
        uint32_t i0 = raw.indices[t], i1 = raw.indices[t + 1], i2 = raw.indices[t + 2];
        const float* A = raw.vpos.data() + i0 * 3;
        const float* B = raw.vpos.data() + i1 * 3;
        const float* C = raw.vpos.data() + i2 * 3;
        double e1x = B[0] - A[0], e1y = B[1] - A[1], e1z = B[2] - A[2];
        double e2x = C[0] - A[0], e2y = C[1] - A[1], e2z = C[2] - A[2];
        double tx = e1y * e2z - e1z * e2y;
        double ty = e1z * e2x - e1x * e2z;
        double tz = e1x * e2y - e1y * e2x;
        a += 0.5 * sqrt(tx * tx + ty * ty + tz * tz);
    }
    return a;
}

// ---- orthographic +Z silhouette via software rasterization ----
static void rasterSilhouette(const RawExtract& raw, float x0, float y0, float x1, float y1,
                             int N, std::vector<uint8_t>& out) {
    out.assign((size_t)N * N, 0);
    float s = (float)N / (x1 - x0);
    for (size_t t = 0; t + 2 < raw.indices.size(); t += 3) {
        const float* A = raw.vpos.data() + raw.indices[t] * 3;
        const float* B = raw.vpos.data() + raw.indices[t + 1] * 3;
        const float* C = raw.vpos.data() + raw.indices[t + 2] * 3;
        float x[3] = {(A[0] - x0) * s, (B[0] - x0) * s, (C[0] - x0) * s};
        float y[3] = {(A[1] - y0) * s, (B[1] - y0) * s, (C[1] - y0) * s};
        int minX = (int)floorf(std::min(x[0], std::min(x[1], x[2])));
        int maxX = (int)ceilf(std::max(x[0], std::max(x[1], x[2])));
        int minY = (int)floorf(std::min(y[0], std::min(y[1], y[2])));
        int maxY = (int)ceilf(std::max(y[0], std::max(y[1], y[2])));
        minX = std::max(0, minX); maxX = std::min(N - 1, maxX);
        minY = std::max(0, minY); maxY = std::min(N - 1, maxY);
        float e0x = x[1] - x[0], e0y = y[1] - y[0];
        float e1x = x[2] - x[0], e1y = y[2] - y[0];
        float denom = e0x * e1y - e0y * e1x;
        if (fabsf(denom) < 1e-12f) continue;
        for (int py = minY; py <= maxY; py++) {
            for (int px = minX; px <= maxX; px++) {
                float qx = px + 0.5f, qy = py + 0.5f;
                float ddx = qx - x[0], ddy = qy - y[0];
                float u = (ddx * e1y - ddy * e1x) / denom;
                float v = (e0x * ddy - e0y * ddx) / denom;
                if (u >= 0 && v >= 0 && u + v <= 1) out[(size_t)py * N + px] = 1;
            }
        }
    }
}

static void rayMarchSilhouette(const SDFLocalField& field,
                               float x0, float y0, float x1, float y1, float zmin, float zmax,
                               int N, float step, std::vector<uint8_t>& out) {
    out.assign((size_t)N * N, 0);
    for (int py = 0; py < N; py++) {
        for (int px = 0; px < N; px++) {
            float wx = x0 + (px + 0.5f) / N * (x1 - x0);
            float wy = y0 + (py + 0.5f) / N * (y1 - y0);
            bool hit = false;
            for (float wz = zmin; wz <= zmax; wz += step) {
                if (field.Eval({wx, wy, wz}) < 0.0f) { hit = true; break; }
            }
            if (hit) out[(size_t)py * N + px] = 1;
        }
    }
}

static float silhouetteDiff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    int diff = 0;
    for (size_t i = 0; i < a.size(); i++) if (a[i] != b[i]) diff++;
    return (float)diff / (float)a.size();
}

// ---- per-scene run ----
static void runScene(const char* name, const std::vector<SDFPrimitive>& prims, const ChunkRange& r,
                     float silX0, float silY0, float silX1, float silY1) {
    char buf[160];

    SDFModel model;
    for (const auto& p : prims) model.Put(model.primitives.size(), p);
    model.RebuildAcceleration();
    SDFLocalField field = model.MakeField();

    RawExtract cpu, gpu;
    DualContouringExtractor::extractRaw(field, r, ExtractAlgo::DualContouring, cpu);

    std::vector<float> objects;
    buildObjects(model, objects);
    if (!gpuExtract(cpu, objects, 0, gpu)) {
        check(false, "GPU extraction ran", name);
        return;
    }
    check(true, "GPU extraction ran", name);

    // [1] corner distances (tolerance) + inside bits (exact)
    float maxD = 0.0f; int inDiff = 0;
    for (size_t i = 0; i < cpu.cornerD.size(); i++) {
        float dd = fabsf(cpu.cornerD[i] - gpu.cornerD[i]);
        if (dd > maxD) maxD = dd;
        if (cpu.cornerIn[i] != gpu.cornerIn[i]) inDiff++;
    }
    snprintf(buf, sizeof(buf), "corner SDF max diff %.2e (%d inside flips)", maxD, inDiff);
    check(maxD < 1e-3f && inDiff == 0, buf, name);

    // [2] present flags exact
    int presDiff = 0;
    for (size_t i = 0; i < cpu.present.size(); i++) if (cpu.present[i] != gpu.present[i]) presDiff++;
    snprintf(buf, sizeof(buf), "present flags exact (%d diff)", presDiff);
    check(presDiff == 0, buf, name);

    // [3] vertex positions / normals within tolerance (present slots only)
    int nPres = 0; float maxPos = 0.0f, maxNorm = 0.0f; double sumPos = 0;
    int nOutPos = 0, nOutNorm = 0;
    size_t worstPos = 0, worstNorm = 0;
    for (size_t cid = 0; cid < cpu.present.size(); cid++) {
        if (!cpu.present[cid]) continue;
        nPres++;
        float dpx = fabsf(cpu.vpos[cid*3] - gpu.vpos[cid*3]);
        float dpy = fabsf(cpu.vpos[cid*3+1] - gpu.vpos[cid*3+1]);
        float dpz = fabsf(cpu.vpos[cid*3+2] - gpu.vpos[cid*3+2]);
        float dp = fmaxf(dpx, fmaxf(dpy, dpz));
        if (dp > 1e-3f) nOutPos++;
        if (dp > maxPos) { maxPos = dp; worstPos = cid; }
        sumPos += dp;
        float dnx = fabsf(cpu.vnorm[cid*3] - gpu.vnorm[cid*3]);
        float dny = fabsf(cpu.vnorm[cid*3+1] - gpu.vnorm[cid*3+1]);
        float dnz = fabsf(cpu.vnorm[cid*3+2] - gpu.vnorm[cid*3+2]);
        float dn = fmaxf(dnx, fmaxf(dny, dnz));
        if (dn > 1e-3f) nOutNorm++;
        if (dn > maxNorm) { maxNorm = dn; worstNorm = cid; }
    }
    if (maxPos > 1e-4f) {
        int wi = (int)(worstPos / (cpu.sy * cpu.sz)), wj = (int)((worstPos / cpu.sz) % cpu.sy), wk = (int)(worstPos % cpu.sz);
        float wx = (cpu.minX + wi) * cpu.cellSize, wy = (cpu.minY + wj) * cpu.cellSize, wz = (cpu.minZ + wk) * cpu.cellSize;
        printf("[dbg] [%s] worst pos cell (%d,%d,%d) slot %zu world (%.3f,%.3f,%.3f): CPU (%.4f,%.4f,%.4f) GPU (%.4f,%.4f,%.4f) norm CPU (%.3f,%.3f,%.3f) GPU (%.3f,%.3f,%.3f)\n",
               name, wi, wj, wk, worstPos, wx, wy, wz,
               cpu.vpos[worstPos*3], cpu.vpos[worstPos*3+1], cpu.vpos[worstPos*3+2],
               gpu.vpos[worstPos*3], gpu.vpos[worstPos*3+1], gpu.vpos[worstPos*3+2],
               cpu.vnorm[worstPos*3], cpu.vnorm[worstPos*3+1], cpu.vnorm[worstPos*3+2],
               gpu.vnorm[worstPos*3], gpu.vnorm[worstPos*3+1], gpu.vnorm[worstPos*3+2]);
    }
    snprintf(buf, sizeof(buf), "pos max diff %.2e / mean %.2e (%d cells, %d out>1e-3)", maxPos, nPres ? sumPos / nPres : 0, nPres, nOutPos);
    bool posOk = maxPos < 1e-3f ||
                 (nPres && (float)nOutPos * 100.0f / nPres < 2.0f &&
                  maxPos <= cpu.cellSize && sumPos / nPres < 1e-3f);
    check(posOk, buf, name);
    snprintf(buf, sizeof(buf), "normal max diff %.2e", maxNorm);
    bool normOk = maxNorm < 1e-3f ||
                  (nPres && (float)nOutNorm * 100.0f / nPres < 2.0f && maxNorm < 0.5f);
    check(normOk, buf, name);

    // [4] crossed-edge flags exact
    int crossDiff = 0;
    for (size_t i = 0; i < cpu.crossed.size(); i++) if (cpu.crossed[i] != gpu.crossed[i]) crossDiff++;
    snprintf(buf, sizeof(buf), "crossed-edge flags exact (%d diff)", crossDiff);
    check(crossDiff == 0, buf, name);

    // [5] triangle indices exact (derived from crossed on both sides)
    bool indEq = cpu.indices.size() == gpu.indices.size() &&
                 memcmp(cpu.indices.data(), gpu.indices.data(), cpu.indices.size() * sizeof(uint32_t)) == 0;
    snprintf(buf, sizeof(buf), "triangle indices exact (%zu tris)", cpu.indices.size() / 3);
    check(indEq, buf, name);

    // [6] watertightness + area + silhouette
    check(checkWatertightRaw(gpu), "watertight (raw, each edge twice)", name);
    double aGpu = rawArea(gpu), aCpu = rawArea(cpu);
    snprintf(buf, sizeof(buf), "area CPU %.1f / GPU %.1f", aCpu, aGpu);
    check(fabs(aCpu - aGpu) < 0.5, buf, name);

    std::vector<uint8_t> gs, cs, rm;
    const int N = 64;
    rasterSilhouette(gpu, silX0, silY0, silX1, silY1, N, gs);
    rasterSilhouette(cpu, silX0, silY0, silX1, silY1, N, cs);
    rayMarchSilhouette(field, silX0, silY0, silX1, silY1, silX0, silX1, N, 0.1f, rm);
    float dGm = silhouetteDiff(gs, rm), dCv = silhouetteDiff(gs, cs);
    snprintf(buf, sizeof(buf), "GPU silhouette vs ray-march diff %.1f%%", dGm * 100.0f);
    check(dGm < 0.03f, buf, name);
    snprintf(buf, sizeof(buf), "GPU vs CPU silhouette diff %.1f%%", dCv * 100.0f);
    check(dCv < 0.01f, buf, name);
}

int main() {
    if (!clInit()) { printf("\nDC GPU TEST INIT FAILED\n"); return 1; }

    // sphere
    {
        SDFPrimitive sp;
        sp.sceneType = 3; sp.size = {2.0f, 2.0f, 2.0f};
        ChunkRange r;
        r.minX = -12; r.minY = -12; r.minZ = -12;
        r.sizeX = 24; r.sizeY = 24; r.sizeZ = 24;
        r.cellSize = 0.2f;
        runScene("sphere", {sp}, r, -2.4f, -2.4f, 2.4f, 2.4f);
    }
    // box
    {
        SDFPrimitive bp;
        bp.sceneType = 2; bp.size = {2.0f, 2.0f, 2.0f};
        ChunkRange r;
        r.minX = -16; r.minY = -16; r.minZ = -16;
        r.sizeX = 32; r.sizeY = 32; r.sizeZ = 32;
        r.cellSize = 0.25f;
        runScene("box", {bp}, r, -3.0f, -3.0f, 3.0f, 3.0f);
    }
    // composite: two overlapping spheres
    {
        SDFPrimitive a, b;
        a.sceneType = 3; a.position = {-1.0f, 0.0f, 0.0f}; a.size = {1.5f, 1.5f, 1.5f};
        b.sceneType = 3; b.position = {1.0f, 0.0f, 0.0f};  b.size = {1.5f, 1.5f, 1.5f};
        ChunkRange r;
        r.minX = -20; r.minY = -12; r.minZ = -12;
        r.sizeX = 40; r.sizeY = 24; r.sizeZ = 24;
        r.cellSize = 0.2f;
        runScene("composite", {a, b}, r, -3.0f, -3.0f, 3.0f, 3.0f);
    }

    clShutdown();
    if (g_fail == 0) { printf("\nALL DC GPU SELF-TESTS PASS\n"); return 0; }
    printf("\nDC GPU SELF-TESTS FAILED (%d)\n", g_fail);
    return 1;
}
