#pragma once
// xr_reference_march.h — platform-independent SDF ray march reference renderer.
//
// THE shared rendering math: CPU backend and GPU backend both call this to
// produce their pixel output, guaranteeing identical results for the same
// scene + camera. No OS, no window, no GL — pure math into a pixel buffer.
//
// Extracted from xfawa_winrt.cpp renderMultiPrimitiveFrame (the march loop,
// not the mesh extraction path) into a standalone header so it can be:
//   * unit-tested on any platform,
//   * used by the verification harness to produce reference frames,
//   * linked into the GPU backend as the pixel-truth oracle.

#include "../math/Vec3.h"
#include "../math/Mat4.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace xrender {

// ---- SDF primitive (mirrors SDFScene.h, but standalone) ----
struct MarchPrimitive {
    int      sceneType = 2;    // 2=box 3=sphere 4=plane 5=cylinder 6=capsule 7=cone 8=torus
    float    px = 0, py = 0, pz = 0;
    float    sx = 1, sy = 1, sz = 1;
    uint32_t color = 0xFFFFFFFF; // 0xAABBGGRR (ARGB, matching Win32 COLORREF layout)
    float    rotation = 0;       // degrees around Y
    // Precomputed (set by Prepare)
    float cosRot = 1, sinRot = 0;
    float invSx = 1, invSy = 1, invSz = 1;
    float boundRadius = 1;

    void Prepare() {
        float rad = rotation * 3.14159265358979323846f / 180.0f;
        cosRot = cosf(rad); sinRot = sinf(rad);
        invSx = 1.0f / (sx > 0.001f ? sx : 0.001f);
        invSy = 1.0f / (sy > 0.001f ? sy : 0.001f);
        invSz = 1.0f / (sz > 0.001f ? sz : 0.001f);
        boundRadius = fmaxf(sx, fmaxf(sy, sz)) * 1.2f;
    }
};

// ---- SDF evaluation (one primitive, world-space p) ----
// Returns distance (negative = inside). Uses the same formulas as
// sd_primitives.cl (the OpenCL kernel source), ensuring CPU/GPU parity.
inline float sdPrimitive(const MarchPrimitive& prim, Vec3 p) {
    // Translate to object space (account for Y-rotation).
    float dx = p.x - prim.px;
    float dz = p.z - prim.pz;
    float rx =  dx * prim.cosRot + dz * prim.sinRot;
    float rz = -dx * prim.sinRot + dz * prim.cosRot;
    float ry = p.y - prim.py;

    // Normalize by half-extents.
    float qx = rx * prim.invSx;
    float qy = ry * prim.invSy;
    float qz = rz * prim.invSz;

    switch (prim.sceneType) {
        case 2: { // Box (exact)
            float ax = fabsf(qx) - 1.0f;
            float ay = fabsf(qy) - 1.0f;
            float az = fabsf(qz) - 1.0f;
            float outside = fmaxf(ax, fmaxf(ay, az));
            float inside = fminf(fmaxf(ax, fmaxf(ay, az)), 0.0f);
            // Scale distance back to world space.
            return (outside + inside) * fminf(prim.invSx, fminf(prim.invSy, prim.invSz));
        }
        case 3: { // Sphere
            float d = sqrtf(qx*qx + qy*qy + qz*qz) - 1.0f;
            return d * fminf(prim.invSx, fminf(prim.invSy, prim.invSz));
        }
        case 4: { // Plane (infinite in XZ at y=0)
            return (p.y - prim.py) * (p.y >= prim.py ? 1.0f : -1.0f);
        }
        case 5: { // Cylinder (Y axis)
            float d = fmaxf(
                sqrtf(qx*qx + qz*qz) - 1.0f,   // radial
                fabsf(qy) - 1.0f);              // caps
            return d * fminf(prim.invSx, prim.invSz);
        }
        case 6: { // Capsule (Y axis)
            qy = fmaxf(qy, -0.5f);
            qy = fminf(qy,  0.5f);
            float d = sqrtf(qx*qx + qy*qy + qz*qz) - 1.0f;
            return d * fminf(prim.invSx, fminf(prim.invSy, prim.invSz));
        }
        case 7: { // Cone (Y axis)
            float d1 = sqrtf(qx*qx + qz*qz) - (1.0f - qy) * 0.5f;
            float d2 = fabsf(qy) - 1.0f;
            float d = fmaxf(d1, d2);
            return d * fminf(prim.invSx, prim.invSz);
        }
        case 8: { // Torus (XY plane)
            float lxy = sqrtf(qx*qx + qy*qy) - 0.7f;
            float d = sqrtf(lxy*lxy + qz*qz) - 0.3f;
            return d * fminf(prim.invSx, prim.invSy);
        }
        default: { // Unknown → treat as small box
            float ax = fabsf(qx) - 0.5f;
            float ay = fabsf(qy) - 0.5f;
            float az = fabsf(qz) - 0.5f;
            float outside = fmaxf(ax, fmaxf(ay, az));
            return (outside + fminf(0.0f, fmaxf(ax, fmaxf(ay, az)))) * 0.5f;
        }
    }
}

// Scene SDF: minimum over all primitives (or sky/far if none hit).
inline float sdScene(const std::vector<MarchPrimitive>& prims, Vec3 p) {
    float d = 1e30f;
    for (const auto& prim : prims) {
        float dc = sdPrimitive(prim, p);
        if (dc < d) d = dc;
    }
    return d;
}

// Find which primitive is nearest at p (for shading).
inline int nearestPrimitive(const std::vector<MarchPrimitive>& prims, Vec3 p) {
    int best = -1;
    float bestD = 1e30f;
    for (size_t i = 0; i < prims.size(); ++i) {
        float dc = sdPrimitive(prims[i], p);
        if (dc < bestD) { bestD = dc; best = (int)i; }
    }
    return best;
}

