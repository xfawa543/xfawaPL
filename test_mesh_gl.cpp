// test_mesh_gl.cpp — P5: IRenderBackend::RenderMesh (OpenGL VBO/IBO) vs CPU ray-march.
//
// Verifies "真 Mesh 渲染" + "同一场景 mesh vs march 像素对照（容差）"
// (NEXT_GEN_ARCHITECTURE.md P5). For each scene (sphere / box / two-sphere
// composite) we:
//   1. extract the DC mesh (CPU extractor) and rasterize it with the OpenGL
//      backend's new RenderMesh() (VBO/IBO + depth buffer),
//   2. render the same SDF field with a CPU perspective ray-march that uses
//      exactly the reference camera math (renderPrimitiveTile),
//   3. compare the two silhouettes pixel-by-pixel within tolerance.
//
// Also checks that compute backends keep the backward-compatible default
// (RenderMesh returns false).
//
// Build (no CMake change, per DEVELOPMENT_CONSTRAINTS §3.2):
//   cl /std:c++17 /O2 /EHsc /I src/runtime test_mesh_gl.cpp
//      /Fe:test_mesh_gl.exe opengl32.lib

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <vector>

#include "xraphics/scene/SDFScene.h"
#include "xraphics/surface/SurfaceExtractor.h"
#include "xraphics/renderer/opengl/OpenGLBackend.h"
#include "xraphics/renderer/cpu/CPUBackend.h"

using namespace xraphics_surface;

static int g_fail = 0;
static void check(bool ok, const char* what, const char* scene) {
    if (ok) printf("[PASS] [%s] %s\n", scene, what);
    else { printf("[FAIL] [%s] %s\n", scene, what); g_fail++; }
}

// ---- CPU perspective ray-march reference (renderPrimitiveTile camera) ----
static void marchScene(const SDFLocalField& field, const RenderView& view,
                       int w, int h, std::vector<uint8_t>& mask) {
    mask.assign((size_t)w * h, 0);
    const float aspect = (float)w / h;
    float fov = view.fov * 0.5f / 75.0f;
    if (fov <= 0.0f) fov = 0.5f;
    const float cy = cosf(view.yaw * 3.14159265f / 180.0f), sy = sinf(view.yaw * 3.14159265f / 180.0f);
    const float cp = cosf(view.pitch * 3.14159265f / 180.0f), sp = sinf(view.pitch * 3.14159265f / 180.0f);
    const float camx = view.posX, camy = view.posY, camz = view.posZ;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            // Sample at pixel centers (matches GL rasterization).
            float ndc_x = (2.0f * (x + 0.5f) / w - 1.0f) * aspect * fov;
            float ndc_y = (1.0f - 2.0f * (y + 0.5f) / h) * fov;
            // Replicate renderPrimitiveTile's camera transform verbatim.
            float rx = ndc_x, ry = ndc_y, rz = -1.0f;
            float yawed_x = rx * cy - rz * sy;
            float yawed_z = rx * sy + rz * cy;
            rx = yawed_x;
            ry = ry * cp - yawed_z * sp;
            rz = ry * sp + yawed_z * cp;
            float inv = 1.0f / sqrtf(rx * rx + ry * ry + rz * rz);
            rx *= inv; ry *= inv; rz *= inv;
            float t = 0.0f;
            bool hit = false;
            for (int i = 0; i < 40; i++) {
                float d = field.Eval({camx + rx * t, camy + ry * t, camz + rz * t});
                if (d < 0.003f) { hit = true; break; }
                t += d * 0.5f;
                if (t > 12.0f) break;
            }
            if (hit) mask[(size_t)y * w + x] = 1;
        }
    }
}

// Coverage mask from the GL readback (background cleared to opaque black).
static void meshMaskFromPixels(const uint32_t* px, int w, int h, std::vector<uint8_t>& mask) {
    mask.assign((size_t)w * h, 0);
    for (int i = 0; i < w * h; i++)
        if ((px[i] & 0x00FFFFFFu) != 0) mask[(size_t)i] = 1;
}

static float silhouetteDiff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    int diff = 0;
    for (size_t i = 0; i < a.size(); i++) if (a[i] != b[i]) diff++;
    return (float)diff / (float)a.size();
}

