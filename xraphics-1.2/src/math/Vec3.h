#pragma once
#include <cmath>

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
inline Vec3 vec3_norm(Vec3 v) {
    float l = vec3_len(v);
    if (l < 1e-8f) return {0,0,0};
    float inv = 1.0f / l;
    return {v.x*inv, v.y*inv, v.z*inv};
}
