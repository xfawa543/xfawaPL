/* xstdio.c -- printf family with an exact big-integer decimal engine.
 *
 * The generated code only ever formats %d / %lld / %s / %f / %g (plus the
 * %02x... color parser is compiler-side C++). %f/%e/%g are rendered from the
 * EXACT decimal expansion of the binary double (binary fractions have finite
 * decimal expansions), rounded half-to-even -- the same IEEE-style semantics
 * the compiler fixed in route A, now computed by us instead of ucrtbase.
 */
#include "xruntime.h"
#include <stdarg.h>
#include <stddef.h>

/* ------------------------------------------------------------ stdout -- */
static xr_FILE xr_stdin_s  = { 0, 0, 0, 0, {0}, 0, {0}, 0, 0, 0 };
static xr_FILE xr_stdout_s = { 0, 0, 0, 1, {0}, 0, {0}, 0, 0, 0 };
static xr_FILE xr_stderr_s = { 0, 0, 0, 1, {0}, 0, {0}, 0, 0, 0 };
xr_FILE* xr_stdin_p  = &xr_stdin_s;
xr_FILE* xr_stdout_p = &xr_stdout_s;
xr_FILE* xr_stderr_p = &xr_stderr_s;

static void xr_file_init(xr_FILE* f, int which, int isOutput) {
    if (f->inited) return;
    f->handle = xr_getstd(which);
    f->isOutput = isOutput;
    f->isConsole = xr_isconsole(f->handle);
    f->inited = 1;
}

xr_FILE* xr_iob_func(int index) {
    if (index == 0) { xr_file_init(&xr_stdin_s, 0, 0); return &xr_stdin_s; }
    if (index == 1) { xr_file_init(&xr_stdout_s, 1, 1); return &xr_stdout_s; }
    xr_file_init(&xr_stderr_s, 2, 1);
    return &xr_stderr_s;
}

/* The generated code calls __acrt_iob_func (the UCRT-era name for the
 * stdin/stdout/stderr accessor); keep it as a thin alias. */
void* __acrt_iob_func(int index) {
    return (void*)xr_iob_func(index);
}

static void xr_raw_write(xr_FILE* f, const unsigned char* data, int len) {
    if (len <= 0) return;
    xr_write(f->handle, data, len);
}

void xr_out_flush(xr_FILE* f) {
    if (f->isOutput && f->wlen > 0) {
        xr_raw_write(f, f->wbuf, f->wlen);
        f->wlen = 0;
    }
}

void xr_out_write(xr_FILE* f, const char* data, int len) {
    if (!f->isOutput) return;
    xr_file_init(f, f == xr_stdout_p ? 1 : 2, 1);
    if (f->isConsole || f == xr_stderr_p) {
        /* console (or stderr): write through, like the CRT's console mode */
        xr_raw_write(f, (const unsigned char*)data, len);
        return;
    }
    /* redirected: buffer, flushed by fflush / exit */
    while (len > 0) {
        int space = (int)sizeof(f->wbuf) - f->wlen;
        int take = len < space ? len : space;
        if (take <= 0) { xr_out_flush(f); continue; }
        {
            int i;
            for (i = 0; i < take; i++) f->wbuf[f->wlen + i] = (unsigned char)data[i];
        }
        f->wlen += take;
        data += take;
        len -= take;
        if (f->wlen == (int)sizeof(f->wbuf)) xr_out_flush(f);
    }
}

int fflush(xr_FILE* f) {
    if (!f) { xr_out_flush(&xr_stdout_s); return 0; }
    xr_out_flush(f);
    return 0;
}

int setvbuf(xr_FILE* f, char* buf, int mode, unsigned long long size) {
    (void)f; (void)buf; (void)mode; (void)size;
    return 0; /* buffering policy is fixed; generated code never relies on it */
}

/* ---------------------------------------------------------- bigint ---- */
/* Little-endian u32 limbs; enough range for the exact expansion of any
 * double (<= ~760 decimal digits ~ 24 u32 limbs) plus headroom. */
#define BIG_LIMBS 96

typedef struct {
    xr_u32 limb[BIG_LIMBS];
    int    len;   /* significant limbs (0 == value 0) */
} xr_big;

