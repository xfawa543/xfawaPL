/* xtime.c -- time / clock / rand.
 *
 * rand/srand reproduce the classic CRT LCG bit-for-bit, so seeded sequences
 * match the previous ucrtbase behavior exactly.
 */
#include "xruntime.h"

/* On Windows, we provide custom time() and clock() implementations.
 * On Linux/Unix, we use the standard library versions to avoid conflicts. */
#if defined(_WIN32) || defined(_WIN64)

/* returns seconds since 1970-01-01 UTC (time_t = 64-bit) */
long long time(long long* out) {
    long long secs = xr_epoch_seconds();
    if (out) *out = secs;
    return secs;
}

static long long clockStartPerf = 0;
static double clockUsPerMs = 0.0;

static void clock_init(void) {
    if (clockUsPerMs != 0.0) return;
    clockUsPerMs = xr_perf_us_per_ms();
    clockStartPerf = xr_perf_us();
}

/* CRT clock(): wall time since process start in CLOCKS_PER_SEC (=1000) ticks */
long long clock(void) {
    clock_init();
    return (long long)(((double)(xr_perf_us() - clockStartPerf) / clockUsPerMs));
}

#endif /* Windows */

/* classic CRT rand LCG */
static unsigned long long randSeed = 1;

void srand(unsigned int seed) {
    randSeed = (unsigned long long)seed;
}

int rand(void) {
    randSeed = randSeed * 214013ULL + 2531011ULL;
    return (int)((randSeed >> 16) & 0x7FFFULL);
}
