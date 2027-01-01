// backend_verify_gl.cpp — real GPU-path cross-backend verification.
//
// Renders the SAME verification scene (verify_scene.h) twice:
//   1. CPU  — xr_reference_march (the pixel-truth oracle, pure math).
//   2. GPU  — an OpenGL raster path: a fullscreen triangle whose fragment
//             shader re-implements the reference march line-for-line in GLSL,
//             running on the platform GL context (GLX under Xvfb in CI).
// The frame is read back with glReadPixels, saved as BMP, hashed, and
// compared against the CPU output with the shared similarity threshold.
//
// Float precision differs slightly between llvmpipe and the CPU march, so
// bit-identical hashes are NOT expected here — the verdict uses PixelDiff
// similarity (>= kSimilarityThreshold), exactly like the fallback compare.
//
// Usage:
//   ./backend_verify_gl [output_dir]     (requires a display: xvfb-run in CI)
//
// Exit code: 0 = pass, 1 = fail.

#define GL_GLEXT_PROTOTYPES 1

#include "verify_scene.h"

#include "../src/rendercore/platform/XrPlatform.h"
#include "../src/rendercore/renderer/xr_bmp.h"
#include "../src/rendercore/renderer/xr_hash.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>

#include <GL/gl.h>

using namespace xrender;

// The fragment shader mirrors xr_reference_march.h step by step:
//   * same primitive SDFs (box/sphere/plane/cylinder/capsule/cone/torus),
//   * same Y-rotation transform and inverse-extent normalization,
//   * same march constants (128 steps, eps 0.001, maxDist 100),
//   * same lambert shading and sky gradient,
//   * same 0xAABBGGRR color extraction (via GL_BGRA readback).
static const char* kVertexShader = R"(
#version 330 core
void main() {
    // Fullscreen triangle from gl_VertexID — no vertex buffers needed.
    vec2 pos = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
)";

static const char* kFragmentShader = R"(
#version 330 core
uniform vec2  uViewport;                       // (width, height)
uniform vec3  uCamPos;
uniform vec3  uForward;
uniform vec3  uRight;
uniform vec3  uUp;
uniform float uTanHalfFov;
uniform float uAspect;
uniform int   uCount;
uniform int   uType[8];
uniform vec3  uPos[8];
uniform vec3  uInvSize[8];
uniform float uCosRot[8];
uniform float uSinRot[8];
uniform uint  uColor[8];
out vec4 fragColor;

float sdPrim(int i, vec3 p) {
    // Translate to object space (account for Y-rotation) — mirrors sdPrimitive.
    float dx = p.x - uPos[i].x;
    float dz = p.z - uPos[i].z;
    float rx =  dx * uCosRot[i] + dz * uSinRot[i];
    float rz = -dx * uSinRot[i] + dz * uCosRot[i];
    float ry = p.y - uPos[i].y;
    float qx = rx * uInvSize[i].x;
    float qy = ry * uInvSize[i].y;
    float qz = rz * uInvSize[i].z;
    int t = uType[i];
    if (t == 2) { // box (exact)
        float ax = abs(qx) - 1.0;
        float ay = abs(qy) - 1.0;
        float az = abs(qz) - 1.0;
        float outside = max(ax, max(ay, az));
        float inside = min(max(ax, max(ay, az)), 0.0);
        return (outside + inside) * min(uInvSize[i].x, min(uInvSize[i].y, uInvSize[i].z));
    } else if (t == 3) { // sphere
        return (sqrt(qx*qx + qy*qy + qz*qz) - 1.0)
             * min(uInvSize[i].x, min(uInvSize[i].y, uInvSize[i].z));
    } else if (t == 4) { // plane (infinite in XZ)
        return (p.y - uPos[i].y) * (p.y >= uPos[i].y ? 1.0 : -1.0);
    } else if (t == 5) { // cylinder (Y axis)
        return max(sqrt(qx*qx + qz*qz) - 1.0, abs(qy) - 1.0)
             * min(uInvSize[i].x, uInvSize[i].z);
    } else if (t == 6) { // capsule (Y axis)
        float cy = clamp(qy, -0.5, 0.5);
        return (sqrt(qx*qx + cy*cy + qz*qz) - 1.0)
             * min(uInvSize[i].x, min(uInvSize[i].y, uInvSize[i].z));
    } else if (t == 7) { // cone (Y axis)
        float d1 = sqrt(qx*qx + qz*qz) - (1.0 - qy) * 0.5;
        float d2 = abs(qy) - 1.0;
        return max(d1, d2) * min(uInvSize[i].x, uInvSize[i].z);
    } else if (t == 8) { // torus (XY plane)
        float lxy = sqrt(qx*qx + qy*qy) - 0.7;
        return (sqrt(lxy*lxy + qz*qz) - 0.3)
             * min(uInvSize[i].x, uInvSize[i].y);
    }
    // Unknown → treat as small box (mirrors the CPU default case).
    float ax = abs(qx) - 0.5;
    float ay = abs(qy) - 0.5;
    float az = abs(qz) - 0.5;
    float outside = max(ax, max(ay, az));
    return (outside + min(0.0, max(ax, max(ay, az)))) * 0.5;
}

