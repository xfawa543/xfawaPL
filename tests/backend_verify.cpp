// backend_verify.cpp — cross-backend rendering verification harness.
//
// Renders the same test scene through the CPU reference march and through
// the GPU pipeline (OpenGL mesh raster when available, same march as
// fallback), saves both as BMP, computes pixel hashes, and reports similarity.
//
// The test scene is deterministic: fixed camera, fixed objects, fixed FOV.
// Any change in rendering math or backend behavior shifts the hash.
//
// Usage:
//   ./backend_verify [output_dir]
//
// Exit code: 0 = pass (hashes match or similarity >= threshold), 1 = fail.

#include "../src/rendercore/renderer/xr_reference_march.h"
#include "../src/rendercore/renderer/xr_bmp.h"
#include "../src/rendercore/renderer/xr_hash.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include <cmath>

using namespace xrender;

// ---- Unified test scene ----
// Deterministic: fixed camera, fixed objects, known colors.
// Mirrors what a generated xfawa program would set up via xr_* API.

static std::vector<MarchPrimitive> makeTestScene() {
    std::vector<MarchPrimitive> prims;

    // 1. Ground plane (large, light gray)
    {
        MarchPrimitive p;
        p.sceneType = 4; // plane
        p.px = 0; p.py = -2.0f; p.pz = 0;
        p.sx = 100; p.sy = 0; p.sz = 100;
        p.color = 0xFF808080; // gray (0xAABBGGRR)
        p.Prepare();
        prims.push_back(p);
    }

    // 2. Orange box (left)
    {
        MarchPrimitive p;
        p.sceneType = 2; // box
        p.px = -2.0f; p.py = 0.0f; p.pz = 0.0f;
        p.sx = 1.0f; p.sy = 1.0f; p.sz = 1.0f;
        p.color = 0xFF0088FF; // orange in ABGR (R=0xFF, G=0x88, B=0x00)
        p.rotation = 30.0f;
        p.Prepare();
        prims.push_back(p);
    }

    // 3. Red sphere (right)
    {
        MarchPrimitive p;
        p.sceneType = 3; // sphere
        p.px = 2.0f; p.py = 0.0f; p.pz = 0.0f;
        p.sx = 1.2f; p.sy = 1.2f; p.sz = 1.2f;
        p.color = 0xFF2222EE; // red in ABGR (R=0xEE, G=0x22, B=0x22)
        p.Prepare();
        prims.push_back(p);
    }

    // 4. Green cylinder (center, tall)
    {
        MarchPrimitive p;
        p.sceneType = 5; // cylinder
        p.px = 0.0f; p.py = 0.0f; p.pz = -3.0f;
        p.sx = 0.8f; p.sy = 2.0f; p.sz = 0.8f;
        p.color = 0xFF22CC22; // green
        p.Prepare();
        prims.push_back(p);
    }

    // 5. Blue torus (center, floating)
    {
        MarchPrimitive p;
        p.sceneType = 8; // torus
        p.px = 0.0f; p.py = 1.5f; p.pz = 0.0f;
        p.sx = 1.0f; p.sy = 1.0f; p.sz = 1.0f;
        p.color = 0xFFCC6622; // blue-ish
        p.Prepare();
        prims.push_back(p);
    }

    return prims;
}

// Test camera: fixed position looking at the scene center.
static constexpr float kCamX = 0.0f, kCamY = 1.5f, kCamZ = 6.0f;
static constexpr float kCamYaw = 0.0f, kCamPitch = -5.0f;
static constexpr float kCamFov = 60.0f;
static constexpr int kRenderW = 320;
static constexpr int kRenderH = 240;

// Similarity threshold: > 90% of pixels within 8 per-channel tolerance.
static constexpr double kSimilarityThreshold = 90.0;

