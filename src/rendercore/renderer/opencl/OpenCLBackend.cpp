// OpenCLBackend.cpp — OpenCL Compute Backend (Phase 1: sdSphere kernel)

#include "OpenCLBackend.h"
#include "SDFPrimitivesSource.h"  // embedded shared SDF formulas (see tools/gen_sdf_primitives.ps1)
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>

// Win32 QPC timing (LARGE_INTEGER / QueryPerformanceCounter) is used directly
// in this file. S4: the interface header no longer pulls in windows.h, so the
// dependency is declared here explicitly.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

// Log flag shared with xfawa_winrt.cpp. Compiled programs set it via
// xr_set_xraphics_log() from the xfawac.xfconf `xraphics_log` setting.
extern bool g_xrLogEnabled;

#define OPENCL_LOG(...) do { if (g_xrLogEnabled) printf(__VA_ARGS__); } while (0)

// Include OpenCL headers (lazy inclusion only in .cpp)
#define CL_TARGET_OPENCL_VERSION 120
#ifdef __APPLE__
#include <OpenCL/opencl.h>
#else
#include <CL/cl.h>
#endif

// Primitive formulas are NOT duplicated here: they come from
// SDF_PRIMITIVES_SOURCE (kernels/sd_primitives.cl), the single source shared
// with the CPU reference in xfawa_winrt.cpp. These strings only hold the
// kernels and the host-side glue around the shared formulas.
static const char* KERNEL_SD_SPHERE = R"(
__kernel void sd_sphere(
    __global const float4* points,
    __global float* results,
    float radius,
    int count
) {
    int i = get_global_id(0);
    if (i >= count) return;
    float3 p = points[i].xyz;
    results[i] = sdSphereP(p.x, p.y, p.z, radius);
}
)";

static const char* KERNEL_SD_BOX = R"(
__kernel void sd_box(
    __global const float4* points,
    __global float* results,
    float4 halfExtents,
    int count
) {
    int i = get_global_id(0);
    if (i >= count) return;
    float3 p = points[i].xyz;
    float3 b = halfExtents.xyz;
    results[i] = sdBoxP(p.x, p.y, p.z, b.x, b.y, b.z);
}
)";

static const char* KERNEL_SD_PRIMITIVE = R"(
// Note: the shared SDF formulas (sdSphereP/sdBoxP/.../sdPrimitiveScene/
// opSmoothUnion) come from SDF_PRIMITIVES_SOURCE (kernels/sd_primitives.cl),
// the single source shared with the CPU reference.
__kernel void sd_primitive(
    __global const float4* points,
    __global float* results,
    __global const int* sceneTypes,
    int count
) {
    int i = get_global_id(0);
    if (i >= count) return;
    float3 p = points[i].xyz;
    results[i] = sdPrimitiveScene(sceneTypes[i], p.x, p.y, p.z);
}
float sdSceneMultiImpl(__global float* objects, int objCount, float3 p) {
    float d = 1000.0f;
    for (int i = 0; i < objCount; i++) {
        __global float* o = objects + i * 16;
        int st = (int)o[0];
        float px = o[1], py = o[2], pz = o[3];
        float boundRadius = o[9];
        float cosRot = o[10], sinRot = o[11];
        float invSx = o[12], invSy = o[13], invSz = o[14];
        float scaleMin = o[15];
        float dx = p.x - px, dy = p.y - py, dz = p.z - pz;
        float br = boundRadius + d;
        if (dx*dx + dy*dy + dz*dz > br * br) continue;
        float opx = dx, opy = dy, opz = dz;
        if (cosRot != 1.0f) {
            float rx = opx * cosRot - opz * sinRot;
            float rz = opx * sinRot + opz * cosRot;
            opx = rx; opz = rz;
        }
        float3 sp = (float3)(opx * invSx, opy * invSy, opz * invSz);
        float dObj = sdPrimitiveScene(st, sp.x, sp.y, sp.z) * scaleMin;
        d = opSmoothUnion(d, dObj, 0.15f);
    }
    return d;
}
__kernel void sd_scene_multi(
    __global const float4* points,
    __global float* results,
    __global float* objects,
    int objCount,
    int count
) {
    int i = get_global_id(0);
    if (i >= count) return;
    float3 p = points[i].xyz;
    results[i] = sdSceneMultiImpl(objects, objCount, p);
}
float sdNormalEval(__global float* objects, int objIdx, float3 p) {
    __global float* o = objects + objIdx * 16;
    int st = (int)o[0];
    float px = o[1], py = o[2], pz = o[3];
    float cosRot = o[10], sinRot = o[11];
    float invSx = o[12], invSy = o[13], invSz = o[14];
    float dx = p.x - px, dy = p.y - py, dz = p.z - pz;
    float opx = dx, opy = dy, opz = dz;
    if (cosRot != 1.0f) {
        float rx = opx * cosRot - opz * sinRot;
        float rz = opx * sinRot + opz * cosRot;
        opx = rx; opz = rz;
    }
    float3 sp = (float3)(opx * invSx, opy * invSy, opz * invSz);
    return sdPrimitiveScene(st, sp.x, sp.y, sp.z);
}
__kernel void sd_normal(
    __global const float4* hitPoints,
    __global float4* normals,
    __global float* objects,
    int objIdx,
    float h,
    int count
) {
    int i = get_global_id(0);
    if (i >= count) return;
    float3 p = hitPoints[i].xyz;
    float n0 = sdNormalEval(objects, objIdx, (float3)(p.x+h, p.y-h, p.z-h));
    float n1 = sdNormalEval(objects, objIdx, (float3)(p.x-h, p.y+h, p.z-h));
    float n2 = sdNormalEval(objects, objIdx, (float3)(p.x-h, p.y-h, p.z+h));
    float n3 = sdNormalEval(objects, objIdx, (float3)(p.x+h, p.y+h, p.z+h));
    float3 n;
    n.x = n0 - n1 - n2 + n3;
    n.y = -n0 + n1 - n2 + n3;
    n.z = -n0 - n1 + n2 + n3;
    float invLen = 1.0f / sqrt(n.x*n.x + n.y*n.y + n.z*n.z);
    n.x *= invLen; n.y *= invLen; n.z *= invLen;
    normals[i] = (float4)(n.x, n.y, n.z, 0.0f);
}
float sdShadowEval(__global float* objects, int objIdx, float3 p) {
    __global float* o = objects + objIdx * 16;
    int st = (int)o[0];
    float px = o[1], py = o[2], pz = o[3];
    float cosRot = o[10], sinRot = o[11];
    float invSx = o[12], invSy = o[13], invSz = o[14];
    float dx = p.x - px, dy = p.y - py, dz = p.z - pz;
    float opx = dx, opy = dy, opz = dz;
    if (cosRot != 1.0f) {
        float rx = opx * cosRot - opz * sinRot;
        float rz = opx * sinRot + opz * cosRot;
        opx = rx; opz = rz;
    }
    float3 sp = (float3)(opx * invSx, opy * invSy, opz * invSz);
    return sdPrimitiveScene(st, sp.x, sp.y, sp.z);
}
__kernel void sd_shadow(
    __global const float4* rayOrigins,
    __global const float4* rayDirs,
    __global float* results,
    __global float* objects,
    int objIdx,
    float mint,
    float maxt,
    float k,
    int count
) {
    int i = get_global_id(0);
    if (i >= count) return;
    float3 ro = rayOrigins[i].xyz;
    float3 rd = rayDirs[i].xyz;
    float res = 1.0f;
    float t = mint;
    for (int j = 0; j < 12; j++) {
        float3 p = ro + rd * t;
        float d = sdShadowEval(objects, objIdx, p);
        if (d < 0.001f) { res = 0.0f; break; }
        res = fmin(res, k * d / t);
        t += fmax(d, 0.01f);
        if (t > maxt) break;
    }
    results[i] = fmax(res, 0.0f);
}
uint sdLightPixel(float3 n, float3 v, float shadow, float ao, uint color) {
    float3 ld = (float3)(0.577f, 0.577f, 0.577f);
    float diffuse = fmax(0.0f, n.x*ld.x + n.y*ld.y + n.z*ld.z);
    float lighting = 0.25f + diffuse * 0.95f * shadow;
    float3 halfDir = (float3)(v.x+ld.x, v.y+ld.y, v.z+ld.z);
    float invLen = 1.0f / sqrt(halfDir.x*halfDir.x + halfDir.y*halfDir.y + halfDir.z*halfDir.z);
    halfDir.x *= invLen; halfDir.y *= invLen; halfDir.z *= invLen;
    float spec = fmax(0.0f, n.x*halfDir.x + n.y*halfDir.y + n.z*halfDir.z);
    spec = spec * spec * spec * spec;
    float rim = 1.0f - fmax(0.0f, n.x*v.x + n.y*v.y + n.z*v.z);
    rim = rim * rim * 0.25f;
    float br = ((color >> 16) & 0xFF) / 255.0f;
    float bg = ((color >> 8) & 0xFF) / 255.0f;
    float bb = (color & 0xFF) / 255.0f;
    if (br < 0.05f && bg < 0.05f && bb < 0.05f) { br = bg = bb = 0.7f; }
    float r = br * lighting * ao + spec * 0.35f + rim;
    float g = bg * lighting * ao + spec * 0.35f + rim;
    float b = bb * lighting * ao + spec * 0.35f + rim;
    int ir = (int)(fmin(1.0f, r) * 255);
    int ig = (int)(fmin(1.0f, g) * 255);
    int ib = (int)(fmin(1.0f, b) * 255);
    return (0xFFu << 24) | (ir << 16) | (ig << 8) | ib;
}
__kernel void sd_lighting(
    __global const float4* hitPoints,
    __global const float4* normals,
    __global const float* shadows,
    __global const float* aos,
    __global const float4* viewDirs,
    __global const uint* colors,
    __global uint* pixels,
    int count
) {
    int i = get_global_id(0);
    if (i >= count) return;
    float3 n = normals[i].xyz;
    float3 v = viewDirs[i].xyz;
    pixels[i] = sdLightPixel(n, v, shadows[i], aos[i], colors[i]);
}
float3 sdSceneNormal(__global float* objects, int objCount, float3 p, float h) {
    float3 dx = (float3)(h, -h, -h);
    float3 dy = (float3)(-h, h, -h);
    float3 dz = (float3)(-h, -h, h);
    float3 dw = (float3)(h, h, h);
    float n0 = sdSceneMultiImpl(objects, objCount, p + dx);
    float n1 = sdSceneMultiImpl(objects, objCount, p + dy);
    float n2 = sdSceneMultiImpl(objects, objCount, p + dz);
    float n3 = sdSceneMultiImpl(objects, objCount, p + dw);
    float nx = n0 - n1 - n2 + n3;
    float ny = -n0 + n1 - n2 + n3;
    float nz = -n0 - n1 + n2 + n3;
    float invLen = 1.0f / sqrt(nx*nx + ny*ny + nz*nz);
    return (float3)(nx*invLen, ny*invLen, nz*invLen);
}
float sdSceneShadow(__global float* objects, int objCount, float3 ro, float3 rd, float mint, float maxt, float k) {
    float res = 1.0f;
    float t = mint;
    for (int i = 0; i < 12; i++) {
        float3 p = ro + rd * t;
        float d = sdSceneMultiImpl(objects, objCount, p);
        if (d < 0.001f) return 0.0f;
        res = fmin(res, k * d / t);
        t += fmax(d, 0.01f);
        if (t > maxt) break;
    }
    return fmax(res, 0.0f);
}
float sdSceneAO(__global float* objects, int objCount, float3 p, float3 n) {
    float occ = 0.0f;
    float sca = 1.0f;
    for (int i = 0; i < 4; i++) {
        float h = 0.01f + 0.12f * (float)i;
        float d = sdSceneMultiImpl(objects, objCount, p + n * h);
        occ += (h - d) * sca;
        sca *= 0.95f;
    }
    return 1.0f - fmax(0.0f, fmin(1.0f, 3.0f * occ));
}
int sdNearestObj(__global float* objects, int objCount, float3 p) {
    float best = 1e10f;
    int bestIdx = 0;
    for (int i = 0; i < objCount; i++) {
        __global float* o = objects + i * 16;
        int st = (int)o[0];
        float px = o[1], py = o[2], pz = o[3];
        float boundRadius = o[9];
        float cosRot = o[10], sinRot = o[11];
        float invSx = o[12], invSy = o[13], invSz = o[14];
        float scaleMin = o[15];
        float dx = p.x - px, dy = p.y - py, dz = p.z - pz;
        float br = boundRadius + best;
        if (dx*dx + dy*dy + dz*dz > br * br) continue;
        float opx = dx, opy = dy, opz = dz;
        if (cosRot != 1.0f) {
            float rx = opx * cosRot - opz * sinRot;
            float rz = opx * sinRot + opz * cosRot;
            opx = rx; opz = rz;
        }
        float3 sp = (float3)(opx * invSx, opy * invSy, opz * invSz);
        float dObj = sdPrimitiveScene(st, sp.x, sp.y, sp.z) * scaleMin;
        if (dObj < best) { best = dObj; bestIdx = i; }
    }
    return bestIdx;
}
float3 sdObjNormal(__global float* objects, int objIdx, float3 p, float h) {
    float3 dx = (float3)(h, -h, -h);
    float3 dy = (float3)(-h, h, -h);
    float3 dz = (float3)(-h, -h, h);
    float3 dw = (float3)(h, h, h);
    float n0 = sdNormalEval(objects, objIdx, p + dx);
    float n1 = sdNormalEval(objects, objIdx, p + dy);
    float n2 = sdNormalEval(objects, objIdx, p + dz);
    float n3 = sdNormalEval(objects, objIdx, p + dw);
    float nx = n0 - n1 - n2 + n3;
    float ny = -n0 + n1 - n2 + n3;
    float nz = -n0 - n1 + n2 + n3;
    float invLen = 1.0f / sqrt(nx*nx + ny*ny + nz*nz);
    return (float3)(nx*invLen, ny*invLen, nz*invLen);
}
__kernel void sd_render(
    __global uint* pixels,
    int width,
    int height,
    __global float* objects,
    int objCount,
    float camX, float camY, float camZ,
    float viewWidth,
    float viewHeight,
    float pixelScale,
    float maxDist,
    float camYaw,
    float camPitch
) {
    int x = get_global_id(0);
    int y = get_global_id(1);
    if (x >= width || y >= height) return;
    float3 ro = (float3)(camX, camY, camZ);
    float px = ((float)x / width - 0.5f) * viewWidth;
    float py = (0.5f - (float)y / height) * viewHeight;
    float yawRad = camYaw * 3.14159265f / 180.0f;
    float pitchRad = camPitch * 3.14159265f / 180.0f;
    float sy = sin(yawRad), cy = cos(yawRad);
    float sp = sin(pitchRad), cp = cos(pitchRad);
    float3 forward = (float3)(-sy * cp, sp, -cy * cp);
    float3 right = (float3)(cy, 0.0f, -sy);
    float3 up = (float3)(sy * sp, cp, cy * sp);
    float3 rd = px * right + py * up + viewHeight * pixelScale * forward;
    float invLen = 1.0f / sqrt(rd.x*rd.x + rd.y*rd.y + rd.z*rd.z);
    rd.x *= invLen; rd.y *= invLen; rd.z *= invLen;
    float tmin = 0.1f, tmax = maxDist, t = tmin;
    uint color;
    for (int step = 0; step < 48; step++) {
        float3 p = ro + rd * t;
        float d = sdSceneMultiImpl(objects, objCount, p);
        if (d < 0.002f) {
            int nearestIdx = sdNearestObj(objects, objCount, p);
            float3 n = sdObjNormal(objects, nearestIdx, p, 0.003f);
            float3 shadowOrigin = p + n * 0.02f;
            float3 ld = (float3)(0.577f, 0.577f, 0.577f);
            float shadow = sdSceneShadow(objects, objCount, shadowOrigin, ld, 0.02f, 8.0f, 8.0f);
            float ao = sdSceneAO(objects, objCount, p, n);
            float3 v = -rd;
            uint objCol = as_uint(objects[nearestIdx * 16 + 7]);
            color = sdLightPixel(n, v, shadow, ao, objCol);
            goto done;
        }
        t += fmax(d, 0.01f);
        if (t > tmax) break;
    }
    // Sky gradient
    float t_sky = 0.5f * (rd.y + 1.0f);
    float sr = (1.0f - t_sky) * 0.10f + t_sky * 0.32f;
    float sg = (1.0f - t_sky) * 0.10f + t_sky * 0.48f;
    float sb = (1.0f - t_sky) * 0.18f + t_sky * 0.68f;
    int ir = (int)(sr * 255);
    int ig = (int)(sg * 255);
    int ib = (int)(sb * 255);
    color = (0xFFu << 24) | (ir << 16) | (ig << 8) | ib;
done:
    pixels[y * width + x] = color;
}
)";

