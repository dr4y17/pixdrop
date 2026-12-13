#include <stdint.h>
#include <string.h>
#include "qr.h"

static const uint8_t ECC_CW[11] = {0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26};
static const uint8_t B1[11] = {0, 1, 1, 1, 2, 2, 4, 4, 2, 3, 4};
static const uint8_t D1[11] = {0, 16, 28, 44, 32, 43, 27, 31, 38, 36, 43};
static const uint8_t B2[11] = {0, 0, 0, 0, 0, 0, 0, 0, 2, 2, 1};
static const uint8_t AL[11][3] = {{0}, {0}, {6, 18}, {6, 22}, {6, 26}, {6, 30}, {6, 34}, {6, 22, 38}, {6, 24, 42}, {6, 26, 46}, {6, 28, 50}};

static uint8_t M[QR_MAX][QR_MAX], F[QR_MAX][QR_MAX];
static int N;

static void setf(int x, int y, int v) { if (x >= 0 && y >= 0 && x < N && y < N) { M[y][x] = (uint8_t)v; F[y][x] = 1; } }

static uint8_t gmul(uint8_t a, uint8_t b) {
    uint8_t r = 0;
    for (int i = 7; i >= 0; i--) { r = (uint8_t)((r << 1) ^ ((r >> 7) * 0x1D)); if ((b >> i) & 1) r ^= a; }
    return r;
}
static void rs(const uint8_t *d, int n, uint8_t *ecc, int deg) {
    uint8_t g[32]; memset(g, 0, sizeof g); g[deg - 1] = 1;
    uint8_t root = 1;
    for (int i = 0; i < deg; i++) {
        for (int j = 0; j < deg; j++) { g[j] = gmul(g[j], root); if (j + 1 < deg) g[j] ^= g[j + 1]; }
        root = gmul(root, 2);
    }
    memset(ecc, 0, deg);
    for (int i = 0; i < n; i++) {
        uint8_t f = d[i] ^ ecc[0];
        memmove(ecc, ecc + 1, deg - 1); ecc[deg - 1] = 0;
        for (int j = 0; j < deg; j++) ecc[j] ^= gmul(g[j], f);
    }
}

static void finder(int cx, int cy) {
    for (int dy = -4; dy <= 4; dy++) for (int dx = -4; dx <= 4; dx++) {
        int d = dx < 0 ? -dx : dx, e = dy < 0 ? -dy : dy; if (e > d) d = e;
        setf(cx + dx, cy + dy, d != 2 && d != 4);
    }
}
static void format(int mask) {
    int data = 0 << 3 | mask, r = data;
    for (int i = 0; i < 10; i++) r = (r << 1) ^ ((r >> 9) * 0x537);
    int b = ((data << 10) | r) ^ 0x5412;
    for (int i = 0; i <= 5; i++) setf(8, i, (b >> i) & 1);
    setf(8, 7, (b >> 6) & 1); setf(8, 8, (b >> 7) & 1); setf(7, 8, (b >> 8) & 1);
    for (int i = 9; i < 15; i++) setf(14 - i, 8, (b >> i) & 1);
    for (int i = 0; i < 8; i++) setf(N - 1 - i, 8, (b >> i) & 1);
    for (int i = 8; i < 15; i++) setf(8, N - 15 + i, (b >> i) & 1);
    setf(8, N - 8, 1);
}
static int maskbit(int m, int x, int y) {
    switch (m) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}
static void apply(int m) { for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) if (!F[y][x] && maskbit(m, x, y)) M[y][x] ^= 1; }

static long penalty(void) {
    long p = 0; int dark = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int a = 0; a < N; a++) {
            int run = 0, prev = -1; uint32_t hist = 0;
            for (int b = 0; b < N; b++) {
                int v = pass ? M[b][a] : M[a][b];
                if (v == prev) { run++; if (run == 5) p += 3; else if (run > 5) p++; } else { run = 1; prev = v; }
                hist = (hist << 1 | (uint32_t)v) & 0x7FF;
                if (b >= 10 && (hist == 0x5D || hist == 0x5D0)) p += 40;
            }
        }
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
        dark += M[y][x];
        if (x + 1 < N && y + 1 < N && M[y][x] == M[y][x + 1] && M[y][x] == M[y + 1][x] && M[y][x] == M[y + 1][x + 1]) p += 3;
    }
    int tot = N * N, k = 0;
    while ((dark * 20L - tot * 10L) * ((dark * 20L - tot * 10L) < 0 ? -1 : 1) > (long)(k + 1) * tot) k++;
    return p + k * 10;
}

