#pragma once
#include <cmath>

// Shared cross-TU guard: xfawa_winrt.cpp historically declares its own local
// `struct Vec3` + vec3_* helpers (3D Math Library section). SDFScene.h includes
// this header, so both must agree on a single definition. Whichever is included
// first wins; the other side checks this macro and skips its own definitions.
#ifndef XR_MATH_VEC3_DEFINED
#define XR_MATH_VEC3_DEFINED

struct Vec3 {
    float x, y, z;
};

inline Vec3 vec3_add(Vec3 a, Vec3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
inline Vec3 vec3_sub(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
inline Vec3 vec3_scale(Vec3 v, float s) { return {v.x*s, v.y*s, v.z*s}; }
inline float vec3_dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline Vec3 vec3_cross(Vec3 a, Vec3 b) {
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}
inline float vec3_len(Vec3 v) { return sqrtf(v.x*v.x + v.y*v.y + v.z*v.z); }
// Quake-style fast inverse square root (used by the runtime's vec3_norm).
inline float fastInvSqrt(float x) {
    float half = 0.5f * x;
    int i = *(int*)&x;
    i = 0x5f3759df - (i >> 1);
    x = *(float*)&i;
    return x * (1.5f - half * x * x);
}

inline Vec3 vec3_norm(Vec3 v) {
    float l = vec3_len(v);
    if (l < 1e-8f) return {0,0,0};
    float inv = 1.0f / l;
    return {v.x*inv, v.y*inv, v.z*inv};
}

#endif // XR_MATH_VEC3_DEFINED