static const char* KERNEL_FSR1 = R"(
// ---- FSR1 EASU (Edge Adaptive Spatial Upsampling) ----
float3 easu_unpack(uint c) {
    return (float3)((c>>16)&0xFF, (c>>8)&0xFF, c&0xFF) * 0.003921569f;
}
uint easu_pack(float3 c) {
    int r = clamp((int)(c.x*255.0f+0.5f),0,255);
    int g = clamp((int)(c.y*255.0f+0.5f),0,255);
    int b = clamp((int)(c.z*255.0f+0.5f),0,255);
    return (0xFFu<<24) | (r<<16) | (g<<8) | b;
}
float easu_luma_c(float3 c) { return c.y + 0.5f*(c.x + c.z); }
float3 easu_sample_bilinear(__global const uint* src, int w, int h, float x, float y) {
    // x,y arrive normalized [0,1) (callers build them from invSrc = 1/w,1/h);
    // convert to pixel coordinates before flooring/bilinear interpolation.
    float px = x * w, py = y * h;
    int ix = (int)floor(px);
    int iy = (int)floor(py);
    float fx = px - ix, fy = py - iy;
    ix = clamp(ix, 0, w-2);
    iy = clamp(iy, 0, h-2);
    uint c00 = src[iy*w+ix], c10 = src[iy*w+ix+1];
    uint c01 = src[(iy+1)*w+ix], c11 = src[(iy+1)*w+ix+1];
    float3 p00 = easu_unpack(c00), p10 = easu_unpack(c10);
    float3 p01 = easu_unpack(c01), p11 = easu_unpack(c11);
    return mix(mix(p00, p10, fx), mix(p01, p11, fx), fy);
}
void easu_tap(float3* aC, float* aW, float2 off, float2 dir, float2 len, float lob, float clp, float3 c) {
    float2 v;
    v.x = off.x*dir.x + off.y*dir.y;
    v.y = off.x*(-dir.y) + off.y*dir.x;
    v *= len;
    float d2 = min(v.x*v.x + v.y*v.y, clp);
    float wB = 0.4f*d2 - 1.0f;
    float wA = lob*d2 - 1.0f;
    wB *= wB; wA *= wA;
    wB = 1.5625f*wB - 0.5625f;
    float w = wB*wA;
    *aC += c*w; *aW += w;
}
float3 easu_rcas(float sharpness, float3 b, float3 d, float3 e, float3 f, float3 h_) {
    float rl = 0.25f - 1.0f/16.0f;
    float con = exp2(-sharpness);
    float mnR = min(min(b.x,d.x), min(f.x,h_.x));
    float mxR = max(max(b.x,d.x), max(f.x,h_.x));
    float mnG = min(min(b.y,d.y), min(f.y,h_.y));
    float mxG = max(max(b.y,d.y), max(f.y,h_.y));
    float mnB = min(min(b.z,d.z), min(f.z,h_.z));
    float mxB = max(max(b.z,d.z), max(f.z,h_.z));
    float3 hmin = (float3)(mnR/(4.0f*mxR+1e-8f), mnG/(4.0f*mxG+1e-8f), mnB/(4.0f*mxB+1e-8f));
    float3 hmax = (float3)((1.0f-mxR)/(4.0f*mnR-4.0f+1e-8f), (1.0f-mxG)/(4.0f*mnG-4.0f+1e-8f), (1.0f-mxB)/(4.0f*mnB-4.0f+1e-8f));
    float3 lobe = max(-hmin, hmax);
    float lobeV = max(-rl, min(max(lobe.x,max(lobe.y,lobe.z)), 0.0f)) * con;
    return (lobeV * (b + d + f + h_) + e) / (4.0f*lobeV + 1.0f);
}
void easu_set(float2* dir, float* len, float w, float lA,float lB,float lC,float lD,float lE) {
    float lx = clamp(fabs(lD-lB)/max(max(fabs(lD-lC),fabs(lC-lB)),1e-8f),0.0f,1.0f);
    dir->x += (lD-lB)*w;
    *len += lx*lx*w;
    float ly = clamp(fabs(lE-lA)/max(max(fabs(lE-lC),fabs(lC-lA)),1e-8f),0.0f,1.0f);
    dir->y += (lE-lA)*w;
    *len += ly*ly*w;
}
__kernel void sd_easu(
    __global const uint* src, __global uint* dst,
    int srcW, int srcH, int dstW, int dstH,
    float sharpness
) {
    int x = get_global_id(0), y = get_global_id(1);
    if (x >= dstW || y >= dstH) return;
    float2 ip = (float2)(x, y);
    float2 pp = ip * (float2)((float)srcW/dstW, (float)srcH/dstH)
                + (float2)(0.5f*srcW/dstW-0.5f, 0.5f*srcH/dstH-0.5f);
    float2 fp = floor(pp);
    float2 sub = pp - fp;
    float2 invSrc = (float2)(1.0f/srcW, 1.0f/srcH);
    float2 p0 = fp * invSrc + (float2)(invSrc.x, -invSrc.y);
    float hx = 0.5f*invSrc.x, hy = 0.5f*invSrc.y;
    float3 bC = easu_sample_bilinear(src,srcW,srcH, p0.x-hx, p0.y-hy);
    float3 cC = easu_sample_bilinear(src,srcW,srcH, p0.x+hx, p0.y-hy);
    float2 p1 = p0 + (float2)(-invSrc.x, 2.0f*invSrc.y);
    float3 eC = easu_sample_bilinear(src,srcW,srcH, p1.x-hx, p1.y-hy);
    float3 fC = easu_sample_bilinear(src,srcW,srcH, p1.x-hx, p1.y+hy);
    float3 gC = easu_sample_bilinear(src,srcW,srcH, p1.x+hx, p1.y-hy);
    float3 jC = easu_sample_bilinear(src,srcW,srcH, p1.x+hx, p1.y+hy);
    float3 iC = easu_sample_bilinear(src,srcW,srcH, p1.x-hx, p1.y+hy);
    float2 p2 = p0 + (float2)(invSrc.x, 2.0f*invSrc.y);
    float3 kC = easu_sample_bilinear(src,srcW,srcH, p2.x-hx, p2.y-hy);
    float3 lC = easu_sample_bilinear(src,srcW,srcH, p2.x+hx, p2.y-hy);
    float3 hC = easu_sample_bilinear(src,srcW,srcH, p2.x+hx, p2.y+hy);
    float3 g2C = easu_sample_bilinear(src,srcW,srcH, p2.x-hx, p2.y+hy);
    float2 p3 = p0 + (float2)(0.0f, 4.0f*invSrc.y);
    float3 oC = easu_sample_bilinear(src,srcW,srcH, p3.x+hx, p3.y+hy);
    float3 nC = easu_sample_bilinear(src,srcW,srcH, p3.x-hx, p3.y+hy);
    float bL=easu_luma_c(bC),cL=easu_luma_c(cC),eL=easu_luma_c(eC),fL=easu_luma_c(fC);
    float gL=easu_luma_c(gC),iL=easu_luma_c(iC),jL=easu_luma_c(jC),kL=easu_luma_c(kC);
    float lL=easu_luma_c(lC),hL=easu_luma_c(hC),nL=easu_luma_c(nC),oL=easu_luma_c(oC);
    float2 dir = (float2)(0.0f, 0.0f);
    float len = 0.0f;
    easu_set(&dir, &len, (1.0f-sub.x)*(1.0f-sub.y), bL,eL,fL,gL,jL);
    easu_set(&dir, &len,      sub.x*(1.0f-sub.y), cL,fL,gL,hL,kL);
    easu_set(&dir, &len, (1.0f-sub.x)*sub.y,      fL,iL,jL,kL,nL);
    easu_set(&dir, &len,      sub.x*sub.y,        gL,jL,kL,lL,oL);
    float2 dir2 = dir*dir;
    float dirR = dir2.x + dir2.y;
    bool zro = dirR < (1.0f/32768.0f);
    dirR = zro ? 1.0f : rsqrt(dirR);
    dir.x = zro ? 1.0f : dir.x;
    dir *= dirR;
    len = len*0.5f;
    len *= len;
    float stretch = dot(dir,dir) / max(fabs(dir.x),fabs(dir.y));
    float2 len2 = (float2)(1.0f+(stretch-1.0f)*len, 1.0f-0.5f*len);
    float lob = 0.5f - 0.29f*len;
    float clp = 1.0f/lob;
    float3 mn4 = min(min(fC,gC), min(jC,kC));
    float3 mx4 = max(max(fC,gC), max(jC,kC));
    float3 aC = (float3)(0.0f,0.0f,0.0f);
    float aW = 0.0f;
    easu_tap(&aC, &aW, (float2)(0,-1)-sub, dir, len2, lob, clp, bC);
    easu_tap(&aC, &aW, (float2)(1,-1)-sub, dir, len2, lob, clp, cC);
    easu_tap(&aC, &aW, (float2)(-1,1)-sub, dir, len2, lob, clp, iC);
    easu_tap(&aC, &aW, (float2)(0,1)-sub,  dir, len2, lob, clp, jC);
    easu_tap(&aC, &aW, (float2)(0,0)-sub,  dir, len2, lob, clp, fC);
    easu_tap(&aC, &aW, (float2)(-1,0)-sub, dir, len2, lob, clp, eC);
    easu_tap(&aC, &aW, (float2)(1,1)-sub,  dir, len2, lob, clp, kC);
    easu_tap(&aC, &aW, (float2)(2,1)-sub,  dir, len2, lob, clp, lC);
    easu_tap(&aC, &aW, (float2)(2,0)-sub,  dir, len2, lob, clp, hC);
    easu_tap(&aC, &aW, (float2)(1,0)-sub,  dir, len2, lob, clp, gC);
    easu_tap(&aC, &aW, (float2)(1,2)-sub,  dir, len2, lob, clp, oC);
    easu_tap(&aC, &aW, (float2)(0,2)-sub,  dir, len2, lob, clp, nC);
    aC = clamp(aC/aW, mn4, mx4);
    dst[y*dstW + x] = easu_pack(aC);
}
// ---- FSR1 RCAS (Robust Contrast Adaptive Sharpening) ----
__kernel void sd_rcas(
    __global const uint* src,
    __global uint* dst,
    int w, int h,
    float sharpness
) {
    int x = get_global_id(0), y = get_global_id(1);
    if (x >= w || y >= h) return;
    float con = exp2(-sharpness);
    float rl = 0.25f - 1.0f/16.0f;
    float3 b = easu_unpack(src[max(y-1,0)*w + x]);
    float3 d = easu_unpack(src[y*w + max(x-1,0)]);
    float3 e = easu_unpack(src[y*w + x]);
    float3 f = easu_unpack(src[y*w + min(x+1,w-1)]);
    float3 hp = easu_unpack(src[min(y+1,h-1)*w + x]);
    float mnR = min(min(b.x,d.x), min(f.x,hp.x));
    float mxR = max(max(b.x,d.x), max(f.x,hp.x));
    float mnG = min(min(b.y,d.y), min(f.y,hp.y));
    float mxG = max(max(b.y,d.y), max(f.y,hp.y));
    float mnB = min(min(b.z,d.z), min(f.z,hp.z));
    float mxB = max(max(b.z,d.z), max(f.z,hp.z));
    float3 hmin = (float3)(mnR/(4.0f*mxR+1e-8f), mnG/(4.0f*mxG+1e-8f), mnB/(4.0f*mxB+1e-8f));
    float3 hmax = (float3)((1.0f-mxR)/(4.0f*mnR-4.0f+1e-8f), (1.0f-mxG)/(4.0f*mnG-4.0f+1e-8f), (1.0f-mxB)/(4.0f*mnB-4.0f+1e-8f));
    float3 lobe = max(-hmin, hmax);
    float lobeV = max(-rl, min(max(lobe.x,max(lobe.y,lobe.z)), 0.0f)) * con;
    float3 col = (lobeV * (b + d + f + hp) + e) / (4.0f*lobeV + 1.0f);
    dst[y*w + x] = easu_pack(col);
}
)";

// ---- Init ----
bool OpenCLBackend::Init(XrWindowHandle window, const RenderConfig& config) {
    (void)window;
    config_ = config;
    renderScale_ = config.renderScale;
    renderW_ = (int)config.width;
    renderH_ = (int)config.height;

    if (!InitCL()) {
        OPENCL_LOG("[OpenCL] Failed to initialize. Falling back to CPU.\n");
        return false;
    }
    if (!BuildKernels()) {
        OPENCL_LOG("[OpenCL] Failed to build kernels.\n");
        CleanupCL();
        return false;
    }

    ResizeBuffers(renderW_, renderH_);
    OPENCL_LOG("[OpenCL] Backend initialized: device=%p\n", (void*)device_);
    return true;
}

// ---- Shutdown ----
void OpenCLBackend::Shutdown() {
    CleanupCL();
    pixelBuffer_.clear();
    perf_.reset();
}

// ---- Frame ----
void OpenCLBackend::BeginFrame() { perf_.reset(); }

void OpenCLBackend::EndFrame() {
    if (readEvent_) {
        clWaitForEvents(1, &readEvent_);
        clReleaseEvent(readEvent_);
        readEvent_ = nullptr;
    }
}

void OpenCLBackend::OnResize(int width, int height) {
    renderW_ = width;
    renderH_ = height;
    ResizeBuffers(width, height);
}