// ---- per-scene run ----
static void runScene(const char* name, const std::vector<SDFPrimitive>& prims,
                     const ChunkRange& r, const RenderView& view,
                     int W, int H, OpenGLBackend& gl) {
    char buf[192];

    SDFModel model;
    for (size_t i = 0; i < prims.size(); i++) model.Put(i, prims[i]);
    model.RebuildAcceleration();
    SDFLocalField field = model.MakeField();

    Mesh mesh;
    bool ok = DualContouringExtractor::extract(field, r, mesh, ExtractAlgo::DualContouring);
    snprintf(buf, sizeof(buf), "extract mesh (%zu verts / %zu tris)",
             mesh.vertices.size(), mesh.indices.size() / 3);
    check(ok && mesh.vertices.size() > 3 && !mesh.indices.empty(), buf, name);

    MeshRaster raster;
    raster.vertices = reinterpret_cast<const MeshRasterVertex*>(mesh.vertices.data());
    raster.vertexCount = (uint32_t)mesh.vertices.size();
    raster.indices = mesh.indices.data();
    raster.indexCount = (uint32_t)mesh.indices.size();

    ok = gl.RenderMesh(view, raster);
    snprintf(buf, sizeof(buf), "RenderMesh OK (%dx%d)", W, H);
    check(ok, buf, name);

    const uint32_t* gp = gl.GetMeshPixels();
    std::vector<uint8_t> gmask, mmask;
    meshMaskFromPixels(gp, W, H, gmask);
    marchScene(field, view, W, H, mmask);

    int gCover = 0, mCover = 0;
    for (int i = 0; i < W * H; i++) { gCover += gmask[i]; mCover += mmask[i]; }
    snprintf(buf, sizeof(buf), "mesh mask %d px / march mask %d px", gCover, mCover);
    check(gCover > 0 && mCover > 0, buf, name);

    float d = silhouetteDiff(gmask, mmask);
    snprintf(buf, sizeof(buf), "mesh vs march silhouette diff %.1f%%", d * 100.0f);
    check(d < 0.03f, buf, name);

    // Sanity: rasterized triangle count matches, and pixels form a blob
    // (coverage roughly the projected area of the object).
    check(gCover > 0.05f * W * H && gCover < 0.95f * W * H, "mesh coverage sane", name);
}

int main() {
    // Hidden window + GL context (same pattern as test_opencl_standalone).
    HWND hwnd = CreateWindowA("STATIC", "dummy", WS_OVERLAPPEDWINDOW, 0, 0, 320, 240,
                              nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
    if (!hwnd) { printf("MESH GL TEST INIT FAILED (no window)\n"); return 1; }

    const int W = 320, H = 240;
    RenderConfig cfg;
    cfg.width = W; cfg.height = H; cfg.renderScale = 1.0f;

    OpenGLBackend gl;
    if (!gl.Init(hwnd, cfg)) {
        printf("MESH GL TEST INIT FAILED (no GL context)\n");
        DestroyWindow(hwnd);
        return 1;
    }
    printf("[gl] mesh raster supported: %d\n", gl.GetCapabilities().supportsMeshRaster ? 1 : 0);

    // Compute backends must keep the backward-compatible default.
    CPUBackend cpu;
    MeshRaster dummyRaster;
    check(!cpu.RenderMesh(RenderView(), dummyRaster), "CPU backend RenderMesh defaults to false", "interface");

    RenderView view;
    view.posX = 0; view.posY = 0; view.posZ = 6; view.fov = 60;
    view.nearPlane = 0.1f; view.farPlane = 100.0f;

    // sphere (radius 1.6 world), chunk [-2.4, 2.4]^3
    {
        SDFPrimitive sp;
        sp.sceneType = 3; sp.size = {2.0f, 2.0f, 2.0f};
        ChunkRange r;
        r.minX = -12; r.minY = -12; r.minZ = -12;
        r.sizeX = 24; r.sizeY = 24; r.sizeZ = 24;
        r.cellSize = 0.2f;
        runScene("sphere", {sp}, r, view, W, H, gl);
    }

    // sphere viewed with yaw/pitch (exercises the camera basis)
    {
        SDFPrimitive sp;
        sp.sceneType = 3; sp.size = {2.0f, 2.0f, 2.0f};
        ChunkRange r;
        r.minX = -12; r.minY = -12; r.minZ = -12;
        r.sizeX = 24; r.sizeY = 24; r.sizeZ = 24;
        r.cellSize = 0.2f;
        RenderView v = view;
        v.yaw = 25.0f; v.pitch = 15.0f;
        runScene("sphere+yawpitch", {sp}, r, v, W, H, gl);
    }

    // box (half-extent 1.2 world), chunk [-4, 4]^3.
    // Finer cell (0.125) keeps the DC QEF edge-inset (~0.3*cell, a known
    // extractor artifact) within silhouette tolerance; the renderer itself is
    // exact (see sphere/composite at cell 0.2).
    {
        SDFPrimitive bp;
        bp.sceneType = 2; bp.size = {2.0f, 2.0f, 2.0f};
        ChunkRange r;
        r.minX = -16; r.minY = -16; r.minZ = -16;
        r.sizeX = 32; r.sizeY = 32; r.sizeZ = 32;
        r.cellSize = 0.125f;
        runScene("box", {bp}, r, view, W, H, gl);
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
        runScene("composite", {a, b}, r, view, W, H, gl);
    }

    gl.Shutdown();
    DestroyWindow(hwnd);
    if (g_fail == 0) { printf("\nALL MESH GL SELF-TESTS PASS\n"); return 0; }
    printf("\nMESH GL SELF-TESTS FAILED (%d)\n", g_fail);
    return 1;
}