void main() {
    // gl_FragCoord origin is bottom-left; the CPU buffer is top-down.
    // gl_FragCoord.y == (h - py - 0.5)  =>  (py + 0.5) == h - gl_FragCoord.y
    float sx = 2.0 * gl_FragCoord.x / uViewport.x - 1.0;
    float sy = 1.0 - 2.0 * (uViewport.y - gl_FragCoord.y) / uViewport.y;
    sy *= uTanHalfFov;
    sx *= uTanHalfFov * uAspect;

    vec3 rd = normalize(uForward + uRight * sx + uUp * sy);

    // Ray march (same constants as the CPU reference).
    float t = 0.0;
    bool hit = false;
    vec3 hitPos = vec3(0.0);
    int hitPrim = -1;
    for (int step = 0; step < 128; ++step) {
        vec3 pos = uCamPos + rd * t;
        // Scene min + nearest primitive in one pass (strict < keeps the
        // first-wins tie behavior of sdScene + nearestPrimitive).
        float d = 1e30;
        int best = -1;
        for (int i = 0; i < uCount; ++i) {
            float dc = sdPrim(i, pos);
            if (dc < d) { d = dc; best = i; }
        }
        if (d < 0.001) {
            hit = true;
            hitPos = pos;
            hitPrim = best;
            break;
        }
        t += d;
        if (t > 100.0) break;
    }

    vec3 outRGB;
    if (hit && hitPrim >= 0) {
        // Same shading as the CPU: normal = hitPos - primPos (normalized),
        // lambert against light (0.4, 0.8, 0.5), ambient 0.3.
        vec3 n = hitPos - uPos[hitPrim];
        float nLen = length(n);
        if (nLen < 0.0001) nLen = 1.0;
        n /= nLen;
        vec3 lightDir = normalize(vec3(0.4, 0.8, 0.5));
        float lambert = max(0.0, dot(n, lightDir));
        float shade = 0.3 + (1.0 - 0.3) * lambert;
        uint pc = uColor[hitPrim];
        float cr = float(pc & 0xFFu);
        float cg = float((pc >> 8) & 0xFFu);
        float cb = float((pc >> 16) & 0xFFu);
        outRGB = min(vec3(255.0), vec3(cr, cg, cb) * shade);
    } else {
        // Sky gradient (matches skyColor).
        float skyT = max(0.0, rd.y * 0.5 + 0.5);
        float r = 135.0 + (120.0 - 135.0) * skyT;
        float g = 206.0 + (180.0 - 206.0) * skyT;
        float b = 235.0 + (160.0 - 235.0) * skyT;
        outRGB = vec3(r, g, b);
    }
    fragColor = vec4(outRGB / 255.0, 1.0);
}
)";

