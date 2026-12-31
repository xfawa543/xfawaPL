/* xmath.c -- math without the CRT.
 *
 * floor/ceil/round/trunc: exact pure-C integer-path implementations.
 * sqrt: SSE2 sqrtsd (hardware, correctly rounded).
 * sin/cos/tan: Cody-Waite pi/2 reduction + the classic (fdlibm) minimax
 *   coefficients; B1 accuracy is excellent for |x| within ~1e6 and degrades
 *   gracefully beyond (B2 upgrade target: fdlibm __rem_pio2 quality).
 * exp/log: fdlibm-style algorithms; pow = exp(y*log(x)) with special cases.
 */
#include "xruntime.h"
#include <emmintrin.h>

double fabs(double x) {
    union { double d; unsigned long long u; } b;
    b.d = x;
    b.u &= 0x7FFFFFFFFFFFFFFFULL;
    return b.d;
}

static double xr_nan(void) {
    union { double d; unsigned long long u; } b;
    b.u = 0x7FF8000000000000ULL;
    return b.d;
}

static double xr_inf(void) {
    union { double d; unsigned long long u; } b;
    b.u = 0x7FF0000000000000ULL;
    return b.d;
}

double sqrt(double x) {
    return _mm_cvtsd_f64(_mm_sqrt_sd(_mm_setzero_pd(), _mm_set_sd(x)));
}

double trunc(double x) {
    if (x != x || x >= 9223372036854775808.0 || x <= -9223372036854775808.0) return x;
    return (double)(long long)x;
}

double floor(double x) {
    double t;
    if (x != x || x >= 9223372036854775808.0 || x <= -9223372036854775808.0) return x;
    t = (double)(long long)x;
    if (t > x) t -= 1.0;
    return t;
}

double ceil(double x) {
    double t;
    if (x != x || x >= 9223372036854775808.0 || x <= -9223372036854775808.0) return x;
    t = (double)(long long)x;
    if (t < x) t += 1.0;
    return t;
}

double round(double x) {
    double t, frac;
    if (x != x || x >= 9.007199254740992e15 || x <= -9.007199254740992e15) return x;
    t = (double)(long long)x;
    if (t > x) t -= 1.0;      /* floor */
    frac = x - t;             /* exact for |x| < 2^52 */
    if (x >= 0.0) { if (frac >= 0.5) t += 1.0; }
    else { if (frac <= -0.5) t -= 1.0; }
    return t;
}

/* ---------------------------------------------------- sin/cos/tan ----- */
#define XR_PI2_1  1.57079632673412561417e+00  /* first 33 bits of pi/2 */
#define XR_PI2_1T 6.07710050650619224932e-11
#define XR_PI2_2T 2.02226624879595063154e-21
#define XR_INV_PI2 0.63661977236758134308e+00 /* 2/pi */

/* fdlibm kernel coefficients */
static const double S1 = -1.66666666666666324348e-01;
static const double S2 =  8.33333333332248946124e-03;
static const double S3 = -1.98412698298579493134e-04;
static const double S4 =  2.75573137070700676789e-06;
static const double S5 = -2.50507602534068634195e-08;
static const double S6 =  1.58969099521155010221e-10;
static const double C1 =  4.16666666666666019037e-02;
static const double C2 = -1.38888888888741095749e-03;
static const double C3 =  2.48015872894767294178e-05;
static const double C4 = -2.75573143513906633035e-07;
static const double C5 =  2.08757232129817482790e-09;
static const double C6 = -1.13596475577881948265e-11;

static double kernel_sin(double r) {
    double z = r * r;
    double v = z * r;
    return r + v * (S1 + z * (S2 + z * (S3 + z * (S4 + z * (S5 + z * S6)))));
}

static double kernel_cos(double r) {
    double z = r * r;
    return 1.0 - 0.5 * z + z * z * (C1 + z * (C2 + z * (C3 + z * (C4 + z * (C5 + z * C6)))));
}

/* reduce x to r in [-pi/4, pi/4], k = round(x / (pi/2)); returns 0 on the
 * fast path (|x| < 2^20), -1 when the argument is too large for the 3-part
 * split (caller still gets a reduced value, with reduced accuracy). */
static void reduce_pio2(double x, double* rOut, long long* kOut) {
    long long k;
    double kd, r;
    if (x >= 0.0) k = (long long)(x * XR_INV_PI2 + 0.5);
    else k = (long long)(x * XR_INV_PI2 - 0.5);
    kd = (double)k;
    r = (x - kd * XR_PI2_1) - kd * XR_PI2_1T;
    r = r - kd * XR_PI2_2T;
    *rOut = r;
    *kOut = k;
}

double sin(double x) {
    double r; long long k, q;
    if (x != x) return x;
    if (x > 1e18 || x < -1e18) { /* beyond the split's useful range */ }
    reduce_pio2(x, &r, &k);
    q = k & 3;
    if (q == 0) return kernel_sin(r);
    if (q == 1) return kernel_cos(r);
    if (q == 2) return -kernel_sin(r);
    return -kernel_cos(r);
}

