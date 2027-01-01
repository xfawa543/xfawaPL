/* xcore.c -- heap, string helpers, integer abs. No CRT references. */
#include "xruntime.h"

/* ---------------------------------------------------------------- heap --
 * Generated code never calls free (verified against the codegen surface),
 * so a simple committing bump allocator over VirtualAlloc matches the old
 * CRT's observable behavior (allocations live for the process lifetime).
 */
static unsigned char* heapCur = 0;
static unsigned char* heapEnd = 0;

void* xr_heap_alloc(unsigned long long size) {
    if (size == 0) size = 1;
    size = (size + 15ULL) & ~15ULL;
    if (heapCur + size > heapEnd) {
        unsigned long long chunk = size + 0x10000ULL; /* 64 KiB */
        chunk = (chunk + 0xFFFFULL) & ~0xFFFFULL;
        heapCur = (unsigned char*)xr_map(chunk);
        if (!heapCur) return 0;
        heapEnd = heapCur + chunk;
    }
    {
        void* p = heapCur;
        heapCur += size;
        return p;
    }
}

void* malloc(unsigned long long size) { return xr_heap_alloc(size); }
void* calloc(unsigned long long n, unsigned long long size) {
    unsigned char* p = (unsigned char*)xr_heap_alloc(n * size);
    if (p) {
        unsigned long long i, total = n * size;
        for (i = 0; i < total; i++) p[i] = 0;
    }
    return p;
}
void free(void* p) { (void)p; /* bump allocator: no-op (parity with generated code, which never frees) */ }

/* ------------------------------------------------------------ string -- */
unsigned long long strlen(const char* s) {
    const char* p = s;
    while (*p) p++;
    return (unsigned long long)(p - s);
}

int strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

char* strcpy(char* dst, const char* src) {
    char* d = dst;
    while ((*d++ = *src++) != 0) { }
    return dst;
}

char* strcat(char* dst, const char* src) {
    char* d = dst;
    while (*d) d++;
    while ((*d++ = *src++) != 0) { }
    return dst;
}

void* memcpy(void* dst, const void* src, unsigned long long n) {
    unsigned char* d = (unsigned char*)dst;
    const unsigned char* s = (const unsigned char*)src;
    while (n--) *d++ = *s++;
    return dst;
}

void* memmove(void* dst, const void* src, unsigned long long n) {
    unsigned char* d = (unsigned char*)dst;
    const unsigned char* s = (const unsigned char*)src;
    if (d < s) { while (n--) *d++ = *s++; }
    else { d += n; s += n; while (n--) *--d = *--s; }
    return dst;
}

void* memset(void* dst, int c, unsigned long long n) {
    unsigned char* d = (unsigned char*)dst;
    while (n--) *d++ = (unsigned char)c;
    return dst;
}

/* -------------------------------------------------------------- misc -- */
int abs(int v) { return v < 0 ? -v : v; }

/* MSVC emits a reference to _fltused from objects using floating point; the
 * runtime owns the definition (the static CRT used to provide it). */
unsigned int _fltused = 0x9876;


/* ---------------------------------------------------------------- qsort --
 * C-standard qsort over an array of nmemb elements of size bytes each,
 * ordered by the caller's comparator (libc contract: <0 / 0 / >0).
 * Provided by the freestanding runtime so #ffi declarations of qsort link
 * on every platform without a real libc (Windows generated programs are
 * CRT-less by design). Insertion sort: small, deterministic, no helpers.
 */
void qsort(void* base, unsigned long long nmemb, unsigned long long size,
           int (*compar)(const void*, const void*)) {
    unsigned char* bytes = (unsigned char*)base;
    unsigned long long i;
    if (!base || size == 0) return;
    for (i = 1; i < nmemb; i++) {
        unsigned long long j = i;
        while (j > 0 &&
               compar(bytes + (j - 1) * size, bytes + j * size) > 0) {
            unsigned long long b;
            for (b = 0; b < size; b++) {
                unsigned char tmp = bytes[(j - 1) * size + b];
                bytes[(j - 1) * size + b] = bytes[j * size + b];
                bytes[j * size + b] = tmp;
            }
            j--;
        }
    }
}
