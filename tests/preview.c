#include "../src/app.h"
#include "../src/gfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

static wchar_t logs[64][200];
static int nl;
void log_add(const wchar_t *tag, const wchar_t *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    wchar_t m[160]; vswprintf(m, 160, fmt, ap); va_end(ap);
    swprintf(logs[nl % 64], 200, L"[12:%02d:%02d] [%ls] %ls", nl / 6, (nl * 7) % 60, tag, m);
    nl++;
}
int log_count(void) { return nl < 64 ? nl : 64; }
const wchar_t *log_line(int i) { return logs[i]; }
void plat_minimize(void) {}
void plat_close(void) {}
void plat_pick_files(void) {}
void plat_pick_dir(void) {}
void plat_open_dir(const wchar_t *d) { (void)d; }
void plat_show_file(const wchar_t *d) { (void)d; }
void plat_cancel(void) {}
void plat_open_log(void) {}
void plat_save_settings(void) {}
void plat_beep(int k) { (void)k; }
void plat_remove_item(int i) { (void)i; }
void plat_clear_items(void) {}
void plat_hotspot(int on) { (void)on; }
void plat_firewall(void) {}
void plat_copy_url(void) {}
void plat_next_ip(void) {}

static double Tm;
static int phonesOn;
int phones_online(void) { return phonesOn; }

static uint32_t fb[WIN_W * (WIN_H0 + LOGS_H)];
static const char *outdir;
static int animOn, animN;
static double animNext;

static void save(const char *name, int h) {
    char fn[512]; snprintf(fn, sizeof fn, "%s/%s.ppm", outdir, name);
    FILE *f = fopen(fn, "wb");
    fprintf(f, "P6 %d %d 255\n", WIN_W, h);
    for (int i = 0; i < WIN_W * h; i++) { uint32_t c = fb[i]; fputc(c >> 16, f); fputc((c >> 8) & 255, f); fputc(c & 255, f); }
    fclose(f);
}
static void run(double dur, int h) {
    for (double e = 0; e < dur; e += 1 / 60.0) {
        Tm += 1 / 60.0;
        g_init(fb, WIN_W, h);
        ui_frame(Tm, 1 / 60.0, h);
        if (animOn && Tm >= animNext) { char n[32]; snprintf(n, 32, "anim_%04d", animN++); save(n, h); animNext += 1 / 15.0; }
    }
}
static void base(int lang) {
    memset(&A, 0, sizeof A); A.lang = lang; A.sound = 1; A.fw = 0; A.hsOffOnExit = 1;
    phonesOn = 0;
    wcscpy(A.myName, L"STUDIO-PC");
    wcscpy(A.recvDir, L"C:\\Users\\User\\Downloads\\PixDrop");
    wcscpy(A.ips[0], L"192.168.1.20"); A.nips = 2; wcscpy(A.ips[1], L"10.0.0.5");
    A.port = 47830; strcpy(A.token, "K7M2Q9XB4T");
    strcpy(A.url, "http://192.168.1.20:47830/s/K7M2Q9XB4T");
    A.hs = HSU_OFF; A.hsAvail = 1;
    wcscpy(A.ssid, L"STUDIO-PC 4821"); wcscpy(A.pass, L"8m3K29xq");
    ui_init(); ui_qr_changed();
}
static void hs_on(void) {
    A.hs = HSU_ON; wcscpy(A.hsIp, L"192.168.137.1");
    strcpy(A.url, "http://192.168.137.1:47830/s/K7M2Q9XB4T"); A.qrMode = QR_WIFI; ui_qr_changed();
}
static void phone_on(void) {
    A.nclients = 1; A.clients[0].kind = 0; wcscpy(A.clients[0].name, L"iPhone 23"); A.clients[0].seen = 1e9;
    phonesOn = 1; ui_phone(L"iPhone 23");
}
static void share(void) {
    static const wchar_t *n[] = {L"presentation_final.pdf", L"holiday_video.mp4", L"tickets.pdf", L"Music/track01.mp3", L"photos.zip"};
    static const uint64_t s[] = {4718592, 734003200, 220000, 8100000, 152043520};
    for (int i = 0; i < 5; i++) { wcscpy(A.items[i].name, n[i]); A.items[i].size = s[i]; A.totalBytes += s[i]; }
    A.nitems = 5;
}
static void hist(void) {
    static const wchar_t *n[] = {L"IMG_4821.HEIC", L"IMG_4822.HEIC", L"VID_0193.MOV", L"holiday_video.mp4", L"scan.pdf"};
    static const uint64_t s[] = {2311000, 2290000, 184000000, 734003200, 913000};
    for (int i = 0; i < 5; i++) { Hist *h = &A.hist[i]; h->dir = i == 3 ? DIR_DOWN : DIR_UP; h->ok = i != 4; wcscpy(h->name, n[i]); wcscpy(h->who, L"iPhone 23"); h->bytes = s[i]; wcscpy(h->path, L"x"); }
    A.nhist = 5;
}
static void xfer(int dir, double p, const wchar_t *f, uint32_t i, uint32_t n) {
    A.busy = 1; A.dir = dir; A.result = RES_NONE; A.total = 400ull << 20; A.done = (uint64_t)(A.total * p);
    A.fileIdx = i; A.fileCount = n; wcscpy(A.curFile, f); A.speed = dir == DIR_UP ? 11.4 : 23.8; A.eta = 21; wcscpy(A.jobWho, L"iPhone 23");
}
extern void ui_key(int vk);
static void click(int x, int y) { ui_mouse_down(x, y); ui_mouse_up(x, y); }