static void big_set_u64(xr_big* a, xr_u64 v) {
    int i;
    for (i = 0; i < BIG_LIMBS; i++) a->limb[i] = 0;
    a->limb[0] = (xr_u32)(v & 0xFFFFFFFFULL);
    a->limb[1] = (xr_u32)(v >> 32);
    a->len = a->limb[1] ? 2 : (a->limb[0] ? 1 : 0);
}

static void big_mul_u32(xr_big* a, xr_u32 k) {
    int i;
    xr_u64 carry = 0;
    for (i = 0; i < a->len; i++) {
        xr_u64 cur = (xr_u64)a->limb[i] * k + carry;
        a->limb[i] = (xr_u32)(cur & 0xFFFFFFFFULL);
        carry = cur >> 32;
    }
    while (carry && a->len < BIG_LIMBS) {
        a->limb[a->len++] = (xr_u32)(carry & 0xFFFFFFFFULL);
        carry >>= 32;
    }
}

static void big_shl_bits(xr_big* a, int bits) {
    int words = bits >> 5, shift = bits & 31, i;
    if (a->len == 0 || (bits == 0)) { if (a->len == 0) return; }
    if (shift == 0) {
        for (i = a->len - 1; i >= 0; i--) {
            int t = i + words;
            if (t < BIG_LIMBS) a->limb[t] = a->limb[i];
            a->limb[i] = 0;
        }
        a->len += words;
        if (a->len > BIG_LIMBS) a->len = BIG_LIMBS;
        while (a->len > 0 && a->limb[a->len - 1] == 0) a->len--;
        return;
    }
    for (i = a->len - 1; i >= 0; i--) {
        xr_u64 cur = ((xr_u64)a->limb[i] << shift);
        int t = i + words;
        if (t < BIG_LIMBS) a->limb[t] |= (xr_u32)((cur >> 32) & 0xFFFFFFFFULL);
        if (t + 1 < BIG_LIMBS) a->limb[t + 1] |= (xr_u32)(cur & 0xFFFFFFFFULL);
        a->limb[i] = 0;
    }
    a->len += words + 1;
    if (a->len > BIG_LIMBS) a->len = BIG_LIMBS;
    while (a->len > 0 && a->limb[a->len - 1] == 0) a->len--;
}

/* decimal string of the bigint (no leading zeros; "0" when zero) */
static int big_to_decimal(const xr_big* a, char* out) {
    xr_u32 tmp[BIG_LIMBS];
    int len = a->len, pos = 0, i;
    if (len == 0) { out[0] = '0'; out[1] = 0; return 1; }
    for (i = 0; i < len; i++) tmp[i] = a->limb[i];
    /* repeated division by 10^9, producing 9-digit groups least-significant first */
    {
        char groups[128][9];
        int g = 0, gi, j;
        while (len > 0) {
            xr_u64 rem = 0;
            for (i = len - 1; i >= 0; i--) {
                xr_u64 cur = (rem << 32) | tmp[i];
                tmp[i] = (xr_u32)(cur / 1000000000ULL);
                rem = cur % 1000000000ULL;
            }
            while (len > 0 && tmp[len - 1] == 0) len--;
            for (gi = 0; gi < 9; gi++) { groups[g][gi] = (char)('0' + (int)(rem % 10)); rem /= 10; }
            g++;
            if (g >= 128) break;
        }
        /* emit most-significant group first, without leading zeros */
        {
            int started = 0;
            for (i = g - 1; i >= 0; i--) {
                for (j = 8; j >= 0; j--) {
                    char c = groups[i][j];
                    if (!started) {
                        if (c == '0' && !(i == 0 && j == 0)) continue;
                        started = 1;
                    }
                    out[pos++] = c;
                }
            }
        }
    }
    out[pos] = 0;
    return pos;
}

/* ---------------------------------------------------- exact expansion -- */
/* Decompose v into mantissa m and exponent e with v = m * 2^e (m odd or zero).
 * Then render the exact decimal digit string; *pointPos is the position of
 * the decimal point in that string (digit i has weight 10^(pointPos-1-i)).
 */
