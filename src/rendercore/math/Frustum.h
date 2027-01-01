#pragma once
#include "Vec3.h"
#include "Mat4.h"

struct Plane {
    float a, b, c, d; // ax + by + cz + d = 0
};

struct Frustum {
    Plane planes[6]; // left, right, bottom, top, near, far

    static Frustum fromViewProjection(Mat4 vp) {
        Frustum f;
        // Left
        f.planes[0] = { vp.m[0][3]+vp.m[0][0], vp.m[1][3]+vp.m[1][0], vp.m[2][3]+vp.m[2][0], vp.m[3][3]+vp.m[3][0] };
        // Right
        f.planes[1] = { vp.m[0][3]-vp.m[0][0], vp.m[1][3]-vp.m[1][0], vp.m[2][3]-vp.m[2][0], vp.m[3][3]-vp.m[3][0] };
        // Bottom
        f.planes[2] = { vp.m[0][3]+vp.m[0][1], vp.m[1][3]+vp.m[1][1], vp.m[2][3]+vp.m[2][1], vp.m[3][3]+vp.m[3][1] };
        // Top
        f.planes[3] = { vp.m[0][3]-vp.m[0][1], vp.m[1][3]-vp.m[1][1], vp.m[2][3]-vp.m[2][1], vp.m[3][3]-vp.m[3][1] };
        // Near
        f.planes[4] = { vp.m[0][3]+vp.m[0][2], vp.m[1][3]+vp.m[1][2], vp.m[2][3]+vp.m[2][2], vp.m[3][3]+vp.m[3][2] };
        // Far
        f.planes[5] = { vp.m[0][3]-vp.m[0][2], vp.m[1][3]-vp.m[1][2], vp.m[2][3]-vp.m[2][2], vp.m[3][3]-vp.m[3][2] };

        for (int i = 0; i < 6; i++) {
            float len = sqrtf(f.planes[i].a*f.planes[i].a + f.planes[i].b*f.planes[i].b + f.planes[i].c*f.planes[i].c);
            if (len > 1e-8f) {
                float inv = 1.0f / len;
                f.planes[i].a *= inv;
                f.planes[i].b *= inv;
                f.planes[i].c *= inv;
                f.planes[i].d *= inv;
            }
        }
        return f;
    }

    bool isSphereVisible(Vec3 center, float radius) const {
        for (int i = 0; i < 6; i++) {
            float dist = planes[i].a*center.x + planes[i].b*center.y + planes[i].c*center.z + planes[i].d;
            if (dist < -radius) return false;
        }
        return true;
    }

    // AABB vs frustum (positive-vertex / n-vertex test). Takes the box
    // corners directly so callers keep their own bounds types.
    bool isBoxVisible(Vec3 bmin, Vec3 bmax) const {
        for (int i = 0; i < 6; i++) {
            const Plane& p = planes[i];
            float vx = p.a > 0.0f ? bmax.x : bmin.x;
            float vy = p.b > 0.0f ? bmax.y : bmin.y;
            float vz = p.c > 0.0f ? bmax.z : bmin.z;
            if (p.a * vx + p.b * vy + p.c * vz + p.d < 0.0f) return false;
        }
        return true;
    }
};