int main(int argc, char **argv) {
    outdir = argc > 1 ? argv[1] : ".";
    font_init();
    animOn = 1; animNext = 0;
    base(1); Tm = 0; run(3.0, WIN_H0);
    hs_on(); A.hs = HSU_STARTING; run(1.2, WIN_H0); hs_on(); run(2.5, WIN_H0);
    click(56 + 200, 72 + 34 + 16 + 24 + 6); run(1.6, WIN_H0);
    phone_on(); run(2.0, WIN_H0);
    for (int k = 0; k <= 60; k++) { xfer(DIR_UP, k / 60.0, L"IMG_4821.HEIC", 1 + k / 20, 3); run(1 / 15.0 * 1.5, WIN_H0); }
    A.busy = 0; A.okCount = 3; A.result = RES_OK; wcscpy(A.jobMsg, L"Received 3 files, 400.0 MB"); A.lastFile[0] = L'x'; ui_job_finished(RES_OK); run(2.5, WIN_H0);
    animOn = 0;

    const char *suf[3] = {"ru", "en", "zh"};
    for (int L = 0; L < 3; L++) {
        char n[64];
        base(L); Tm = 100; run(2.5, WIN_H0); snprintf(n, 64, "lan_%s", suf[L]); save(n, WIN_H0);
        hs_on(); run(1.5, WIN_H0); snprintf(n, 64, "wifi_%s", suf[L]); save(n, WIN_H0);
        A.qrMode = QR_PAGE; run(1.0, WIN_H0); snprintf(n, 64, "page_%s", suf[L]); save(n, WIN_H0);
        phone_on(); run(1.0, WIN_H0); snprintf(n, 64, "phone_%s", suf[L]); save(n, WIN_H0);
        share(); ui_key(9); run(1.2, WIN_H0); snprintf(n, 64, "files_%s", suf[L]); save(n, WIN_H0);
        ui_key(9); run(0.8, WIN_H0); snprintf(n, 64, "settings_%s", suf[L]); save(n, WIN_H0);
        hist(); ui_key(9); run(0.8, WIN_H0); snprintf(n, 64, "history_%s", suf[L]); save(n, WIN_H0);
        xfer(DIR_UP, 0.43, L"VID_0193.MOV", 2, 5); run(1.5, WIN_H0); snprintf(n, 64, "up_%s", suf[L]); save(n, WIN_H0);
        xfer(DIR_DOWN, 0.71, L"holiday_video.mp4", 1, 1); run(1.0, WIN_H0); snprintf(n, 64, "down_%s", suf[L]); save(n, WIN_H0);
        A.busy = 0; A.okCount = 5; wcscpy(A.jobMsg, L == 0 ? L"Принято 5 файлов, 400.0 MB" : L == 1 ? L"Received 5 files, 400.0 MB" : L"已接收 5 个文件, 400.0 MB"); A.lastFile[0] = L'x'; ui_job_finished(RES_OK); run(1.2, WIN_H0); snprintf(n, 64, "done_%s", suf[L]); save(n, WIN_H0);
        A.result = RES_NONE; A.hs = HSU_OFF; A.hsAvail = 0; strcpy(A.url, "http://192.168.1.20:47830/s/K7M2Q9XB4T"); phonesOn = 0; ui_key(9); ui_qr_changed(); run(1.0, WIN_H0); snprintf(n, 64, "nowifi_%s", suf[L]); save(n, WIN_H0);
    }
    printf("%d frames\n", animN);
    return 0;
}