static void big_decimal_of_double(double v, char* digits, int* ndigits, int* pointPos) {
    union { double d; xr_u64 u; } bits;
    xr_u64 mant;
    int rawExp, e2, i;
    xr_big a;
    bits.d = v;
    mant = bits.u & 0xFFFFFFFFFFFFFULL;
    rawExp = (int)((bits.u >> 52) & 0x7FF);
    if (rawExp == 0) e2 = -1074; else { mant |= 0x10000000000000ULL; e2 = rawExp - 1075; }
    big_set_u64(&a, mant);
    if (e2 >= 0) {
        big_shl_bits(&a, e2);
        *ndigits = big_to_decimal(&a, digits);
        *pointPos = *ndigits;
    } else {
        for (i = 0; i < -e2; i++) big_mul_u32(&a, 5); /* x = m * 5^(-e) / 10^(-e) */
        *ndigits = big_to_decimal(&a, digits);
        *pointPos = *ndigits + e2; /* e2 < 0 */
    }
}

/* Round the digit string at index roundPos (first dropped digit), half-even.
 * Returns the new length; *ppointPos grows by one on carry-out. */
static int digits_round(char* d, int len, int roundPos, int* ppointPos) {
    int i;
    int up = 0;
    if (roundPos >= len) return len;
    if (d[roundPos] > '5') up = 1;
    else if (d[roundPos] == '5') {
        for (i = roundPos + 1; i < len; i++) if (d[i] != '0') { up = 1; break; }
        if (!up) {
            int last = (roundPos == 0) ? 0 : (d[roundPos - 1] - '0');
            up = (last & 1);
        }
    }
    if (!up) return roundPos;
    i = roundPos - 1;
    while (i >= 0 && d[i] == '9') { d[i] = '0'; i--; }
    if (i >= 0) { d[i]++; return roundPos; }
    /* carry out of the most significant kept digit */
    for (i = len; i > 0; i--) d[i] = d[i - 1];
    d[0] = '1';
    (*ppointPos)++;
    return len + 1;
}

/* -------------------------------------------------------- formatting -- */
typedef struct {
    char*  s;      /* string target (sprintf/snprintf), may be 0 */
    int    cap;    /* capacity incl. NUL, for string target */
    int    len;    /* written so far (would-be length) */
    int    trunc;  /* string target hit the cap */
    xr_FILE* f;    /* file target */
} Out;

static void out_ch(Out* o, char c) {
    if (o->s) {
        if (o->len + 1 < o->cap) o->s[o->len] = c;
        else o->trunc = 1;
    } else {
        char b = c;
        xr_out_write(o->f, &b, 1);
    }
    o->len++;
}

static void out_str(Out* o, const char* s, int n) {
    int i;
    for (i = 0; i < n; i++) out_ch(o, s[i]);
}

static void out_padded(Out* o, const char* body, int blen, int width, char pad, int leftAlign) {
    int padn = width - blen, i;
    if (padn <= 0) { out_str(o, body, blen); return; }
    if (leftAlign) { out_str(o, body, blen); for (i = 0; i < padn; i++) out_ch(o, pad); }
    else { for (i = 0; i < padn; i++) out_ch(o, pad); out_str(o, body, blen); }
}

static void out_i64(Out* o, long long v, int base, int isUnsigned, int width, char pad, int leftAlign) {
    char tmp[24];
    int n = 0, neg = 0;
    unsigned long long u;
    if (isUnsigned) u = (unsigned long long)v;
    else {
        if (v < 0) { neg = 1; u = (unsigned long long)(-(v + 1)) + 1ULL; }
        else u = (unsigned long long)v;
    }
    if (u == 0) tmp[n++] = '0';
    while (u) {
        int d = (int)(u % (unsigned)base);
        tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        u /= (unsigned)base;
    }
    if (neg) tmp[n++] = '-';
    /* reverse */
    {
        char buf2[26];
        int i;
        for (i = 0; i < n; i++) buf2[i] = tmp[n - 1 - i];
        if (base == 16 && !isUnsigned) { /* unreachable */ }
        out_padded(o, buf2, n, width, pad, leftAlign);
    }
}

