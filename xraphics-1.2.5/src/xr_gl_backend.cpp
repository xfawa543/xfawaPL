// xr_gl_backend.cpp - OpenGL texture upload display backend
// Replace this entire file to swap display backend.
// Links: opengl32.lib (Windows system DLL, not third-party)

#include "xr_gl_backend.h"

// Forward declarations for head‑less fallback (defined in xfawa_winrt.cpp)
extern bool g_windowless;
extern HDC g_hdc;
extern HGLRC g_hglrc;

#include <gl/GL.h>

#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT 0x80E1
#endif

// ---- Internal state ----
static HGLRC s_glContext = nullptr;
static HDC   s_glDC     = nullptr;
static GLuint s_glTexture = 0;
static int   s_texW = 0, s_texH = 0;
static bool  s_initialized = false;

int xr_gl_init(HWND window) {
    if (s_initialized) return 1;

    if (window) {
        s_glDC = GetDC(window);
    } else if (g_windowless) {
        // Head‑less mode: use the dummy DC created in xfawa_winrt.cpp.
        s_glDC = g_hdc;
    } else {
        // Fallback: try generic screen DC.
        s_glDC = GetDC(nullptr);
    }
    if (!s_glDC) return 0;

    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize        = sizeof(pfd);
    pfd.nVersion     = 1;
    pfd.dwFlags      = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL;
    pfd.iPixelType   = PFD_TYPE_RGBA;
    pfd.cColorBits   = 32;
    pfd.cDepthBits   = 0;
    pfd.iLayerType   = PFD_MAIN_PLANE;

    int pf = ChoosePixelFormat(s_glDC, &pfd);
    if (!pf || !SetPixelFormat(s_glDC, pf, &pfd)) {
        ReleaseDC(window, s_glDC);
        s_glDC = nullptr;
        return 0;
    }

    s_glContext = wglCreateContext(s_glDC);
    if (!s_glContext) {
        ReleaseDC(window, s_glDC);
        s_glDC = nullptr;
        return 0;
    }

    wglMakeCurrent(s_glDC, s_glContext);
    s_initialized = true;
    return 1;
}

int xr_gl_paint(HDC dc, HWND window, const uint32_t* pixels, int x, int y, int width, int height) {
    if (!s_initialized || !s_glContext || !pixels) return 0;

    wglMakeCurrent(s_glDC, s_glContext);

    // Create or recreate texture if size changed
    if (s_texW != width || s_texH != height) {
        if (s_glTexture) glDeleteTextures(1, &s_glTexture);
        glGenTextures(1, &s_glTexture);
        glBindTexture(GL_TEXTURE_2D, s_glTexture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0,
                     GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels);
        s_texW = width;
        s_texH = height;
    } else {
        glBindTexture(GL_TEXTURE_2D, s_glTexture);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height,
                        GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels);
    }

    // Choose viewport size: real window or head‑less fallback.
    int winW, winH;
    if (window) {
        RECT cr;
        GetClientRect(window, &cr);
        winW = cr.right - cr.left;
        winH = cr.bottom - cr.top;
    } else {
        // Head‑less: use texture dimensions.
        winW = width;
        winH = height;
    }

    glViewport(0, 0, winW, winH);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, winW, winH, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, s_glTexture);

    // Draw textured quad covering the area
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f((float)x,             (float)y);
    glTexCoord2f(1, 0); glVertex2f((float)(x + width),   (float)y);
    glTexCoord2f(1, 1); glVertex2f((float)(x + width),   (float)(y + height));
    glTexCoord2f(0, 1); glVertex2f((float)x,             (float)(y + height));
    glEnd();

    glDisable(GL_TEXTURE_2D);
    // In head‑less mode there is no swap chain – just flush.
    if (window) {
        SwapBuffers(s_glDC);
    } else {
        glFlush();
    }
    return 1;
}

void xr_gl_cleanup(HWND window) {
    if (s_glContext) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(s_glContext);
        s_glContext = nullptr;
    }
    if (s_glDC) {
        if (window) {
            ReleaseDC(window, s_glDC);
        } else {
            // Head‑less: release the dummy DC obtained from GetDC(nullptr).
            ReleaseDC(nullptr, s_glDC);
        }
        s_glDC = nullptr;
    }
    if (s_glTexture) {
        glDeleteTextures(1, &s_glTexture);
        s_glTexture = 0;
    }
    s_texW = s_texH = 0;
    s_initialized = false;
}
