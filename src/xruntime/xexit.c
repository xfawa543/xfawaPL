/* xexit.c -- exit / abort / errno. The runtime owns the exit path: flush the
 * stdio buffers, then ExitProcess (xraw_entry also flushes on plain return).
 */
#include "xruntime.h"
#include <stddef.h>

void exit(int code) {
    xr_out_flush(xr_stdout_p);
    xr_out_flush(xr_stderr_p);
    xr_terminate(code);
}

void abort(void) {
    xr_out_write(xr_stderr_p, "abort\n", 6);
    xr_out_flush(xr_stderr_p);
    xr_terminate(3);
}

static int xr_errno_val = 0;

int* _errno(void) {
    return &xr_errno_val;
}
