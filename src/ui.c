#include "app.h"
#include "gfx.h"
#include "qr.h"
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>

App A;

void lcd_render(double t, double since, double dt);
void lcd_blit(int x0, int y0, int sc, uint32_t bg, uint32_t fg);
int phones_online(void);

#define C_BG     0x000000
#define C_PANEL  0x0B0603
#define C_GRID   0x1D0F05
#define C_OR     0xFF8A1E
#define C_ORL    0xFFB060
#define C_ORD    0xA0561A
#define C_ORDD   0x4A2608
#define C_BAR    0x3A1C05
#define C_GRN    0x4BE65A
#define C_GRNL   0x8CFF96
#define C_GRND   0x0E3A14
#define C_RED    0xFF4B3A
#define C_REDD   0x3A0B07
#define C_YEL    0xFFD23A
#define C_LCDBG  0xFF8A1E
#define C_LCDFG  0x1E0E02
#define C_BOX    0x0D0703
#define C_QRBG   0xFFE2C2
#define C_QRFG   0x140802

#define ROWS 7

enum {
    ID_NONE, ID_MIN, ID_CLOSE, ID_TAB0, ID_TAB1, ID_TAB2, ID_TAB3, ID_DROPZONE, ID_ADD, ID_CLEAR, ID_HS,
    ID_LINK_FILES, ID_LINK_DIR, ID_LOGS, ID_CANCEL, ID_RESULT_OK, ID_SHOW_FILE,
    ID_OPT_SOUND, ID_OPT_HSOFF, ID_LANG_RU, ID_LANG_EN, ID_LANG_ZH, ID_DIR_CHANGE, ID_DIR_OPEN, ID_FW,
    ID_QR_WIFI, ID_QR_PAGE, ID_COPY, ID_NEXT_IP, ID_QR, ID_LOG_OPEN, ID_LOGAREA, ID_LIST,
    ID_ITEM0, ID_ITEMX0 = ID_ITEM0 + ROWS, ID_HIST0 = ID_ITEMX0 + ROWS,
    ID_MAX = ID_HIST0 + ROWS + 1
};

typedef struct { int x, y, w, h, id; } Hit;
static Hit hits[128]; static int nhits;
static float hv[ID_MAX];
static int hoverId, pressId, mx = -1, my = -1;

static int tab, itemScroll, histScroll, logScroll, logsOpen;
static double busyA, bootT0 = -1, now, shakeT = -10, logsA, itemsT = -10, hsA, qrT = -10;
static int lastNItems;

typedef struct { float x, y, vx, vy, life; uint32_t c; int s; } Part;
static Part parts[160]; static int nparts;

static double clampd(double v, double a, double b) { return v < a ? a : v > b ? b : v; }
static double eoc(double t) { t = clampd(t, 0, 1); t = 1 - t; return 1 - t * t * t; }
static double approach(double v, double tg, double rate, double dt) { double k = 1 - exp(-rate * dt); return v + (tg - v) * k; }

static void hit(int x, int y, int w, int h, int id) {
    if (nhits < 128) { hits[nhits].x = x + G.ox; hits[nhits].y = y + G.oy; hits[nhits].w = w; hits[nhits].h = h; hits[nhits].id = id; nhits++; }
}
int ui_hit(int x, int y) {
    for (int i = nhits - 1; i >= 0; i--)
        if (x >= hits[i].x && y >= hits[i].y && x < hits[i].x + hits[i].w && y < hits[i].y + hits[i].h) return hits[i].id;
    return 0;
}
static float H(int id) { return id >= 0 && id < ID_MAX ? hv[id] : 0; }

static void fmt_size(wchar_t *o, int n, uint64_t b) {
    double v = (double)b;
    if (b >= (1ull << 40)) swprintf(o, n, L"%.2f TB", v / (1ull << 40));
    else if (b >= (1ull << 30)) swprintf(o, n, L"%.1f GB", v / (1ull << 30));
    else if (b >= (1ull << 20)) swprintf(o, n, L"%.1f MB", v / (1ull << 20));
    else if (b >= 1024) swprintf(o, n, L"%.0f KB", v / 1024);
    else swprintf(o, n, L"%llu B", (unsigned long long)b);
}
static void ellipsize(wchar_t *o, const wchar_t *s, int maxc) {
    int n = (int)wcslen(s);
    if (n <= maxc) { wcscpy(o, s); return; }
    int a = (maxc - 1) * 2 / 3, b = maxc - 1 - a;
    wmemcpy(o, s, a); o[a] = 0x2026; wmemcpy(o + a + 1, s + n - b, b); o[maxc] = 0;
}

static void underline_text(int x, int y, const wchar_t *s, int sc, uint32_t c) {
    g_text(x, y, s, sc, c);
    g_hdash(x, y + 8 * sc + 1, g_textw(s, sc), sc > 1 ? 2 : 1, 1000, 0, 0, c);
}

static uint32_t *bgcache; static int bgw, bgh;
static void build_bg(int w, int h) {
    free(bgcache); bgcache = malloc(sizeof(uint32_t) * w * h); bgw = w; bgh = h;
    double cx = w * 0.55, cy = h * 0.45;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        double d = sqrt((x - cx) * (x - cx) / (w * w * 0.36) + (y - cy) * (y - cy) / (h * h * 0.5));
        int glow = (int)(clampd(1 - d, 0, 1) * 34);
        uint32_t c = mixc(C_PANEL, 0x2A1406, glow * 4);
        if ((x % 22) == 11 || (y % 22) == 11) c = mixc(c, C_GRID + 0x080400, 150 + glow);
        bgcache[y * w + x] = c;
    }
}
static void draw_bg(int x, int y, int w, int h) {
    if (!bgcache || bgw != w || bgh != h) build_bg(w, h);
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) g_px(x + i, y + j, bgcache[j * w + i]);
}

static void btn_frame(int x, int y, int w, int h, int id, uint32_t fg, uint32_t fill, const wchar_t *txt, int sc, const Icon *ic) {
    float hvv = H(id);
    int press = pressId == id && hoverId == id;
    y += press;
    uint32_t f = mixc(fill, mixc(fill, fg, 90), (int)(hvv * 256));
    g_fillch(x, y, w, h, 5, f);
    g_framech(x, y, w, h, 2, 5, mixc(fg, 0xFFFFFF, (int)(hvv * 60)));
    int tw = txt ? g_textw(txt, sc) : 0, iw = ic ? ic->w * 2 + (txt ? 10 : 0) : 0;
    int sx = x + (w - tw - iw) / 2;
    if (ic) g_icon(sx, y + (h - ic->h * 2) / 2, ic, 2, fg);
    if (txt) g_text(sx + iw, y + (h - 7 * sc) / 2, txt, sc, fg);
    hit(x, y - press, w, h, id);
}

