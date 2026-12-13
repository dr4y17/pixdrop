#include "app.h"
#include "gfx.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

#define LW 128
#define LH 64
static uint8_t fb[LH][LW];
static float persist[LH][LW];

enum { SC_BOOT, SC_WAIT, SC_HSWAIT, SC_HELLO, SC_UP, SC_DOWN, SC_DONE, SC_ERR };

static void lp(int x, int y, int v) { if (x >= 0 && y >= 0 && x < LW && y < LH) fb[y][x] = (uint8_t)v; }
static void lfill(int x, int y, int w, int h, int v) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) lp(x + i, y + j, v); }
static void lrect(int x, int y, int w, int h) { lfill(x, y, w, 1, 1); lfill(x, y + h - 1, w, 1, 1); lfill(x, y, 1, h, 1); lfill(x + w - 1, y, 1, h, 1); }
static void lhdots(int x, int y, int w, int ph) { for (int i = 0; i < w; i++) if (((i + ph) % 4) < 2) lp(x + i, y, 1); }
static int lcd_v;
static void lfillc(int x, int y, int w, int h, uint32_t c) { (void)c; lfill(x, y, w, h, lcd_v); }
static int ltext(int x, int y, const wchar_t *s, int sc, int v) {
    lcd_v = v;
    for (; *s; s++) x += font_char(x, y, *s, sc, 0, 1, lfillc);
    return x;
}
static int ltw(const wchar_t *s, int sc) { return g_textw(s, sc); }
static void ltextc(int cx, int y, const wchar_t *s, int sc) { ltext(cx - ltw(s, sc) / 2, y, s, sc, 1); }

static void mascot(int x, int y, double t, int mood, int legs) {
    int w = 26, h = 19;
    lfill(x, y, w, h, 0);
    lrect(x, y, w, h);
    for (int k = 0; k <= 12; k++) { lp(x + k, y + k * 8 / 12, 1); lp(x + w - 1 - k, y + k * 8 / 12, 1); }
    int ex = x + 7, ey = y + 11;
    int blink = fmod(t, 3.3) > 3.15;
    if (mood == 2) {
        for (int e = 0; e < 2; e++) { int cx = ex + e * 9; lp(cx, ey, 1); lp(cx + 2, ey, 1); lp(cx + 1, ey + 1, 1); lp(cx, ey + 2, 1); lp(cx + 2, ey + 2, 1); }
        lfill(x + 10, y + 16, 6, 1, 1);
    } else if (mood == 1) {
        for (int e = 0; e < 2; e++) { int cx = ex + e * 9; lp(cx, ey + 1, 1); lp(cx + 1, ey, 1); lp(cx + 2, ey + 1, 1); }
        lp(x + 9, y + 14, 1); lp(x + 16, y + 14, 1); lfill(x + 10, y + 15, 6, 1, 1);
    } else if (mood == 3) {
        for (int e = 0; e < 2; e++) lfill(ex + e * 9, ey + 1, 3, 1, 1);
        lfill(x + 11, y + 15, 4, 1, 1);
    } else {
        for (int e = 0; e < 2; e++) {
            if (blink) lfill(ex + e * 9, ey + 2, 3, 1, 1);
            else { lfill(ex + e * 9, ey, 3, 3, 1); lp(ex + e * 9 + (mood == 4 ? 2 : 1), ey + 1, 0); }
        }
        lfill(x + 11, y + 15, 4, 1, 1);
    }
    if (legs) {
        int a = (int)(t * 6) & 1, l2 = legs == 2;
        lfill(x + 7, y + h, 1, 3 - (l2 && a), 1); lfill(x + 6, y + h + 3 - (l2 && a), 2, 1, 1);
        lfill(x + 18, y + h, 1, 3 - (l2 && !a), 1); lfill(x + 18, y + h + 3 - (l2 && !a), 2, 1, 1);
    }
}

static void monitor(int x, int y, int lit, double t) {
    lfill(x, y, 26, 18, 0);
    lrect(x, y, 26, 18); lrect(x + 2, y + 2, 22, 14);
    if (lit) for (int j = 0; j < 3; j++) lfill(x + 5, y + 5 + j * 3, 6 + ((int)(t * 3 + j * 2) % 12), 1, 1);
    lfill(x + 11, y + 18, 4, 2, 1); lfill(x + 7, y + 20, 12, 1, 1);
}

int phones_online(void);