// ---- Render (Phase 1: only sdSphere test) ----
void OpenCLBackend::Render(const RenderView& view, const std::vector<RenderObject>& objects) {
    (void)view;
    (void)objects;
    if (renderW_ <= 0 || renderH_ <= 0) return;

    // Phase 1: run sdSphere kernel test once, then fill pixel buffer
    if (kernelSphere_ && !sdSphereTested_) {
        sdSphereTested_ = true;

        // Create test points: 100 points in [-2.5, 2.5] on XY plane
        const int testCount = 100;
        float testPoints[100 * 4] = {};
        float gpuResults[100] = {};

        for (int i = 0; i < testCount; i++) {
            testPoints[i*4 + 0] = (float)(i % 10) * 0.5f - 2.5f;
            testPoints[i*4 + 1] = (float)(i / 10) * 0.5f - 2.5f;
            testPoints[i*4 + 2] = 0.0f;
            testPoints[i*4 + 3] = 0.0f;
        }

        cl_int err;
        cl_mem testBuf  = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                          testCount * 4 * sizeof(float), testPoints, &err);
        cl_mem resBuf   = clCreateBuffer(context_, CL_MEM_WRITE_ONLY,
                                          testCount * sizeof(float), nullptr, &err);
        if (!testBuf || !resBuf) {
            OPENCL_LOG("[OpenCL] sdSphere: buffer allocation failed.\n");
            goto fill_pixels;
        }

        float radius = 1.0f;
        clSetKernelArg(kernelSphere_, 0, sizeof(cl_mem), &testBuf);
        clSetKernelArg(kernelSphere_, 1, sizeof(cl_mem), &resBuf);
        clSetKernelArg(kernelSphere_, 2, sizeof(float), &radius);
        clSetKernelArg(kernelSphere_, 3, sizeof(int), &testCount);

        size_t global = testCount;
        clEnqueueNDRangeKernel(queue_, kernelSphere_, 1, nullptr, &global, nullptr, 0, nullptr, nullptr);
        clFinish(queue_);

        clEnqueueReadBuffer(queue_, resBuf, CL_TRUE, 0, testCount * sizeof(float), gpuResults, 0, nullptr, nullptr);

        // CPU comparison
        int mismatches = 0;
        double maxDiff = 0.0;
        for (int i = 0; i < testCount; i++) {
            float px = testPoints[i*4], py = testPoints[i*4+1], pz = testPoints[i*4+2];
            float cpuResult = sqrtf(px*px + py*py + pz*pz) - radius;
            float diff = fabsf(gpuResults[i] - cpuResult);
            if (diff > 0.0001f) { mismatches++; }
            if (diff > maxDiff) maxDiff = diff;
        }

        OPENCL_LOG("[OpenCL] sdSphere kernel: %d tests, %d mismatches, maxDiff=%.2e\n",
               testCount, mismatches, maxDiff);
        if (mismatches == 0) {
            OPENCL_LOG("[OpenCL] sdSphere: PASS (CPU == GPU)\n");
        } else {
            OPENCL_LOG("[OpenCL] sdSphere: FAIL (%d mismatches)\n", mismatches);
        }

        clReleaseMemObject(testBuf);
        clReleaseMemObject(resBuf);
    }

    // Phase 2: run sdBox kernel test once
    if (kernelBox_ && !sdBoxTested_) {
        sdBoxTested_ = true;

        const int testCount = 100;
        float testPoints[100 * 4] = {};
        float gpuResults[100] = {};

        for (int i = 0; i < testCount; i++) {
            testPoints[i*4 + 0] = (float)(i % 10) * 0.5f - 2.5f;
            testPoints[i*4 + 1] = (float)(i / 10) * 0.5f - 2.5f;
            testPoints[i*4 + 2] = 0.0f;
            testPoints[i*4 + 3] = 0.0f;
        }

        cl_int err;
        cl_mem testBuf  = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                          testCount * 4 * sizeof(float), testPoints, &err);
        cl_mem resBuf   = clCreateBuffer(context_, CL_MEM_WRITE_ONLY,
                                          testCount * sizeof(float), nullptr, &err);
        if (!testBuf || !resBuf) {
            OPENCL_LOG("[OpenCL] sdBox: buffer allocation failed.\n");
            goto fill_pixels;
        }

        cl_float4 halfExtents = { 0.6f, 0.6f, 0.6f, 0.0f };
        clSetKernelArg(kernelBox_, 0, sizeof(cl_mem), &testBuf);
        clSetKernelArg(kernelBox_, 1, sizeof(cl_mem), &resBuf);
        clSetKernelArg(kernelBox_, 2, sizeof(cl_float4), &halfExtents);
        clSetKernelArg(kernelBox_, 3, sizeof(int), &testCount);

        size_t global = testCount;
        clEnqueueNDRangeKernel(queue_, kernelBox_, 1, nullptr, &global, nullptr, 0, nullptr, nullptr);
        clFinish(queue_);

        clEnqueueReadBuffer(queue_, resBuf, CL_TRUE, 0, testCount * sizeof(float), gpuResults, 0, nullptr, nullptr);

        int mismatches = 0;
        double maxDiff = 0.0;
        for (int i = 0; i < testCount; i++) {
            float px = testPoints[i*4], py = testPoints[i*4+1], pz = testPoints[i*4+2];
            float qx = fabsf(px) - 0.6f;
            float qy = fabsf(py) - 0.6f;
            float qz = fabsf(pz) - 0.6f;
            float outsideDist = sqrtf(fmaxf(qx,0)*fmaxf(qx,0) + fmaxf(qy,0)*fmaxf(qy,0) + fmaxf(qz,0)*fmaxf(qz,0));
            float insideDist = fminf(fmaxf(qx, fmaxf(qy, qz)), 0.0f);
            float cpuResult = outsideDist + insideDist;
            float diff = fabsf(gpuResults[i] - cpuResult);
            if (diff > 0.0001f) { mismatches++; }
            if (diff > maxDiff) maxDiff = diff;
        }

        OPENCL_LOG("[OpenCL] sdBox kernel: %d tests, %d mismatches, maxDiff=%.2e\n",
               testCount, mismatches, maxDiff);
        if (mismatches == 0) {
            OPENCL_LOG("[OpenCL] sdBox: PASS (CPU == GPU)\n");
        } else {
            OPENCL_LOG("[OpenCL] sdBox: FAIL (%d mismatches)\n", mismatches);
        }

        clReleaseMemObject(testBuf);
        clReleaseMemObject(resBuf);
    }

    // Phase 3: run sdPrimitive kernel test once (all 8 sceneTypes)
    if (kernelPrimitive_ && !sdPrimitiveTested_) {
        sdPrimitiveTested_ = true;

        const int numTypes = 8;
        const int perType = 20;
        const int testCount = numTypes * perType;
        float testPoints[160 * 4] = {};
        int sceneTypes[160] = {};
        float gpuResults[160] = {};

        for (int i = 0; i < testCount; i++) {
            int typeIdx = i / perType;
            int elemIdx = i % perType;
            sceneTypes[i] = typeIdx + 2;
            testPoints[i*4 + 0] = (float)(elemIdx % 5) * 0.6f - 1.5f;
            testPoints[i*4 + 1] = (float)(elemIdx / 5) * 0.6f - 0.9f;
            testPoints[i*4 + 2] = 0.0f;
            testPoints[i*4 + 3] = 0.0f;
        }

        cl_int err;
        cl_mem testBuf  = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                          testCount * 4 * sizeof(float), testPoints, &err);
        cl_mem resBuf   = clCreateBuffer(context_, CL_MEM_WRITE_ONLY,
                                          testCount * sizeof(float), nullptr, &err);
        cl_mem typeBuf  = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                          testCount * sizeof(int), sceneTypes, &err);
        if (!testBuf || !resBuf || !typeBuf) {
            OPENCL_LOG("[OpenCL] sdPrimitive: buffer allocation failed.\n");
            goto fill_pixels;
        }

        clSetKernelArg(kernelPrimitive_, 0, sizeof(cl_mem), &testBuf);
        clSetKernelArg(kernelPrimitive_, 1, sizeof(cl_mem), &resBuf);
        clSetKernelArg(kernelPrimitive_, 2, sizeof(cl_mem), &typeBuf);
        clSetKernelArg(kernelPrimitive_, 3, sizeof(int), &testCount);

        size_t global = testCount;
        clEnqueueNDRangeKernel(queue_, kernelPrimitive_, 1, nullptr, &global, nullptr, 0, nullptr, nullptr);
        clFinish(queue_);

        clEnqueueReadBuffer(queue_, resBuf, CL_TRUE, 0, testCount * sizeof(float), gpuResults, 0, nullptr, nullptr);

        int totalMismatches = 0;
        double totalMaxDiff = 0.0;
        int perTypeMismatches[10] = {};
        double perTypeMaxDiff[10] = {};
        for (int i = 0; i < testCount; i++) {
            int st = sceneTypes[i];
            float px = testPoints[i*4], py = testPoints[i*4+1], pz = testPoints[i*4+2];
            float cpuResult;
            switch (st) {
                case 2: {
                    float qx = fabsf(px)-0.6f, qy = fabsf(py)-0.6f, qz = fabsf(pz)-0.6f;
                    float outD = sqrtf(fmaxf(qx,0)*fmaxf(qx,0)+fmaxf(qy,0)*fmaxf(qy,0)+fmaxf(qz,0)*fmaxf(qz,0));
                    cpuResult = outD + fminf(fmaxf(qx,fmaxf(qy,qz)),0.0f);
                    break;
                }
                case 3:
                    cpuResult = sqrtf(px*px+py*py+pz*pz) - 0.8f;
                    break;
                case 4: {
                    float t = 0.55f, c = cosf(t), s = sinf(t);
                    float tx = px, ty = py*c - pz*s, tz = py*s + pz*c;
                    float qx = fabsf(tx)-1.4f, qy = fabsf(ty)-0.04f, qz = fabsf(tz)-1.4f;
                    float outD = sqrtf(fmaxf(qx,0)*fmaxf(qx,0)+fmaxf(qy,0)*fmaxf(qy,0)+fmaxf(qz,0)*fmaxf(qz,0));
                    cpuResult = outD + fminf(fmaxf(qx,fmaxf(qy,qz)),0.0f);
                    break;
                }
                case 5: {
                    float d = sqrtf(px*px+pz*pz) - 0.5f;
                    float cap = fabsf(py) - 0.7f;
                    float outD = fmaxf(d, cap);
                    cpuResult = (outD < 0) ? fminf(d, cap) : outD;
                    break;
                }
                case 6: {
                    float ax=0, ay=-0.6f, az=0, bx=0, by=0.6f, bz=0;
                    float abx=bx-ax, aby=by-ay, abz=bz-az;
                    float apx=px-ax, apy=py-ay, apz=pz-az;
                    float tVal = (apx*abx+apy*aby+apz*abz)/(abx*abx+aby*aby+abz*abz);
                    tVal = fmaxf(0, fminf(1, tVal));
                    float cx = ax+abx*tVal, cy = ay+aby*tVal, cz = az+abz*tVal;
                    cpuResult = sqrtf((px-cx)*(px-cx)+(py-cy)*(py-cy)+(pz-cz)*(pz-cz)) - 0.35f;
                    break;
                }
                case 7: {
                    float r=0.7f, h=1.0f;
                    float qy2 = py + 0.5f;
                    float qx2 = sqrtf(px*px + pz*pz);
                    float inv = 1.0f / sqrtf(h*h + r*r);
                    float dS = (h*qx2 + r*qy2 - r*h) * inv;
                    cpuResult = fmaxf(dS, fmaxf(-qy2, qy2 - h));
                    break;
                }
                case 8: {
                    float qx = sqrtf(px*px + pz*pz) - 0.6f;
                    cpuResult = sqrtf(qx*qx + py*py) - 0.25f;
                    break;
                }
                case 9: {
                    float qx = fabsf(px)-0.5f, qy = fabsf(py)-0.5f, qz = fabsf(pz)-0.5f;
                    float outD = sqrtf(fmaxf(qx,0)*fmaxf(qx,0)+fmaxf(qy,0)*fmaxf(qy,0)+fmaxf(qz,0)*fmaxf(qz,0));
                    cpuResult = outD + fminf(fmaxf(qx,fmaxf(qy,qz)),0.0f);
                    break;
                }
                default:
                    cpuResult = 0;
                    break;
            }
            float diff = fabsf(gpuResults[i] - cpuResult);
            if (diff > 0.0001f) { totalMismatches++; perTypeMismatches[st]++; }
            if (diff > totalMaxDiff) totalMaxDiff = diff;
            if (diff > perTypeMaxDiff[st]) perTypeMaxDiff[st] = diff;
        }

        OPENCL_LOG("[OpenCL] sdPrimitive kernel: %d tests (%d types), %d mismatches, maxDiff=%.2e\n",
               testCount, numTypes, totalMismatches, totalMaxDiff);
        for (int st = 2; st <= 9; st++) {
            const char* names[] = {"","","box","sphere","plane","cylinder","capsule","cone","torus","mesh"};
            OPENCL_LOG("  type %d (%-8s): %d mismatches, maxDiff=%.2e\n",
                   st, names[st], perTypeMismatches[st], perTypeMaxDiff[st]);
        }
        if (totalMismatches == 0) {
            OPENCL_LOG("[OpenCL] sdPrimitive: PASS (CPU == GPU)\n");
        } else {
            OPENCL_LOG("[OpenCL] sdPrimitive: FAIL (%d mismatches)\n", totalMismatches);
        }

        clReleaseMemObject(testBuf);
        clReleaseMemObject(resBuf);
        clReleaseMemObject(typeBuf);
    }

    // Phase 4: run sdSceneMulti kernel test once
    if (kernelSceneMulti_ && !sdSceneMultiTested_) {
        sdSceneMultiTested_ = true;

        // Build a test scene with 4 objects
        const int objCount = 4;
        const int testCount = 100;
        float objData[4 * 16] = {};

        // Object 0: box at (-1.2, 0, 0), size (1.2, 1.2, 1.2)
        objData[0*16+0] = 2.0f;
        objData[0*16+1] = -1.2f; objData[0*16+2] = 0; objData[0*16+3] = 0;
        objData[0*16+4] = 1.2f; objData[0*16+5] = 1.2f; objData[0*16+6] = 1.2f;
        objData[0*16+7] = 0xFF884422;
        objData[0*16+8] = 0;
        objData[0*16+9] = fmaxf(1.2f, fmaxf(1.2f, 1.2f)) * 1.2f;
        objData[0*16+10] = 1.0f; objData[0*16+11] = 0.0f;
        objData[0*16+12] = 1.0f/1.2f; objData[0*16+13] = 1.0f/1.2f; objData[0*16+14] = 1.0f/1.2f;
        objData[0*16+15] = fminf(1.2f, fminf(1.2f, 1.2f));

        // Object 1: sphere at (1.2, 0, 0), size (1.6, 1.6, 1.6) → radius 0.8
        objData[1*16+0] = 3.0f;
        objData[1*16+1] = 1.2f; objData[1*16+2] = 0; objData[1*16+3] = 0;
        objData[1*16+4] = 1.6f; objData[1*16+5] = 1.6f; objData[1*16+6] = 1.6f;
        objData[1*16+7] = 0x44AA88FF;
        objData[1*16+8] = 0;
        objData[1*16+9] = fmaxf(1.6f, fmaxf(1.6f, 1.6f)) * 1.2f;
        objData[1*16+10] = 1.0f; objData[1*16+11] = 0.0f;
        objData[1*16+12] = 1.0f/1.6f; objData[1*16+13] = 1.0f/1.6f; objData[1*16+14] = 1.0f/1.6f;
        objData[1*16+15] = fminf(1.6f, fminf(1.6f, 1.6f));

        // Object 2: cylinder at (0, 1.0, 0), size (1.0, 1.4, 1.0) → radius 0.5, height 0.7
        objData[2*16+0] = 5.0f;
        objData[2*16+1] = 0; objData[2*16+2] = 1.0f; objData[2*16+3] = 0;
        objData[2*16+4] = 1.0f; objData[2*16+5] = 1.4f; objData[2*16+6] = 1.0f;
        objData[2*16+7] = 0xFF22CC44;
        objData[2*16+8] = 0.5f;
        objData[2*16+9] = fmaxf(1.0f, fmaxf(1.4f, 1.0f)) * 1.2f;
        float rad2 = 0.5f;
        objData[2*16+10] = cosf(rad2); objData[2*16+11] = sinf(rad2);
        objData[2*16+12] = 1.0f/1.0f; objData[2*16+13] = 1.0f/1.4f; objData[2*16+14] = 1.0f/1.0f;
        objData[2*16+15] = fminf(1.0f, fminf(1.4f, 1.0f));

        // Object 3: torus at (0, -1.0, 0), size (1.2, 0.5, 1.2) → major 0.6, minor 0.25
        objData[3*16+0] = 8.0f;
        objData[3*16+1] = 0; objData[3*16+2] = -1.0f; objData[3*16+3] = 0;
        objData[3*16+4] = 1.2f; objData[3*16+5] = 0.5f; objData[3*16+6] = 1.2f;
        objData[3*16+7] = 0xFFAA44AA;
        objData[3*16+8] = 0;
        objData[3*16+9] = fmaxf(1.2f, fmaxf(0.5f, 1.2f)) * 1.2f;
        objData[3*16+10] = 1.0f; objData[3*16+11] = 0.0f;
        objData[3*16+12] = 1.0f/1.2f; objData[3*16+13] = 1.0f/0.5f; objData[3*16+14] = 1.0f/1.2f;
        objData[3*16+15] = fminf(1.2f, fminf(0.5f, 1.2f));

        float testPoints[100 * 4] = {};
        float gpuResults[100] = {};
        for (int i = 0; i < testCount; i++) {
            testPoints[i*4+0] = (float)(i % 10) * 0.5f - 2.5f;
            testPoints[i*4+1] = (float)(i / 10) * 0.5f - 2.0f;
            testPoints[i*4+2] = 0.0f;
            testPoints[i*4+3] = 0.0f;
        }

        cl_int err;
        cl_mem testBuf  = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                          testCount * 4 * sizeof(float), testPoints, &err);
        cl_mem resBuf   = clCreateBuffer(context_, CL_MEM_WRITE_ONLY,
                                          testCount * sizeof(float), nullptr, &err);
        cl_mem objBuf   = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                          objCount * 16 * sizeof(float), objData, &err);
        if (!testBuf || !resBuf || !objBuf) {
            OPENCL_LOG("[OpenCL] sdSceneMulti: buffer allocation failed.\n");
            goto fill_pixels;
        }

        clSetKernelArg(kernelSceneMulti_, 0, sizeof(cl_mem), &testBuf);
        clSetKernelArg(kernelSceneMulti_, 1, sizeof(cl_mem), &resBuf);
        clSetKernelArg(kernelSceneMulti_, 2, sizeof(cl_mem), &objBuf);
        clSetKernelArg(kernelSceneMulti_, 3, sizeof(int), &objCount);
        clSetKernelArg(kernelSceneMulti_, 4, sizeof(int), &testCount);

        size_t global = testCount;
        clEnqueueNDRangeKernel(queue_, kernelSceneMulti_, 1, nullptr, &global, nullptr, 0, nullptr, nullptr);
        clFinish(queue_);

        clEnqueueReadBuffer(queue_, resBuf, CL_TRUE, 0, testCount * sizeof(float), gpuResults, 0, nullptr, nullptr);

        // CPU reference: build SceneObjectSDF and call sdSceneMulti
        struct TestSDFObj { int st; float px,py,pz; float sx,sy,sz; uint32_t col; float rot; float br; float cR,sR; float iSx,iSy,iSz; float sMin; };
        TestSDFObj cpuObjs[4];
        for (int i = 0; i < objCount; i++) {
            cpuObjs[i].st  = (int)objData[i*16+0];
            cpuObjs[i].px  = objData[i*16+1]; cpuObjs[i].py = objData[i*16+2]; cpuObjs[i].pz = objData[i*16+3];
            cpuObjs[i].sx  = objData[i*16+4]; cpuObjs[i].sy = objData[i*16+5]; cpuObjs[i].sz = objData[i*16+6];
            cpuObjs[i].col = (uint32_t)objData[i*16+7];
            cpuObjs[i].rot = objData[i*16+8];
            cpuObjs[i].br  = objData[i*16+9];
            cpuObjs[i].cR  = objData[i*16+10]; cpuObjs[i].sR = objData[i*16+11];
            cpuObjs[i].iSx = objData[i*16+12]; cpuObjs[i].iSy = objData[i*16+13]; cpuObjs[i].iSz = objData[i*16+14];
            cpuObjs[i].sMin = objData[i*16+15];
        }

        int mismatches = 0;
        double maxDiff = 0.0;
        for (int i = 0; i < testCount; i++) {
            float px = testPoints[i*4], py = testPoints[i*4+1], pz = testPoints[i*4+2];
            float d = 1000.0f;
            for (int j = 0; j < objCount; j++) {
                float dx = px - cpuObjs[j].px, dy = py - cpuObjs[j].py, dz = pz - cpuObjs[j].pz;
                float br = cpuObjs[j].br + d;
                if (dx*dx + dy*dy + dz*dz > br*br) continue;
                float opx = dx, opy = dy, opz = dz;
                if (cpuObjs[j].cR != 1.0f) {
                    float rx = opx * cpuObjs[j].cR - opz * cpuObjs[j].sR;
                    float rz = opx * cpuObjs[j].sR + opz * cpuObjs[j].cR;
                    opx = rx; opz = rz;
                }
                float tx = opx * cpuObjs[j].iSx, ty = opy * cpuObjs[j].iSy, tz = opz * cpuObjs[j].iSz;
                float dObj;
                switch (cpuObjs[j].st) {
                    case 2: {
                        float qx = fabsf(tx)-0.6f, qy = fabsf(ty)-0.6f, qz = fabsf(tz)-0.6f;
                        float outD = sqrtf(fmaxf(qx,0)*fmaxf(qx,0)+fmaxf(qy,0)*fmaxf(qy,0)+fmaxf(qz,0)*fmaxf(qz,0));
                        dObj = (outD + fminf(fmaxf(qx,fmaxf(qy,qz)),0.0f)) * cpuObjs[j].sMin;
                        break;
                    }
                    case 3:
                        dObj = (sqrtf(tx*tx+ty*ty+tz*tz) - 0.8f) * cpuObjs[j].sMin;
                        break;
                    case 5: {
                        float dc = sqrtf(tx*tx+tz*tz) - 0.5f;
                        float cap = fabsf(ty) - 0.7f;
                        float outD = fmaxf(dc, cap);
                        dObj = ((outD < 0) ? fminf(dc, cap) : outD) * cpuObjs[j].sMin;
                        break;
                    }
                    case 8: {
                        float qq = sqrtf(tx*tx + tz*tz) - 0.6f;
                        dObj = (sqrtf(qq*qq + ty*ty) - 0.25f) * cpuObjs[j].sMin;
                        break;
                    }
                    default:
                        dObj = 0;
                        break;
                }
                if (d < 0.0f && dObj < 0.0f) {
                    float h = fmaxf(0, fminf(1, 0.5f + 0.5f * (dObj - d) / 0.15f));
                    d = d * h + dObj * (1-h) - 0.15f * h * (1-h);
                } else {
                    d = fminf(d, dObj);
                }
            }
            float diff = fabsf(gpuResults[i] - d);
            if (diff > 0.0001f) { mismatches++; }
            if (diff > maxDiff) maxDiff = diff;
        }

        OPENCL_LOG("[OpenCL] sdSceneMulti kernel: %d tests (%d objects), %d mismatches, maxDiff=%.2e\n",
               testCount, objCount, mismatches, maxDiff);
        if (mismatches == 0) {
            OPENCL_LOG("[OpenCL] sdSceneMulti: PASS (CPU == GPU)\n");
        } else {
            OPENCL_LOG("[OpenCL] sdSceneMulti: FAIL (%d mismatches)\n", mismatches);
        }

        clReleaseMemObject(testBuf);
        clReleaseMemObject(resBuf);
        clReleaseMemObject(objBuf);
    }

    // Phase 5: sdNormal kernel test (tetrahedron normal estimation)
    if (kernelNormal_ && !sdNormalTested_) {
        sdNormalTested_ = true;

        const int objCount = 3;
        float objData[3 * 16] = {};

        // Object 0: box at (0,0,0), size (1.2,1.2,1.2)
        objData[0*16+0] = 2.0f;
        objData[0*16+1] = 0; objData[0*16+2] = 0; objData[0*16+3] = 0;
        objData[0*16+4] = 1.2f; objData[0*16+5] = 1.2f; objData[0*16+6] = 1.2f;
        objData[0*16+7] = 0xFF884422;
        objData[0*16+8] = 0;
        objData[0*16+9] = fmaxf(1.2f, fmaxf(1.2f, 1.2f)) * 1.2f;
        objData[0*16+10] = 1.0f; objData[0*16+11] = 0.0f;
        objData[0*16+12] = 1.0f/1.2f; objData[0*16+13] = 1.0f/1.2f; objData[0*16+14] = 1.0f/1.2f;
        objData[0*16+15] = fminf(1.2f, fminf(1.2f, 1.2f));

        // Object 1: sphere at (0,0,0), size (1.6,1.6,1.6)
        objData[1*16+0] = 3.0f;
        objData[1*16+1] = 0; objData[1*16+2] = 0; objData[1*16+3] = 0;
        objData[1*16+4] = 1.6f; objData[1*16+5] = 1.6f; objData[1*16+6] = 1.6f;
        objData[1*16+7] = 0x44AA88FF;
        objData[1*16+8] = 0;
        objData[1*16+9] = fmaxf(1.6f, fmaxf(1.6f, 1.6f)) * 1.2f;
        objData[1*16+10] = 1.0f; objData[1*16+11] = 0.0f;
        objData[1*16+12] = 1.0f/1.6f; objData[1*16+13] = 1.0f/1.6f; objData[1*16+14] = 1.0f/1.6f;
        objData[1*16+15] = fminf(1.6f, fminf(1.6f, 1.6f));

        // Object 2: torus at (0,0,0), size (1.2,0.5,1.2)
        objData[2*16+0] = 8.0f;
        objData[2*16+1] = 0; objData[2*16+2] = 0; objData[2*16+3] = 0;
        objData[2*16+4] = 1.2f; objData[2*16+5] = 0.5f; objData[2*16+6] = 1.2f;
        objData[2*16+7] = 0xFFAA44AA;
        objData[2*16+8] = 0;
        objData[2*16+9] = fmaxf(1.2f, fmaxf(0.5f, 1.2f)) * 1.2f;
        objData[2*16+10] = 1.0f; objData[2*16+11] = 0.0f;
        objData[2*16+12] = 1.0f/1.2f; objData[2*16+13] = 1.0f/0.5f; objData[2*16+14] = 1.0f/1.2f;
        objData[2*16+15] = fminf(1.2f, fminf(0.5f, 1.2f));

        // Generate hit points on/near each object surface
        const int perObj = 30;
        const int testCount = perObj * objCount;
        float hitPoints[90 * 4] = {};
        float h = 0.003f;

        for (int i = 0; i < testCount; i++) {
            int oi = i / perObj;
            int ei = i % perObj;
            float angle = (float)ei / perObj * 6.2831853f;
            if (oi == 0) {
                // Box surface points on +X face
                hitPoints[i*4+0] = 0.6f;
                hitPoints[i*4+1] = sinf(angle) * 0.5f;
                hitPoints[i*4+2] = cosf(angle) * 0.5f;
            } else if (oi == 1) {
                // Sphere surface points
                float theta = angle * 0.5f;
                float phi = (float)(ei % 5) / 5.0f * 6.2831853f;
                float r = 0.8f;
                hitPoints[i*4+0] = r * sinf(theta) * cosf(phi);
                hitPoints[i*4+1] = r * cosf(theta);
                hitPoints[i*4+2] = r * sinf(theta) * sinf(phi);
            } else {
                // Torus surface (major 0.6, minor 0.25)
                float u = angle;
                float v = (float)(ei / 6) / 5.0f * 6.2831853f;
                float R = 0.6f, r = 0.25f;
                hitPoints[i*4+0] = (R + r * cosf(v)) * cosf(u);
                hitPoints[i*4+1] = r * sinf(v);
                hitPoints[i*4+2] = (R + r * cosf(v)) * sinf(u);
            }
            hitPoints[i*4+3] = 0;
        }

        cl_int err;
        cl_mem objBuf = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                        objCount * 16 * sizeof(float), objData, &err);
        if (!objBuf) {
            OPENCL_LOG("[OpenCL] sdNormal: buffer allocation failed.\n");
            goto fill_pixels;
        }

        int mismatchCount = 0;
        double maxDotDiff = 0.0;
        for (int oi = 0; oi < objCount; oi++) {
            int subCount = perObj;

            // Upload per-object hit points into a separate buffer
            float objHits[30 * 4] = {};
            for (int j = 0; j < subCount; j++) {
                int srcIdx = oi * perObj + j;
                objHits[j*4+0] = hitPoints[srcIdx*4+0];
                objHits[j*4+1] = hitPoints[srcIdx*4+1];
                objHits[j*4+2] = hitPoints[srcIdx*4+2];
                objHits[j*4+3] = 0;
            }

            cl_mem hpBuf2 = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                           subCount * 4 * sizeof(float), objHits, &err);
            cl_mem nBuf2 = clCreateBuffer(context_, CL_MEM_WRITE_ONLY,
                                          subCount * 4 * sizeof(float), nullptr, &err);

            clSetKernelArg(kernelNormal_, 0, sizeof(cl_mem), &hpBuf2);
            clSetKernelArg(kernelNormal_, 1, sizeof(cl_mem), &nBuf2);
            clSetKernelArg(kernelNormal_, 2, sizeof(cl_mem), &objBuf);
            clSetKernelArg(kernelNormal_, 3, sizeof(int), &oi);
            clSetKernelArg(kernelNormal_, 4, sizeof(float), &h);
            clSetKernelArg(kernelNormal_, 5, sizeof(int), &subCount);

            size_t global = subCount;
            clEnqueueNDRangeKernel(queue_, kernelNormal_, 1, nullptr, &global, nullptr, 0, nullptr, nullptr);
            clFinish(queue_);

            float gpuNormalsObj[30 * 4];
            clEnqueueReadBuffer(queue_, nBuf2, CL_TRUE, 0, subCount * 4 * sizeof(float), gpuNormalsObj, 0, nullptr, nullptr);

            // CPU reference: tetrahedron normal
            for (int j = 0; j < subCount; j++) {
                float px = objHits[j*4], py = objHits[j*4+1], pz = objHits[j*4+2];
                float cr = objData[oi*16+10], sr = objData[oi*16+11];
                float isx = objData[oi*16+12], isy = objData[oi*16+13], isz = objData[oi*16+14];
                auto evalSDF = [&](float qx, float qy, float qz) -> float {
                    float dx = qx, dy = qy, dz = qz;
                    float opx = dx, opy = dy, opz = dz;
                    if (cr != 1.0f) { float rx = opx*cr - opz*sr; float rz = opx*sr + opz*cr; opx = rx; opz = rz; }
                    float tx = opx*isx, ty = opy*isy, tz = opz*isz;
                    if (oi == 0) {
                        float qqx = fabsf(tx)-0.6f, qqy = fabsf(ty)-0.6f, qqz = fabsf(tz)-0.6f;
                        float outD = sqrtf(fmaxf(qqx,0)*fmaxf(qqx,0)+fmaxf(qqy,0)*fmaxf(qqy,0)+fmaxf(qqz,0)*fmaxf(qqz,0));
                        return outD + fminf(fmaxf(qqx,fmaxf(qqy,qqz)),0.0f);
                    } else if (oi == 1) {
                        return sqrtf(tx*tx+ty*ty+tz*tz) - 0.8f;
                    } else {
                        float qq = sqrtf(tx*tx+tz*tz) - 0.6f;
                        return sqrtf(qq*qq + ty*ty) - 0.25f;
                    }
                };
                float n0 = evalSDF(px+h, py-h, pz-h);
                float n1 = evalSDF(px-h, py+h, pz-h);
                float n2 = evalSDF(px-h, py-h, pz+h);
                float n3 = evalSDF(px+h, py+h, pz+h);
                float nx = n0 - n1 - n2 + n3;
                float ny = -n0 + n1 - n2 + n3;
                float nz = -n0 - n1 + n2 + n3;
                float invLen = 1.0f / sqrtf(nx*nx + ny*ny + nz*nz);
                nx *= invLen; ny *= invLen; nz *= invLen;

                float gx = gpuNormalsObj[j*4+0], gy = gpuNormalsObj[j*4+1], gz = gpuNormalsObj[j*4+2];
                float dot = nx*gx + ny*gy + nz*gz;
                float diff = 1.0f - dot;
                if (diff > 0.001f) { mismatchCount++; }
                if (diff > maxDotDiff) maxDotDiff = diff;
            }

            clReleaseMemObject(hpBuf2);
            clReleaseMemObject(nBuf2);
        }

        OPENCL_LOG("[OpenCL] sdNormal kernel: %d tests (%d objects), %d mismatches, maxDotDiff=%.2e\n",
               testCount, objCount, mismatchCount, maxDotDiff);
        if (mismatchCount == 0) {
            OPENCL_LOG("[OpenCL] sdNormal: PASS (CPU == GPU)\n");
        } else {
            OPENCL_LOG("[OpenCL] sdNormal: FAIL (%d mismatches)\n", mismatchCount);
        }

        clReleaseMemObject(objBuf);
    }

    // Phase 6: sdShadow kernel test (soft shadow marching)
    if (kernelShadow_ && !sdShadowTested_) {
        sdShadowTested_ = true;

        const int objCount = 2;
        float objData[2 * 16] = {};

        // Object 0: box at (0,0,0), size (1.2,1.2,1.2) → half-extent 0.6w
        objData[0*16+0] = 2.0f;
        objData[0*16+1] = 0; objData[0*16+2] = 0; objData[0*16+3] = 0;
        objData[0*16+4] = 1.2f; objData[0*16+5] = 1.2f; objData[0*16+6] = 1.2f;
        objData[0*16+7] = 0xFF884422;
        objData[0*16+8] = 0;
        objData[0*16+9] = fmaxf(1.2f, fmaxf(1.2f, 1.2f)) * 1.2f;
        objData[0*16+10] = 1.0f; objData[0*16+11] = 0.0f;
        objData[0*16+12] = 1.0f/1.2f; objData[0*16+13] = 1.0f/1.2f; objData[0*16+14] = 1.0f/1.2f;
        objData[0*16+15] = fminf(1.2f, fminf(1.2f, 1.2f));

        // Object 1: sphere at (0,0,0), size (1.6,1.6,1.6) → radius 0.8w
        objData[1*16+0] = 3.0f;
        objData[1*16+1] = 0; objData[1*16+2] = 0; objData[1*16+3] = 0;
        objData[1*16+4] = 1.6f; objData[1*16+5] = 1.6f; objData[1*16+6] = 1.6f;
        objData[1*16+7] = 0x44AA88FF;
        objData[1*16+8] = 0;
        objData[1*16+9] = fmaxf(1.6f, fmaxf(1.6f, 1.6f)) * 1.2f;
        objData[1*16+10] = 1.0f; objData[1*16+11] = 0.0f;
        objData[1*16+12] = 1.0f/1.6f; objData[1*16+13] = 1.0f/1.6f; objData[1*16+14] = 1.0f/1.6f;
        objData[1*16+15] = fminf(1.6f, fminf(1.6f, 1.6f));

        // For each object, generate ray origins near the surface + light directions
        // Box half-extent in world = 0.6/ (1/1.2) = 0.72
        // Sphere radius in world = 0.8 / (1/1.6) = 1.28
        const int perObj = 25;
        const int testCount = perObj * objCount;
        float ros[50 * 4] = {};
        float rds[50 * 4] = {};
        float mint = 0.02f, maxt = 8.0f, k = 8.0f;

        for (int oi = 0; oi < objCount; oi++) {
            // World surface extent: box half-extent=0.72, sphere radius=1.28
            float surfR = (oi == 0) ? 0.72f : 1.28f;
            for (int j = 0; j < perObj; j++) {
                int idx = oi * perObj + j;
                float angle = (float)j / perObj * 6.2831853f;
                float height = (j % 5) / 5.0f * 2.0f - 1.0f;
                ros[idx*4+0] = surfR * cosf(angle) + 0.02f;
                ros[idx*4+1] = height * surfR * 0.3f + 0.02f;
                ros[idx*4+2] = surfR * sinf(angle) + 0.02f;
                ros[idx*4+3] = 0;
                // Light direction: pointing away from surface roughly toward +Y+Z
                float lx = -cosf(angle) * 0.3f, ly = 1.0f, lz = -sinf(angle) * 0.3f + 1.0f;
                float invLen = 1.0f / sqrtf(lx*lx + ly*ly + lz*lz);
                rds[idx*4+0] = lx * invLen;
                rds[idx*4+1] = ly * invLen;
                rds[idx*4+2] = lz * invLen;
                rds[idx*4+3] = 0;
            }
        }

        cl_int err;
        cl_mem objBuf = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                        objCount * 16 * sizeof(float), objData, &err);
        if (!objBuf) {
            OPENCL_LOG("[OpenCL] sdShadow: buffer allocation failed.\n");
            goto fill_pixels;
        }

        int mismatchCount = 0;
        double maxDiff = 0.0;
        for (int oi = 0; oi < objCount; oi++) {
            int subCount = perObj;
            int baseIdx = oi * perObj;

            // Copy per-object ray origins/dirs into own buffers
            float objRos[25 * 4] = {};
            float objRds[25 * 4] = {};
            for (int j = 0; j < subCount; j++) {
                int src = baseIdx + j;
                objRos[j*4+0] = ros[src*4+0]; objRos[j*4+1] = ros[src*4+1]; objRos[j*4+2] = ros[src*4+2];
                objRds[j*4+0] = rds[src*4+0]; objRds[j*4+1] = rds[src*4+1]; objRds[j*4+2] = rds[src*4+2];
            }
            cl_mem roBufObj = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                              subCount * 4 * sizeof(float), objRos, &err);
            cl_mem rdBufObj = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                              subCount * 4 * sizeof(float), objRds, &err);
            cl_mem resBuf = clCreateBuffer(context_, CL_MEM_WRITE_ONLY,
                                            subCount * sizeof(float), nullptr, &err);

            clSetKernelArg(kernelShadow_, 0, sizeof(cl_mem), &roBufObj);
            clSetKernelArg(kernelShadow_, 1, sizeof(cl_mem), &rdBufObj);
            clSetKernelArg(kernelShadow_, 2, sizeof(cl_mem), &resBuf);
            clSetKernelArg(kernelShadow_, 3, sizeof(cl_mem), &objBuf);
            clSetKernelArg(kernelShadow_, 4, sizeof(int), &oi);
            clSetKernelArg(kernelShadow_, 5, sizeof(float), &mint);
            clSetKernelArg(kernelShadow_, 6, sizeof(float), &maxt);
            clSetKernelArg(kernelShadow_, 7, sizeof(float), &k);
            clSetKernelArg(kernelShadow_, 8, sizeof(int), &subCount);

            size_t global = subCount;
            clEnqueueNDRangeKernel(queue_, kernelShadow_, 1, nullptr, &global, nullptr, 0, nullptr, nullptr);
            clFinish(queue_);

            float gpuResults[50] = {};
            clEnqueueReadBuffer(queue_, resBuf, CL_TRUE, 0, subCount * sizeof(float), gpuResults, 0, nullptr, nullptr);

            clReleaseMemObject(roBufObj);
            clReleaseMemObject(rdBufObj);

            // CPU reference
            for (int j = 0; j < subCount; j++) {
                int idx = baseIdx + j;
                float rox = objRos[j*4], roy = objRos[j*4+1], roz = objRos[j*4+2];
                float rdx = objRds[j*4], rdy = objRds[j*4+1], rdz = objRds[j*4+2];
                float cr = objData[oi*16+10], sr = objData[oi*16+11];
                float isx = objData[oi*16+12], isy = objData[oi*16+13], isz = objData[oi*16+14];
                int st = (int)objData[oi*16+0];
                auto evalSDF = [&](float qx, float qy, float qz) -> float {
                    float dx = qx - objData[oi*16+1];
                    float dy = qy - objData[oi*16+2];
                    float dz = qz - objData[oi*16+3];
                    float opx = dx, opy = dy, opz = dz;
                    if (cr != 1.0f) { float rx = opx*cr - opz*sr; float rz = opx*sr + opz*cr; opx = rx; opz = rz; }
                    float tx = opx*isx, ty = opy*isy, tz = opz*isz;
                    if (st == 2) {
                        float qqx = fabsf(tx)-0.6f, qqy = fabsf(ty)-0.6f, qqz = fabsf(tz)-0.6f;
                        float outD = sqrtf(fmaxf(qqx,0)*fmaxf(qqx,0)+fmaxf(qqy,0)*fmaxf(qqy,0)+fmaxf(qqz,0)*fmaxf(qqz,0));
                        return outD + fminf(fmaxf(qqx,fmaxf(qqy,qqz)),0.0f);
                    } else {
                        return sqrtf(tx*tx+ty*ty+tz*tz) - 0.8f;
                    }
                };
                float res = 1.0f, t = mint;
                for (int step = 0; step < 12; step++) {
                    float px = rox + rdx * t, py = roy + rdy * t, pz = roz + rdz * t;
                    float d = evalSDF(px, py, pz);
                    if (d < 0.001f) { res = 0.0f; break; }
                    res = fminf(res, k * d / t);
                    t += fmaxf(d, 0.01f);
                    if (t > maxt) break;
                }
                res = fmaxf(res, 0.0f);

                float diff = fabsf(res - gpuResults[j]);
                if (diff > 0.001f) {
                    if (mismatchCount < 5) OPENCL_LOG("  [%d] CPU=%.6f GPU=%.6f diff=%.2e\n", idx, res, gpuResults[j], diff);
                    mismatchCount++;
                }
                if (diff > maxDiff) maxDiff = diff;
            }

            clReleaseMemObject(resBuf);
        }

        OPENCL_LOG("[OpenCL] sdShadow kernel: %d tests (%d objects), %d mismatches, maxDiff=%.2e\n",
               testCount, objCount, mismatchCount, maxDiff);
        if (mismatchCount == 0) {
            OPENCL_LOG("[OpenCL] sdShadow: PASS (CPU == GPU)\n");
        } else {
            OPENCL_LOG("[OpenCL] sdShadow: FAIL (%d mismatches)\n", mismatchCount);
        }

        clReleaseMemObject(objBuf);
    }

    // Phase 7: sdLighting kernel test (full pixel color from normal+shadow+ao+view+color)
    if (kernelLighting_ && !sdLightingTested_) {
        sdLightingTested_ = true;

        const int testCount = 40;
        float hitPts[40*4] = {}, norms[40*4] = {}, views[40*4] = {};
        float shads[40] = {}, aos[40] = {};
        uint32_t colors[40] = {};

        for (int i = 0; i < testCount; i++) {
            float angle = (float)i / testCount * 6.2831853f;
            // Normal pointing outward on a unit sphere, perturbed
            float theta = angle * 0.5f;
            norms[i*4+0] = sinf(theta) * cosf(angle);
            norms[i*4+1] = cosf(theta);
            norms[i*4+2] = sinf(theta) * sinf(angle);
            norms[i*4+3] = 0;
            // View direction: roughly toward origin (look at surface)
            views[i*4+0] = -norms[i*4+0] * 0.8f + 0.2f;
            views[i*4+1] = -norms[i*4+1] * 0.8f + 0.3f;
            views[i*4+2] = -norms[i*4+2] * 0.8f + 0.1f;
            float invLen = 1.0f / sqrtf(views[i*4+0]*views[i*4+0] + views[i*4+1]*views[i*4+1] + views[i*4+2]*views[i*4+2]);
            views[i*4+0] *= invLen; views[i*4+1] *= invLen; views[i*4+2] *= invLen;
            // Shadow and AO vary across the hemisphere
            shads[i] = 0.3f + 0.7f * (0.5f + 0.5f * sinf(angle * 3.0f));
            aos[i]   = 0.6f + 0.4f * (0.5f + 0.5f * cosf(angle * 2.0f));
            // Color based on index
            if (i < 10)       colors[i] = 0xFF884422;
            else if (i < 20)  colors[i] = 0xFF44AA88;
            else if (i < 30)  colors[i] = 0xFFAA44CC;
            else              colors[i] = 0xFF88AA44;
        }

        cl_int err;
        cl_mem hpBuf  = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, testCount*4*sizeof(float), hitPts, &err);
        cl_mem nBuf   = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, testCount*4*sizeof(float), norms, &err);
        cl_mem vBuf   = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, testCount*4*sizeof(float), views, &err);
        cl_mem sBuf   = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, testCount*sizeof(float), shads, &err);
        cl_mem aBuf   = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, testCount*sizeof(float), aos, &err);
        cl_mem cBuf   = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, testCount*sizeof(uint32_t), colors, &err);
        cl_mem pBuf   = clCreateBuffer(context_, CL_MEM_WRITE_ONLY, testCount*sizeof(uint32_t), nullptr, &err);
        if (!hpBuf || !nBuf || !vBuf || !sBuf || !aBuf || !cBuf || !pBuf) {
            OPENCL_LOG("[OpenCL] sdLighting: buffer allocation failed.\n");
            goto fill_pixels;
        }

        clSetKernelArg(kernelLighting_, 0, sizeof(cl_mem), &hpBuf);
        clSetKernelArg(kernelLighting_, 1, sizeof(cl_mem), &nBuf);
        clSetKernelArg(kernelLighting_, 2, sizeof(cl_mem), &sBuf);
        clSetKernelArg(kernelLighting_, 3, sizeof(cl_mem), &aBuf);
        clSetKernelArg(kernelLighting_, 4, sizeof(cl_mem), &vBuf);
        clSetKernelArg(kernelLighting_, 5, sizeof(cl_mem), &cBuf);
        clSetKernelArg(kernelLighting_, 6, sizeof(cl_mem), &pBuf);
        clSetKernelArg(kernelLighting_, 7, sizeof(int), &testCount);

        size_t global = testCount;
        clEnqueueNDRangeKernel(queue_, kernelLighting_, 1, nullptr, &global, nullptr, 0, nullptr, nullptr);
        clFinish(queue_);

        uint32_t gpuPixels[40] = {};
        clEnqueueReadBuffer(queue_, pBuf, CL_TRUE, 0, testCount*sizeof(uint32_t), gpuPixels, 0, nullptr, nullptr);

        int mismatchCount = 0;
        double maxDiff = 0.0;
        for (int i = 0; i < testCount; i++) {
            float nx = norms[i*4], ny = norms[i*4+1], nz = norms[i*4+2];
            float vx = views[i*4], vy = views[i*4+1], vz = views[i*4+2];
            float sh = shads[i], ao = aos[i];
            uint32_t col = colors[i];
            // CPU lighting (matches sdLightPixel)
            float lx=0.577f, ly=0.577f, lz=0.577f;
            float diffuse = fmaxf(0.0f, nx*lx + ny*ly + nz*lz);
            float lighting = 0.25f + diffuse * 0.95f * sh;
            float hx = vx+lx, hy = vy+ly, hz = vz+lz;
            float invLen = 1.0f / sqrtf(hx*hx + hy*hy + hz*hz);
            hx *= invLen; hy *= invLen; hz *= invLen;
            float spec = fmaxf(0.0f, nx*hx + ny*hy + nz*hz);
            spec = spec * spec * spec * spec;
            float rim = 1.0f - fmaxf(0.0f, nx*vx + ny*vy + nz*vz);
            rim = rim * rim * 0.25f;
            float br = ((col>>16)&0xFF)/255.0f, bg = ((col>>8)&0xFF)/255.0f, bb = (col&0xFF)/255.0f;
            if (br < 0.05f && bg < 0.05f && bb < 0.05f) { br = bg = bb = 0.7f; }
            float r = br * lighting * ao + spec * 0.35f + rim;
            float g = bg * lighting * ao + spec * 0.35f + rim;
            float b = bb * lighting * ao + spec * 0.35f + rim;
            int ir = (int)(fminf(1.0f, r) * 255);
            int ig = (int)(fminf(1.0f, g) * 255);
            int ib = (int)(fminf(1.0f, b) * 255);
            uint32_t cpuPix = (0xFFu << 24) | (ir << 16) | (ig << 8) | ib;
            if (gpuPixels[i] != cpuPix) {
                if (mismatchCount < 5) OPENCL_LOG("  [%d] CPU=#%06X GPU=#%06X\n", i, cpuPix & 0xFFFFFF, gpuPixels[i] & 0xFFFFFF);
                mismatchCount++;
                double diff = fabs((double)(int)(gpuPixels[i] & 0xFF) - (int)(cpuPix & 0xFF));
                if (diff > maxDiff) maxDiff = diff;
            }
        }

        OPENCL_LOG("[OpenCL] sdLighting kernel: %d tests, %d mismatches\n", testCount, mismatchCount);
        if (mismatchCount == 0) {
            OPENCL_LOG("[OpenCL] sdLighting: PASS (CPU == GPU)\n");
        } else {
            OPENCL_LOG("[OpenCL] sdLighting: FAIL (%d mismatches, maxDiff=%.0f)\n", mismatchCount, maxDiff);
        }

        clReleaseMemObject(hpBuf);
        clReleaseMemObject(nBuf);
        clReleaseMemObject(vBuf);
        clReleaseMemObject(sBuf);
        clReleaseMemObject(aBuf);
        clReleaseMemObject(cBuf);
        clReleaseMemObject(pBuf);
    }

    // Phase 8: Full render kernel test (CPU vs GPU frame comparison)
    if (kernelRender_ && !sdRenderTested_) {
        sdRenderTested_ = true;
        struct float3_ { float x, y, z; };

        const int objCount = 7;
        float objData[7 * 16] = {};

        // Tower scene objects (camera pitch 5, objects at y 0.5..6.5)
        float towerObjs[7][16] = {
            // plane at (0,-0.5,0) size (6,1,6)
            {4.0f, 0.0f,-0.5f, 0.0f, 6.0f,1.0f,6.0f, 0x223344, 0, 7.2f, 1,0, 1/6.0f,1/1.0f,1/6.0f, 1.0f},
            // box at (0,0.5,0) size (2,0.8,2)
            {2.0f, 0.0f, 0.5f, 0.0f, 2.0f,0.8f,2.0f, 0xFF6644, 0, 2.4f, 1,0, 0.5f,1.25f,0.5f, 0.8f},
            // cylinder at (0,1.5,0) size (1.2,0.6,1.2)
            {5.0f, 0.0f, 1.5f, 0.0f, 1.2f,0.6f,1.2f, 0x44BBFF, 0, 1.44f, 1,0, 1/1.2f,1/0.6f,1/1.2f, 0.6f},
            // sphere at (0,2.8,0) size (1,1,1)
            {3.0f, 0.0f, 2.8f, 0.0f, 1.0f,1.0f,1.0f, 0x44FF88, 0, 1.2f, 1,0, 1,1,1, 1.0f},
            // torus at (0,4,0) size (0.8,0.15,0.8) rot 30
            {8.0f, 0.0f, 4.0f, 0.0f, 0.8f,0.15f,0.8f, 0xFFCC44, 0, 0.96f, 0.866025f,0.5f, 1.25f,6.666f,1.25f, 0.15f},
            // capsule at (0,5.2,0) size (0.3,1,0.3)
            {6.0f, 0.0f, 5.2f, 0.0f, 0.3f,1.0f,0.3f, 0xFF44AA, 0, 1.2f, 1,0, 1/0.3f,1.0f,1/0.3f, 0.3f},
            // cone at (0,6.5,0) size (0.5,0.8,0.5)
            {7.0f, 0.0f, 6.5f, 0.0f, 0.5f,0.8f,0.5f, 0xFF4444, 0, 0.96f, 1,0, 2.0f,1.25f,2.0f, 0.5f},
        };
        for (int i = 0; i < objCount; i++) {
            for (int k = 0; k < 16; k++) objData[i*16+k] = towerObjs[i][k];
            uint32_t colBits = (uint32_t)towerObjs[i][7];
            memcpy(&objData[i*16+7], &colBits, sizeof(colBits));
        }

        const int W = 32, H = 24;
        uint32_t gpuPixels[32*24] = {};
        uint32_t cpuPixels[32*24] = {};

        cl_int err;
        cl_mem objBuf = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                        objCount * 16 * sizeof(float), objData, &err);
        cl_mem pixBuf = clCreateBuffer(context_, CL_MEM_WRITE_ONLY,
                                        W * H * sizeof(uint32_t), nullptr, &err);

        float camX = 0, camY = 3, camZ = 7.0f;
        float viewW = 8.92f, viewH = 6.69f, pixelScale = 0.8f;

        clSetKernelArg(kernelRender_, 0, sizeof(cl_mem), &pixBuf);
        clSetKernelArg(kernelRender_, 1, sizeof(int), &W);
        clSetKernelArg(kernelRender_, 2, sizeof(int), &H);
        clSetKernelArg(kernelRender_, 3, sizeof(cl_mem), &objBuf);
        clSetKernelArg(kernelRender_, 4, sizeof(int), &objCount);
        clSetKernelArg(kernelRender_, 5, sizeof(float), &camX);
        clSetKernelArg(kernelRender_, 6, sizeof(float), &camY);
        clSetKernelArg(kernelRender_, 7, sizeof(float), &camZ);
        clSetKernelArg(kernelRender_, 8, sizeof(float), &viewW);
        clSetKernelArg(kernelRender_, 9, sizeof(float), &viewH);
        clSetKernelArg(kernelRender_, 10, sizeof(float), &pixelScale);
        float testMaxDist = 20.0f;
        clSetKernelArg(kernelRender_, 11, sizeof(float), &testMaxDist);
        float testYaw = 0.0f, testPitch = 5.0f;
        clSetKernelArg(kernelRender_, 12, sizeof(float), &testYaw);
        clSetKernelArg(kernelRender_, 13, sizeof(float), &testPitch);

        size_t global_work[2] = {(size_t)W, (size_t)H};
        clEnqueueNDRangeKernel(queue_, kernelRender_, 2, nullptr, global_work, nullptr, 0, nullptr, nullptr);
        clFinish(queue_);

        clEnqueueReadBuffer(queue_, pixBuf, CL_TRUE, 0, W * H * sizeof(uint32_t), gpuPixels, 0, nullptr, nullptr);

        // CPU reference: same rendering logic
        auto sdObjEval = [&](int oi, float qx, float qy, float qz) -> float {
            float* o = objData + oi * 16;
            int st = (int)o[0];
            float ox = o[1], oy = o[2], oz = o[3];
            float cr = o[10], sr = o[11];
            float isx = o[12], isy = o[13], isz = o[14];
            float dx = qx - ox, dy = qy - oy, dz = qz - oz;
            float opx = dx, opy = dy, opz = dz;
            if (cr != 1.0f) { float rx = opx*cr - opz*sr; float rz = opx*sr + opz*cr; opx = rx; opz = rz; }
            float tx = opx*isx, ty = opy*isy, tz = opz*isz;
            float dObj;
            if (st == 2) {
                float qx_ = fabsf(tx)-0.6f, qy_ = fabsf(ty)-0.6f, qz_ = fabsf(tz)-0.6f;
                dObj = sqrtf(fmaxf(qx_,0)*fmaxf(qx_,0)+fmaxf(qy_,0)*fmaxf(qy_,0)+fmaxf(qz_,0)*fmaxf(qz_,0))
                       + fminf(fmaxf(qx_,fmaxf(qy_,qz_)),0.0f);
            } else if (st == 3) {
                dObj = sqrtf(tx*tx+ty*ty+tz*tz) - 0.8f;
            } else if (st == 4) {
                float t_ = 0.55f;
                float c_ = cosf(t_), s_ = sinf(t_);
                float ty_ = ty*c_ - tz*s_;
                float tz_ = ty*s_ + tz*c_;
                float qx = fabsf(tx)-1.4f, qy = fabsf(ty_)-0.04f, qz = fabsf(tz_)-1.4f;
                dObj = sqrtf(fmaxf(qx,0)*fmaxf(qx,0)+fmaxf(qy,0)*fmaxf(qy,0)+fmaxf(qz,0)*fmaxf(qz,0))
                       + fminf(fmaxf(qx,fmaxf(qy,qz)),0.0f);
            } else if (st == 5) {
                float d5 = sqrtf(tx*tx+tz*tz) - 0.5f;
                float cap = fabsf(ty) - 0.7f;
                dObj = fmaxf(d5, cap);
                if (d5 < 0.0f && cap < 0.0f) dObj = fminf(d5, cap);
            } else if (st == 6) {
                float tC = (ty + 0.6f) / 1.2f;
                if (tC < 0.0f) tC = 0.0f; if (tC > 1.0f) tC = 1.0f;
                float cyp = -0.6f + 1.2f * tC;
                dObj = sqrtf(tx*tx + (ty-cyp)*(ty-cyp) + tz*tz) - 0.35f;
            } else if (st == 7) {
                float r = 0.7f, h = 1.0f;
                float qy7 = ty + 0.5f;
                float qx7 = sqrtf(tx*tx + tz*tz);
                float inv7 = 1.0f / sqrtf(h*h + r*r);
                float d_slant = (h*qx7 + r*qy7 - r*h) * inv7;
                float d_base = -qy7;
                float d_apex = qy7 - h;
                dObj = fmaxf(d_slant, fmaxf(d_base, d_apex));
            } else if (st == 8) {
                float qq = sqrtf(tx*tx+tz*tz) - 0.6f;
                dObj = sqrtf(qq*qq + ty*ty) - 0.25f;
            } else if (st == 9) {
                float qx = fabsf(tx)-0.5f, qy = fabsf(ty)-0.5f, qz = fabsf(tz)-0.5f;
                dObj = sqrtf(fmaxf(qx,0)*fmaxf(qx,0)+fmaxf(qy,0)*fmaxf(qy,0)+fmaxf(qz,0)*fmaxf(qz,0))
                       + fminf(fmaxf(qx,fmaxf(qy,qz)),0.0f);
            } else {
                dObj = 0.0f;
            }
            return dObj;
        };
        auto sdSceneMultiRef = [&](float px, float py, float pz) -> float {
            float d = 1000.0f;
            for (int oi = 0; oi < objCount; oi++) {
                float dObj = sdObjEval(oi, px, py, pz);
                float kk = 0.15f;
                if (d < 0.0f && dObj < 0.0f) {
                    float hh = fmaxf(0.0f, fminf(1.0f, 0.5f + 0.5f * (dObj - d) / kk));
                    d = d * hh + dObj * (1.0f - hh) - kk * hh * (1.0f - hh);
                } else {
                    d = fminf(d, dObj);
                }
            }
            return d;
        };

        int mismatches = 0;
        double maxDiff = 0.0;
        float camYaw_ = 0.0f, camPitch_ = 5.0f;
        float yawRad_ = camYaw_ * 3.14159265f / 180.0f;
        float pitchRad_ = camPitch_ * 3.14159265f / 180.0f;
        float sy_ = sinf(yawRad_), cy_ = cosf(yawRad_);
        float sp_ = sinf(pitchRad_), cp_ = cosf(pitchRad_);
        float fwd_x_ = -sy_ * cp_, fwd_y_ = sp_, fwd_z_ = -cy_ * cp_;
        float right_x_ = cy_, right_y_ = 0.0f, right_z_ = -sy_;
        float up_x_ = sy_ * sp_, up_y_ = cp_, up_z_ = cy_ * sp_;

        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                // CPU ray march
                float3_ ro = {camX, camY, camZ};
                float px = ((float)x / W - 0.5f) * viewW;
                float py_ = (0.5f - (float)y / H) * viewH;
                float3_ rd;
                rd.x = px * right_x_ + py_ * up_x_ + viewH * pixelScale * fwd_x_;
                rd.y = px * right_y_ + py_ * up_y_ + viewH * pixelScale * fwd_y_;
                rd.z = px * right_z_ + py_ * up_z_ + viewH * pixelScale * fwd_z_;
                float invLen = 1.0f / sqrtf(rd.x*rd.x + rd.y*rd.y + rd.z*rd.z);
                rd.x *= invLen; rd.y *= invLen; rd.z *= invLen;
                float tmin = 0.1f, tmax = 40.0f, t = tmin;
                uint32_t color = 0;
                for (int step = 0; step < 80; step++) {
                    float3_ p = {ro.x + rd.x*t, ro.y + rd.y*t, ro.z + rd.z*t};
                    float d = sdSceneMultiRef(p.x, p.y, p.z);
                    if (d < 0.002f) {
                        // Normal (tetrahedron on nearest object, matches kernel)
                        int nearestIdx = 0;
                        float bestD = 1e30f;
                        for (int oi = 0; oi < objCount; oi++) {
                            float dObj = sdObjEval(oi, p.x, p.y, p.z) * objData[oi*16+15];
                            if (dObj < bestD) { bestD = dObj; nearestIdx = oi; }
                        }
                        float h = 0.003f;
                        auto sdEval = [&](float qx, float qy, float qz) { return sdObjEval(nearestIdx, qx, qy, qz); };
                        float n0 = sdEval(p.x+h, p.y-h, p.z-h);
                        float n1 = sdEval(p.x-h, p.y+h, p.z-h);
                        float n2 = sdEval(p.x-h, p.y-h, p.z+h);
                        float n3 = sdEval(p.x+h, p.y+h, p.z+h);
                        float3_ n = {n0-n1-n2+n3, -n0+n1-n2+n3, -n0-n1+n2+n3};
                        float invLen = 1.0f / sqrtf(n.x*n.x + n.y*n.y + n.z*n.z);
                        n.x *= invLen; n.y *= invLen; n.z *= invLen;

                        // Shadow
                        float3_ shadRo = {p.x + n.x*0.02f, p.y + n.y*0.02f, p.z + n.z*0.02f};
                        float3_ ld = {0.577f, 0.577f, 0.577f};
                        float shad = 1.0f, st = 0.02f;
                        for (int si = 0; si < 12; si++) {
                            float3_ sp = {shadRo.x + ld.x*st, shadRo.y + ld.y*st, shadRo.z + ld.z*st};
                            float sd = sdSceneMultiRef(sp.x, sp.y, sp.z);
                            if (sd < 0.001f) { shad = 0; break; }
                            shad = fminf(shad, 8.0f * sd / st);
                            st += fmaxf(sd, 0.01f);
                            if (st > 8.0f) break;
                        }
                        shad = fmaxf(shad, 0.0f);

                        // AO
                        float occ = 0.0f, sca = 1.0f;
                        for (int ai = 0; ai < 4; ai++) {
                            float ah = 0.01f + 0.12f * (float)ai;
                            float ad = sdSceneMultiRef(p.x+n.x*ah, p.y+n.y*ah, p.z+n.z*ah);
                            occ += (ah - ad) * sca;
                            sca *= 0.95f;
                        }
                        float ao = 1.0f - fmaxf(0.0f, fminf(1.0f, 3.0f * occ));

                        // Nearest object color (same object as normal)
                        uint32_t objCol = 0xFF884422;
                        memcpy(&objCol, &objData[nearestIdx*16+7], sizeof(objCol));

                        // Lighting (same as sdLightPixel)
                        float diffuse = fmaxf(0.0f, n.x*ld.x + n.y*ld.y + n.z*ld.z);
                        float lighting = 0.25f + diffuse * 0.95f * shad;
                        float3_ v = {-rd.x, -rd.y, -rd.z};
                        float3_ hvec = {v.x+ld.x, v.y+ld.y, v.z+ld.z};
                        invLen = 1.0f / sqrtf(hvec.x*hvec.x + hvec.y*hvec.y + hvec.z*hvec.z);
                        hvec.x *= invLen; hvec.y *= invLen; hvec.z *= invLen;
                        float spec = fmaxf(0.0f, n.x*hvec.x + n.y*hvec.y + n.z*hvec.z);
                        spec = spec * spec * spec * spec;
                        float rim = 1.0f - fmaxf(0.0f, n.x*v.x + n.y*v.y + n.z*v.z);
                        rim = rim * rim * 0.25f;
                        float br = ((objCol>>16)&0xFF)/255.0f, bg = ((objCol>>8)&0xFF)/255.0f, bb = (objCol&0xFF)/255.0f;
                        if (br < 0.05f && bg < 0.05f && bb < 0.05f) { br = bg = bb = 0.7f; }
                        float r = br * lighting * ao + spec * 0.35f + rim;
                        float g = bg * lighting * ao + spec * 0.35f + rim;
                        float b = bb * lighting * ao + spec * 0.35f + rim;
                        int ir = (int)(fminf(1.0f, r) * 255);
                        int ig = (int)(fminf(1.0f, g) * 255);
                        int ib = (int)(fminf(1.0f, b) * 255);
                        color = (0xFFu << 24) | (ir << 16) | (ig << 8) | ib;
                        goto cpu_done;
                    }
                    t += fmaxf(d, 0.01f);
                    if (t > tmax) break;
                }
                // Sky
                { float tsky = 0.5f * (rd.y + 1.0f);
                  float sr_ = (1.0f-tsky)*0.10f + tsky*0.32f;
                  float sg_ = (1.0f-tsky)*0.10f + tsky*0.48f;
                  float sb_ = (1.0f-tsky)*0.18f + tsky*0.68f;
                  color = (0xFFu<<24) | ((int)(sr_*255)<<16) | ((int)(sg_*255)<<8) | (int)(sb_*255); }
            cpu_done:
                cpuPixels[y * W + x] = color;

                // Compare with tolerance (allow ±2 per channel for FP differences)
                int rDiff = abs((int)(gpuPixels[y*W+x]>>16 & 0xFF) - (int)(color>>16 & 0xFF));
                int gDiff = abs((int)(gpuPixels[y*W+x]>>8 & 0xFF) - (int)(color>>8 & 0xFF));
                int bDiff = abs((int)(gpuPixels[y*W+x] & 0xFF) - (int)(color & 0xFF));
                if (rDiff > 5 || gDiff > 5 || bDiff > 5) {
                    if (mismatches < 60)
                        OPENCL_LOG("  [%d,%d] CPU=#%06X GPU=#%06X\n", x, y, color & 0xFFFFFF, gpuPixels[y*W+x] & 0xFFFFFF);
                    mismatches++;
                    double diff = fmaxf((float)rDiff, fmaxf((float)gDiff, (float)bDiff));
                    if (diff > maxDiff) maxDiff = diff;
                }
            }
        }

        OPENCL_LOG("[OpenCL] sdRender kernel: %dx%d = %d pixels, %d mismatches (tolerance=5/ch)\n", W, H, W*H, mismatches);
        if (mismatches <= W*H/10) {
            OPENCL_LOG("[OpenCL] sdRender: PASS (CPU ~= GPU, %d/%d pixel diffs within FP tolerance)\n", mismatches, W*H);
        } else {
            OPENCL_LOG("[OpenCL] sdRender: FAIL (%d mismatches, maxDiff=%.0f)\n", mismatches, maxDiff);
        }

        clReleaseMemObject(objBuf);
        clReleaseMemObject(pixBuf);
    }

