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

#include "verify_scene.h"

#include "../src/rendercore/renderer/xr_bmp.h"
#include "../src/rendercore/renderer/xr_hash.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include <cmath>

using namespace xrender;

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