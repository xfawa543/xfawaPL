// verify_scene.h — the unified cross-backend verification scene.
//
// Shared by backend_verify.cpp (CPU vs CPU-fallback) and
// backend_verify_gl.cpp (CPU reference vs real GLX raster). One scene, one
// camera, deterministic constants — any rendering-math change shifts the
// output and shows up as a similarity drop.

#pragma once

#include "../src/rendercore/renderer/xr_reference_march.h"

#include <vector>

namespace xrender {

// Test camera: fixed position looking at the scene center.
inline constexpr float kCamX = 0.0f, kCamY = 1.5f, kCamZ = 6.0f;
inline constexpr float kCamYaw = 0.0f, kCamPitch = -5.0f;
inline constexpr float kCamFov = 60.0f;
inline constexpr int kRenderW = 320;
inline constexpr int kRenderH = 240;

// Similarity threshold: > 90% of pixels within 8 per-channel tolerance.
inline constexpr double kSimilarityThreshold = 90.0;

// ---- Unified test scene ----
// Deterministic: fixed camera, fixed objects, known colors.
// Mirrors what a generated xfawa program would set up via xr_* API.
inline std::vector<MarchPrimitive> makeTestScene() {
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

    // 2. Orange box (left, rotated 30°)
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

} // namespace xrender