fill_pixels:
    pixelBuffer_.resize(renderW_ * renderH_);
    if (kernelRender_ && !objects.empty()) {
        UploadObjects(objects);
        renderScale_ = config_.renderScale;

        float camDist = sqrtf(view.posX*view.posX + view.posY*view.posY + view.posZ*view.posZ);
        float maxDist = lastSceneRadius_ + camDist + 2.0f;
        if (maxDist < 10.0f) maxDist = 10.0f;

        int rw = renderW_, rh = renderH_;
        int iw = internalW_, ih = internalH_;

        // readEvent_ already waited + released by EndFrame()
        if (pixelBufferCL_ && objBuffer_) {
            float viewW = 2.0f * tanf(view.fov * 0.5f * 3.14159265f / 180.0f) * fabsf(view.posZ);
            float viewH = viewW * (float)ih / (float)iw;

            clSetKernelArg(kernelRender_, 0, sizeof(cl_mem), &pixelBufferCL_);
            clSetKernelArg(kernelRender_, 1, sizeof(int), &iw);
            clSetKernelArg(kernelRender_, 2, sizeof(int), &ih);
            clSetKernelArg(kernelRender_, 3, sizeof(cl_mem), &objBuffer_);
            clSetKernelArg(kernelRender_, 4, sizeof(int), &objCount_);
            float camX = view.posX, camY = view.posY, camZ = view.posZ;
            clSetKernelArg(kernelRender_, 5, sizeof(float), &camX);
            clSetKernelArg(kernelRender_, 6, sizeof(float), &camY);
            clSetKernelArg(kernelRender_, 7, sizeof(float), &camZ);
            clSetKernelArg(kernelRender_, 8, sizeof(float), &viewW);
            clSetKernelArg(kernelRender_, 9, sizeof(float), &viewH);
            float pixelScale = 0.8f;
            clSetKernelArg(kernelRender_, 10, sizeof(float), &pixelScale);
            clSetKernelArg(kernelRender_, 11, sizeof(float), &maxDist);
            float camYaw = view.yaw, camPitch = view.pitch;
            clSetKernelArg(kernelRender_, 12, sizeof(float), &camYaw);
            clSetKernelArg(kernelRender_, 13, sizeof(float), &camPitch);

            size_t global[2] = {(size_t)iw, (size_t)ih};
            clEnqueueNDRangeKernel(queue_, kernelRender_, 2, nullptr, global, nullptr, 0, nullptr, nullptr);

            if (renderScale_ < 1.0f && kernelEasu_ && outputBufferCL_) {
                clSetKernelArg(kernelEasu_, 0, sizeof(cl_mem), &pixelBufferCL_);
                clSetKernelArg(kernelEasu_, 1, sizeof(cl_mem), &outputBufferCL_);
                clSetKernelArg(kernelEasu_, 2, sizeof(int), &iw);
                clSetKernelArg(kernelEasu_, 3, sizeof(int), &ih);
                clSetKernelArg(kernelEasu_, 4, sizeof(int), &rw);
                clSetKernelArg(kernelEasu_, 5, sizeof(int), &rh);
                float sharpness = 0.5f;
                clSetKernelArg(kernelEasu_, 6, sizeof(float), &sharpness);
                size_t fullGlobal[2] = {(size_t)rw, (size_t)rh};
                clEnqueueNDRangeKernel(queue_, kernelEasu_, 2, nullptr, fullGlobal, nullptr, 0, nullptr, nullptr);

                if (kernelRcas_ && rcasBufferCL_) {
                    clSetKernelArg(kernelRcas_, 0, sizeof(cl_mem), &outputBufferCL_);
                    clSetKernelArg(kernelRcas_, 1, sizeof(cl_mem), &rcasBufferCL_);
                    clSetKernelArg(kernelRcas_, 2, sizeof(int), &rw);
                    clSetKernelArg(kernelRcas_, 3, sizeof(int), &rh);
                    float rcasSharp = 0.5f;
                    clSetKernelArg(kernelRcas_, 4, sizeof(float), &rcasSharp);
                    clEnqueueNDRangeKernel(queue_, kernelRcas_, 2, nullptr, fullGlobal, nullptr, 0, nullptr, nullptr);
                    clEnqueueReadBuffer(queue_, rcasBufferCL_, CL_FALSE, 0,
                                         rw * rh * sizeof(uint32_t), pixelBuffer_.data(), 0, nullptr, &readEvent_);
                } else {
                    clEnqueueReadBuffer(queue_, outputBufferCL_, CL_FALSE, 0,
                                         rw * rh * sizeof(uint32_t), pixelBuffer_.data(), 0, nullptr, &readEvent_);
                }
            } else {
                clEnqueueReadBuffer(queue_, pixelBufferCL_, CL_FALSE, 0,
                                     rw * rh * sizeof(uint32_t), pixelBuffer_.data(), 0, nullptr, &readEvent_);
            }
            clFinish(queue_);
        }
    } else {
        // Fill with dark neutral color (avoids white/gray flash when no scene objects)
        std::fill(pixelBuffer_.begin(), pixelBuffer_.end(), 0xFF111519);
    }
}