/* %f: fixed, precision prec, half-even at the cut */
static void fmt_fixed(Out* o, double v, int prec, int altExp) {
    char digits[1100];
    int nd, pointPos, neg, i, first;
    union { double d; xr_u64 u; } bits;
    bits.d = v;
    neg = (int)(bits.u >> 63);
    if (((bits.u >> 52) & 0x7FF) == 0x7FF) {
        if (bits.u & 0x000FFFFFFFFFFFFFULL) { out_padded(o, neg ? "-nan" : "nan", neg ? 4 : 3, 0, ' ', 0); return; }
        out_padded(o, neg ? "-inf" : "inf", neg ? 4 : 3, 0, ' ', 0);
        return;
    }
    if (altExp == 0 && neg && (bits.u & 0x7FFFFFFFFFFFFFULL) == 0) {
        /* negative zero: keep the sign */
    }
    big_decimal_of_double(bits.d, digits, &nd, &pointPos);
    if (nd == 1 && digits[0] == '0') {
        /* zero (or underflow-to-zero expansion) */
        if (altExp) {
            char b2[24]; int n = 0;
            if (neg) b2[n++] = '-';
            b2[n++] = '0'; b2[n++] = '.';
            for (i = 0; i < prec; i++) b2[n++] = '0';
            b2[n++] = 'e'; b2[n++] = '+'; b2[n++] = '0'; b2[n++] = '0';
            out_padded(o, b2, n, 0, ' ', 0);
        } else {
            /* "0.000000" with sign for -0.0 */
            char b2[1100]; int n = 0;
            if (neg) b2[n++] = '-';
            b2[n++] = '0'; b2[n++] = '.';
            for (i = 0; i < prec; i++) b2[n++] = '0';
            out_padded(o, b2, n, 0, ' ', 0);
        }
        return;
    }
    /* skip leading zeros of the expansion (pointPos <= 0 case) */
    first = 0;
    while (first < nd && digits[first] == '0') first++;
    {
        int roundPos;
        if (altExp) {
            int X = pointPos - 1 - first;
            roundPos = first + prec + 1;
            nd = digits_round(digits, nd, roundPos, &pointPos);
            /* recompute first/X after a possible carry */
            first = 0;
            while (first < nd && digits[first] == '0') first++;
            X = pointPos - 1 - first;
            {
                char b2[1200]; int n = 0;
                if (neg) b2[n++] = '-';
                b2[n++] = digits[first];
                if (prec > 0) {
                    b2[n++] = '.';
                    for (i = 1; i <= prec; i++) {
                        int idx = first + i;
                        b2[n++] = (idx < nd) ? digits[idx] : '0';
                    }
                }
                b2[n++] = 'e';
                b2[n++] = (X < 0) ? '-' : '+';
                {
                    int ax = X < 0 ? -X : X;
                    char eb[8]; int en = 0;
                    if (ax == 0) eb[en++] = '0';
                    while (ax) { eb[en++] = (char)('0' + ax % 10); ax /= 10; }
                    while (en < 2) eb[en++] = '0';
                    for (i = en - 1; i >= 0; i--) b2[n++] = eb[i];
                }
                out_padded(o, b2, n, 0, ' ', 0);
            }
        } else {
            roundPos = pointPos + prec;
            nd = digits_round(digits, nd, roundPos, &pointPos);
            {
                char b2[1200]; int n = 0;
                if (neg) b2[n++] = '-';
                if (pointPos <= 0) {
                    b2[n++] = '0'; b2[n++] = '.';
                    for (i = 0; i < prec; i++) {
                        int idx = pointPos + i;
                        b2[n++] = (idx >= 0 && idx < nd) ? digits[idx] : '0';
                    }
                } else {
                    for (i = 0; i < pointPos; i++) b2[n++] = (i < nd) ? digits[i] : '0';
                    if (prec > 0) {
                        b2[n++] = '.';
                        for (i = 0; i < prec; i++) {
                            int idx = pointPos + i;
                            b2[n++] = (idx < nd) ? digits[idx] : '0';
                        }
                    }
                }
                out_padded(o, b2, n, 0, ' ', 0);
            }
        }
    }
}

