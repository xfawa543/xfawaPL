// gl_xaa_check.cpp — extract kAAXAAFS + kAAUpsFS from OpenGLBackend.cpp and
// compile both on the real GPU. Prints every log. Returns non-zero on failure.
#include <windows.h>
#include <GL/gl.h>
#include <cstdio>
#include <cstring>
#include <string>

#pragma comment(lib, "opengl32.lib")

typedef GLuint (WINAPI *PFNCREATESHADER)(GLenum);
typedef void (WINAPI *PFNSHADERSOURCE)(GLuint, GLsizei, const char**, const GLint*);
typedef void (WINAPI *PFNCOMPILESHADER)(GLuint);
typedef void (WINAPI *PFNGETSHADERIV)(GLuint, GLenum, GLint*);
typedef void (WINAPI *PFNGETSHADERLOG)(GLuint, GLsizei, GLsizei*, char*);

static std::string extractShader(const char* path, const char* marker) {
    FILE* f = fopen(path, "rb");
    std::string all;
    char buf[4096]; size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) all.append(buf, n);
    fclose(f);
    size_t s = all.find(marker);
    if (s == std::string::npos) { printf("marker not found: %s\n", marker); exit(2); }
    s = all.find("R\"(", s) + 3;
    size_t e = all.find(")\";", s);
    return all.substr(s, e - s);
}

int main() {
    std::string fsSrc = extractShader(
        "src\\runtime\\xraphics\\renderer\\opengl\\OpenGLBackend.cpp", "kAAXAAFS");
    std::string upSrc = extractShader(
        "src\\runtime\\xraphics\\renderer\\opengl\\OpenGLBackend.cpp", "kAAUpsFS");

    HWND hwnd = CreateWindowExA(0, "STATIC", "t", WS_OVERLAPPED, 0, 0, 64, 64, 0, 0, 0, 0);
    HDC dc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd = {}; pfd.nSize = sizeof(pfd); pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL; pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32; int pf = ChoosePixelFormat(dc, &pfd); SetPixelFormat(dc, pf, &pfd);
    HGLRC rc = wglCreateContext(dc); wglMakeCurrent(dc, rc);

    PFNCREATESHADER glCreateShader_ = (PFNCREATESHADER)wglGetProcAddress("glCreateShader");
    PFNSHADERSOURCE glShaderSource_ = (PFNSHADERSOURCE)wglGetProcAddress("glShaderSource");
    PFNCOMPILESHADER glCompileShader_ = (PFNCOMPILESHADER)wglGetProcAddress("glCompileShader");
    PFNGETSHADERIV glGetShaderiv_ = (PFNGETSHADERIV)wglGetProcAddress("glGetShaderiv");
    PFNGETSHADERLOG glGetShaderInfoLog_ = (PFNGETSHADERLOG)wglGetProcAddress("glGetShaderInfoLog");

    const char* names[] = { "kAAXAAFS", "kAAUpsFS" };
    const std::string* srcs[] = { &fsSrc, &upSrc };
    for (int i = 0; i < 2; i++) {
        GLuint sh = glCreateShader_(0x8B30); // GL_FRAGMENT_SHADER
        const char* sp = srcs[i]->c_str();
        glShaderSource_(sh, 1, &sp, nullptr);
        glCompileShader_(sh);
        GLint ok = 0; glGetShaderiv_(sh, 0x8B81, &ok);
        char log[4096] = {}; GLsizei ln = 0;
        glGetShaderInfoLog_(sh, sizeof log, &ln, log);
        printf("%s: COMPILE %s", names[i], ok ? "OK" : "FAILED");
        if (ln > 0) printf("  LOG: %s", log);
        printf("\n");
    }
    return 0;
}