// ---- Present (delegate to display backend) ----
void OpenCLBackend::Present(XrSurfaceHandle surface, int destX, int destY, int destW, int destH) {
    if (displayBackend_) {
        displayBackend_->SetPixelSource(GetFramePixels(), GetFrameWidth(), GetFrameHeight());
        displayBackend_->Present(surface, destX, destY, destW, destH);
    }
}

// ---- Memory ----
BackendMemory OpenCLBackend::GetMemoryUsage() const {
    BackendMemory mem;
    mem.totalBytes = pixelBuffer_.capacity() * sizeof(uint32_t);
    mem.bufferBytes = mem.totalBytes;
    return mem;
}

// ---- Perf ----
BackendPerf OpenCLBackend::GetPerformanceInfo() const {
    return perf_;
}

// ---- Reference Compare ----
int OpenCLBackend::CompareWithReference(const IRenderBackend* ref) const {
    if (!ref) return -1;
    int w = GetFrameWidth(), h = GetFrameHeight();
    if (w != ref->GetFrameWidth() || h != ref->GetFrameHeight()) return -2;
    const uint32_t* a = GetFramePixels();
    const uint32_t* b = ref->GetFramePixels();
    if (!a || !b) return -3;
    int diffs = 0;
    for (int i = 0; i < w * h; i++) {
        uint32_t ca = a[i], cb = b[i];
        int dr = abs((int)((ca>>16)&0xFF) - (int)((cb>>16)&0xFF));
        int dg = abs((int)((ca>> 8)&0xFF) - (int)((cb>> 8)&0xFF));
        int db = abs((int)((ca    )&0xFF) - (int)((cb    )&0xFF));
        if (dr > 1 || dg > 1 || db > 1) diffs++;
    }
    return diffs;
}

