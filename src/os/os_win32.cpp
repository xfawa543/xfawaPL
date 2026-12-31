/* os_win32.cpp -- the Win32 implementation of the compiler's platform layer.
 * This file (plus src/xruntime/xwin.h for the generated-program side) is the
 * only OS-API surface in the repository. Compiled on Windows only; the POSIX
 * counterpart lives in os_posix.cpp.
 */
#include "os.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdlib>
#include <filesystem>

namespace os {

std::string exePath() {
    char buffer[4096];
    DWORD length = GetModuleFileNameA(nullptr, buffer, (DWORD)sizeof(buffer));
    if (length == 0 || length >= sizeof(buffer)) {
        return "";
    }
    return std::string(buffer, length);
}

std::string exeDir() {
    std::string exe = exePath();
    if (exe.empty()) return "";
    return std::filesystem::path(exe).parent_path().string();
}

std::optional<std::string> getEnv(const char* name) {
    const char* value = std::getenv(name);
    if (!value || *value == '\0') return std::nullopt;
    return std::string(value);
}

std::wstring toWide(const std::string& utf8) {
    if (utf8.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring wide(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &wide[0], n);
    if (!wide.empty() && wide.back() == L'\0') wide.pop_back();
    return wide;
}

std::string toUtf8(const std::wstring& wide) {
    if (wide.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, &out[0], n, nullptr, nullptr);
    if (!out.empty() && out.back() == '\0') out.pop_back();
    return out;
}

void consoleUtf8() {
    SetConsoleOutputCP(65001);
    SetConsoleCP(65001);
}

bool ensureDirectory(const std::string& utf8Path) {
    std::wstring dir = toWide(utf8Path);
    if (dir.empty()) return false;
    /* create every path component on the way down, like the CRT-free
     * equivalent of "mkdir -p" */
    std::wstring::size_type pos = 0;
    while ((pos = dir.find(L'\\', pos + 1)) != std::wstring::npos) {
        std::wstring subdir = dir.substr(0, pos);
        if (!subdir.empty() && subdir != L":") {
            CreateDirectoryW(subdir.c_str(), nullptr);
        }
    }
    return CreateDirectoryW(dir.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

void* loadLibrary(const std::string& pathUtf8) {
    std::wstring wide = toWide(pathUtf8);
    if (wide.empty()) return nullptr;
    return (void*)LoadLibraryW(wide.c_str());
}

void* librarySymbol(void* lib, const char* name) {
    return lib ? (void*)GetProcAddress((HMODULE)lib, name) : nullptr;
}

void freeLibrary(void* lib) {
    if (lib) FreeLibrary((HMODULE)lib);
}

} // namespace os