int qr_encode(const char *text, uint8_t *out, int *size) {
    int len = (int)strlen(text), ver = 0;
    for (int v = 1; v <= 10; v++) {
        int cap = B1[v] * D1[v] + B2[v] * (D1[v] + 1), bits = 4 + (v < 10 ? 8 : 16) + len * 8;
        if (bits <= cap * 8) { ver = v; break; }
    }
    if (!ver) return 0;
    int nb = B1[ver] + B2[ver], dcw = B1[ver] * D1[ver] + B2[ver] * (D1[ver] + 1), ec = ECC_CW[ver];
    uint8_t data[400]; memset(data, 0, sizeof data);
    int bl = 0;
#define PUT(v, n) for (int _i = (n) - 1; _i >= 0; _i--, bl++) if (((v) >> _i) & 1) data[bl >> 3] |= (uint8_t)(0x80 >> (bl & 7))
    PUT(4, 4);
    PUT(len, ver < 10 ? 8 : 16);
    for (int i = 0; i < len; i++) PUT((uint8_t)text[i], 8);
    int term = dcw * 8 - bl; if (term > 4) term = 4;
    bl += term;
    bl = (bl + 7) & ~7;
    for (int i = bl / 8, k = 0; i < dcw; i++, k++) data[i] = k & 1 ? 0x11 : 0xEC;
#undef PUT
    uint8_t all[400], ecb[16][32]; int pos = 0, off[16], dl[16];
    for (int b = 0, o = 0; b < nb; b++) { dl[b] = D1[ver] + (b >= B1[ver]); off[b] = o; rs(data + o, dl[b], ecb[b], ec); o += dl[b]; }
    for (int i = 0; i <= D1[ver]; i++) for (int b = 0; b < nb; b++) if (i < dl[b]) all[pos++] = data[off[b] + i];
    for (int i = 0; i < ec; i++) for (int b = 0; b < nb; b++) all[pos++] = ecb[b][i];

    N = ver * 4 + 17;
    memset(M, 0, sizeof M); memset(F, 0, sizeof F);
    for (int i = 0; i < N; i++) { setf(6, i, i % 2 == 0); setf(i, 6, i % 2 == 0); }
    finder(3, 3); finder(N - 4, 3); finder(3, N - 4);
    int na = ver == 1 ? 0 : ver < 7 ? 2 : 3;
    for (int i = 0; i < na; i++) for (int j = 0; j < na; j++) {
        if ((i == 0 && j == 0) || (i == 0 && j == na - 1) || (i == na - 1 && j == 0)) continue;
        for (int dy = -2; dy <= 2; dy++) for (int dx = -2; dx <= 2; dx++) {
            int d = dx < 0 ? -dx : dx, e = dy < 0 ? -dy : dy; if (e > d) d = e;
            setf(AL[ver][i] + dx, AL[ver][j] + dy, d != 1);
        }
    }
    format(0);
    if (ver >= 7) {
        int r = ver;
        for (int i = 0; i < 12; i++) r = (r << 1) ^ ((r >> 11) * 0x1F25);
        long b = (long)ver << 12 | r;
        for (int i = 0; i < 18; i++) { int bit = (b >> i) & 1, a = N - 11 + i % 3, c = i / 3; setf(a, c, bit); setf(c, a, bit); }
    }
    int i = 0, total = pos * 8;
    for (int right = N - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int v = 0; v < N; v++) for (int j = 0; j < 2; j++) {
            int x = right - j, up = ((right + 1) & 2) == 0, y = up ? N - 1 - v : v;
            if (!F[y][x] && i < total) { M[y][x] = (all[i >> 3] >> (7 - (i & 7))) & 1; i++; }
        }
    }
    int best = 0; long bp = -1;
    for (int m = 0; m < 8; m++) {
        apply(m); format(m);
        long p = penalty();
        if (bp < 0 || p < bp) { bp = p; best = m; }
        apply(m);
    }
    apply(best); format(best);
    *size = N;
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) out[y * N + x] = M[y][x];
    return 1;
}