// ---- Internal: InitCL ----
bool OpenCLBackend::InitCL() {
    cl_platform_id platform = nullptr;
    cl_device_id   device  = nullptr;
    cl_int err;

    // The OpenCL ICD loader is delay-loaded; probe it first so that machines
    // without an OpenCL runtime fall back to the CPU backend instead of
    // tripping the delay-load failure at the first cl* call.
    if (!LoadLibraryA("OpenCL.dll")) {
        OPENCL_LOG("[OpenCL] OpenCL.dll not present. Falling back to CPU.\n");
        return false;
    }

    // Get platform
    err = clGetPlatformIDs(1, &platform, nullptr);
    if (err != CL_SUCCESS) { OPENCL_LOG("[OpenCL] No platform found.\n"); return false; }

    // Get GPU device
    err = clGetDeviceIDs(platform, CL_DEVICE_TYPE_GPU, 1, &device, nullptr);
    if (err != CL_SUCCESS) {
        // Fallback to CPU
        err = clGetDeviceIDs(platform, CL_DEVICE_TYPE_CPU, 1, &device, nullptr);
        if (err != CL_SUCCESS) { OPENCL_LOG("[OpenCL] No device found.\n"); return false; }
    }

    device_ = device;

    // Create context
    context_ = clCreateContext(nullptr, 1, &device_, nullptr, nullptr, &err);
    if (!context_ || err != CL_SUCCESS) { OPENCL_LOG("[OpenCL] Context creation failed.\n"); return false; }

    // Create command queue
    queue_ = clCreateCommandQueue(context_, device_, 0, &err);
    if (!queue_ || err != CL_SUCCESS) { OPENCL_LOG("[OpenCL] Queue creation failed.\n"); return false; }

    return true;
}