static void checkbox(int x, int y, int on, const wchar_t *txt, int id) {
    float hvv = H(id);
    uint32_t c = mixc(C_OR, C_ORL, (int)(hvv * 256));
    g_rect(x, y, 16, 16, 2, c);
    if (on) g_fill(x + 4, y + 4, 8, 8, C_GRN);
    g_text(x + 26, y + 1, txt, 2, on ? c : mixc(C_ORD, C_OR, (int)(hvv * 256)));
    hit(x - 4, y - 4, 26 + g_textw(txt, 2) + 8, 24, id);
}
static void segment(int x, int y, const wchar_t **items, int n, int sel, int id0) {
    for (int i = 0; i < n; i++) {
        int w = g_textw(items[i], 2) + 16;
        int on = i == sel; float hvv = H(id0 + i);
        if (on) g_fill(x, y - 4, w, 22, C_OR);
        else g_rect(x, y - 4, w, 22, 2, mixc(C_ORDD, C_ORD, (int)(hvv * 256)));
        g_text(x + 8, y, items[i], 2, on ? C_BG : mixc(C_ORD, C_OR, (int)(hvv * 256)));
        hit(x, y - 4, w, 22, id0 + i);
        x += w + 6;
    }
}
static void link(int x, int y, const wchar_t *s, int sc, uint32_t c, uint32_t ch, int id) {
    underline_text(x, y, s, sc, mixc(c, ch, (int)(H(id) * 256)));
    hit(x - 4, y - 4, g_textw(s, sc) + 8, 8 * sc + 8, id);
}


static void progress_bar(int x, int y, int w, int h, double p, double t, int indet) {
    g_fillch(x, y, w, h, 6, 0x140A03);
    int fw = indet ? w - 8 : (int)((w - 8) * clampd(p, 0, 1));
    Canvas save = G;
    g_clip(x + 4, y + 4, fw, h - 8);
    if (indet) {
        int ph = (int)(t * 60) % 48;
        for (int k = -h - 48; k < w + h; k += 48) for (int j = 0; j < h - 8; j++) g_fill(x + 4 + k + j + ph, y + 4 + j, 22, 1, C_ORDD);
    } else {
        g_fill(x + 4, y + 4, w - 8, h - 8, C_OR);
        int ph = (int)(t * 40) % 24;
        for (int k = -h; k < w + h; k += 24) for (int j = 0; j < h - 8; j++) g_fill(x + 4 + k + j + ph - 24, y + 4 + j, 10, 1, 0xE5761A);
    }
    G.cx0 = save.cx0; G.cy0 = save.cy0; G.cx1 = save.cx1; G.cy1 = save.cy1;
    if (!indet) {
        wchar_t s[16]; swprintf(s, 16, L"%d%%", (int)(p * 100 + 1e-9));
        g_clip(x + 4, y + 4, fw, h - 8);
        g_textb(x + w / 2 - g_textw(s, 3) / 2 - 3, y + (h - 21) / 2, s, 3, C_BG);
        G.cx0 = save.cx0; G.cy0 = save.cy0; G.cx1 = save.cx1; G.cy1 = save.cy1;
        g_clip(x + 4 + fw, y, w - fw, h);
        g_textb(x + w / 2 - g_textw(s, 3) / 2 - 3, y + (h - 21) / 2, s, 3, C_OR);
        G.cx0 = save.cx0; G.cy0 = save.cy0; G.cx1 = save.cx1; G.cy1 = save.cy1;
    }
    g_framech(x, y, w, h, 2, 6, C_OR);
}

static void burst(int x, int y, int n) {
    static const uint32_t cols[] = {C_OR, C_ORL, C_GRN, C_GRNL, 0xFFFFFF, C_YEL};
    for (int i = 0; i < n && nparts < 160; i++) {
        Part *p = &parts[nparts++];
        double a = (rand() % 1000) / 1000.0 * 6.2832, s = 120 + rand() % 360;
        p->x = (float)x; p->y = (float)y; p->vx = (float)(cos(a) * s); p->vy = (float)(sin(a) * s - 220);
        p->life = 1.4f + (rand() % 100) / 100.0f; p->c = cols[rand() % 6]; p->s = 2 + (rand() % 3) * 2;
    }
}



static uint8_t qrm[QR_MAX * QR_MAX]; static int qrn; static char qrText[400];

