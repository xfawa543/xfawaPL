/* xruntime.h -- xfawaPL freestanding runtime, shared internals.
 *
 * Route B: this little library provides every CRT-facing symbol that the
 * compiler's generated code declares (printf family, malloc, string helpers,
 * strtod/strtol, math, time, exit...) WITHOUT depending on the Microsoft CRT.
 * Platform specifics go through xplatform.h (xwin.h declarations on Windows,
 * libc/POSIX on Linux); the engine files stay platform-neutral.
 */
#ifndef XRUNTIME_H
#define XRUNTIME_H

#include "xplatform.h"

typedef unsigned int      xr_u32;
typedef unsigned long long xr_u64;
typedef long long         xr_i64;

/* ---- stdio (our own FILE: an OS handle/fd + buffering) ---- */
typedef struct xr_FILE {
    xr_handle       handle;     /* kernel32 handle / POSIX fd */
    int             inited;
    int             isConsole;
    int             isOutput;
    /* write buffer (stdout when redirected; stderr is unbuffered) */
    unsigned char   wbuf[4096];
    int             wlen;
    /* read buffer (stdin) */
    unsigned char   rbuf[4096];
    int             rlen;
    int             rpos;
    int             eof;
} xr_FILE;

extern xr_FILE* xr_stdin_p;
extern xr_FILE* xr_stdout_p;
extern xr_FILE* xr_stderr_p;

xr_FILE* xr_iob_func(int index);    /* backs __acrt_iob_func */

/* internal write of a formatted chunk */
void xr_out_write(xr_FILE* f, const char* data, int len);
void xr_out_flush(xr_FILE* f);

/* ---- heap ---- */
void* xr_heap_alloc(unsigned long long size);

#endif /* XRUNTIME_H */
