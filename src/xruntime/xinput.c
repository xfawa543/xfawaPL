/* xinput.c -- stdin reads (fgets). Console handles work in line mode, so a
 * read returns one cooked line; redirected stdin is buffered here.
 */
#include "xruntime.h"
#include <stddef.h>

static int stdin_fill(xr_FILE* f) {
    if (f->eof) return 0;
    if (!f->inited) {
        f->handle = xr_getstd(0);
        f->isOutput = 0;
        f->isConsole = xr_isconsole(f->handle);
        f->inited = 1;
    }
    {
        int got = xr_read(f->handle, f->rbuf, (int)sizeof(f->rbuf));
        if (got <= 0) {
            f->eof = 1;
            return 0;
        }
        f->rlen = got;
        f->rpos = 0;
        return 1;
    }
}

/* Mirrors CRT fgets in text mode: keeps the '\n', translates nothing else,
 * NUL-terminates, returns 0 at EOF with nothing read. */
char* fgets(char* dst, int size, xr_FILE* f) {
    int n = 0;
    if (!f || size <= 0) return 0;
    if (f == (xr_FILE*)0) return 0;
    for (;;) {
        if (f->rpos >= f->rlen) {
            if (!stdin_fill(f)) {
                if (n == 0) return 0;
                break;
            }
        }
        while (f->rpos < f->rlen && n < size - 1) {
            char c = (char)f->rbuf[f->rpos++];
            if (c == '\r') {
                /* swallow CR; the following LF (if any) is kept as the newline */
                if (f->rpos >= f->rlen) {
                    if (!stdin_fill(f)) { dst[n] = 0; return dst; }
                    f->rpos--; /* re-examine first byte of the new chunk */
                    continue;
                }
                continue;
            }
            dst[n++] = c;
            if (c == '\n') { dst[n] = 0; return dst; }
        }
        if (n >= size - 1) break;
    }
    dst[n] = 0;
    return dst;
}