static void phone(int x, int y, int scr) {
    lfill(x, y, 15, 24, 0);
    lrect(x, y, 15, 24);
    lfill(x + 5, y + 1, 5, 1, 1);
    lrect(x + 2, y + 3, 11, 16);
    if (scr) lfill(x + 4, y + 5, 7, 12, 1);
    lfill(x + 6, y + 21, 3, 1, 1);
}

static void topbar(double t, double prog, int showProg) {
    ltext(2, 1, APP_NAME, 1, 1);
    lfill(0, 9, LW, 1, 1);
    int ax = LW - 30;
    if (A.hs == HSU_ON || A.hs == HSU_STARTING) {
        int ph = (int)(t * 3) % 4;
        for (int k = 0; k < 3; k++) { int on = A.hs == HSU_ON || ph > k; int r = 2 + k * 2; if (on) { lfill(ax + 6 - r, 7 - r, r * 2 + 1, 1, 1); } }
        lp(ax + 6, 7, 1);
    }
    if (showProg) { lrect(LW - 13, 1, 12, 7); lfill(LW - 11, 3, (int)(8 * prog + 0.5), 3, 1); }
    else { wchar_t n[8]; swprintf(n, 8, L"%d", phones_online()); ltext(LW - 9, 1, n, 1, 1); }
}

static void marquee(int y, const wchar_t *s, double t) {
    int w = ltw(s, 1);
    if (w <= LW - 4) { ltextc(LW / 2, y, s, 1); return; }
    int off = (int)(t * 24) % (w + 40);
    ltext(2 - off, y, s, 1, 1);
    ltext(2 - off + w + 40, y, s, 1, 1);
}

