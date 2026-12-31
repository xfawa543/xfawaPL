#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
static unsigned char* loadBmp(const char* path, int* W, int* H) {
    FILE* f = fopen(path, "rb");
    if (!f) return nullptr;
    unsigned char hdr[54];
    fread(hdr, 1, 54, f);
    int off = *(int*)(hdr + 10);
    *W = *(int*)(hdr + 18); *H = *(int*)(hdr + 22);
    int bytes = (*W) * (*H) * 4;
    unsigned char* buf = (unsigned char*)malloc(bytes);
    fseek(f, off, SEEK_SET);
    fread(buf, 1, bytes, f);
    fclose(f);
    return buf;
}
static float lum(const unsigned char* p, int i) {
    return 0.114f * p[i] + 0.587f * p[i + 1] + 0.299f * p[i + 2];
}
int main(int argc, char** argv) {
    for (int a = 1; a < argc; a++) {
        int W, H;
        unsigned char* px = loadBmp(argv[a], &W, &H);
        if (!px) { printf("%s: load fail\n", argv[a]); continue; }
        long hv = 0, dg = 0, edges = 0; double hard = 0.0;
        for (int y = 1; y < H - 1; y++)
            for (int x = 1; x < W - 1; x++) {
                int i = (y * W + x) * 4;
                float lN = lum(px, i - W * 4), lS = lum(px, i + W * 4);
                float lW = lum(px, i - 4),   lE = lum(px, i + 4);
                float lNW = lum(px, i - W * 4 - 4), lNE = lum(px, i - W * 4 + 4);
                float lSW = lum(px, i + W * 4 - 4), lSE = lum(px, i + W * 4 + 4);
                float rE0 = fabsf(lN - lS), rE1 = fabsf(lW - lE);
                float rE2 = fabsf(lNE - lSW), rE3 = fabsf(lNW - lSE);
                float m = fmaxf(fmaxf(rE0, rE1), fmaxf(rE2, rE3));
                if (m > 60.0f) {
                    edges++;
                    hard += m;
                    if (fmaxf(rE0, rE1) >= fmaxf(rE2, rE3)) hv++; else dg++;
                }
            }
        printf("%s: strongEdges=%ld  axis-aligned%%=%.1f  diag%%=%.1f  meanHardContrast=%.1f\n",
               argv[a], edges,
               100.0 * hv / (hv + dg), 100.0 * dg / (hv + dg), hard / edges);
        free(px);
    }
    return 0;
}