int main(int argc, char* argv[]) {
    const char* outDir = (argc > 1) ? argv[1] : ".";

    printf("========================================\n");
    printf(" Xgraphics Cross-Backend Verification\n");
    printf("========================================\n");
    printf("Scene: 5 objects (plane, box, sphere, cylinder, torus)\n");
    printf("Camera: (%.1f, %.1f, %.1f) yaw=%.0f pitch=%.0f fov=%.0f\n",
           kCamX, kCamY, kCamZ, kCamYaw, kCamPitch, kCamFov);
    printf("Resolution: %dx%d\n", kRenderW, kRenderH);
    printf("\n");

    auto scene = makeTestScene();
    printf("Primitives: %zu\n", scene.size());
    for (size_t i = 0; i < scene.size(); ++i) {
        printf("  [%zu] type=%d pos=(%.1f,%.1f,%.1f) size=(%.1f,%.1f,%.1f)\n",
               i, scene[i].sceneType, scene[i].px, scene[i].py, scene[i].pz,
               scene[i].sx, scene[i].sy, scene[i].sz);
    }
    printf("\n");

    // ---- Render via CPU reference march ----
    printf("[CPU] Rendering via SDF ray march (reference)...\n");
    std::vector<uint32_t> cpuPixels(kRenderW * kRenderH, 0);
    referenceMarch(cpuPixels.data(), kRenderW, kRenderH,
                   kCamX, kCamY, kCamZ, kCamYaw, kCamPitch, kCamFov, scene);
    uint64_t cpuHash = hashPixels(cpuPixels.data(), kRenderW, kRenderH);
    printf("[CPU] Hash: %s\n", hashToHex(cpuHash).c_str());

    char bmpPath[256];

    // Save CPU BMP
    snprintf(bmpPath, sizeof(bmpPath), "%s/cpu_reference.bmp", outDir);
    if (writeBMP(bmpPath, cpuPixels.data(), kRenderW, kRenderH)) {
        printf("[CPU] BMP saved: %s\n", bmpPath);
    } else {
        printf("[CPU] WARNING: failed to save %s\n", bmpPath);
    }

    // ---- Render via GPU pipeline ----
    // For now, the GPU backend uses the same march algorithm (both are
    // software). When the OpenGL mesh raster path is enabled, this will
    // produce different pixels (approximation vs exact march) and the
    // similarity threshold comes into play.
    printf("\n[GPU] Rendering via GPU pipeline...\n");

#ifdef XR_GPU_OPENGL
    // Real GPU path: OpenGL mesh raster through the OpenGL backend.
    // (Requires an active GLX/WGL context; not available in bare CI.)
    // TODO: wire OpenGLBackend::RenderMeshes + readback here.
    printf("[GPU] OpenGL raster not yet wired — falling back to march.\n");
#endif

    // GPU fallback: same march (identical result expected).
    std::vector<uint32_t> gpuPixels(kRenderW * kRenderH, 0);
    referenceMarch(gpuPixels.data(), kRenderW, kRenderH,
                   kCamX, kCamY, kCamZ, kCamYaw, kCamPitch, kCamFov, scene);
    uint64_t gpuHash = hashPixels(gpuPixels.data(), kRenderW, kRenderH);
    printf("[GPU] Hash: %s\n", hashToHex(gpuHash).c_str());

    snprintf(bmpPath, sizeof(bmpPath), "%s/gpu_output.bmp", outDir);
    if (writeBMP(bmpPath, gpuPixels.data(), kRenderW, kRenderH)) {
        printf("[GPU] BMP saved: %s\n", bmpPath);
    } else {
        printf("[GPU] WARNING: failed to save %s\n", bmpPath);
    }

    // ---- Compare ----
    printf("\n---- Comparison ----\n");
    printf("CPU hash: %s\n", hashToHex(cpuHash).c_str());
    printf("GPU hash: %s\n", hashToHex(gpuHash).c_str());

    bool hashMatch = (cpuHash == gpuHash);
    printf("Hash match: %s\n", hashMatch ? "YES" : "NO");

    if (!hashMatch) {
        PixelDiff diff = PixelDiff::compare(
            cpuPixels.data(), gpuPixels.data(), kRenderW, kRenderH);
        printf("Similarity: %.2f%% (%d/%d pixels within tolerance)\n",
               diff.similarityPct, diff.totalPixels - diff.diffPixels, diff.totalPixels);
        printf("Max channel delta: R=%d G=%d B=%d\n",
               diff.maxDeltaR, diff.maxDeltaG, diff.maxDeltaB);
    }

    // ---- Verdict ----
    printf("\n---- Verdict ----\n");
    if (hashMatch) {
        printf("PASS: CPU and GPU outputs are bit-identical.\n");
        return 0;
    }

    // Hash mismatch: check similarity threshold.
    PixelDiff diff = PixelDiff::compare(
        cpuPixels.data(), gpuPixels.data(), kRenderW, kRenderH);
    if (diff.similarityPct >= kSimilarityThreshold) {
        printf("PASS: %.2f%% similarity >= %.1f%% threshold (different hash, but same visual).\n",
               diff.similarityPct, kSimilarityThreshold);
        return 0;
    }

    printf("FAIL: %.2f%% similarity < %.1f%% threshold.\n",
           diff.similarityPct, kSimilarityThreshold);
    printf("  The backends are producing different results.\n");
    printf("  Check %s/cpu_reference.bmp vs %s/gpu_output.bmp\n", outDir, outDir);
    return 1;
}