// ---- Sky color (matches meshPathSkyColor in xfawa_winrt.cpp) ----
inline uint32_t skyColor(Vec3 rd) {
    float t = fmaxf(0.0f, rd.y * 0.5f + 0.5f);
    uint8_t r = (uint8_t)(135 + (120 - 135) * t);
    uint8_t g = (uint8_t)(206 + (180 - 206) * t);
    uint8_t b = (uint8_t)(235 + (160 - 235) * t);
    return 0xFF000000u | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}

// ---- Reference march: full-frame SDF ray marching ----
// cameraPos: eye position in world space.
// camYaw/camPitch: degrees (matches xr_camera).
// fovDeg: vertical FOV.
// pixels: output ARGB8888 buffer (w*h).
// Fixed epsilon + max steps for determinism.
inline void referenceMarch(
    uint32_t* pixels, int width, int height,
    float camX, float camY, float camZ,
    float camYaw, float camPitch, float fovDeg,
    const std::vector<MarchPrimitive>& prims)
{
    // Camera basis vectors (look-at convention, matching renderMultiPrimitiveFrame).
    float yawRad   = camYaw   * 3.14159265358979323846f / 180.0f;
    float pitchRad = camPitch * 3.14159265358979323846f / 180.0f;

    Vec3 forward {
        sinf(yawRad) * cosf(pitchRad),
        sinf(pitchRad),
        cosf(yawRad) * cosf(pitchRad)
    };
    Vec3 right {
        cosf(yawRad), 0.0f, -sinf(yawRad)
    };
    Vec3 up = {
        right.y * forward.z - right.z * forward.y,
        right.z * forward.x - right.x * forward.z,
        right.x * forward.y - right.y * forward.x
    };
    // Normalize up.
    float upLen = sqrtf(up.x*up.x + up.y*up.y + up.z*up.z);
    if (upLen > 0.0001f) { up.x/=upLen; up.y/=upLen; up.z/=upLen; }

    Vec3 camPos { camX, camY, camZ };
    float aspect = (float)width / (float)height;
    float tanHalfFov = tanf(fovDeg * 3.14159265358979323846f / 360.0f);

    // March parameters (deterministic).
    const int   kMaxSteps = 128;
    const float kEpsilon  = 0.001f;
    const float kMaxDist  = 100.0f;

    for (int py = 0; py < height; ++py) {
        // Screen Y: top = +1 (up in world).
        float sy = 1.0f - 2.0f * ((float)py + 0.5f) / (float)height;
        sy *= tanHalfFov;

        for (int px = 0; px < width; ++px) {
            float sx = 2.0f * ((float)px + 0.5f) / (float)width - 1.0f;
            sx *= tanHalfFov * aspect;

            // Ray direction.
            Vec3 rd {
                forward.x + right.x * sx + up.x * sy,
                forward.y + right.y * sx + up.y * sy,
                forward.z + right.z * sx + up.z * sy
            };
            float rdLen = sqrtf(rd.x*rd.x + rd.y*rd.y + rd.z*rd.z);
            if (rdLen < 0.0001f) rdLen = 1.0f;
            rd.x /= rdLen; rd.y /= rdLen; rd.z /= rdLen;

            // Ray march.
            float t = 0.0f;
            bool hit = false;
            Vec3 hitPos { 0, 0, 0 };
            int hitPrim = -1;

            for (int step = 0; step < kMaxSteps; ++step) {
                Vec3 pos { camPos.x + rd.x * t, camPos.y + rd.y * t, camPos.z + rd.z * t };
                float d = sdScene(prims, pos);
                if (d < kEpsilon) {
                    hit = true;
                    hitPos = pos;
                    hitPrim = nearestPrimitive(prims, pos);
                    break;
                }
                t += d;
                if (t > kMaxDist) break;
            }

            uint32_t outColor;
            if (hit && hitPrim >= 0) {
                // Shade: simple lambert from a directional light.
                Vec3 n {
                    hitPos.x - prims[hitPrim].px,
                    hitPos.y - prims[hitPrim].py,
                    hitPos.z - prims[hitPrim].pz
                };
                float nLen = sqrtf(n.x*n.x + n.y*n.y + n.z*n.z);
                if (nLen < 0.0001f) nLen = 1.0f;
                n.x /= nLen; n.y /= nLen; n.z /= nLen;

                Vec3 lightDir { 0.4f, 0.8f, 0.5f };
                float ldLen = sqrtf(lightDir.x*lightDir.x + lightDir.y*lightDir.y + lightDir.z*lightDir.z);
                lightDir.x /= ldLen; lightDir.y /= ldLen; lightDir.z /= ldLen;

                float lambert = fmaxf(0.0f, n.x*lightDir.x + n.y*lightDir.y + n.z*lightDir.z);
                float ambient = 0.3f;
                float shade = ambient + (1.0f - ambient) * lambert;

                // Extract RGB from the primitive color (0xAABBGGRR layout).
                uint32_t pc = prims[hitPrim].color;
                uint8_t cr = pc & 0xFF;
                uint8_t cg = (pc >> 8) & 0xFF;
                uint8_t cb = (pc >> 16) & 0xFF;

                uint8_t rr = (uint8_t)fminf(255.0f, cr * shade);
                uint8_t gr = (uint8_t)fminf(255.0f, cg * shade);
                uint8_t br = (uint8_t)fminf(255.0f, cb * shade);
                outColor = 0xFF000000u | ((uint32_t)br << 16) | ((uint32_t)gr << 8) | (uint32_t)rr;
            } else {
                outColor = skyColor(rd);
            }

            pixels[static_cast<size_t>(py) * width + px] = outColor;
        }
    }
}

} // namespace xrender