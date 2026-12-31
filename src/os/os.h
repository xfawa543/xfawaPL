/* os.h -- the compiler's platform layer (Rust "sys"-style).
 *
 * This directory is the ONLY place in the compiler that touches OS APIs:
 * every other source file sees the plain interface below. (The generated
 * programs have their own, separate layer: src/xruntime/xwin.h.)
 */
#ifndef XFAWA_OS_H
#define XFAWA_OS_H

#include <optional>
#include <string>

namespace os {

/* Full path of the running compiler executable (UTF-8); "" on failure.
 * (Replaces direct GetModuleFileNameA use.) */
std::string exePath();

/* Directory containing the running executable ("" on failure). */
std::string exeDir();

/* Environment variable; nullopt when unset or empty. */
std::optional<std::string> getEnv(const char* name);

/* UTF-16 -> UTF-8 conversion (the reverse of toWide). */
std::string toUtf8(const std::wstring& wide);

/* Switch the console input/output code pages to UTF-8 (no-op where the
 * concept does not exist). For the compiler's own console output. */
void consoleUtf8();

/* UTF-8 -> UTF-16 conversion (CP_UTF8 on Windows); empty input yields
 * empty output. (Replaces direct MultiByteToWideChar use.) */
std::wstring toWide(const std::string& utf8);

/* Create the directory and any missing parents; returns true when the
 * directory exists afterwards. (Replaces the CreateDirectoryW /
 * mkdir branching that used to live in main.cpp.) */
bool ensureDirectory(const std::string& utf8Path);

/* Dynamic-library helpers for compiler-side queries (e.g. asking
 * xraphics.dll for its version at -v time; the generated programs handle
 * xraphics.dll through their own import table instead). */
void* loadLibrary(const std::string& pathUtf8);   /* nullptr when unavailable */
void* librarySymbol(void* lib, const char* name); /* nullptr when absent */
void  freeLibrary(void* lib);

} // namespace os

#endif /* XFAWA_OS_H */