static void to_utf8(char *o, int n, const wchar_t *s) {
    int k = 0;
    for (; *s && k < n - 5; s++) {
        uint32_t c = (uint32_t)*s;
        if (c >= 0xD800 && c < 0xDC00 && s[1] >= 0xDC00 && s[1] < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + ((uint32_t)s[1] - 0xDC00); s++; }
        if (c < 0x80) o[k++] = (char)c;
        else if (c < 0x800) { o[k++] = (char)(0xC0 | c >> 6); o[k++] = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { o[k++] = (char)(0xE0 | c >> 12); o[k++] = (char)(0x80 | (c >> 6 & 63)); o[k++] = (char)(0x80 | (c & 63)); }
        else { o[k++] = (char)(0xF0 | c >> 18); o[k++] = (char)(0x80 | (c >> 12 & 63)); o[k++] = (char)(0x80 | (c >> 6 & 63)); o[k++] = (char)(0x80 | (c & 63)); }
    }
    o[k] = 0;
}
static void wifi_esc(char *o, int n, const wchar_t *s) {
    char u[300]; to_utf8(u, sizeof u, s);
    int k = 0;
    for (const char *p = u; *p && k < n - 2; p++) { if (strchr("\\;,:\"", *p)) o[k++] = '\\'; o[k++] = *p; }
    o[k] = 0;
}
static void url_text(wchar_t *o, int n) { swprintf(o, n, L"%hs", A.url); }

static void build_qr(void) {
    char t[400];
    if (A.qrMode == QR_WIFI && A.hs == HSU_ON) {
        char s[160], p[200]; wifi_esc(s, sizeof s, A.ssid); wifi_esc(p, sizeof p, A.pass);
        snprintf(t, sizeof t, "WIFI:T:WPA;S:%s;P:%s;;", s, p);
    } else snprintf(t, sizeof t, "%s", A.url);
    if (strcmp(t, qrText)) { strcpy(qrText, t); if (!t[0] || !qr_encode(t, qrm, &qrn)) qrn = 0; qrT = now; }
}

static void draw_qr(int x, int y, int px, double t) {
    if (!qrn) return;
    int sc = px / (qrn + 4); if (sc < 2) sc = 2;
    int sz = (qrn + 4) * sc, ox = x + (px - sz) / 2, oy = y + (px - sz) / 2;
    double ap = clampd((now - qrT) / 0.5, 0, 1);
    g_fillch(ox, oy, sz, sz, 4, C_QRBG);
    int lim = (int)((qrn + qrn) * eoc(ap)) + 1;
    for (int j = 0; j < qrn; j++) for (int i = 0; i < qrn; i++)
        if (qrm[j * qrn + i] && i + j <= lim) g_fill(ox + (i + 2) * sc, oy + (j + 2) * sc, sc, sc, C_QRFG);
    int sl = (int)(fmod(t * 0.6, 1.0) * sz);
    int a = G.a; G.a = a / 5; g_fill(ox, oy + sl, sz, 2, C_OR); G.a = a;
    g_framech(ox - 3, oy - 3, sz + 6, sz + 6, 2, 6, C_OR);
    hit(ox, oy, sz, sz, ID_QR);
}

static int wrap1(int x, int y, int w, const wchar_t *s, uint32_t c) {
    wchar_t line[128] = L""; int n = 0;
    while (*s) {
        const wchar_t *e = s; while (*e && *e != L' ') e++;
        wchar_t cand[128]; swprintf(cand, 128, L"%ls%ls%.*ls", line, n ? L" " : L"", (int)(e - s), s);
        if (n && g_textw(cand, 1) > w) { g_text(x, y, line, 1, c); y += 11; swprintf(line, 128, L"%.*ls", (int)(e - s), s); }
        else wcscpy(line, cand);
        n = 1; s = *e ? e + 1 : e;
    }
    if (line[0]) { g_text(x, y, line, 1, c); y += 11; }
    return y;
}

static void phone_tab(int x0, int by, int bw, int bh, double t) {
    build_qr();
    int qs = 176, qx = x0 + 12, qy = by + (bh - qs) / 2;
    int rx = x0 + 12 + qs + 12, rw = x0 + bw - 10 - rx;
    if (!qrn) {
        g_icon(qx + qs / 2 - 18, qy + 50, &IC_WARN, 4, C_RED);
        g_textc(qx + qs / 2, qy + 100, T(S_HS_NA), 2, C_RED);
    } else draw_qr(qx, qy, qs, t);
    int y = by + 16;
    if (A.hs == HSU_ON) {
        const wchar_t *it[2] = {T(S_STEP1), T(S_STEP2)};
        for (int i = 0; i < 2; i++) {
            int on = A.qrMode == i, id = ID_QR_WIFI + i; float hvv = H(id);
            if (on) g_fill(rx, y - 4, rw, 20, C_OR); else g_rect(rx, y - 4, rw, 20, 2, mixc(C_ORDD, C_ORD, (int)(hvv * 256)));
            g_text(rx + 6, y + 2, it[i], 1, on ? C_BG : mixc(C_ORD, C_OR, (int)(hvv * 256)));
            hit(rx, y - 4, rw, 20, id);
            y += 24;
        }
        y += 4;
    }
    wchar_t e[40];
    if (A.hs == HSU_ON && A.qrMode == QR_WIFI) {
        y = wrap1(rx, y, rw, T(S_SCAN_WIFI), C_ORL) + 7;
        g_text(rx, y, T(S_NET), 1, C_ORD); y += 11;
        ellipsize(e, A.ssid, rw / 6); g_text(rx, y, e, 1, C_GRN); y += 16;
        g_text(rx, y, T(S_PASS), 1, C_ORD); y += 11;
        ellipsize(e, A.pass, rw / 6); g_text(rx, y, e, 1, C_GRN); y += 18;
        g_text(rx, y, L"→ 2", 1, C_ORDD);
    } else {
        y = wrap1(rx, y, rw, T(S_SCAN_PAGE), C_ORL) + 3;
        if (A.hs != HSU_ON) y = wrap1(rx, y, rw, T(S_SAME_NET), C_ORD) + 3;
        y += 4;
        y = wrap1(rx, y, rw, T(S_OR_TYPE), C_ORD) + 1;
        wchar_t u[100]; url_text(u, 100);
        const wchar_t *p = u; if (!wcsncmp(p, L"http://", 7)) p += 7;
        int per = rw / 6, len = (int)wcslen(p);
        for (int k = 0; k < len && k < per * 4; k += per) { g_textn(rx, y, p + k, per, 1, C_GRN); y += 11; }
        y += 8;
        link(rx, y, T(S_COPY_URL), 1, C_OR, C_ORL, ID_COPY); y += 16;
        if (A.nips > 1 && A.hs != HSU_ON) link(rx, y, T(S_CLICK_IP), 1, C_OR, C_ORL, ID_NEXT_IP);
    }
}

static void files_tab(int x0, int by, int bw, int bh, double t) {
    if (!A.nitems) {
        float hvv = H(ID_DROPZONE);
        int zx = x0 + 14, zy = by + 14, zw = bw - 28, zh = bh - 28;
        uint32_t c = mixc(C_ORD, C_OR, (int)(hvv * 256));
        if (hvv > 0.01f) { int a = G.a; G.a = (int)(a * hvv * 0.5); g_fill(zx, zy, zw, zh, C_ORDD); G.a = a; }
        int ph = (int)(t * 16);
        g_hdash(zx, zy, zw, 2, 8, 6, ph, c); g_hdash(zx, zy + zh - 2, zw, 2, 8, 6, -ph, c);
        g_vdash(zx, zy, zh, 2, 8, 6, -ph, c); g_vdash(zx + zw - 2, zy, zh, 2, 8, 6, ph, c);
        int bob = (int)lround(sin(t * 2.6) * 4);
        g_icon(x0 + bw / 2 - 12, zy + 28 + bob, &IC_PHONE, 4, mixc(C_OR, C_ORL, (int)(hvv * 256)));
        g_textc(x0 + bw / 2, zy + 98, T(S_DROP_1), 2, C_OR);
        g_textc(x0 + bw / 2, zy + 124, T(S_DROP_2), 1, C_ORD);
        hit(zx, zy, zw, zh, ID_DROPZONE);
        return;
    }
    int ly = by + 10, lh = ROWS * 24;
    hit(x0 + 4, ly - 4, bw - 8, lh + 4, ID_LIST);
    if (itemScroll > A.nitems - ROWS) itemScroll = A.nitems - ROWS;
    if (itemScroll < 0) itemScroll = 0;
    for (int r = 0; r < ROWS; r++) {
        int i = itemScroll + r;
        if (i >= A.nitems) break;
        Item *it = &A.items[i];
        int y = ly + r * 24;
        double ra = eoc((now - itemsT) * 5 - r * 0.15);
        int dx = (int)((1 - ra) * 30);
        int a0 = G.a; G.a = (int)(a0 * ra);
        float hvv = H(ID_ITEM0 + r);
        if (hvv > 0.01f) { int a = G.a; G.a = (int)(a * hvv * 0.6); g_fill(x0 + 6, y - 4, bw - 12, 22, C_ORDD); G.a = a; }
        hit(x0 + 6, y - 4, bw - 12, 22, ID_ITEM0 + r);
        g_icon(x0 + 14 + dx, y, &IC_FILE, 2, C_OR);
        wchar_t e[32], sz[32];
        const wchar_t *bn = wcsrchr(it->name, L'/'); bn = bn ? bn + 1 : it->name;
        ellipsize(e, bn, 17);
        g_text(x0 + 38 + dx, y + 1, e, 2, C_OR);
        if (hvv > 0.3f || H(ID_ITEMX0 + r) > 0.3f) {
            float hx = H(ID_ITEMX0 + r);
            g_icon(x0 + bw - 30, y + 1, &IC_CLOSE, 2, mixc(C_ORD, C_RED, (int)(hx * 256)));
            hit(x0 + bw - 36, y - 4, 26, 22, ID_ITEMX0 + r);
        } else { fmt_size(sz, 32, it->size); g_textr(x0 + bw - 14, y + 4, sz, 1, C_ORD); }
        G.a = a0;
    }
    if (A.nitems > ROWS) {
        int th = lh * ROWS / A.nitems, ty = ly + (lh - th) * itemScroll / (A.nitems - ROWS);
        g_fill(x0 + bw - 5, ly - 2, 2, lh, C_ORDD); g_fill(x0 + bw - 5, ty - 2, 2, th, C_OR);
    }
    int fy = by + bh - 36;
    g_hdash(x0 + 14, fy, bw - 28, 2, 2, 4, 0, C_ORDD);
    wchar_t s[64], sz[32]; fmt_size(sz, 32, A.totalBytes);
    swprintf(s, 64, L"%d %ls · %ls", A.nitems, T(S_FILES_N), sz);
    g_text(x0 + 16, fy + 13, s, 1, C_ORL);
    btn_frame(x0 + bw - 112, fy + 7, 46, 22, ID_ADD, C_OR, C_BOX, NULL, 2, &IC_PLUS);
    btn_frame(x0 + bw - 60, fy + 7, 46, 22, ID_CLEAR, C_OR, C_BOX, NULL, 2, &IC_CLOSE);
}

static void opt_tab(int x0, int by, int bw, int bh) {
    int y = by + 16;
    wchar_t e[40];
    g_textr(x0 + 104, y, T(S_OPT_NAME), 2, C_ORD); ellipsize(e, A.myName, 16); g_text(x0 + 116, y, e, 2, C_GRN); y += 20;
    g_textr(x0 + 104, y, T(S_FW), 1, C_ORDD);
    if (A.fw == 1) { g_icon(x0 + 116, y - 1, &IC_CHECK, 1, C_GRN); g_text(x0 + 128, y, T(S_FW_OK), 1, C_GRN); }
    else if (A.fw == 0) link(x0 + 116, y, T(S_FW_ALLOW), 1, C_GRN, C_GRNL, ID_FW);
    else g_text(x0 + 116, y, L"...", 1, C_ORD);
    y += 20;
    g_textr(x0 + 104, y, T(S_OPT_DIR), 2, C_ORD); ellipsize(e, A.recvDir, 16); g_text(x0 + 116, y, e, 2, C_OR); y += 22;
    link(x0 + 116, y, T(S_OPT_CHANGE), 1, C_GRN, C_GRNL, ID_DIR_CHANGE);
    link(x0 + 116 + g_textw(T(S_OPT_CHANGE), 1) + 18, y, T(S_OPT_OPEN), 1, C_OR, C_ORL, ID_DIR_OPEN);
    y += 22;
    g_hdash(x0 + 14, y - 4, bw - 28, 2, 2, 4, 0, C_ORDD); y += 8;
    checkbox(x0 + 18, y, A.hsOffOnExit, T(S_OPT_HSOFF), ID_OPT_HSOFF); y += 28;
    checkbox(x0 + 18, y, A.sound, T(S_OPT_SOUND), ID_OPT_SOUND); y += 30;
    g_text(x0 + 18, y, T(S_OPT_LANG), 2, C_ORD);
    const wchar_t *lg[3] = {L"RU", L"EN", L"中文"};
    segment(x0 + 140, y, lg, 3, A.lang, ID_LANG_RU);
    (void)bh;
}

static void hist_tab(int x0, int by, int bw, int bh, double t) {
    if (!A.nhist) {
        g_icon(x0 + bw / 2 - 18, by + 60 + (int)lround(sin(t * 2) * 3), &IC_CLOCK, 4, C_ORDD);
        g_textc(x0 + bw / 2, by + 120, T(S_HIST_EMPTY), 2, C_ORD);
        return;
    }
    int ly = by + 12;
    if (histScroll > A.nhist - ROWS - 1) histScroll = A.nhist - ROWS - 1;
    if (histScroll < 0) histScroll = 0;
    for (int r = 0; r < ROWS + 1; r++) {
        int i = histScroll + r;
        if (i >= A.nhist) break;
        Hist *h = &A.hist[i];
        int y = ly + r * 24, id = ID_HIST0 + r;
        uint32_t c = !h->ok ? C_RED : h->dir == DIR_UP ? C_GRN : C_OR;
        if (h->ok && h->path[0]) {
            float hvv = H(id);
            if (hvv > 0.01f) { int a = G.a; G.a = (int)(a * hvv * 0.6); g_fill(x0 + 6, y - 4, bw - 12, 22, C_ORDD); G.a = a; }
            hit(x0 + 6, y - 4, bw - 12, 22, id);
        }
        g_icon(x0 + 14, y, h->dir == DIR_UP ? &IC_DOWN : &IC_UP, 2, c);
        wchar_t e[24], w2[24], sz[24];
        ellipsize(w2, h->name, 14);
        g_text(x0 + 34, y + 1, w2, 2, c);
        ellipsize(e, h->who, 13);
        g_textr(x0 + bw - 14, y - 2, e, 1, C_ORL);
        fmt_size(sz, 24, h->bytes);
        g_textr(x0 + bw - 14, y + 9, sz, 1, C_ORD);
    }
    (void)bh;
}

static void left_panel(int x0, int y0, double t) {
    const Icon *ics[4] = {&IC_QR, &IC_PHONE, &IC_GEAR, &IC_CLOCK};
    for (int i = 0; i < 4; i++) {
        int tx = x0 + i * 46, on = tab == i, id = ID_TAB0 + i;
        float hvv = H(id);
        int ix = tx + 23 - ics[i]->w, iy = y0 + 18 - ics[i]->h;
        if (on) { g_fill(tx, y0, 46, 36, C_OR); g_icon(ix, iy, ics[i], 2, C_BG); }
        else {
            g_rect(tx, y0, 46, 36, 2, C_OR);
            if (hvv > 0) { int a = G.a; G.a = (int)(a * hvv); g_fill(tx + 2, y0 + 2, 42, 32, C_ORDD); G.a = a; }
            g_icon(ix, iy, ics[i], 2, C_OR);
        }
        hit(tx, y0, 46, 36, id);
    }
    static const int tl[4] = {S_TAB_PHONE, S_TAB_FILES, S_TAB_OPT, S_TAB_HIST};
    g_text(x0 + 194, y0 + 22, T(tl[tab]), 1, C_ORD);
    if (tab == 1 && A.nitems) {
        wchar_t s[16]; swprintf(s, 16, L"%d", A.nitems);
        int lx = x0 + 194 + g_textw(T(tl[tab]), 1) + 8;
        g_fill(lx, y0 + 19, g_textw(s, 1) + 8, 11, C_OR);
        g_text(lx + 4, y0 + 21, s, 1, C_BG);
    }
    int by = y0 + 34, bw = 330, bh = 218;
    g_rect(x0, by, bw, bh, 2, C_OR);
    if (tab == 0) phone_tab(x0, by, bw, bh, t);
    else if (tab == 1) files_tab(x0, by, bw, bh, t);
    else if (tab == 2) opt_tab(x0, by, bw, bh);
    else hist_tab(x0, by, bw, bh, t);
}

static const wchar_t *phone_name(void) {
    double best = -1; const wchar_t *n = NULL;
    for (int i = 0; i < A.nclients; i++) if (A.clients[i].seen > best) { best = A.clients[i].seen; n = A.clients[i].name; }
    return n;
}

static void device(int cx, int y, double t, uint32_t col) {
    int bw = 322, bh = 176;
    int x = cx - bw / 2;
    int ax = x + bw - 84, atop = y - 22;
    g_fill(ax, atop, 6, 24, C_PANEL);
    g_rect(ax, atop, 6, 24, 2, col);
    g_fillch(ax - 4, atop - 10, 14, 12, 3, col);
    g_fill(x + 34, y - 6, 56, 8, C_PANEL);
    g_rect(x + 34, y - 6, 56, 8, 2, col);
    if (hsA > 0.02) {
        for (int k = 0; k < 3; k++) {
            double ph = fmod(t * 0.9 + k / 3.0, 1.0);
            int r = 10 + (int)(ph * 18);
            int a0 = G.a; G.a = (int)(a0 * (1 - ph) * 0.9 * hsA);
            for (int sd = -1; sd <= 1; sd += 2)
                for (int j = -r / 3; j <= r / 3; j += 2) {
                    int qx = ax + 3 + sd * (int)lround(sqrt((double)r * r - j * j)), qy = atop - 4 + j;
                    g_fill(qx - 1, qy, 2, 2, A.hs == HSU_ON ? C_GRN : col);
                }
            G.a = a0;
        }
    }
    g_fillch(x, y, bw, bh, 22, mixc(C_PANEL, 0x1A0D04, 200));
    g_framech(x, y, bw, bh, 3, 22, col);
    g_framech(x + 6, y + 6, bw - 12, bh - 12, 1, 18, mixc(C_PANEL, col, 70));
    int lx = x + 18, ly = y + 14;
    g_fillch(lx, ly, 266, 138, 4, 0x150A02);
    g_framech(lx, ly, 266, 138, 2, 4, col);
    lcd_blit(lx + 5, ly + 5, 2, C_LCDBG, C_LCDFG);
    uint32_t led = C_ORDD;
    if (A.busy) led = ((int)(t * 14) + (rand() & 3)) & 1 ? C_ORL : C_ORDD;
    else if (A.result == RES_OK) led = C_GRN;
    else if (A.result == RES_ERR) led = ((int)(t * 4)) & 1 ? C_RED : C_REDD;
    else if (phones_online()) led = mixc(C_GRND, C_GRN, (int)(180 + 70 * sin(t * 2)));
    g_fill(x + 293, y + 26, 12, 12, led);
    g_rect(x + 291, y + 24, 16, 16, 2, col);
    for (int k = 0; k < 4; k++) g_fill(x + 293, y + 60 + k * 8, 12, 3, mixc(C_PANEL, col, 120));
    g_framech(x + 290, y + 104, 18, 34, 2, 5, col);
    wchar_t lab[48], e[24];
    const wchar_t *pn = phone_name();
    if (A.busy || A.result != RES_NONE) wcscpy(lab, A.jobWho[0] ? A.jobWho : APP_NAME);
    else if (pn && phones_online()) { ellipsize(e, pn, 20); swprintf(lab, 48, L"%ls", e); }
    else if (A.hs == HSU_ON) { ellipsize(e, A.ssid, 20); swprintf(lab, 48, L"%ls", e); }
    else wcscpy(lab, APP_NAME);
    g_textb(lx + 133 - g_textw(lab, 2) / 2 - 3, y + bh - 20, lab, 2, col);
}

static void ready_status(void);

void ui_init(void) { font_init(); tab = 0; ready_status(); }

static int hs_button_state(void) { return A.hs == HSU_STARTING || A.hs == HSU_STOPPING ? 2 : !A.hsAvail ? 3 : A.hs == HSU_ON ? 1 : 0; }

void ui_frame(double t, double dt, int Hh) {
    now = t;
    if (bootT0 < 0) bootT0 = t;
    double since = t - bootT0;
    nhits = 0;
    G.a = 256; G.ox = G.oy = 0; g_noclip();
    g_fill(0, 0, WIN_W, Hh, C_BG);

    if (A.nitems != lastNItems) { if (A.nitems > lastNItems) itemsT = t; lastNItems = A.nitems; }
    busyA = approach(busyA, (A.busy || A.result != RES_NONE) ? 1 : 0, 7, dt);
    logsA = approach(logsA, logsOpen ? 1 : 0, 10, dt);
    hsA = approach(hsA, A.hs == HSU_ON || A.hs == HSU_STARTING ? 1 : 0, 5, dt);
    for (int i = 0; i < ID_MAX; i++) hv[i] = (float)approach(hv[i], i == hoverId ? 1 : 0, 16, dt);

    double boot = eoc(since / 0.7);
    g_framech(4, 4, WIN_W - 8, Hh - 8, 2, 10, C_ORDD);
    {
        float h1 = H(ID_MIN), h2 = H(ID_CLOSE);
        if (h1 > 0.01f) { G.a = (int)(h1 * 256); g_fill(782, 12, 30, 26, C_ORDD); G.a = 256; }
        if (h2 > 0.01f) { G.a = (int)(h2 * 256); g_fill(816, 12, 30, 26, 0x6A1A10); G.a = 256; }
        g_icon(790, 18, &IC_MIN, 2, C_OR); hit(782, 12, 30, 26, ID_MIN);
        g_icon(824, 18, &IC_CLOSE, 2, h2 > 0.5f ? C_RED : C_OR); hit(816, 12, 30, 26, ID_CLOSE);
        g_textb(32, 18, APP_NAME, 2, C_ORD);
        g_icon(140, 17, &IC_PHONE, 1, C_ORDD);
    }

    int shx = 0;
    if (t - shakeT < 0.5) shx = (int)lround(sin((t - shakeT) * 60) * 10 * (1 - (t - shakeT) / 0.5));
    G.ox = shx;

    int px = 28, py = 42, pw = 804, ph = 404;
    Canvas sv = G;
    g_clip(px, py, pw, ph);
    draw_bg(px, py, pw, ph);
    G.cx0 = sv.cx0; G.cy0 = sv.cy0; G.cx1 = sv.cx1; G.cy1 = sv.cy1;
    {
        int lw = (int)(pw * boot), lh = (int)(ph * boot);
        g_fill(px, py, lw, 2, C_OR); g_fill(px + pw - lw, py + ph - 2, lw, 2, C_OR);
        g_fill(px, py + ph - lh, 2, lh, C_OR); g_fill(px + pw - 2, py, 2, lh, C_OR);
    }
    g_textr(px + pw - 12, py + 10, L"V" APP_VERSION, 1, C_ORD);

    double content = eoc((since - 0.35) / 0.6);
    double bA = eoc(busyA);
    lcd_render(t, since, dt);

    g_clip(px + 2, py + 2, pw - 4, ph - 4);
    G.a = (int)(256 * content * (1 - bA));
    if (G.a > 4) left_panel(56 - (int)(bA * 360) - (int)((1 - content) * 30), py + 30, t);

    G.a = (int)(256 * content * (1 - bA));
    if (G.a > 4) {
        g_textb(446, py + 30, APP_NAME, 4, C_OR);
        int cx = 668, np = phones_online();
        int on = A.hs == HSU_ON;
        g_fill(cx, py + 30, 104, 14, on ? C_GRND : C_ORDD);
        wchar_t s[48]; swprintf(s, 48, L"%ls: %ls", T(S_HS_CHIP), on ? L"ON" : A.hsAvail ? L"OFF" : L"-");
        g_text(cx + 4, py + 34, s, 1, on ? C_GRN : C_ORD);
        if (on && (int)(t * 1.2) % 6) g_icon(cx + 88, py + 32, &IC_WIFI, 1, C_GRN);
        swprintf(s, 48, L"%ls: %d", T(S_PHONES), np);
        g_fill(cx, py + 48, 104, 14, np ? C_GRND : C_ORDD);
        g_text(cx + 4, py + 52, s, 1, np ? C_GRN : C_ORD);
    }
    G.a = (int)(256 * bA);
    if (G.a > 4) {
        const wchar_t *title = A.result == RES_OK ? T(S_DONE) : A.result == RES_ERR ? T(S_ERROR) : A.result == RES_CANCEL ? T(S_CANCELLED) : T(A.dir == DIR_UP ? S_TITLE_UP : S_TITLE_DOWN);
        uint32_t tc = A.result == RES_OK ? C_GRN : A.result == RES_ERR ? C_RED : C_OR;
        g_textb(430 - (g_textw(title, 4) + (int)wcslen(title) * 2) / 2, py + 22 - (int)((1 - bA) * 20), title, 4, tc);
    }

    G.a = (int)(256 * content);
    int dcx = (int)(616 + (430 - 616) * bA), dy = py + 90;
    if (G.a > 4) device(dcx, dy - (int)((1 - content) * 20), t, phones_online() || A.busy || A.hs == HSU_ON ? C_OR : C_ORD);

    G.a = (int)(256 * content * (1 - bA));
    if (G.a > 4) {
        int bx = 478, by = py + 280, bw = 276, bh = 56, st = hs_button_state();
        const wchar_t *s = T(st == 0 ? S_HS_ON : st == 1 ? S_HS_OFF : st == 3 ? S_HS_NA : A.hs == HSU_STOPPING ? S_HS_STOPPING : S_HS_STARTING);
        int sc = g_textw(s, 3) + (int)wcslen(s) * 2 + 34 > bw - 20 ? 2 : 3;
        int tw = g_textw(s, sc) + (int)wcslen(s) * 2, iw = 26;
        if (st == 0 || st == 1) {
            float hvv = H(ID_HS);
            int press = pressId == ID_HS && hoverId == ID_HS;
            double pulse = st == 0 ? 0.5 + 0.5 * sin(t * 3.2) : 0;
            uint32_t fc = st == 0 ? C_GRN : C_OR, fl = st == 0 ? C_GRNL : C_ORL;
            uint32_t fill = st == 0 ? mixc(C_GRND, 0x1C6A26, (int)(pulse * 70 + hvv * 150)) : mixc(0x1A0D04, C_ORDD, (int)(hvv * 200));
            int yy = by + press * 2;
            if (st == 0) for (int k = 1; k <= 3; k++) { int a0 = G.a; G.a = (int)(a0 * (0.10 + 0.10 * pulse) / k); g_framech(bx - k * 3, yy - k * 3, bw + k * 6, bh + k * 6, 3, 8 + k * 3, C_GRN); G.a = a0; }
            g_fillch(bx, yy, bw, bh, 8, fill);
            g_framech(bx, yy, bw, bh, 3, 8, mixc(fc, fl, (int)(hvv * 256)));
            int sx = bx + (bw - tw - iw) / 2;
            g_icon(sx, yy + (bh - 14) / 2, &IC_WIFI, 2, mixc(fc, fl, (int)(hvv * 256)));
            g_textb(sx + iw, yy + (bh - 7 * sc) / 2 - 1, s, sc, mixc(fc, fl, (int)(hvv * 256)));
            hit(bx, by, bw, bh, ID_HS);
        } else {
            g_fillch(bx, by, bw, bh, 8, 0x120903);
            g_framech(bx, by, bw, bh, 3, 8, C_ORDD);
            int sx = bx + (bw - tw - iw) / 2;
            g_icon(sx, by + (bh - 14) / 2, &IC_WIFI, 2, st == 2 && ((int)(t * 4) & 1) ? C_OR : C_ORDD);
            g_textb(sx + iw, by + (bh - 7 * sc) / 2 - 1, s, sc, st == 2 ? C_ORD : C_ORDD);
        }
        const wchar_t *l1 = T(S_ADD_FILES), *l2 = T(S_OPEN_FOLDER);
        int w1 = g_textw(l1, 2), w2 = g_textw(l2, 2), gap = 24, lx = 616 - (w1 + w2 + gap) / 2, ly = py + 352;
        link(lx, ly, l1, 2, C_OR, C_ORL, ID_LINK_FILES);
        link(lx + w1 + gap, ly, l2, 2, C_OR, C_ORL, ID_LINK_DIR);
    }

    G.a = (int)(256 * bA);
    if (G.a > 4) {
        double p = A.total ? (double)A.done / (double)A.total : 0;
        if (A.result == RES_OK) p = 1;
        int by = py + 282 + (int)((1 - bA) * 30);
        progress_bar(230, by, 400, 46, p, t, 0);
        wchar_t s[200], sp[48] = L"", et[48] = L"", fn[40];
        if (A.result != RES_NONE) {
            wcsncpy(s, A.jobMsg, 199); s[199] = 0;
            if (!s[0]) wcscpy(s, T(A.result == RES_OK ? S_DONE : S_ERROR));
        } else {
            if (A.speed > 0.05) swprintf(sp, 48, L" · %.1f %ls", A.speed, T(S_SPEED));
            if (A.eta > 0.5 && A.eta < 360000) swprintf(et, 48, L" · %d:%02d", (int)A.eta / 60, (int)A.eta % 60);
            ellipsize(fn, A.curFile, 24);
            swprintf(s, 200, L"%u/%u %ls%ls%ls", A.fileIdx, A.fileCount, fn, sp, et);
        }
        wchar_t s2[70]; ellipsize(s2, s, 64);
        uint32_t sc = A.result == RES_ERR ? C_RED : A.result == RES_OK ? C_GRN : C_OR;
        g_textc(430, by + 58, s2, 2, sc);
        if (A.result == RES_NONE) {
            if (A.busy) btn_frame(370, by + 84, 120, 32, ID_CANCEL, C_OR, C_BOX, T(S_CANCEL), 2, NULL);
        } else if (A.result == RES_OK && A.dir == DIR_UP && A.lastFile[0]) {
            btn_frame(250, by + 84, 120, 32, ID_RESULT_OK, C_GRN, C_GRND, T(S_OKBTN), 2, NULL);
            btn_frame(390, by + 84, 220, 32, ID_SHOW_FILE, C_OR, C_BOX, T(S_SHOW_FILE), 2, &IC_FOLDER);
        } else btn_frame(370, by + 84, 120, 32, ID_RESULT_OK, A.result == RES_OK ? C_GRN : C_OR, A.result == RES_OK ? C_GRND : C_BOX, T(S_OKBTN), 2, NULL);
    }

    G.a = 256;
    for (int i = 0; i < nparts; i++) {
        Part *p = &parts[i];
        p->life -= (float)dt; p->vy += (float)(620 * dt); p->vx *= (float)(1 - 1.2 * dt);
        p->x += (float)(p->vx * dt); p->y += (float)(p->vy * dt);
        if (p->life <= 0 || p->y > py + ph) { parts[i--] = parts[--nparts]; continue; }
        G.a = p->life < 0.5f ? (int)(p->life * 512) : 256;
        g_fill((int)p->x, (int)p->y, p->s, p->s, p->c);
    }
    G.a = 256;
    G.cx0 = sv.cx0; G.cy0 = sv.cy0; G.cx1 = sv.cx1; G.cy1 = sv.cy1;
    G.ox = 0;

    G.a = (int)(256 * content);
    {
        int y = 456;
        float hvv = H(ID_LOGS);
        g_fillch(28, y, 108, 40, 4, mixc(C_BG, C_ORDD, (int)(hvv * 200)));
        g_framech(28, y, 108, 40, 2, 4, C_OR);
        g_icon(42, y + 16, logsOpen ? &IC_CHEVU : &IC_CHEVD, 2, C_OR);
        g_text(64, y + 13, T(S_LOGS), 2, C_OR);
        hit(28, y, 108, 40, ID_LOGS);
        int sk = A.busy ? ST_WARN : A.statusKind;
        uint32_t bc = sk == ST_ERR ? C_REDD : sk == ST_OK ? 0x0C2A0E : C_BAR;
        uint32_t tc = sk == ST_ERR ? C_RED : sk == ST_OK ? C_GRN : sk == ST_WARN ? C_YEL : C_OR;
        g_fill(148, y, 684, 40, bc);
        g_icon(160, y + 11, sk == ST_WARN || sk == ST_ERR ? &IC_WARN : sk == ST_OK ? &IC_CHECK : &IC_INFO, 2, tc);
        const wchar_t *st = A.busy ? T(S_DONT_CLOSE) : A.status;
        int n = (int)((t - A.statusT) * 70);
        wchar_t e[64]; ellipsize(e, st, 52);
        int ex = g_textn(190, y + 13, e, n, 2, tc);
        if (n < (int)wcslen(e) || ((int)(t * 2.5)) & 1) g_fill(ex, y + 13, 10, 14, tc);
    }

    if (Hh > WIN_H0 + 8) {
        int ly = 508, lh = Hh - 508 - 18;
        g_clip(0, 0, WIN_W, Hh - 10);
        g_fill(28, ly, 804, lh, 0x080402);
        g_rect(28, ly, 804, lh, 2, C_ORDD);
        hit(28, ly, 804, lh, ID_LOGAREA);
        int lines = (lh - 34) / 18, cnt = log_count();
        if (logScroll > cnt - lines) logScroll = cnt - lines;
        if (logScroll < 0) logScroll = 0;
        int first = cnt - lines - logScroll; if (first < 0) first = 0;
        Canvas s2 = G;
        g_clip(32, ly + 4, 796, lh - 30);
        for (int i = 0; i < lines && first + i < cnt; i++) {
            const wchar_t *l = log_line(first + i);
            uint32_t c = wcsstr(l, L"[ERR]") ? C_RED : wcsstr(l, L"[ OK]") ? C_GRN : C_OR;
            wchar_t e[72]; ellipsize(e, l, 66);
            g_text(40, ly + 10 + i * 18, e, 2, mixc(C_ORD, c, 200));
        }
        G.cx0 = s2.cx0; G.cy0 = s2.cy0; G.cx1 = s2.cx1; G.cy1 = s2.cy1;
        const wchar_t *ol = T(S_OPEN_LOG);
        int ow = g_textw(ol, 1);
        underline_text(430 - ow / 2, ly + lh - 18, ol, 1, mixc(C_OR, C_ORL, (int)(H(ID_LOG_OPEN) * 256)));
        hit(430 - ow / 2 - 6, ly + lh - 22, ow + 12, 18, ID_LOG_OPEN);
        g_noclip();
    }
    if (mx >= 0) hoverId = ui_hit(mx, my);
}

void ui_set_status(int kind, const wchar_t *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    wchar_t s[256]; vswprintf(s, 256, fmt, ap); va_end(ap);
    if (wcscmp(s, A.status) || kind != A.statusKind) { wcscpy(A.status, s); A.statusKind = kind; A.statusT = now; }
}
void ui_job_finished(int result) {
    A.result = result;
    if (result == RES_OK) { burst(430, 200, 90); burst(250, 260, 30); burst(610, 260, 30); plat_beep(1); ui_set_status(ST_OK, L"%ls", A.jobMsg[0] ? A.jobMsg : T(S_DONE)); }
    else if (result == RES_ERR) { shakeT = now; plat_beep(0); ui_set_status(ST_ERR, L"%ls", A.jobMsg[0] ? A.jobMsg : T(S_ERROR)); }
    else ui_set_status(ST_WARN, L"%ls", A.jobMsg[0] ? A.jobMsg : T(S_CANCELLED));
}
static void ready_status(void) {
    if (A.busy || A.result != RES_NONE) return;
    const wchar_t *pn = phone_name();
    if (pn && phones_online()) ui_set_status(ST_OK, L"%ls: %ls", pn, T(S_ST_PHONE));
    else if (!A.url[0]) ui_set_status(ST_WARN, L"%ls", T(S_ST_NO_NET));
    else if (A.hs == HSU_ON) ui_set_status(ST_OK, L"%ls", T(S_ST_HS_READY));
    else ui_set_status(ST_INFO, L"%ls", T(S_ST_READY));
}
void ui_items_changed(void) { if (!A.busy && A.result == RES_NONE && A.nitems) ui_set_status(ST_OK, L"%ls: %d %ls", T(S_SHARED), A.nitems, T(S_FILES_N)); }
void ui_phone(const wchar_t *name) { (void)name; ready_status(); }
void ui_qr_changed(void) {
    if (A.hs == HSU_ON && phones_online()) A.qrMode = QR_PAGE;
    ready_status();
}
int ui_logs_open(void) { return logsOpen; }
double ui_logs_anim(void) { return logsA; }

void ui_mouse_move(int x, int y) { mx = x; my = y; hoverId = ui_hit(x, y); }
void ui_mouse_down(int x, int y) { mx = x; my = y; pressId = ui_hit(x, y); }
static void action(int id);
void ui_mouse_up(int x, int y) {
    int id = ui_hit(x, y);
    if (id && id == pressId) action(id);
    pressId = 0;
}
void ui_wheel(int d) {
    int h = ui_hit(mx, my), st = d > 0 ? -1 : 1;
    if (h == ID_LIST || (h >= ID_ITEM0 && h < ID_HIST0)) itemScroll += st;
    else if (tab == 3 && h >= ID_HIST0 && h < ID_MAX) histScroll += st;
    else { logScroll += d > 0 ? 3 : -3; if (logScroll < 0) logScroll = 0; }
}

void ui_key(int vk) {
    if (vk == 27) { if (A.result != RES_NONE && !A.busy) { A.result = RES_NONE; ready_status(); } }
    else if (vk == 13) { if (A.result != RES_NONE && !A.busy) action(ID_RESULT_OK); }
    else if (vk == 'O') { if (!A.busy) { tab = 1; plat_pick_files(); } }
    else if (vk == 'H') action(ID_HS);
    else if (vk == 'L') action(ID_LOGS);
    else if (vk == 0x2E) { if (!A.busy && tab == 1) plat_clear_items(); }
    else if (vk == 9) { if (!A.busy) tab = (tab + 1) % 4; }
}

static void action(int id) {
    if (A.busy && id != ID_CANCEL && id != ID_LOGS && id != ID_MIN && id != ID_CLOSE && id != ID_LOG_OPEN) return;
    switch (id) {
    case ID_MIN: plat_minimize(); break;
    case ID_CLOSE: plat_close(); break;
    case ID_TAB0: case ID_TAB1: case ID_TAB2: case ID_TAB3: tab = id - ID_TAB0; break;
    case ID_DROPZONE: case ID_ADD: plat_pick_files(); break;
    case ID_LINK_FILES: tab = 1; plat_pick_files(); break;
    case ID_LINK_DIR: plat_open_dir(A.recvDir); break;
    case ID_CLEAR: plat_clear_items(); break;
    case ID_HS: { int st = hs_button_state(); if (st == 0) { plat_hotspot(1); A.qrMode = QR_WIFI; tab = 0; } else if (st == 1) plat_hotspot(0); break; }
    case ID_QR_WIFI: case ID_QR_PAGE: A.qrMode = id - ID_QR_WIFI; break;
    case ID_COPY: case ID_QR: plat_copy_url(); ui_set_status(ST_OK, L"%ls: %hs", T(S_COPIED), A.url); break;
    case ID_NEXT_IP: plat_next_ip(); break;
    case ID_LOGS: logsOpen = !logsOpen; break;
    case ID_CANCEL: plat_cancel(); break;
    case ID_RESULT_OK: A.result = RES_NONE; ready_status(); break;
    case ID_SHOW_FILE: plat_show_file(A.lastFile); A.result = RES_NONE; ready_status(); break;
    case ID_OPT_SOUND: A.sound = !A.sound; plat_save_settings(); if (A.sound) plat_beep(1); break;
    case ID_OPT_HSOFF: A.hsOffOnExit = !A.hsOffOnExit; plat_save_settings(); break;
    case ID_LANG_RU: case ID_LANG_EN: case ID_LANG_ZH: A.lang = id - ID_LANG_RU; plat_save_settings(); ready_status(); break;
    case ID_DIR_CHANGE: plat_pick_dir(); break;
    case ID_DIR_OPEN: plat_open_dir(A.recvDir); break;
    case ID_FW: plat_firewall(); break;
    case ID_LOG_OPEN: plat_open_log(); break;
    default:
        if (id >= ID_ITEMX0 && id < ID_ITEMX0 + ROWS) plat_remove_item(itemScroll + id - ID_ITEMX0);
        else if (id >= ID_HIST0 && id < ID_MAX) { int i = histScroll + id - ID_HIST0; if (i < A.nhist && A.hist[i].ok && A.hist[i].path[0]) plat_show_file(A.hist[i].path); }
    }
}