static double sat(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static const wchar_t *pname(void) {
    double best = -1; const wchar_t *n = L"";
    for (int i = 0; i < A.nclients; i++) if (A.clients[i].seen > best) { best = A.clients[i].seen; n = A.clients[i].name; }
    return n;
}

static int scene(double since) {
    if (since < 1.2) return SC_BOOT;
    if (A.busy || A.result != RES_NONE) {
        if (A.result == RES_OK) return SC_DONE;
        if (A.result != RES_NONE) return SC_ERR;
        return A.dir == DIR_UP ? SC_UP : SC_DOWN;
    }
    if (A.hs == HSU_STARTING || A.hs == HSU_STOPPING) return SC_HSWAIT;
    if (phones_online()) return SC_HELLO;
    return SC_WAIT;
}

void lcd_render(double t, double since, double dt) {
    memset(fb, 0, sizeof fb);
    int sc = scene(since);
    double prog = A.total ? (double)A.done / (double)A.total : 0;
    if (prog > 1) prog = 1;
    wchar_t buf[96];
    switch (sc) {
    case SC_BOOT: {
        double p = since / 1.2;
        int rows = (int)(sat(p * 1.6) * LH);
        for (int y = 0; y < rows; y++) if ((y & 1) == 0) lhdots(0, y, LW, y);
        if (p > 0.45) {
            int n = (int)((p - 0.45) / 0.55 * 12);
            wchar_t s[16]; wcsncpy(s, APP_NAME, 15); s[n < 15 ? n : 15] = 0;
            lfill(20, 22, 88, 20, 0); lrect(20, 22, 88, 20);
            ltextc(LW / 2, 29, s, 1);
        }
        break;
    }
    case SC_WAIT: {
        topbar(t, 0, 0);
        int bob = (int)lround(sin(t * 2.4) * 1.5);
        mascot(6, 20 + bob, t, 0, 1);
        int jy = (int)lround(fabs(sin(t * 3)) * -3);
        phone(104, 14 + jy, 0);
        if (((int)(t * 2)) & 1) ltext(108, 21 + jy, L"?", 1, 1);
        ltext(38, 18, T(S_LCD_SCAN), 1, 1);
        if (A.hs == HSU_ON) ltext(38, 30, T(S_LCD_WIFI), 1, 1);
        else { int n = (int)(t * 3) % 4; wchar_t d[5] = L"...."; d[n] = 0; ltext(38, 30, d, 1, 1); }
        lfill(0, 46, LW, 1, 1);
        if (A.hs == HSU_ON) marquee(51, A.ssid, t);
        else { wchar_t u[100]; swprintf(u, 100, L"%hs", A.url[0] ? A.url + 7 : ""); marquee(51, u, t); }
        break;
    }
    case SC_HSWAIT: {
        topbar(t, 0, 0);
        mascot(6, 15, t, 3, 2);
        for (int k = 0; k < 4; k++) {
            double ph = fmod(t * 0.8 + k / 4.0, 1.0);
            int r = 2 + (int)(ph * 16);
            if (ph < 0.85) for (int a = -r; a <= r; a += 2) { lp(84 + a, 30 - (int)lround(sqrt((double)(r * r - a * a)) * 0.7), 1); }
        }
        lfill(81, 31, 7, 3, 1);
        lfill(0, 45, LW, 1, 1);
        ltextc(LW / 2, 51, T(S_LCD_HSWAIT), 1);
        break;
    }
    case SC_HELLO: {
        topbar(t, 0, 0);
        int wave = ((int)(t * 4)) & 1;
        mascot(10, 16 + (int)lround(sin(t * 2.0)), t, 1, 1);
        lp(37, 20 - wave, 1); lp(38, 19 - wave * 2, 1); lp(39, 18 - wave, 1);
        phone(100, 14, 1);
        for (int i = 0; i < 18; i++) if (((i + (int)(t * 8)) % 4) < 2) lp(54 + i * 2, 26, 1);
        ltext(48, 14, T(S_LCD_HELLO), 1, 1);
        lfill(0, 45, LW, 1, 1);
        marquee(51, pname(), t);
        break;
    }
    case SC_UP: case SC_DOWN: {
        topbar(t, prog, 1);
        swprintf(buf, 96, L"%d%%", (int)(prog * 100));
        ltextc(LW / 2, 12, buf, 2);
        int up = sc == SC_UP;
        if (up) { phone(6, 14, 1); monitor(96, 15, 1, t); }
        else { monitor(4, 15, 1, t); phone(106, 14, 1); }
        for (int k = 0; k < 6; k++) {
            double ph = fmod(t * 1.4 + k / 6.0, 1.0);
            int bx = (up ? 26 : 34) + (int)(ph * 58);
            int by = 36 + (int)lround(sin(ph * 3.1416) * -4);
            lrect(bx, by, 6, 4); lp(bx + 2, by + 1, 1); lp(bx + 3, by + 1, 1);
        }
        lfill(0, 45, LW, 1, 1);
        if (A.speed > 0.05) swprintf(buf, 96, L"%.1f %ls", A.speed, T(S_SPEED));
        else wcscpy(buf, L"…");
        ltextc(LW / 2, 51, buf, 1);
        break;
    }
    case SC_DONE: {
        topbar(t, 1, 1);
        double j = fabs(sin(t * 5.0));
        mascot(10, 30 - (int)lround(j * 10), t, 1, 1);
        for (int k = 0; k < 6; k++) {
            double ph = fmod(t * 1.5 + k * 0.19, 1.0);
            if (ph > 0.6) continue;
            int sx = 6 + (k * 37) % 40, sy = 12 + (k * 23) % 20;
            lp(sx, sy - 1, 1); lp(sx, sy + 1, 1); lp(sx - 1, sy, 1); lp(sx + 1, sy, 1);
        }
        ltext(44, 20, T(S_LCD_DONE), 2, 1);
        swprintf(buf, 96, L"%u %ls", A.okCount, T(S_FILES_N));
        ltext(48, 44, buf, 1, 1);
        break;
    }
    case SC_ERR: {
        topbar(t, 0, 0);
        int sh = ((int)(t * 20) & 1);
        mascot(8 + sh, 18, t, 2, 1);
        ltext(42, 18, A.result == RES_CANCEL ? T(S_CANCELLED) : T(S_LCD_ERR), A.result == RES_ERR ? 2 : 1, 1);
        lfill(0, 47, LW, 1, 1);
        marquee(52, A.jobMsg[0] ? A.jobMsg : T(S_ERROR), t);
        break;
    }
    }
    float up = (float)(dt * 30), dn = (float)(dt * 22);
    if (up > 1) up = 1;
    if (dn > 1) dn = 1;
    for (int y = 0; y < LH; y++) for (int x = 0; x < LW; x++) {
        float v = persist[y][x], tg = fb[y][x] ? 1.f : 0.f;
        v += (tg - v) * (tg > v ? up : dn);
        persist[y][x] = v;
    }
}

void lcd_blit(int x0, int y0, int sc, uint32_t bg, uint32_t fg) {
    for (int y = 0; y < LH; y++) for (int x = 0; x < LW; x++) {
        int a = (int)(persist[y][x] * 256);
        uint32_t c = mixc(bg, fg, a);
        g_fill(x0 + x * sc, y0 + y * sc, sc, sc, c);
        if (sc > 1 && a < 128) g_px(x0 + x * sc + sc - 1, y0 + y * sc + sc - 1, mixc(bg, 0x000000, 20));
    }
}