/* %g: %e-style rounding to P significant digits, then %f/%e per the C rule,
 * trailing zeros stripped. */
static void fmt_g(Out* o, double v, int P) {
    char digits[1100];
    int nd, pointPos, neg, i, first, X;
    union { double d; xr_u64 u; } bits;
    bits.d = v;
    neg = (int)(bits.u >> 63);
    if (((bits.u >> 52) & 0x7FF) == 0x7FF) {
        if (bits.u & 0x000FFFFFFFFFFFFFULL) { out_padded(o, neg ? "-nan" : "nan", neg ? 4 : 3, 0, ' ', 0); return; }
        out_padded(o, neg ? "-inf" : "inf", neg ? 4 : 3, 0, ' ', 0);
        return;
    }
    if (P == 0) P = 1;
    big_decimal_of_double(bits.d, digits, &nd, &pointPos);
    if (nd == 1 && digits[0] == '0') { out_ch(o, '0'); return; }
    first = 0;
    while (first < nd && digits[first] == '0') first++;
    nd = digits_round(digits, nd, first + P, &pointPos);
    first = 0;
    while (first < nd && digits[first] == '0') first++;
    X = pointPos - 1 - first;
    if (X < -4 || X >= P) {
        /* e-style, strip trailing zeros */
        int last = first + P - 1;
        char b2[1200]; int n = 0;
        if (neg) b2[n++] = '-';
        b2[n++] = digits[first];
        while (last > first && digits[last] == '0') last--;
        if (last > first) {
            b2[n++] = '.';
            for (i = first + 1; i <= last; i++) b2[n++] = digits[i];
        }
        b2[n++] = 'e';
        b2[n++] = (X < 0) ? '-' : '+';
        {
            int ax = X < 0 ? -X : X;
            char eb[8]; int en = 0;
            if (ax == 0) eb[en++] = '0';
            while (ax) { eb[en++] = (char)('0' + ax % 10); ax /= 10; }
            while (en < 2) eb[en++] = '0';
            for (i = en - 1; i >= 0; i--) b2[n++] = eb[i];
        }
        out_padded(o, b2, n, 0, ' ', 0);
    } else {
        /* f-style with precision P-1-X, strip trailing zeros */
        int fprec = P - 1 - X;
        char b2[1200]; int n = 0, last;
        if (neg) b2[n++] = '-';
        if (pointPos <= 0) {
            b2[n++] = '0'; b2[n++] = '.';
            for (i = 0; i < fprec; i++) {
                int idx = pointPos + i;
                b2[n++] = (idx >= 0 && idx < nd) ? digits[idx] : '0';
            }
        } else {
            for (i = 0; i < pointPos; i++) b2[n++] = (i < nd) ? digits[i] : '0';
            if (fprec > 0) {
                b2[n++] = '.';
                for (i = 0; i < fprec; i++) {
                    int idx = pointPos + i;
                    b2[n++] = (idx < nd) ? digits[idx] : '0';
                }
            }
        }
        /* strip trailing zeros and a bare point */
        last = n - 1;
        while (last >= 0 && b2[last] == '0') last--;
        if (last >= 0 && b2[last] == '.') last--;
        n = last + 1;
        out_padded(o, b2, n, 0, ' ', 0);
    }
}

static void out_double(Out* o, double v, int spec, int prec) {
    /* spec: 'f' fixed, 'g' general */
    if (spec == 'g') fmt_g(o, v, (prec >= 0 ? prec : 6));
    else fmt_fixed(o, v, (prec >= 0 ? prec : 6), 0);
}