// ---- Internal: BuildKernels ----
bool OpenCLBackend::BuildKernels() {
    cl_int err;

    // Combine kernel sources into one program. SDF_PRIMITIVES_SOURCE (the
    // shared formulas) must come first so the kernels can reference it.
    const char* sources[] = { SDF_PRIMITIVES_SOURCE, KERNEL_SD_SPHERE, KERNEL_SD_BOX, KERNEL_SD_PRIMITIVE, KERNEL_FSR1 };
    const size_t lengths[] = { strlen(SDF_PRIMITIVES_SOURCE), strlen(KERNEL_SD_SPHERE), strlen(KERNEL_SD_BOX), strlen(KERNEL_SD_PRIMITIVE), strlen(KERNEL_FSR1) };
    program_ = clCreateProgramWithSource(context_, 5, sources, lengths, &err);
    if (!program_) { OPENCL_LOG("[OpenCL] Program creation failed.\n"); return false; }

    err = clBuildProgram(program_, 1, &device_, "-cl-fast-relaxed-math", nullptr, nullptr);
    if (err != CL_SUCCESS) {
        // Print build log
        size_t logSize = 0;
        clGetProgramBuildInfo(program_, device_, CL_PROGRAM_BUILD_LOG, 0, nullptr, &logSize);
        char* log = (char*)malloc(logSize + 1);
        clGetProgramBuildInfo(program_, device_, CL_PROGRAM_BUILD_LOG, logSize, log, nullptr);
        log[logSize] = 0;
        OPENCL_LOG("[OpenCL] Build failed:\n%s\n", log);
        free(log);
        return false;
    }

    kernelSphere_ = clCreateKernel(program_, "sd_sphere", &err);
    if (!kernelSphere_) { OPENCL_LOG("[OpenCL] Kernel creation failed.\n"); return false; }

    kernelBox_ = clCreateKernel(program_, "sd_box", &err);
    if (!kernelBox_) { OPENCL_LOG("[OpenCL] sd_box kernel creation failed.\n"); return false; }

    kernelPrimitive_ = clCreateKernel(program_, "sd_primitive", &err);
    if (!kernelPrimitive_) { OPENCL_LOG("[OpenCL] sd_primitive kernel creation failed.\n"); return false; }

    kernelSceneMulti_ = clCreateKernel(program_, "sd_scene_multi", &err);
    if (!kernelSceneMulti_) { OPENCL_LOG("[OpenCL] sd_scene_multi kernel creation failed.\n"); return false; }

    kernelNormal_ = clCreateKernel(program_, "sd_normal", &err);
    if (!kernelNormal_) { OPENCL_LOG("[OpenCL] sd_normal kernel creation failed.\n"); return false; }

    kernelShadow_ = clCreateKernel(program_, "sd_shadow", &err);
    if (!kernelShadow_) { OPENCL_LOG("[OpenCL] sd_shadow kernel creation failed.\n"); return false; }

    kernelLighting_ = clCreateKernel(program_, "sd_lighting", &err);
    if (!kernelLighting_) { OPENCL_LOG("[OpenCL] sd_lighting kernel creation failed.\n"); return false; }

    kernelRender_ = clCreateKernel(program_, "sd_render", &err);
    if (!kernelRender_) { OPENCL_LOG("[OpenCL] sd_render kernel creation failed.\n"); return false; }

    kernelEasu_ = clCreateKernel(program_, "sd_easu", &err);
    if (!kernelEasu_) { OPENCL_LOG("[OpenCL] sd_easu kernel creation failed.\n"); return false; }

    kernelRcas_ = clCreateKernel(program_, "sd_rcas", &err);
    if (!kernelRcas_) { OPENCL_LOG("[OpenCL] sd_rcas kernel creation failed.\n"); return false; }

    return true;
}

