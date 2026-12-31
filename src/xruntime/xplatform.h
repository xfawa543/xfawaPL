/* xplatform.h -- the runtime's platform abstraction.
 *
 * Windows: kernel32 through the hand-written declarations in xwin.h.
 * Linux:   libc/POSIX (the generated programs link libc via the system cc;
 *          like kernel32 on Windows, libc IS the OS surface there).
 *
 * The engine files (xstdio/xcore/xinput/xtime/xexit) only call the xr_*
 * shims below and stay platform-neutral.
 */
#ifndef XRUNTIME_PLATFORM_H
#define XRUNTIME_PLATFORM_H

#ifdef _WIN32
#include "xwin.h"

typedef HANDLE xr_handle;
#define XR_HANDLE_INVALID ((HANDLE)(long long)-1)

static xr_handle xr_getstd(int which) {
    xr_DWORD w = (which == 0) ? XR_STD_INPUT_HANDLE
               : (which == 1) ? XR_STD_OUTPUT_HANDLE
               : XR_STD_ERROR_HANDLE;
    return GetStdHandle(w);
}

static int xr_isconsole(xr_handle h) {
    xr_DWORD mode = 0;
    return (h && h != XR_HANDLE_INVALID && GetConsoleMode(h, &mode)) ? 1 : 0;
}

static int xr_write(xr_handle h, const void* buf, int len) {
    xr_DWORD written = 0;
    if (!h || h == XR_HANDLE_INVALID || len <= 0) return 0;
    if (!WriteFile(h, buf, (xr_DWORD)len, &written, 0)) return 0;
    return (int)written;
}

static int xr_read(xr_handle h, void* buf, int len) {
    xr_DWORD got = 0;
    if (!h || h == XR_HANDLE_INVALID || len <= 0) return 0;
    if (!ReadFile(h, buf, (xr_DWORD)len, &got, 0) || got == 0) return 0;
    return (int)got;
}

static void* xr_map(unsigned long long size) {
    return VirtualAlloc(0, size, XR_MEM_COMMIT | XR_MEM_RESERVE, XR_PAGE_READWRITE);
}

static void xr_terminate(int code) {
    ExitProcess((unsigned)code);
}

static long long xr_epoch_seconds(void) {
    unsigned long long ft = 0;
    GetSystemTimeAsFileTime(&ft);
    return (long long)((ft - 116444736000000000ULL) / 10000000ULL);
}

static long long xr_perf_us(void) {
    xr_LARGEINTEGER c;
    QueryPerformanceCounter(&c);
    return c.ll;
}

static double xr_perf_us_per_ms(void) {
    xr_LARGEINTEGER f;
    QueryPerformanceFrequency(&f);
    return (double)f.ll / 1000.0;
}

#else /* POSIX/Linux */

#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>

typedef int xr_handle;
#define XR_HANDLE_INVALID (-1)

static xr_handle xr_getstd(int which) {
    return which; /* 0/1/2 are the standard descriptors */
}

static int xr_isconsole(xr_handle h) {
    return isatty(h) ? 1 : 0;
}

static int xr_write(xr_handle h, const void* buf, int len) {
    if (h < 0 || len <= 0) return 0;
    ssize_t r = write(h, buf, (size_t)len);
    return r <= 0 ? 0 : (int)r;
}

static int xr_read(xr_handle h, void* buf, int len) {
    if (h < 0 || len <= 0) return 0;
    ssize_t r = read(h, buf, (size_t)len);
    return r <= 0 ? 0 : (int)r;
}

static void* xr_map(unsigned long long size) {
    void* p = mmap(0, (size_t)size, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return (p == MAP_FAILED) ? 0 : p;
}

static void xr_terminate(int code) {
    /* our own exit already flushed the runtime buffers; skip libc atexit */
    _exit(code);
}

static long long xr_epoch_seconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (long long)ts.tv_sec;
}

static long long xr_perf_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

static double xr_perf_us_per_ms(void) {
    return 1000.0; /* ticks above are microseconds */
}

#endif /* _WIN32 */

#endif /* XRUNTIME_PLATFORM_H */
