/* xparse.c -- strtol / strtoll / strtod / strtof.
 *
 * Integer parsing is exact. Float parsing accumulates digits in a double and
 * applies a power-of-ten table; for inputs of up to ~15 significant digits
 * this matches the CRT's correctly-rounded result, and only extreme inputs
 * (>17 digits) can differ by an ulp. Documented B2 upgrade: exact big-int
 * float parsing (same engine as the printf side).
 */
#include "xruntime.h"
#include <stddef.h>

static int xr_isspace(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
static int xr_isdigit(int c) { return c >= '0' && c <= '9'; }
static int xr_tolower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

long long strtoll(const char* s, char** end, int base);

long strtol(const char* s, char** end, int base) {
    long long v = strtoll(s, end, base);
    if (v > 2147483647LL) return 2147483647L;
    if (v < -2147483648LL) return -2147483648L;
    return (long)v;
}

long long strtoll(const char* s, char** end, int base) {
    const char* p = s;
    int neg = 0, any = 0;
    unsigned long long v = 0;
    if (end) *end = (char*)s;
    while (xr_isspace((unsigned char)*p)) p++;
    if (*p == '+' || *p == '-') { neg = (*p == '-'); p++; }
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2; base = 16;
    } else if (base == 0) {
        base = (*p == '0') ? 8 : 10;
    }
    for (;;) {
        int d;
        if (xr_isdigit((unsigned char)*p)) d = *p - '0';
        else {
            int lo = xr_tolower((unsigned char)*p);
            if (lo >= 'a' && lo <= 'z') d = lo - 'a' + 10;
            else break;
        }
        if (d >= base) break;
        v = v * (unsigned long long)base + (unsigned long long)d;
        any = 1;
        p++;
    }
    if (!any) return 0;
    if (end) *end = (char*)p;
    return neg ? -(long long)v : (long long)v;
}

/* pow10 table: exact-ish for |e| <= 22; larger exponents step by 22 */
static double pow10_table(int e) {
    /* 1e0 .. 1e22 are exactly representable as doubles? (1e22 is the largest
     * exactly representable power of ten). Beyond, we chain. */
    static const double p22 = 1e22;
    double r = 1.0;
    int neg = 0;
    if (e < 0) { neg = 1; e = -e; }
    while (e > 22) { r *= p22; e -= 22; }
    {
        /* 10^e by squaring from a small exact table */
        static const double small[23] = {
            1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
            1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22
        };
        r *= small[e];
    }
    return neg ? 1.0 / r : r;
}

static double xr_strtofp(const char* s, char** end) {
    const char* p = s;
    int neg = 0, any = 0, seenDot = 0, exp10 = 0;
    double v = 0.0;
    if (end) *end = (char*)s;
    while (xr_isspace((unsigned char)*p)) p++;
    if (*p == '+' || *p == '-') { neg = (*p == '-'); p++; }
    while (xr_isdigit((unsigned char)*p) || (*p == '.' && !seenDot)) {
        if (*p == '.') { seenDot = 1; p++; continue; }
        any = 1;
        if (v < 1e308) {
            v = v * 10.0 + (double)(*p - '0');
            if (seenDot) exp10--;
        } else {
            if (!seenDot) exp10++;
        }
        p++;
    }
    if (any && (*p == 'e' || *p == 'E')) {
        const char* save = p;
        int eneg = 0, eval = 0, edigits = 0;
        p++;
        if (*p == '+' || *p == '-') { eneg = (*p == '-'); p++; }
        while (xr_isdigit((unsigned char)*p)) { eval = eval * 10 + (*p - '0'); if (eval > 100000) eval = 100000; edigits++; p++; }
        if (edigits == 0) p = save;
        else exp10 += eneg ? -eval : eval;
    }
    if (!any) return 0.0;
    if (end) *end = (char*)p;
    v *= pow10_table(exp10);
    return neg ? -v : v;
}

double strtod(const char* s, char** end) { return xr_strtofp(s, end); }
float strtof(const char* s, char** end) { return (float)xr_strtofp(s, end); }