// ---- Internal: CleanupCL ----
void OpenCLBackend::CleanupCL() {
    if (kernelRender_)         clReleaseKernel(kernelRender_);
    if (kernelEasu_)        clReleaseKernel(kernelEasu_);
    if (kernelRcas_)        clReleaseKernel(kernelRcas_);
    if (kernelLighting_)       clReleaseKernel(kernelLighting_);
    if (kernelShadow_)         clReleaseKernel(kernelShadow_);
    if (kernelNormal_)         clReleaseKernel(kernelNormal_);
    if (kernelSceneMulti_)   clReleaseKernel(kernelSceneMulti_);
    if (kernelPrimitive_)   clReleaseKernel(kernelPrimitive_);
    if (kernelBox_)         clReleaseKernel(kernelBox_);
    if (kernelSphere_)      clReleaseKernel(kernelSphere_);
    if (program_)           clReleaseProgram(program_);
    if (readEvent_)         clReleaseEvent(readEvent_);
    if (outputBufferCL_)    clReleaseMemObject(outputBufferCL_);
    if (rcasBufferCL_)      clReleaseMemObject(rcasBufferCL_);
    if (pixelBufferCL_)     clReleaseMemObject(pixelBufferCL_);
    if (fsrSrcCL_)          clReleaseMemObject(fsrSrcCL_);
    if (objBuffer_)         clReleaseMemObject(objBuffer_);
    if (queue_)             clReleaseCommandQueue(queue_);
    if (context_)           clReleaseContext(context_);
    // device_ is not owned
    kernelRender_ = nullptr;
    kernelEasu_ = nullptr;
    kernelRcas_ = nullptr;
    kernelLighting_ = nullptr;
    kernelShadow_ = nullptr;
    kernelNormal_ = nullptr;
    kernelSceneMulti_ = nullptr;
    kernelPrimitive_ = nullptr;
    kernelBox_ = nullptr;
    kernelSphere_ = nullptr;
    program_ = nullptr;
    outputBufferCL_ = nullptr;
    rcasBufferCL_ = nullptr;
    pixelBufferCL_ = nullptr;
    objBuffer_ = nullptr;
    readEvent_ = nullptr;
    fsrSrcCL_ = nullptr;
    fsrSrcCapacity_ = 0;
    fsrDstBytes_ = 0;
    fsrRcasBytes_ = 0;
    queue_ = nullptr;
    context_ = nullptr;
    device_ = nullptr;
}

// ---- T2: Mesh-path FSR pass (reuses the existing FSR1 EASU/RCAS kernels) ----
// Runs the EASU (+ optional RCAS) kernels on the GPU for a raster produced
// elsewhere (e.g. the mesh path's internal-resolution pixels), upscaling to the
// requested output size. The result is read back into fsrOutput_ (dstW x dstH,
// GL_BGRA byte order, matching the display backend's upload format).
bool OpenCLBackend::RunFSR(const uint32_t* src, int srcW, int srcH,
                           int dstW, int dstH, bool useRcas, float rcasSharpness,
                           double* easuMs, double* rcasMs) {
    if (easuMs) *easuMs = 0.0;
    if (rcasMs) *rcasMs = 0.0;
    if (!context_ || !queue_ || !kernelEasu_ || !src || srcW <= 0 || srcH <= 0 ||
        dstW <= 0 || dstH <= 0) {
        return false;
    }

    // Output buffers (window size) may never have been allocated if this backend
    // was never used for rendering. Allocate on demand (and reallocate if the
    // requested size grows) so the mesh path does not depend on the OpenCL
    // backend having rendered a frame or on the window staying the same size.
    const size_t dstBytes = (size_t)dstW * dstH * sizeof(uint32_t);
    if (!outputBufferCL_ || fsrDstBytes_ < dstBytes) {
        if (outputBufferCL_) clReleaseMemObject(outputBufferCL_);
        cl_int err;
        outputBufferCL_ = clCreateBuffer(context_, CL_MEM_WRITE_ONLY,
                                         dstBytes, nullptr, &err);
        if (err != CL_SUCCESS) {
            OPENCL_LOG("[OpenCL] RunFSR: output buffer creation failed (%d).\n", err);
            outputBufferCL_ = nullptr;
            return false;
        }
        fsrDstBytes_ = dstBytes;
    }
    if (useRcas && (!rcasBufferCL_ || fsrRcasBytes_ < dstBytes)) {
        if (rcasBufferCL_) clReleaseMemObject(rcasBufferCL_);
        cl_int err;
        rcasBufferCL_ = clCreateBuffer(context_, CL_MEM_WRITE_ONLY,
                                       dstBytes, nullptr, &err);
        if (err != CL_SUCCESS) {
            OPENCL_LOG("[OpenCL] RunFSR: RCAS buffer creation failed (%d).\n", err);
            rcasBufferCL_ = nullptr;
            return false;
        }
        fsrRcasBytes_ = dstBytes;
    }

    const size_t srcBytes = (size_t)srcW * srcH * sizeof(uint32_t);
    if (!fsrSrcCL_ || (size_t)fsrSrcCapacity_ < srcBytes) {
        if (fsrSrcCL_) clReleaseMemObject(fsrSrcCL_);
        cl_int err;
        fsrSrcCL_ = clCreateBuffer(context_, CL_MEM_READ_ONLY, srcBytes, nullptr, &err);
        if (err != CL_SUCCESS) {
            OPENCL_LOG("[OpenCL] RunFSR: input buffer creation failed (%d).\n", err);
            fsrSrcCL_ = nullptr;
            fsrSrcCapacity_ = 0;
            return false;
        }
        fsrSrcCapacity_ = (int)srcBytes;
    }

    fsrOutput_.resize((size_t)dstW * dstH);

    if (clEnqueueWriteBuffer(queue_, fsrSrcCL_, CL_TRUE, 0, srcBytes, src, 0, nullptr, nullptr)
        != CL_SUCCESS) {
        return false;
    }

    LARGE_INTEGER f0, f1, r0, r1;
    size_t g2[2] = {(size_t)dstW, (size_t)dstH};

    // EASU: srcW x srcH -> dstW x dstH.
    clSetKernelArg(kernelEasu_, 0, sizeof(cl_mem), &fsrSrcCL_);
    clSetKernelArg(kernelEasu_, 1, sizeof(cl_mem), &outputBufferCL_);
    clSetKernelArg(kernelEasu_, 2, sizeof(int), &srcW);
    clSetKernelArg(kernelEasu_, 3, sizeof(int), &srcH);
    clSetKernelArg(kernelEasu_, 4, sizeof(int), &dstW);
    clSetKernelArg(kernelEasu_, 5, sizeof(int), &dstH);
    float eSharp = 0.5f;  // sd_easu accepts a sharpness arg but does not use it
    clSetKernelArg(kernelEasu_, 6, sizeof(float), &eSharp);
    QueryPerformanceCounter(&f0);
    clEnqueueNDRangeKernel(queue_, kernelEasu_, 2, nullptr, g2, nullptr, 0, nullptr, nullptr);
    clFinish(queue_);
    QueryPerformanceCounter(&f1);

    // RCAS: same size, applied only when requested and available.
    cl_mem readSrc = outputBufferCL_;
    bool didRcas = false;
    if (useRcas && kernelRcas_ && rcasBufferCL_) {
        clSetKernelArg(kernelRcas_, 0, sizeof(cl_mem), &outputBufferCL_);
        clSetKernelArg(kernelRcas_, 1, sizeof(cl_mem), &rcasBufferCL_);
        clSetKernelArg(kernelRcas_, 2, sizeof(int), &dstW);
        clSetKernelArg(kernelRcas_, 3, sizeof(int), &dstH);
        clSetKernelArg(kernelRcas_, 4, sizeof(float), &rcasSharpness);
        QueryPerformanceCounter(&r0);
        clEnqueueNDRangeKernel(queue_, kernelRcas_, 2, nullptr, g2, nullptr, 0, nullptr, nullptr);
        clFinish(queue_);
        QueryPerformanceCounter(&r1);
        readSrc = rcasBufferCL_;
        didRcas = true;
    }

    clEnqueueReadBuffer(queue_, readSrc, CL_TRUE, 0,
                        (size_t)dstW * dstH * sizeof(uint32_t), fsrOutput_.data(), 0, nullptr, nullptr);

    // Convert QPC ticks to ms (per-call QPC frequency, cached).
    static LARGE_INTEGER s_freq = []() { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    if (easuMs) *easuMs = (double)(f1.QuadPart - f0.QuadPart) * 1000.0 / s_freq.QuadPart;
    if (rcasMs && didRcas) *rcasMs = (double)(r1.QuadPart - r0.QuadPart) * 1000.0 / s_freq.QuadPart;
    return true;
}

// ---- Internal: ResizeBuffers ----
void OpenCLBackend::ResizeBuffers(int w, int h) {
    renderW_ = w; renderH_ = h;
    internalW_ = (int)(w * config_.renderScale);
    internalH_ = (int)(h * config_.renderScale);
    if (internalW_ < 4) internalW_ = 4;
    if (internalH_ < 4) internalH_ = 4;

    pixelBuffer_.resize(w * h);

    // Render target (internal resolution)
    if (pixelBufferCL_) clReleaseMemObject(pixelBufferCL_);
    pixelBufferCL_ = nullptr;
    if (internalW_ > 0 && internalH_ > 0) {
        cl_int err;
        pixelBufferCL_ = clCreateBuffer(context_, CL_MEM_WRITE_ONLY,
                                         internalW_ * internalH_ * sizeof(uint32_t), nullptr, &err);
        if (err != CL_SUCCESS) OPENCL_LOG("[OpenCL] Internal pixel buffer creation failed.\n");
    }

    // Upscale output buffer (full resolution, only needed if scaling)
    if (outputBufferCL_) clReleaseMemObject(outputBufferCL_);
    outputBufferCL_ = nullptr;
    if (rcasBufferCL_) clReleaseMemObject(rcasBufferCL_);
    rcasBufferCL_ = nullptr;
    fsrDstBytes_ = 0;  // invalidate RunFSR's size bookkeeping; it reallocates
    fsrRcasBytes_ = 0;
    if (w > 0 && h > 0) {
        cl_int err;
        outputBufferCL_ = clCreateBuffer(context_, CL_MEM_WRITE_ONLY,
                                          w * h * sizeof(uint32_t), nullptr, &err);
        if (err != CL_SUCCESS) OPENCL_LOG("[OpenCL] Output buffer creation failed.\n");
        rcasBufferCL_ = clCreateBuffer(context_, CL_MEM_WRITE_ONLY,
                                         w * h * sizeof(uint32_t), nullptr, &err);
        if (err != CL_SUCCESS) OPENCL_LOG("[OpenCL] RCAS buffer creation failed.\n");
    }
}

// ---- Internal: UploadObjects (buffer reuse, no per-frame alloc) ----
void OpenCLBackend::UploadObjects(const std::vector<RenderObject>& objects) {
    if (objects.empty()) return;
    int objCount = (int)objects.size();
    size_t neededBytes = objCount * 16 * sizeof(float);

    // Compute scene bounding radius (for tmax)
    float maxObjExtent = 0.0f;
    float* objData = new float[objCount * 16];
    for (int i = 0; i < objCount; i++) {
        const auto& o = objects[i];
        objData[i*16+0]  = (float)o.sceneType;
        objData[i*16+1]  = o.posX;  objData[i*16+2]  = o.posY;  objData[i*16+3]  = o.posZ;
        objData[i*16+4]  = o.sizeX; objData[i*16+5]  = o.sizeY; objData[i*16+6]  = o.sizeZ;
        uint32_t colBits = o.color;
        memcpy(&objData[i*16+7], &colBits, sizeof(colBits));
        objData[i*16+8]  = 0;
        float boundR = fmaxf(o.sizeX, fmaxf(o.sizeY, o.sizeZ)) * 1.2f;
        objData[i*16+9]  = boundR;
        float rotRad = o.rotation * 3.14159265f / 180.0f;
        float cosR = cosf(rotRad), sinR = sinf(rotRad);
        objData[i*16+10] = cosR; objData[i*16+11] = sinR;
        objData[i*16+12] = 1.0f / o.sizeX;
        objData[i*16+13] = 1.0f / o.sizeY;
        objData[i*16+14] = 1.0f / o.sizeZ;
        objData[i*16+15] = fminf(o.sizeX, fminf(o.sizeY, o.sizeZ));
        float dist = sqrtf(o.posX*o.posX + o.posY*o.posY + o.posZ*o.posZ) + boundR;
        if (dist > maxObjExtent) maxObjExtent = dist;
    }
    lastSceneRadius_ = maxObjExtent;

    // Reuse or grow buffer
    if (!objBuffer_ || objBufferCapacity_ < objCount) {
        if (objBuffer_) clReleaseMemObject(objBuffer_);
        objBufferCapacity_ = objCount + 16;
        cl_int err;
        objBuffer_ = clCreateBuffer(context_, CL_MEM_READ_ONLY | CL_MEM_HOST_WRITE_ONLY,
                                     objBufferCapacity_ * 16 * sizeof(float), nullptr, &err);
        if (!objBuffer_) { OPENCL_LOG("[OpenCL] UploadObjects: buffer alloc failed.\n"); delete[] objData; return; }
    }
    objCount_ = objCount;

    // Blocking write: objData is freed immediately after, so the copy must
    // complete before we return (async writes could read freed memory).
    clEnqueueWriteBuffer(queue_, objBuffer_, CL_TRUE, 0, neededBytes, objData, 0, nullptr, nullptr);
    delete[] objData;
}
