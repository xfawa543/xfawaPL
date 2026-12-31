#include <cstdio>
#include <cstdlib>
#include <cstring>
static unsigned char* loadB(const char* p, int* W, int* H) {
    FILE* f = fopen(p, "rb"); if (!f) return 0;
    unsigned char hdr[54]; fread(hdr, 1, 54, f);
    int off = *(int*)(hdr + 10); *W = *(int*)(hdr + 18); *H = *(int*)(hdr + 22);
    unsigned char* b = (unsigned char*)malloc((size_t)(*W) * *H * 4);
    fseek(f, off, SEEK_SET); fread(b, 1, (size_t)(*W) * *H * 4, f); fclose(f); return b;
}
int main(int argc, char** argv) {
    for (int a = 1; a < argc; a++) {
        int W, H; unsigned char* p = loadB(argv[a], &W, &H);
        if (!p) { printf("%s: err\n", argv[a]); continue; }
        long long lum = 0; long darkc = 0, flatc = 0, c0 = 0;
        long hist[16] = {0};
        for (int i = 0; i < W * H; i++) {
            int b = p[4 * i + 0], g = p[4 * i + 1], r = p[4 * i + 2];
            int L = (77 * r + 150 * g + 29 * b) >> 8;
            lum += L; hist[L >> 4]++;
            if (L < 16) darkc++;
        }
        // flatness: % pixels identical to left neighbor in luminance
        long sameRow = 0;
        for (int y = 0; y < H; y++) for (int x = 1; x < W; x++) {
            int i0 = (y * W + x - 1) * 4, i1 = (y * W + x) * 4;
            if (abs(p[i1] - p[i0]) <= 1 && abs(p[i1+1] - p[i0+1]) <= 1 && abs(p[i1+2] - p[i0+2]) <= 1) sameRow++;
        }
        printf("%s: %dx%d avgLum=%.1f dark=%.1f%% sameleft=%.1f%%\n  hist(0..15|%dL):",
               argv[a], W, H, (double)lum / (W * H), 100.0 * darkc / (W * H), 100.0 * sameRow / (W * H), 16);
        for (int k = 0; k < 16; k++) printf(" %ld", hist[k]); printf("\n");
        free(p);
    }
    return 0;
}
