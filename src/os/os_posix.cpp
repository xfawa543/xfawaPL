/* os_posix.cpp -- the POSIX/Linux implementation of the compiler's platform
 * layer. Selected by CMake on non-Windows builds; os_win32.cpp is the
 * Windows counterpart. (The generated-program runtime keeps its own
 * separate platform surface in src/xruntime/.)
 */
#include "os.h"

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <unistd.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <sys/types.h>

namespace os {

std::string exePath() {
    /* Linux: /proc/self/exe is a symlink to the running binary */
    char buffer[4096];
    ssize_t n = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (n <= 0) return "";
    buffer[n] = '\0';
    return std::string(buffer, (size_t)n);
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

/* Linux paths are UTF-8 natively; "wide" is a Windows concept, so these two
 * stay byte-transparent. */
std::wstring toWide(const std::string& utf8) {
    return std::wstring(utf8.begin(), utf8.end());
}

std::string toUtf8(const std::wstring& wide) {
    return std::string(wide.begin(), wide.end());
}

void consoleUtf8() {
    /* terminals are UTF-8 by convention on Linux: no-op */
}

bool ensureDirectory(const std::string& path) {
    if (path.empty()) return false;
    /* mkdir -p: walk the components, ignore EEXIST along the way */
    std::string partial;
    for (size_t i = 0; i <= path.size(); i++) {
        if (i == path.size() || path[i] == '/') {
            if (!partial.empty()) {
                if (mkdir(partial.c_str(), 0755) != 0 && errno != EEXIST) {
                    /* the next full-path mkdir reports the real failure */
                }
            }
            partial += '/';
        } else {
            partial += path[i];
        }
    }
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

void* loadLibrary(const std::string& pathUtf8) {
    /* dlopen lives in libc since glibc 2.34; older systems need -ldl
     * (CMake links ${CMAKE_DL_LIBS}). */
    return dlopen(pathUtf8.c_str(), RTLD_NOW | RTLD_LOCAL);
}

void* librarySymbol(void* lib, const char* name) {
    return lib ? dlsym(lib, name) : nullptr;
}

void freeLibrary(void* lib) {
    if (lib) dlclose(lib);
}

} // namespace os