static GLuint compileShader(GLenum type, const char* source) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        GLsizei len = 0;
        glGetShaderInfoLog(shader, sizeof(log), &len, log);
        std::fprintf(stderr, "shader compile failed:\n%.*s\n", (int)len, log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

int main(int argc, char* argv[]) {
    const char* outDir = (argc > 1) ? argv[1] : ".";

    printf("==============================================\n");
    printf(" Xgraphics GPU Verification (GLX raster vs CPU)\n");
    printf("==============================================\n");
    printf("Scene: 5 objects | Camera: (%.1f, %.1f, %.1f) | %dx%d\n",
           kCamX, kCamY, kCamZ, kRenderW, kRenderH);
    printf("\n");

    auto scene = makeTestScene();

    // ---- CPU reference ----
    printf("[CPU] Rendering via SDF ray march (reference)...\n");
    std::vector<uint32_t> cpuPixels(kRenderW * kRenderH, 0);
    referenceMarch(cpuPixels.data(), kRenderW, kRenderH,
                   kCamX, kCamY, kCamZ, kCamYaw, kCamPitch, kCamFov, scene);
    uint64_t cpuHash = hashPixels(cpuPixels.data(), kRenderW, kRenderH);
    printf("[CPU] Hash: %s\n", hashToHex(cpuHash).c_str());

    char bmpPath[256];
    snprintf(bmpPath, sizeof(bmpPath), "%s/cpu_reference.bmp", outDir);
    writeBMP(bmpPath, cpuPixels.data(), kRenderW, kRenderH);

    // ---- GPU: platform window + GLX context ----
    printf("[GPU] Creating platform window + GL context...\n");
    xgraphics::XrPlatform* platform = xgraphics::xrPlatformCreate();
    if (!platform) {
        std::fprintf(stderr, "FAIL: xrPlatformCreate returned null\n");
        return 1;
    }
    if (!platform->createWindow(kRenderW, kRenderH, "backend_verify_gl")) {
        std::fprintf(stderr, "FAIL: could not create window (no display? run under xvfb-run)\n");
        delete platform;
        return 1;
    }
    if (!platform->createGLContext()) {
        std::fprintf(stderr, "FAIL: no GL context available (need Xvfb + Mesa software GL)\n");
        platform->destroyWindow();
        delete platform;
        return 1;
    }
    platform->makeGLCurrent();
    printf("[GPU] Platform: %s | GL_RENDERER: %s\n",
           platform->platformName(), (const char*)glGetString(GL_RENDERER));

    // ---- Shader program ----
    GLuint vs = compileShader(GL_VERTEX_SHADER, kVertexShader);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, kFragmentShader);
    if (!vs || !fs) {
        std::fprintf(stderr, "FAIL: shader compilation failed\n");
        platform->destroyGLContext();
        platform->destroyWindow();
        delete platform;
        return 1;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint linked = GL_FALSE;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[2048];
        GLsizei len = 0;
        glGetProgramInfoLog(prog, sizeof(log), &len, log);
        std::fprintf(stderr, "program link failed:\n%.*s\n", (int)len, log);
        return 1;
    }
    glUseProgram(prog);

    // ---- Upload the scene + camera as uniforms ----
    // Camera basis vectors are computed in C++ with the exact same formulas
    // as referenceMarch, so the shader's trig matches bit-for-bit.
    float yawRad   = kCamYaw   * 3.14159265358979323846f / 180.0f;
    float pitchRad = kCamPitch * 3.14159265358979323846f / 180.0f;
    Vec3 forward {
        sinf(yawRad) * cosf(pitchRad),
        sinf(pitchRad),
        cosf(yawRad) * cosf(pitchRad)
    };
    Vec3 right { cosf(yawRad), 0.0f, -sinf(yawRad) };
    Vec3 up {
        right.y * forward.z - right.z * forward.y,
        right.z * forward.x - right.x * forward.z,
        right.x * forward.y - right.y * forward.x
    };
    float upLen = sqrtf(up.x*up.x + up.y*up.y + up.z*up.z);
    if (upLen > 0.0001f) { up.x/=upLen; up.y/=upLen; up.z/=upLen; }
    float aspect = (float)kRenderW / (float)kRenderH;
    float tanHalfFov = tanf(kCamFov * 3.14159265358979323846f / 360.0f);

    auto uni = [&](const char* name) { return glGetUniformLocation(prog, name); };

    glViewport(0, 0, kRenderW, kRenderH);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    glUniform2f(uni("uViewport"), (float)kRenderW, (float)kRenderH);
    glUniform3f(uni("uCamPos"), kCamX, kCamY, kCamZ);
    glUniform3f(uni("uForward"), forward.x, forward.y, forward.z);
    glUniform3f(uni("uRight"), right.x, right.y, right.z);
    glUniform3f(uni("uUp"), up.x, up.y, up.z);
    glUniform1f(uni("uTanHalfFov"), tanHalfFov);
    glUniform1f(uni("uAspect"), aspect);

    GLint count = (GLint)scene.size();
    if (count > 8) count = 8;
    glUniform1i(uni("uCount"), count);
    GLint types[8]; GLint dummyI;
    GLfloat positions[8][3], invSizes[8][3], rotCos[8], rotSin[8];
    GLuint colors[8];
    for (int i = 0; i < 8; ++i) {
        if (i < count) {
            const MarchPrimitive& p = scene[i];
            types[i] = p.sceneType;
            positions[i][0] = p.px; positions[i][1] = p.py; positions[i][2] = p.pz;
            invSizes[i][0] = p.invSx; invSizes[i][1] = p.invSy; invSizes[i][2] = p.invSz;
            rotCos[i] = p.cosRot; rotSin[i] = p.sinRot;
            colors[i] = p.color;
        } else {
            types[i] = 0;
            positions[i][0] = positions[i][1] = positions[i][2] = 0.0f;
            invSizes[i][0] = invSizes[i][1] = invSizes[i][2] = 1.0f;
            rotCos[i] = 1.0f; rotSin[i] = 0.0f;
            colors[i] = 0;
        }
    }
    (void)dummyI;
    glUniform1iv(uni("uType"), 8, types);
    glUniform3fv(uni("uPos"), 8, &positions[0][0]);
    glUniform3fv(uni("uInvSize"), 8, &invSizes[0][0]);
    glUniform1fv(uni("uCosRot"), 8, rotCos);
    glUniform1fv(uni("uSinRot"), 8, rotSin);
    glUniform1uiv(uni("uColor"), 8, colors);

    // ---- Draw + read back ----
    printf("[GPU] Drawing fullscreen-triangle march...\n");
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glFinish();

    std::vector<uint32_t> gpuPixels(kRenderW * kRenderH, 0);
    // GL_RGBA readback: bytes R,G,B,A per pixel → little-endian uint32
    // 0xAABBGGRR — exactly the CPU reference buffer format. (GL_BGRA would
    // produce 0xAARRGGBB and swap red/blue.)
    glReadPixels(0, 0, kRenderW, kRenderH, GL_RGBA, GL_UNSIGNED_BYTE, gpuPixels.data());

    // glReadPixels rows are bottom-up — flip to top-down to match the CPU
    // buffer orientation before hashing/comparing.
    for (int y = 0; y < kRenderH / 2; ++y) {
        uint32_t* rowA = &gpuPixels[(size_t)y * kRenderW];
        uint32_t* rowB = &gpuPixels[(size_t)(kRenderH - 1 - y) * kRenderW];
        for (int x = 0; x < kRenderW; ++x) std::swap(rowA[x], rowB[x]);
    }

    uint64_t gpuHash = hashPixels(gpuPixels.data(), kRenderW, kRenderH);
    printf("[GPU] Hash: %s\n", hashToHex(gpuHash).c_str());

    snprintf(bmpPath, sizeof(bmpPath), "%s/gpu_output.bmp", outDir);
    writeBMP(bmpPath, gpuPixels.data(), kRenderW, kRenderH);

    // ---- Teardown ----
    platform->destroyGLContext();
    platform->destroyWindow();
    delete platform;

    // ---- Compare ----
    printf("\n---- Comparison ----\n");
    printf("CPU hash: %s\n", hashToHex(cpuHash).c_str());
    printf("GPU hash: %s\n", hashToHex(gpuHash).c_str());

    PixelDiff diff = PixelDiff::compare(
        cpuPixels.data(), gpuPixels.data(), kRenderW, kRenderH);
    printf("Similarity: %.2f%% (%d/%d pixels within tolerance)\n",
           diff.similarityPct, diff.totalPixels - diff.diffPixels, diff.totalPixels);
    printf("Max channel delta: R=%d G=%d B=%d\n",
           diff.maxDeltaR, diff.maxDeltaG, diff.maxDeltaB);

    printf("\n---- Verdict ----\n");
    if (cpuHash == gpuHash) {
        printf("PASS: CPU and GPU outputs are bit-identical.\n");
        return 0;
    }
    if (diff.similarityPct >= kSimilarityThreshold) {
        printf("PASS: %.2f%% similarity >= %.1f%% threshold (float-precision drift only).\n",
               diff.similarityPct, kSimilarityThreshold);
        return 0;
    }
    printf("FAIL: %.2f%% similarity < %.1f%% threshold — GPU raster diverged from the CPU reference.\n",
           diff.similarityPct, kSimilarityThreshold);
    return 1;
}
