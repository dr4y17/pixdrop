#pragma once
#include <stdint.h>
#include <wchar.h>

#define APP_NAME    L"PIXDROP"
#define APP_VERSION L"1.0.0"

#define WIN_W   860
#define WIN_H0  540
#define LOGS_H  236

#define MAX_ITEMS   512
#define MAX_CLIENTS 16
#define MAX_HIST    64
#define MAX_IPS     8

typedef struct { wchar_t name[260]; wchar_t path[520]; uint64_t size; } Item;
typedef struct { uint32_t ip; int kind; double seen, first; wchar_t name[48]; } Client;
typedef struct { int dir, ok; wchar_t name[260]; wchar_t who[48]; uint64_t bytes; wchar_t path[520]; } Hist;

enum { RES_NONE, RES_OK, RES_ERR, RES_CANCEL };
enum { ST_INFO, ST_OK, ST_WARN, ST_ERR };
enum { DIR_UP, DIR_DOWN };
enum { HSU_NONE, HSU_OFF, HSU_STARTING, HSU_ON, HSU_STOPPING };
enum { QR_WIFI, QR_PAGE };

typedef struct {
    Item items[MAX_ITEMS]; int nitems; uint64_t totalBytes; volatile int itemsRev;
    Client clients[MAX_CLIENTS]; int nclients;
    int lang, sound, fw, hsOffOnExit;
    wchar_t myName[64]; wchar_t recvDir[520];
    wchar_t ips[MAX_IPS][20]; int nips, ipSel; wchar_t hsIp[20];
    uint16_t port; char token[16]; char url[96];
    int hs, hsAvail, hsCap, hsClients, hsByUs, qrMode;
    wchar_t ssid[64]; wchar_t pass[80]; wchar_t hsErr[160];
    volatile int busy, dir, result, active;
    volatile uint64_t done, total;
    volatile uint32_t fileIdx, fileCount, okCount, errCount;
    double speed, eta;
    wchar_t curFile[260]; wchar_t jobWho[48]; wchar_t jobMsg[256]; wchar_t lastFile[520];
    Hist hist[MAX_HIST]; int nhist;
    wchar_t status[256]; int statusKind; double statusT;
} App;

extern App A;

void log_add(const wchar_t *tag, const wchar_t *fmt, ...);
int  log_count(void);
const wchar_t *log_line(int i);

void plat_minimize(void);
void plat_close(void);
void plat_pick_files(void);
void plat_pick_dir(void);
void plat_open_dir(const wchar_t *dir);
void plat_show_file(const wchar_t *path);
void plat_cancel(void);
void plat_open_log(void);
void plat_save_settings(void);
void plat_beep(int kind);
void plat_remove_item(int i);
void plat_clear_items(void);
void plat_hotspot(int on);
void plat_firewall(void);
void plat_copy_url(void);
void plat_next_ip(void);

void ui_init(void);
void ui_frame(double t, double dt, int h);
int  ui_hit(int x, int y);
void ui_mouse_move(int x, int y);
void ui_mouse_down(int x, int y);
void ui_mouse_up(int x, int y);
void ui_wheel(int delta);
void ui_key(int vk);
void ui_set_status(int kind, const wchar_t *fmt, ...);
void ui_job_finished(int result);
void ui_items_changed(void);
void ui_phone(const wchar_t *name);
void ui_qr_changed(void);
int  ui_logs_open(void);
double ui_logs_anim(void);

enum {
    S_TAB_PHONE, S_TAB_FILES, S_TAB_OPT, S_TAB_HIST,
    S_DROP_1, S_DROP_2, S_FILES_N, S_LOGS,
    S_HS_ON, S_HS_OFF, S_HS_STARTING, S_HS_STOPPING, S_HS_NA,
    S_HS_CHIP, S_PHONES, S_STEP1, S_STEP2, S_SCAN_WIFI, S_SCAN_PAGE, S_OR_TYPE, S_SAME_NET, S_CLICK_IP,
    S_NET, S_PASS, S_ADD_FILES, S_OPEN_FOLDER, S_COPY_URL, S_COPIED,
    S_TITLE_UP, S_TITLE_DOWN, S_DONE, S_ERROR, S_CANCELLED, S_CANCEL, S_OKBTN, S_SHOW_FILE,
    S_LEFT, S_SPEED, S_DONT_CLOSE,
    S_OPT_NAME, S_OPT_DIR, S_OPT_CHANGE, S_OPT_OPEN, S_OPT_SOUND, S_OPT_LANG, S_OPT_HSOFF, S_FW, S_FW_ALLOW, S_FW_OK,
    S_HIST_EMPTY, S_OPEN_LOG,
    S_LCD_SCAN, S_LCD_WIFI, S_LCD_HELLO, S_LCD_DONE, S_LCD_ERR, S_LCD_HSWAIT,
    S_ST_READY, S_ST_HS_READY, S_ST_PHONE, S_ST_GOT, S_ST_SENT, S_ST_HS_FAIL, S_ST_NO_NET, S_SHARED,
    S_COUNT
};
const wchar_t *T(int id);
#define L3(ru, en, zh) (A.lang == 2 ? (zh) : A.lang == 1 ? (en) : (ru))