/* ---------------------------------------------------- format driver -- */
static void xr_vformat(Out* o, const char* fmt, va_list ap) {
    const char* p = fmt;
    while (*p) {
        if (*p != '%') { out_ch(o, *p++); continue; }
        p++;
        if (*p == '%') { out_ch(o, '%'); p++; continue; }
        {
            int leftAlign = 0, zeroPad = 0;
            int width = 0, prec = -1;
            char lenMod = 0;
            while (*p == '-' || *p == '0' || *p == '+' || *p == ' ') {
                if (*p == '-') leftAlign = 1;
                if (*p == '0') zeroPad = 1;
                p++;
            }
            while (*p >= '0' && *p <= '9') { width = width * 10 + (*p - '0'); p++; }
            if (*p == '.') {
                p++;
                prec = 0;
                while (*p >= '0' && *p <= '9') { prec = prec * 10 + (*p - '0'); p++; }
            }
            while (*p == 'l' || *p == 'h') { if (*p == 'l') lenMod++; p++; }
            (void)lenMod;
            {
                char spec = *p;
                if (spec == 0) break;
                p++;
                if (spec == 'd' || spec == 'i') {
                    long long v = (lenMod >= 2) ? va_arg(ap, long long) : (long long)va_arg(ap, int);
                    out_i64(o, v, 10, 0, width, zeroPad ? '0' : ' ', leftAlign);
                } else if (spec == 'u') {
                    long long v = (lenMod >= 2) ? va_arg(ap, long long) : (long long)va_arg(ap, int);
                    out_i64(o, v, 10, 1, width, zeroPad ? '0' : ' ', leftAlign);
                } else if (spec == 'x' || spec == 'X') {
                    long long v = (lenMod >= 2) ? va_arg(ap, long long) : (long long)(unsigned)va_arg(ap, unsigned int);
                    out_i64(o, v, 16, 1, width, zeroPad ? '0' : ' ', leftAlign);
                } else if (spec == 'c') {
                    int v = va_arg(ap, int);
                    char c = (char)v;
                    out_padded(o, &c, 1, width, ' ', leftAlign);
                } else if (spec == 's') {
                    const char* s = va_arg(ap, const char*);
                    int n;
                    if (!s) s = "(null)";
                    n = (int)strlen(s);
                    if (prec >= 0 && prec < n) n = prec;
                    out_padded(o, s, n, width, ' ', leftAlign);
                } else if (spec == 'f' || spec == 'e') {
                    double v = va_arg(ap, double);
                    out_double(o, v, 'f', prec);
                } else if (spec == 'g') {
                    double v = va_arg(ap, double);
                    out_double(o, v, 'g', prec);
                } else {
                    out_ch(o, spec); /* unknown spec: pass through */
                }
            }
        }
    }
}

/* string targets */
static int xr_snprintf_core(char* buf, unsigned long long cap, const char* fmt, va_list ap) {
    Out o;
    o.s = buf; o.cap = (int)cap; o.len = 0; o.trunc = 0; o.f = 0;
    xr_vformat(&o, fmt, ap);
    if (cap > 0) {
        int end = o.len < (int)cap - 1 ? o.len : (int)cap - 1;
        buf[end] = 0;
    }
    return o.len; /* C99: would-be length on truncation */
}

int snprintf(char* buf, unsigned long long cap, const char* fmt, ...) {
    int r; va_list ap; va_start(ap, fmt);
    r = xr_snprintf_core(buf, cap, fmt, ap);
    va_end(ap);
    return r;
}

int sprintf(char* buf, const char* fmt, ...) {
    int r; va_list ap; va_start(ap, fmt);
    r = xr_snprintf_core(buf, (unsigned long long)-1, fmt, ap);
    va_end(ap);
    return r;
}

/* file targets */
int vfprintf(xr_FILE* f, const char* fmt, va_list ap) {
    Out o;
    o.s = 0; o.cap = 0; o.len = 0; o.trunc = 0; o.f = f;
    xr_vformat(&o, fmt, ap);
    return o.len;
}

int fprintf(xr_FILE* f, const char* fmt, ...) {
    int r; va_list ap; va_start(ap, fmt);
    r = vfprintf(f, fmt, ap);
    va_end(ap);
    return r;
}

int printf(const char* fmt, ...) {
    int r; va_list ap; va_start(ap, fmt);
    r = vfprintf(xr_stdout_p, fmt, ap);
    va_end(ap);
    return r;
}

int puts(const char* s) {
    xr_out_write(xr_stdout_p, s, (int)strlen(s));
    xr_out_write(xr_stdout_p, "\n", 1);
    return 0;
}
