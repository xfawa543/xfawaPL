#pragma once
// xr_scene_types.h — private scene-side data types shared between the runtime
// composition (xfawa_winrt.cpp) and the CPU backend bridge (CPUBackend.cpp).
// S3: XRSceneObject moved verbatim from xfawa_winrt.cpp so xr_cpu_render_frame
// can live next to its CPU-backend caller without duplicating the struct.
// Layout is unchanged; this is not a public API.

#include <cstdint>

// 3D Canvas component for rendering 3D scenes (mushroom SDF, tree, etc.)
struct XRSceneObject {
    int sceneType = 0;
    float posX = 0, posY = 0, posZ = 0;
    float sizeX = 1, sizeY = 1, sizeZ = 1;
    uint32_t color = 0xFFFFFFFF;
    float rotation = 0.0f;
};
