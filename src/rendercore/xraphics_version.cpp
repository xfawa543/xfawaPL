/* xraphics_version.cpp -- DLL version query.
 *
 * The compiler's -v output asks the DLL for its version dynamically
 * (LoadLibrary + GetProcAddress from main.cpp via the os layer), so this
 * function must stay exported in src/rendercore/xraphics.def.
 *
 * Xraphics uses its own generation.release scheme (16.5 = generation 16,
 * release 5); it is independent of COMPILER_VERSION.
 */
extern "C" const char* xraphics_version(void) {
    return "1.3pre";
}