double cos(double x) {
    double r; long long k, q;
    if (x != x) return x;
    reduce_pio2(x, &r, &k);
    q = (k + 1) & 3;
    if (q == 0) return kernel_sin(r);
    if (q == 1) return kernel_cos(r);
    if (q == 2) return -kernel_sin(r);
    return -kernel_cos(r);
}

double tan(double x) {
    double r, s, c; long long k;
    if (x != x) return x;
    reduce_pio2(x, &r, &k);
    if ((k & 1) == 0) {
        s = kernel_sin(r);
        c = kernel_cos(r);
        return s / c;
    }
    s = kernel_sin(r);
    c = kernel_cos(r);
    return -c / s;
}

/* ------------------------------------------------------ exp/log/pow --- */
#define XR_LN2_HI 6.93147180369123816490e-01
#define XR_LN2_LO 1.90821492927058770002e-10
#define XR_INV_LN2 1.44269504088896338700e+00

double exp(double x) {
    double kd, r, t, c, scale, result;
    long long k;
    union { double d; unsigned long long u; } b;
    if (x != x) return x;
    if (x > 7.09782712893383973096e+02) return xr_inf();
    if (x < -7.45133219101941108420e+02) return 0.0;
    if (x >= 0.0) k = (long long)(x * XR_INV_LN2 + 0.5);
    else k = (long long)(x * XR_INV_LN2 - 0.5);
    kd = (double)k;
    r = (x - kd * XR_LN2_HI) - kd * XR_LN2_LO;
    t = r * r;
    {
        const double P1 = 1.66666666666666019037e-01;
        const double P2 = -2.77777777770155933842e-03;
        const double P3 = 6.61375632143793436117e-05;
        const double P4 = -1.65339022054652515390e-06;
        const double P5 = 4.13813679705723846039e-08;
        c = r - t * (P1 + t * (P2 + t * (P3 + t * (P4 + t * P5))));
    }
    result = 1.0 - ((r * c) / (c - 2.0) - r);  /* fdlibm arrangement */
    /* exact scaling by 2^k via exponent-field insertion */
    if (k >= -1021 && k <= 1024) {
        b.u = ((unsigned long long)(1023 + k)) << 52;
        return result * b.d;
    }
    b.u = ((unsigned long long)(1023)) << 52;
    scale = b.d;
    if (k < 0) {
        long long i; for (i = 0; i < -k; i++) result *= 0.5;
        return result;
    }
    { long long i; for (i = 0; i < k; i++) result *= 2.0; }
    (void)scale;
    return result;
}

double log(double x) {
    double f, s, z, R, kpart;
    long long k;
    union { double d; unsigned long long u; } b;
    if (x != x) return x;
    if (x <= 0.0) { if (x == 0.0) return -xr_inf(); return xr_nan(); }
    b.d = x;
    k = (long long)((b.u >> 52) & 0x7FF) - 1023;
    /* normalize f into [sqrt(0.5), sqrt(2)) */
    b.u = (b.u & 0x000FFFFFFFFFFFFFULL) | 0x3FF0000000000000ULL;
    f = b.d;
    if (f >= 1.4142135623730951) { f *= 0.5; k += 1; }
    s = (f - 1.0) / (f + 1.0);
    z = s * s;
    /* log(f) = 2*artanh(s) = 2s(1 + z/3 + z^2/5 + z^3/7 + ...) */
    {
        const double T1 = 1.0 / 3.0, T2 = 1.0 / 5.0, T3 = 1.0 / 7.0;
        const double T4 = 1.0 / 9.0, T5 = 1.0 / 11.0, T6 = 1.0 / 13.0, T7 = 1.0 / 15.0;
        R = 1.0 + z * (T1 + z * (T2 + z * (T3 + z * (T4 + z * (T5 + z * (T6 + z * T7))))));
    }
    s = 2.0 * s * R;                     /* = log(f) */
    kpart = (double)k;
    return s + kpart * XR_LN2_HI + kpart * XR_LN2_LO;
}

double pow(double x, double y) {
    int neg = 0;
    if (y == 0.0) return 1.0;
    if (x != x || y != y) return xr_nan();
    if (x == 1.0) return 1.0;
    if (x == 0.0) {
        if (y < 0.0) {
            /* 1/0: sign per odd integer exponent */
            if (y != (double)(long long)y) return xr_inf();
            return (((long long)y) & 1) ? x : xr_inf(); /* +-0 */
        }
        return 0.0;
    }
    if (x < 0.0) {
        if (y != (double)(long long)y) return xr_nan();
        neg = (((long long)y) & 1);
        x = -x;
    }
    if (x == xr_inf()) {
        double r = (y > 0.0) ? xr_inf() : 0.0;
        return neg ? -r : r;
    }
    {
        double r = exp(y * log(x));
        return neg ? -r : r;
    }
}
