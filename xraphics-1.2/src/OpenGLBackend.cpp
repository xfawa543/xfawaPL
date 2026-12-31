// OpenGLBackend.cpp - OpenGL texture display backend implementation

#include "OpenGLBackend.h"
#include <cstdio>
#include <cstring>

#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT 0x80E1
#endif

bool OpenGLBackend::Init(HWND hwnd, const RenderConfig& config) {
    if (initialized_) return true;
    hwnd_ = hwnd;
    config_ = config;

    hdc_ = GetDC(hwnd_);
    if (!hdc_) return false;

    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize        = sizeof(pfd);
    pfd.nVersion     = 1;
    pfd.dwFlags      = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType   = PFD_TYPE_RGBA;
    pfd.cColorBits   = 32;
    pfd.cDepthBits   = 0;
    pfd.iLayerType   = PFD_MAIN_PLANE;

    int pf = ChoosePixelFormat(hdc_, &pfd);
    if (!pf || !SetPixelFormat(hdc_, pf, &pfd)) {
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
        return false;
    }

    hglrc_ = wglCreateContext(hdc_);
    if (!hglrc_) {
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
        return false;
    }

    wglMakeCurrent(hdc_, hglrc_);
    // Create timer query if not already created
    if (timerQuery_ == 0) glGenQueries(1, &timerQuery_);
    lastGpuMs_ = 0.0;
    initialized_ = true;
    return true;
}

void OpenGLBackend::Shutdown() {
    DestroyTexture();
    if (hglrc_) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(hglrc_);
        hglrc_ = nullptr;
    }
    if (hdc_ && hwnd_) {
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
    }
    // Delete timer query if created
    if (timerQuery_ != 0) {
        glDeleteQueries(1, &timerQuery_);
        timerQuery_ = 0;
    }
    initialized_ = false;
}

void OpenGLBackend::BeginFrame() {
    perf_.reset();
}

void OpenGLBackend::Render(const RenderView& view, const std::vector<RenderObject>& objects) {
    (void)view; (void)objects;
    // Display-only backend: no compute
}

void OpenGLBackend::EndFrame() {}

void OpenGLBackend::Present(HDC hdc, int destX, int destY, int destW, int destH) {
    (void)hdc; (void)destX; (void)destY; (void)destW; (void)destH;
    if (!initialized_ || !hglrc_ || !pixels_ || srcW_ <= 0 || srcH_ <= 0) return;
    wglMakeCurrent(hdc_, hglrc_);

    // Begin GPU timer query for the whole backend work (upload + draw + swap)
    if (timerQuery_ != 0) glBeginQuery(GL_TIME_ELAPSED, timerQuery_);

    // Upload texture
    if (texW_ != srcW_ || texH_ != srcH_) {
        DestroyTexture();
        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, srcW_, srcH_, 0,
                     GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels_);
        texW_ = srcW_;
        texH_ = srcH_;
    } else {
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, srcW_, srcH_,
                        GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels_);
    }

    // Viewport matching the window client area
    glViewport(0, 0, destW, destH);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, destW, destH, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture_);

    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(0, 0);
    glTexCoord2f(1, 0); glVertex2f((float)destW, 0);
    glTexCoord2f(1, 1); glVertex2f((float)destW, (float)destH);
    glTexCoord2f(0, 1); glVertex2f(0, (float)destH);
    glEnd();

    glDisable(GL_TEXTURE_2D);
    glFlush();

    SwapBuffers(hdc_);

    // End GPU timer query and retrieve elapsed time (in nanoseconds)
    if (timerQuery_ != 0) {
        glEndQuery(GL_TIME_ELAPSED);
        GLuint64 elapsed = 0;
        glGetQueryObjectui64v(timerQuery_, GL_QUERY_RESULT, &elapsed);
        lastGpuMs_ = static_cast<double>(elapsed) / 1e6; // convert ns to ms
    }
}

void OpenGLBackend::OnResize(int width, int height) {
    (void)width; (void)height;
}

BackendMemory OpenGLBackend::GetMemoryUsage() const {
    BackendMemory mem;
    if (texture_) {
        mem.textureBytes = texW_ * texH_ * 4;
        mem.totalBytes = mem.textureBytes;
    }
    return mem;
}

BackendPerf OpenGLBackend::GetPerformanceInfo() const {
    return perf_;
}

void OpenGLBackend::CreateTexture() {
    if (!texture_ && texW_ > 0 && texH_ > 0) {
        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, texW_, texH_, 0,
                     GL_BGRA_EXT, GL_UNSIGNED_BYTE, nullptr);
    }
}

void OpenGLBackend::DestroyTexture() {
    if (texture_) {
        glDeleteTextures(1, &texture_);
        texture_ = 0;
    }
    texW_ = texH_ = 0;
}
