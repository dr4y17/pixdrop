#define COBJMACROS
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <mmsystem.h>
#include <stdio.h>
#include <math.h>
#include "app.h"
#include "gfx.h"
#include "http.h"
#include "hotspot.h"
#include "mdns.h"

#define WM_NETDONE (WM_APP + 1)
#define WM_PHONE (WM_APP + 2)
#define WM_NETINFO (WM_APP + 3)

HWND g_hwnd;
static uint32_t *fbpx; static HBITMAP fbbmp; static HDC fbdc;
static int scale = 1, curH = WIN_H0;
static LARGE_INTEGER qpf, qp0;
static double lastT;
static ITaskbarList3 *taskbar;
static UINT taskbarMsg;
static wchar_t iniPath[MAX_PATH];

#define LOGMAX 4000
static wchar_t *logs[LOGMAX]; static int logN, logHead;
static CRITICAL_SECTION logCs;
static HANDLE cout; static int coutCon, cliMode, cliVerbose;
static void cprint(const wchar_t *fmt, ...);
void log_add(const wchar_t *tag, const wchar_t *fmt, ...) {
    wchar_t m[400], l[480];
    va_list ap; va_start(ap, fmt); vswprintf(m, 400, fmt, ap); va_end(ap);
    SYSTEMTIME st; GetLocalTime(&st);
    swprintf(l, 480, L"[%02d:%02d:%02d] [%ls] %ls", st.wHour, st.wMinute, st.wSecond, tag, m);
    EnterCriticalSection(&logCs);
    int i = (logHead + logN) % LOGMAX;
    if (logN == LOGMAX) { free(logs[logHead]); logHead = (logHead + 1) % LOGMAX; i = (logHead + logN - 1) % LOGMAX; } else logN++;
    logs[i] = _wcsdup(l);
    LeaveCriticalSection(&logCs);
    if (cliMode && cliVerbose) cprint(L"%ls\r\n", l);
}
int log_count(void) { return logN; }
const wchar_t *log_line(int i) { return logs[(logHead + i) % LOGMAX]; }

static double now_s(void) { LARGE_INTEGER q; QueryPerformanceCounter(&q); return (double)(q.QuadPart - qp0.QuadPart) / qpf.QuadPart; }
static double abs_s(void) { LARGE_INTEGER q; QueryPerformanceCounter(&q); return (double)q.QuadPart / qpf.QuadPart; }

int phones_online(void) {
    double t = abs_s(); int n = 0;
    for (int i = 0; i < A.nclients; i++) if (t - A.clients[i].seen < 8) n++;
    return n;
}

static void default_dir(wchar_t *o) {
    PWSTR p = NULL;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_Downloads, 0, NULL, &p)) && p) { swprintf(o, 520, L"%ls\\PixDrop", p); CoTaskMemFree(p); }
    else { GetModuleFileNameW(NULL, o, 520); wchar_t *s = wcsrchr(o, L'\\'); if (s) wcscpy(s, L"\\Received"); }
}
static void load_settings(void) {
    GetModuleFileNameW(NULL, iniPath, MAX_PATH);
    wchar_t *d = wcsrchr(iniPath, L'.'); if (d) wcscpy(d, L".ini");
    int pl = PRIMARYLANGID(GetUserDefaultUILanguage()), def = pl == LANG_RUSSIAN ? 0 : pl == LANG_CHINESE ? 2 : 1;
    A.sound = GetPrivateProfileIntW(L"pixdrop", L"sound", 1, iniPath);
    A.lang = GetPrivateProfileIntW(L"pixdrop", L"lang", def, iniPath);
    if (A.lang < 0 || A.lang > 2) A.lang = def;
    A.hsOffOnExit = GetPrivateProfileIntW(L"pixdrop", L"hsoff", 1, iniPath);
    GetPrivateProfileStringW(L"pixdrop", L"dir", L"", A.recvDir, 520, iniPath);
    if (!A.recvDir[0]) default_dir(A.recvDir);
    DWORD n = 64; if (!GetComputerNameW(A.myName, &n)) wcscpy(A.myName, L"PC");
}
static void load_key(void) {
    wchar_t k[32] = L"";
    GetPrivateProfileStringW(L"pixdrop", L"key", L"", k, 32, iniPath);
    if (wcslen(k) != 10) return;
    for (int i = 0; i < 10; i++) if (!wcschr(L"ABCDEFGHJKLMNPQRSTUVWXYZ23456789", k[i])) return;
    for (int i = 0; i < 11; i++) A.token[i] = (char)k[i];
}
static void save_key(void) {
    wchar_t k[16]; swprintf(k, 16, L"%hs", A.token);
    WritePrivateProfileStringW(L"pixdrop", L"key", k, iniPath);
}
void plat_save_settings(void) {
    wchar_t v[8];
    swprintf(v, 8, L"%d", A.sound); WritePrivateProfileStringW(L"pixdrop", L"sound", v, iniPath);
    swprintf(v, 8, L"%d", A.lang); WritePrivateProfileStringW(L"pixdrop", L"lang", v, iniPath);
    swprintf(v, 8, L"%d", A.hsOffOnExit); WritePrivateProfileStringW(L"pixdrop", L"hsoff", v, iniPath);
    WritePrivateProfileStringW(L"pixdrop", L"dir", A.recvDir, iniPath);
}

static BYTE wavOk[44 + 22050], wavErr[44 + 22050], wavIn[44 + 22050];
static void synth(BYTE *w, const float *notes, int n, float dur) {
    int rate = 22050, len = 0;
    BYTE *d = w + 44;
    for (int k = 0; k < n; k++) {
        int ns = (int)(rate * dur);
        for (int i = 0; i < ns && len < 22050; i++, len++) {
            float t = (float)i / rate, env = 1.0f - (float)i / ns;
            int sq = fmodf(t * notes[k], 1.0f) < 0.5f ? 1 : -1;
            d[len] = (BYTE)(128 + sq * 34 * env * env);
        }
    }
    memcpy(w, "RIFF", 4); *(DWORD *)(w + 4) = 36 + len; memcpy(w + 8, "WAVEfmt ", 8);
    *(DWORD *)(w + 16) = 16; *(WORD *)(w + 20) = 1; *(WORD *)(w + 22) = 1; *(DWORD *)(w + 24) = rate; *(DWORD *)(w + 28) = rate;
    *(WORD *)(w + 32) = 1; *(WORD *)(w + 34) = 8; memcpy(w + 36, "data", 4); *(DWORD *)(w + 40) = len;
}
void plat_beep(int kind) {
    if (!A.sound || cliMode) return;
    PlaySoundW((LPCWSTR)(kind == 1 ? wavOk : kind == 2 ? wavIn : wavErr), NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

typedef struct {
    wchar_t ips[MAX_IPS][20]; int nips; wchar_t hsIp[20];
    int hsAvail, hsState, hsCap, hsClients, opDone, opOk, opOn; HsInfo hs;
} NetInfo;

static HANDLE wakeEv;
static volatile int hsReq;
static volatile int workerStop;

static void scan_ips(NetInfo *ni) {
    ULONG sz = 32768; IP_ADAPTER_ADDRESSES *aa = malloc(sz);
    ULONG fl = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS;
    if (GetAdaptersAddresses(AF_INET, fl, NULL, aa, &sz) == ERROR_BUFFER_OVERFLOW) { free(aa); aa = malloc(sz); if (GetAdaptersAddresses(AF_INET, fl, NULL, aa, &sz) != NO_ERROR) { free(aa); return; } }
    wchar_t scope[20] = L"192.168.137.1"; DWORD sz2 = sizeof scope;
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\SharedAccess\\Parameters", L"ScopeAddress", RRF_RT_REG_SZ, NULL, scope, &sz2);
    for (IP_ADAPTER_ADDRESSES *a = aa; a && !ni->hsIp[0]; a = a->Next)
        for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
            uint32_t ip = ((struct sockaddr_in *)u->Address.lpSockaddr)->sin_addr.s_addr;
            wchar_t s[20]; swprintf(s, 20, L"%u.%u.%u.%u", ip & 255, (ip >> 8) & 255, (ip >> 16) & 255, ip >> 24);
            if (!wcscmp(s, scope)) { wcscpy(ni->hsIp, s); break; }
        }
    for (int pass = 0; pass < 2; pass++)
        for (IP_ADAPTER_ADDRESSES *a = aa; a; a = a->Next) {
            if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            int gw = a->FirstGatewayAddress != NULL;
            for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next) {
                if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
                uint32_t ip = ((struct sockaddr_in *)u->Address.lpSockaddr)->sin_addr.s_addr;
                if ((ip & 0xFFFF) == (169 | 254 << 8)) continue;
                wchar_t s[20]; swprintf(s, 20, L"%u.%u.%u.%u", ip & 255, (ip >> 8) & 255, (ip >> 16) & 255, ip >> 24);
                if (!wcscmp(s, ni->hsIp) || (a->Description && wcsstr(a->Description, L"Wi-Fi Direct"))) continue;
                if ((pass == 0) != gw) continue;
                if (ni->nips < MAX_IPS) wcscpy(ni->ips[ni->nips++], s);
            }
        }
    free(aa);
}

static void make_url(void) {
    const wchar_t *ip = A.hs == HSU_ON && A.hsIp[0] ? A.hsIp : A.nips ? A.ips[A.ipSel % A.nips] : NULL;
    if (!ip || !A.port) { A.url[0] = 0; return; }
    if (A.port == 80) snprintf(A.url, sizeof A.url, "http://%ls/s/%s", ip, A.token);
    else snprintf(A.url, sizeof A.url, "http://%ls:%u/s/%s", ip, A.port, A.token);
}

static void apply_netinfo(NetInfo *ni) {
    int oldHs = A.hs; char oldUrl[96]; strcpy(oldUrl, A.url);
    wchar_t cur[20] = L""; if (A.nips) wcscpy(cur, A.ips[A.ipSel % A.nips]);
    memcpy(A.ips, ni->ips, sizeof A.ips); A.nips = ni->nips; A.ipSel = 0;
    for (int i = 0; i < A.nips; i++) if (!wcscmp(A.ips[i], cur)) A.ipSel = i;
    wcscpy(A.hsIp, ni->hsIp);
    A.hsAvail = ni->hsAvail; A.hsCap = ni->hsCap; A.hsClients = ni->hsClients;
    if (ni->hsAvail) { wcscpy(A.ssid, ni->hs.ssid); wcscpy(A.pass, ni->hs.pass); }
    if (A.hs != HSU_STARTING && A.hs != HSU_STOPPING) A.hs = !ni->hsAvail ? HSU_NONE : ni->hsState == HS_ON ? HSU_ON : ni->hsState == HS_TRANSITION ? A.hs : HSU_OFF;
    if (ni->opDone) {
        if (ni->opOn) {
            if (ni->opOk && ni->hsState == HS_ON) { A.hs = HSU_ON; A.hsByUs = 1; A.qrMode = QR_WIFI; log_add(L"HS", L"Hotspot on: %ls", A.ssid); plat_beep(1); }
            else { A.hs = ni->hsState == HS_ON ? HSU_ON : HSU_OFF; swprintf(A.hsErr, 160, L"%ls", ni->hs.err); log_add(L"ERR", L"Hotspot start failed: status %d %ls", ni->hs.opStatus, ni->hs.err); ui_set_status(ST_ERR, L"%ls%ls%ls", T(S_ST_HS_FAIL), ni->hs.err[0] ? L": " : L"", ni->hs.err); plat_beep(0); return; }
        } else { A.hs = ni->hsState == HS_ON ? HSU_ON : HSU_OFF; if (A.hs == HSU_OFF) { A.hsByUs = 0; log_add(L"HS", L"Hotspot off"); } }
    }
    if (oldHs == HSU_ON && A.hs == HSU_OFF && !ni->opDone) log_add(L"HS", L"Hotspot turned off by Windows");
    make_url();
    if (strcmp(oldUrl, A.url) || oldHs != A.hs || ni->opDone) { if (A.url[0]) log_add(L"NET", L"URL %hs", A.url); ui_qr_changed(); }
}

static int elevated(void) {
    HANDLE t; TOKEN_ELEVATION e = {0}; DWORD n;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return 0;
    GetTokenInformation(t, TokenElevation, &e, sizeof e, &n); CloseHandle(t);
    return e.TokenIsElevated != 0;
}
static DWORD WINAPI elev_thread(void *arg) {
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(NULL, exe, MAX_PATH);
    SHELLEXECUTEINFOW se = {sizeof se};
    se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC; se.lpVerb = L"runas"; se.lpFile = exe; se.lpParameters = arg ? L"--hotspot on" : L"--hotspot off"; se.nShow = SW_HIDE;
    DWORD code = 99;
    if (ShellExecuteExW(&se) && se.hProcess) { WaitForSingleObject(se.hProcess, 60000); GetExitCodeProcess(se.hProcess, &code); CloseHandle(se.hProcess); }
    else code = 98;
    CoUninitialize();
    return code;
}

static DWORD WINAPI worker(void *arg) {
    (void)arg;
    while (!workerStop) {
        NetInfo *ni = calloc(1, sizeof *ni);
        int req = InterlockedExchange((volatile LONG *)&hsReq, 0);
        if (req) {
            ni->opDone = 1; ni->opOn = req == 1;
            int st = req == 1 ? hs_start(&ni->hs) : hs_stop(&ni->hs);
            if (st != 0 && !elevated()) {
                log_add(L"HS", L"Hotspot %ls without admin rights failed (status %d), asking for elevation", req == 1 ? L"start" : L"stop", st);
                HANDLE th = CreateThread(NULL, 0, elev_thread, (void *)(uintptr_t)(req == 1), 0, NULL);
                DWORD code = 99;
                if (th) { WaitForSingleObject(th, 70000); GetExitCodeThread(th, &code); CloseHandle(th); }
                HsInfo q; hs_query(&q);
                wchar_t err[160]; wcscpy(err, ni->hs.err);
                ni->hs = q;
                st = code == 0 && q.state == (req == 1 ? HS_ON : HS_OFF) ? 0 : (int)code;
                if (code == 98) wcscpy(ni->hs.err, L3(L"запрос прав отменён", L"elevation cancelled", L"已取消授权"));
                else if (st) wcscpy(ni->hs.err, err);
                ni->hs.opStatus = st;
            }
            ni->opOk = st == 0;

        } else hs_query(&ni->hs);
        ni->hsAvail = ni->hs.avail; ni->hsState = ni->hs.state; ni->hsCap = ni->hs.cap; ni->hsClients = ni->hs.clients;
        scan_ips(ni);
        if (!PostMessageW(g_hwnd, WM_NETINFO, 0, (LPARAM)ni)) free(ni);
        WaitForSingleObject(wakeEv, 3000);
    }
    return 0;
}

void plat_hotspot(int on) {
    if (on && A.hs != HSU_OFF) return;
    if (!on && A.hs != HSU_ON) return;
    A.hs = on ? HSU_STARTING : HSU_STOPPING;
    hsReq = on ? 1 : 2;
    SetEvent(wakeEv);
}
void plat_minimize(void) { ShowWindow(g_hwnd, SW_MINIMIZE); }
void plat_close(void) {
    if (A.busy) {
        if (MessageBoxW(g_hwnd, L3(L"Идёт передача. Прервать и выйти?", L"A transfer is running. Abort it and quit?", L"正在传输。中止并退出？"), APP_NAME, MB_YESNO | MB_ICONWARNING) != IDYES) return;
    }
    ShowWindow(g_hwnd, SW_HIDE);
    http_cancel();
    http_stop();
    mdns_stop();
    workerStop = 1; SetEvent(wakeEv);
    if (A.hsByUs && A.hsOffOnExit && A.hs == HSU_ON) { HsInfo h; hs_stop(&h); }
    DestroyWindow(g_hwnd);
}
static void add_paths(wchar_t **paths, int n) {
    int added = 0;
    for (int i = 0; i < n; i++) added += share_add(paths[i]);
    if (added) ui_items_changed();
    else if (n) ui_set_status(ST_WARN, L"%ls", L3(L"НИЧЕГО НЕ ДОБАВЛЕНО (СМ. ЛОГ)", L"NOTHING ADDED (SEE LOG)", L"未添加任何内容（见日志）"));
}
void plat_pick_files(void) {
    wchar_t *buf = calloc(65536, sizeof(wchar_t));
    OPENFILENAMEW o = {sizeof o};
    o.hwndOwner = g_hwnd; o.lpstrFile = buf; o.nMaxFile = 65536;
    o.lpstrFilter = L"*.*\0*.*\0";
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_ALLOWMULTISELECT;
    if (GetOpenFileNameW(&o)) {
        wchar_t *dir = buf, *p = buf + wcslen(buf) + 1;
        if (!*p) add_paths(&dir, 1);
        else {
            wchar_t *list[512]; int n = 0;
            for (; *p && n < 512; p += wcslen(p) + 1) {
                size_t l = wcslen(dir) + wcslen(p) + 2;
                list[n] = malloc(l * sizeof(wchar_t)); swprintf(list[n], l, L"%ls\\%ls", dir, p); n++;
            }
            add_paths(list, n);
            for (int i = 0; i < n; i++) free(list[i]);
        }
    }
    free(buf);
}
void plat_pick_dir(void) {
    BROWSEINFOW bi = {0};
    bi.hwndOwner = g_hwnd; bi.lpszTitle = T(S_OPT_DIR); bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&bi);
    if (id) {
        wchar_t p[MAX_PATH];
        if (SHGetPathFromIDListW(id, p)) { wcsncpy(A.recvDir, p, 519); plat_save_settings(); log_add(L"CFG", L"Receive folder: %ls", p); }
        CoTaskMemFree(id);
    }
}
void plat_open_dir(const wchar_t *dir) {
    CreateDirectoryW(A.recvDir, NULL);
    ShellExecuteW(g_hwnd, L"open", dir && dir[0] ? dir : A.recvDir, NULL, NULL, SW_SHOWNORMAL);
}
void plat_show_file(const wchar_t *path) {
    if (!path || !path[0] || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) { plat_open_dir(A.recvDir); return; }
    wchar_t args[1100]; swprintf(args, 1100, L"/select,\"%ls\"", path);
    ShellExecuteW(g_hwnd, L"open", L"explorer.exe", args, NULL, SW_SHOWNORMAL);
}
void plat_cancel(void) { http_cancel(); }
void plat_remove_item(int i) { share_remove(i); }
void plat_clear_items(void) { share_clear(); }
void plat_copy_url(void) {
    if (!A.url[0] || !OpenClipboard(g_hwnd)) return;
    EmptyClipboard();
    size_t n = strlen(A.url) + 1;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n * sizeof(wchar_t));
    if (g) { wchar_t *p = GlobalLock(g); for (size_t i = 0; i < n; i++) p[i] = (wchar_t)(unsigned char)A.url[i]; GlobalUnlock(g); SetClipboardData(CF_UNICODETEXT, g); }
    CloseClipboard();
}
void plat_next_ip(void) { if (A.nips > 1) { A.ipSel = (A.ipSel + 1) % A.nips; make_url(); ui_qr_changed(); } }

static DWORD run_hidden(wchar_t *cmd, char *out, int cap) {
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE rd = NULL, wr = NULL;
    if (out && !CreatePipe(&rd, &wr, &sa, 0)) return 99;
    if (rd) SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {sizeof si}; PROCESS_INFORMATION pi;
    si.dwFlags = STARTF_USESHOWWINDOW | (out ? STARTF_USESTDHANDLES : 0); si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr; si.hStdError = wr;
    DWORD code = 99;
    if (CreateProcessW(NULL, cmd, NULL, NULL, out != NULL, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        if (wr) { CloseHandle(wr); wr = NULL; }
        int n = 0; DWORD k;
        if (rd) while (n < cap - 1 && ReadFile(rd, out + n, cap - 1 - n, &k, NULL) && k) n += (int)k;
        if (out) out[n] = 0;
        WaitForSingleObject(pi.hProcess, 15000);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    }
    if (wr) CloseHandle(wr);
    if (rd) CloseHandle(rd);
    return code;
}
static int fw_check(void) {
    wchar_t exe[MAX_PATH], sys[MAX_PATH], cmd[700];
    GetModuleFileNameW(NULL, exe, MAX_PATH); GetSystemDirectoryW(sys, MAX_PATH);
    swprintf(cmd, 700, L"\"%ls\\netsh.exe\" advfirewall firewall show rule name=PixDrop dir=in verbose", sys);
    static char out[32768];
    if (run_hidden(cmd, out, sizeof out) != 0) return 0;
    for (char *c = out; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
    UINT cps[2] = {CP_OEMCP, CP_ACP};
    for (int i = 0; i < 2; i++) {
        char ex[MAX_PATH * 3]; WideCharToMultiByte(cps[i], 0, exe, -1, ex, sizeof ex, NULL, NULL);
        for (char *c = ex; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
        if (strstr(out, ex)) return 1;
    }
    return 0;
}
static DWORD WINAPI fw_thread(void *elevate) {
    if (elevate) {
        wchar_t exe[MAX_PATH]; GetModuleFileNameW(NULL, exe, MAX_PATH);
        SHELLEXECUTEINFOW se = {sizeof se};
        se.fMask = SEE_MASK_NOCLOSEPROCESS; se.lpVerb = L"runas"; se.lpFile = exe; se.lpParameters = L"--firewall"; se.nShow = SW_HIDE;
        if (ShellExecuteExW(&se) && se.hProcess) { WaitForSingleObject(se.hProcess, 30000); CloseHandle(se.hProcess); }
        else log_add(L"WRN", L"Firewall: elevation cancelled");
    }
    A.fw = fw_check();
    log_add(L"NET", L"Firewall rule: %ls", A.fw ? L"present" : L"missing");
    if (elevate && A.fw) { ui_set_status(ST_OK, L"%ls: %ls", T(S_FW), T(S_FW_OK)); }
    return 0;
}
void plat_firewall(void) { if (A.fw >= 0) { A.fw = -1; CloseHandle(CreateThread(NULL, 0, fw_thread, (void *)1, 0, NULL)); } }
static int fw_install(void) {
    wchar_t exe[MAX_PATH], sys[MAX_PATH], cmd[900];
    GetModuleFileNameW(NULL, exe, MAX_PATH); GetSystemDirectoryW(sys, MAX_PATH);
    swprintf(cmd, 900, L"\"%ls\\netsh.exe\" advfirewall firewall delete rule name=PixDrop", sys);
    run_hidden(cmd, NULL, 0);
    swprintf(cmd, 900, L"\"%ls\\netsh.exe\" advfirewall firewall add rule name=PixDrop dir=in action=allow program=\"%ls\" profile=any remoteip=localsubnet enable=yes", sys, exe);
    return run_hidden(cmd, NULL, 0) == 0 ? 0 : 4;
}
void plat_open_log(void) {
    wchar_t p[MAX_PATH]; GetTempPathW(MAX_PATH, p); wcscat(p, L"pixdrop.log");
    HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w; WriteFile(f, "\xEF\xBB\xBF", 3, &w, NULL);
    EnterCriticalSection(&logCs);
    for (int i = 0; i < logN; i++) {
        char u[1500]; int n = WideCharToMultiByte(CP_UTF8, 0, log_line(i), -1, u, 1490, NULL, NULL);
        if (n > 0) { u[n - 1] = '\r'; u[n] = '\n'; WriteFile(f, u, n + 1, &w, NULL); }
    }
    LeaveCriticalSection(&logCs);
    CloseHandle(f);
    ShellExecuteW(g_hwnd, L"open", p, NULL, NULL, SW_SHOWNORMAL);
}

static void cb_done(int r) { if (g_hwnd) PostMessageW(g_hwnd, WM_NETDONE, (WPARAM)r, 0); }
static void cb_phone(int i) { if (g_hwnd) PostMessageW(g_hwnd, WM_PHONE, (WPARAM)i, 0); }

static void resize_to(int h) {
    if (h == curH) return;
    curH = h;
    SetWindowPos(g_hwnd, NULL, 0, 0, WIN_W * scale, h * scale, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void frame(void) {
    double t = now_s(), dt = t - lastT;
    if (dt > 0.1) dt = 0.1;
    if (dt <= 0) dt = 1.0 / 60;
    lastT = t;
    http_tick(dt);
    int want = WIN_H0 + (int)lround(LOGS_H * ui_logs_anim());
    if (abs(want - curH) <= 1) want = ui_logs_open() ? WIN_H0 + LOGS_H : WIN_H0;
    resize_to(want);
    g_init(fbpx, WIN_W, WIN_H0 + LOGS_H);
    ui_frame(t, dt, curH);
    static int lastPct = -2, lastBusy;
    int pct = A.busy && A.total ? (int)(A.done * 100 / A.total) : -1;
    if (pct != lastPct || lastBusy != A.busy) {
        if (taskbar) {
            if (A.busy && pct >= 0) { ITaskbarList3_SetProgressState(taskbar, g_hwnd, TBPF_NORMAL); ITaskbarList3_SetProgressValue(taskbar, g_hwnd, pct, 100); }
            else if (A.busy) ITaskbarList3_SetProgressState(taskbar, g_hwnd, TBPF_INDETERMINATE);
            else ITaskbarList3_SetProgressState(taskbar, g_hwnd, TBPF_NOPROGRESS);
        }
        wchar_t tt[64];
        if (A.busy && pct >= 0) swprintf(tt, 64, L"%d%% · %ls", pct, APP_NAME); else wcscpy(tt, APP_NAME);
        SetWindowTextW(g_hwnd, tt);
        lastPct = pct; lastBusy = A.busy;
    }
    HDC dc = GetDC(g_hwnd);
    if (scale == 1) BitBlt(dc, 0, 0, WIN_W, curH, fbdc, 0, 0, SRCCOPY);
    else { SetStretchBltMode(dc, COLORONCOLOR); StretchBlt(dc, 0, 0, WIN_W * scale, curH * scale, fbdc, 0, 0, WIN_W, curH, SRCCOPY); }
    ReleaseDC(g_hwnd, dc);
}

static void attention(void) {
    FLASHWINFO fw = {sizeof fw, g_hwnd, FLASHW_ALL | FLASHW_TIMERNOFG, 5, 0};
    FlashWindowEx(&fw);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_NCHITTEST: {
        POINT p; p.x = (short)LOWORD(l); p.y = (short)HIWORD(l);
        ScreenToClient(h, &p);
        int id = ui_hit(p.x / scale, p.y / scale);
        return id ? HTCLIENT : HTCAPTION;
    }
    case WM_NCMOUSEMOVE: ui_mouse_move(-100, -100); return DefWindowProcW(h, m, w, l);
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) { SetCursor(LoadCursor(NULL, IDC_HAND)); return TRUE; }
        SetCursor(LoadCursor(NULL, IDC_ARROW)); return TRUE;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT te = {sizeof te, TME_LEAVE, h, 0}; TrackMouseEvent(&te);
        ui_mouse_move((short)LOWORD(l) / scale, (short)HIWORD(l) / scale); return 0;
    }
    case WM_MOUSELEAVE: ui_mouse_move(-100, -100); return 0;
    case WM_LBUTTONDOWN: SetCapture(h); ui_mouse_down((short)LOWORD(l) / scale, (short)HIWORD(l) / scale); return 0;
    case WM_LBUTTONUP: ReleaseCapture(); ui_mouse_up((short)LOWORD(l) / scale, (short)HIWORD(l) / scale); return 0;
    case WM_MOUSEWHEEL: {
        POINT p; p.x = (short)LOWORD(l); p.y = (short)HIWORD(l); ScreenToClient(h, &p);
        ui_mouse_move(p.x / scale, p.y / scale);
        ui_wheel(GET_WHEEL_DELTA_WPARAM(w)); return 0;
    }
    case WM_KEYDOWN: {
        int ctrl = GetKeyState(VK_CONTROL) < 0;
        if ((w == 'O' || w == 'H' || w == 'L') && !ctrl) return 0;
        ui_key((int)w); return 0;
    }
    case WM_TIMER:
        if (!IsIconic(h)) frame();
        else http_tick(0.015);
        return 0;
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); frame(); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_DROPFILES: {
        HDROP d = (HDROP)w;
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, NULL, 0);
        {
            wchar_t **list = calloc(n ? n : 1, sizeof(wchar_t *)); int k = 0;
            for (UINT i = 0; i < n; i++) {
                UINT len = DragQueryFileW(d, i, NULL, 0) + 1;
                list[k] = malloc(len * sizeof(wchar_t));
                if (DragQueryFileW(d, i, list[k], len)) k++; else free(list[k]);
            }
            add_paths(list, k);
            for (int i = 0; i < k; i++) free(list[i]);
            free(list);
        }
        DragFinish(d);
        SetForegroundWindow(h);
        return 0;
    }
    case WM_NETDONE:
        ui_job_finished((int)w);
        if (taskbar) ITaskbarList3_SetProgressState(taskbar, h, (int)w == RES_OK ? TBPF_NOPROGRESS : TBPF_ERROR);
        attention();
        return 0;
    case WM_PHONE: {
        wchar_t nm[48]; wcsncpy(nm, A.clients[w].name, 47); nm[47] = 0;
        log_add(L"WEB", L"%ls connected", nm);
        plat_beep(2);
        ui_phone(nm);
        ui_qr_changed();
        return 0;
    }
    case WM_NETINFO: apply_netinfo((NetInfo *)l); free((void *)l); return 0;
    case WM_DPICHANGED: {
        int dpi = HIWORD(w); scale = dpi / 96 < 1 ? 1 : dpi / 96;
        RECT *r = (RECT *)l;
        SetWindowPos(h, NULL, r->left, r->top, WIN_W * scale, curH * scale, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_CLOSE: plat_close(); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    default:
        if (m == taskbarMsg && !taskbar) {
            CoCreateInstance(&CLSID_TaskbarList, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskbarList3, (void **)&taskbar);
            return 0;
        }
    }
    return DefWindowProcW(h, m, w, l);
}

static void cprint(const wchar_t *fmt, ...) {
    wchar_t m[1024]; va_list ap; va_start(ap, fmt); vswprintf(m, 1024, fmt, ap); va_end(ap);
    DWORD w;
    if (!cout) return;
    if (coutCon) { WriteConsoleW(cout, m, (DWORD)wcslen(m), &w, NULL); return; }
    char u[3072]; int n = WideCharToMultiByte(CP_UTF8, 0, m, -1, u, sizeof u, NULL, NULL);
    if (n > 1) WriteFile(cout, u, n - 1, &w, NULL);
}
static volatile int cliJobs, cliBad;
static void cli_done(int r) { cliJobs++; if (r != RES_OK) cliBad = r; }
static int cli_attach_ex(int alloc) {
    cout = GetStdHandle(STD_OUTPUT_HANDLE);
    int attached = AttachConsole(ATTACH_PARENT_PROCESS);
    if (!cout || cout == INVALID_HANDLE_VALUE || GetFileType(cout) == FILE_TYPE_UNKNOWN) {
        if (!attached && !alloc) { cout = NULL; cliMode = 1; return 0; }
        if (!attached) AllocConsole();
        cout = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    }
    DWORD cm; coutCon = GetConsoleMode(cout, &cm) != 0;
    cliMode = 1; A.lang = 1;
    return 1;
}
static int cli_attach(void) { return cli_attach_ex(1); }
static int cli_hotspot(int argc, wchar_t **argv) {
    cli_attach_ex(0);
    HsInfo h; int r;
    const wchar_t *c = argc > 2 ? argv[2] : L"status";
    if (!wcscmp(c, L"on")) r = hs_start(&h); else if (!wcscmp(c, L"off")) r = hs_stop(&h); else { hs_query(&h); r = 0; }
    if (!wcscmp(c, L"on") && h.state != HS_ON && !r) r = 5;
    cprint(L"available=%d capability=%d state=%ls clients=%d/%d ssid=%ls op=%d %ls\r\n", h.avail, h.cap, h.state == HS_ON ? L"on" : h.state == HS_OFF ? L"off" : h.state == HS_TRANSITION ? L"transition" : L"unknown", h.clients, h.maxClients, h.ssid, r, h.err);
    return h.avail ? (r == 0 ? 0 : 4) : 2;
}
static BOOL WINAPI on_ctrl(DWORD ev) { (void)ev; http_cancel(); cliBad = RES_CANCEL; cliJobs = 1 << 20; return TRUE; }
static int cli_serve(int argc, wchar_t **argv) {
    cli_attach();
    SetConsoleCtrlHandler(on_ctrl, TRUE);
    int port = 0, timeout = 0, count = 0;
    for (int i = 2; i < argc; i++) {
        if (!wcscmp(argv[i], L"--port") && i + 1 < argc) port = _wtoi(argv[++i]);
        else if (!wcscmp(argv[i], L"--dir") && i + 1 < argc) GetFullPathNameW(argv[++i], 520, A.recvDir, NULL);
        else if (!wcscmp(argv[i], L"--timeout") && i + 1 < argc) timeout = _wtoi(argv[++i]);
        else if (!wcscmp(argv[i], L"--count") && i + 1 < argc) count = _wtoi(argv[++i]);
        else if (!wcscmp(argv[i], L"--verbose")) cliVerbose = 1;
        else if (!wcscmp(argv[i], L"--share") && i + 1 < argc) { i++; }
        else { cprint(L"usage: pixdrop --serve [--port P] [--dir DIR] [--count N] [--timeout S] [--share PATH]... [--verbose]\r\n       pixdrop --hotspot on|off|status\r\n       pixdrop --firewall\r\n"); return 1; }
    }
    HttpCallbacks cb = {cli_done, NULL};
    if (!http_start(&cb, (uint16_t)port)) { cprint(L"error: cannot start server\r\n"); for (int i = 0; i < logN; i++) cprint(L"%ls\r\n", log_line(i)); return 4; }
    for (int i = 2; i < argc; i++) if (!wcscmp(argv[i], L"--share") && i + 1 < argc) share_add(argv[++i]);
    mdns_start(MDNS_NAME);
    NetInfo ni = {0}; scan_ips(&ni);
    cprint(L"token %hs port %u dir %ls shared %d\r\n", A.token, A.port, A.recvDir, A.nitems);
    cprint(L"url http://127.0.0.1:%u/s/%hs\r\n", A.port, A.token);
    for (int i = 0; i < ni.nips; i++) cprint(L"url http://%ls:%u/s/%hs\r\n", ni.ips[i], A.port, A.token);
    if (ni.hsIp[0]) cprint(L"url http://%ls:%u/s/%hs\r\n", ni.hsIp, A.port, A.token);
    double t0 = now_s(); int seen = 0, rc = 0;
    while (!count || cliJobs < count) {
        Sleep(100); http_tick(0.1);
        if (!cliVerbose) while (seen < logN) cprint(L"%ls\r\n", log_line(seen++));
        if (cliJobs >= (1 << 20)) { rc = 6; break; }
        if (timeout && now_s() - t0 > timeout && !A.busy) { cprint(L"timeout\r\n"); rc = 7; break; }
    }
    for (int i = 0; i < 30 && A.busy; i++) { Sleep(100); http_tick(0.1); }
    if (!cliVerbose) while (seen < logN) cprint(L"%ls\r\n", log_line(seen++));
    http_stop();
    mdns_stop();
    if (!rc && cliBad) rc = cliBad == RES_CANCEL ? 6 : 4;
    cprint(L"result %d jobs %d\r\n", rc, cliJobs);
    return rc;
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE hp, PWSTR cmdl, int show) {
    (void)hp; (void)cmdl;
    InitializeCriticalSection(&logCs);
    QueryPerformanceFrequency(&qpf); QueryPerformanceCounter(&qp0);
    font_init();
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    load_settings();
    int argc; wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc > 1 && !wcscmp(argv[1], L"--firewall")) return fw_install();
    if (argc > 1 && !wcscmp(argv[1], L"--hotspot")) return cli_hotspot(argc, argv);
    if (argc > 1 && !wcscmp(argv[1], L"--serve")) return cli_serve(argc, argv);
    if (argc > 1 && argv[1][0] == L'-' && argv[1][1] == L'-') { cli_attach(); cprint(L"usage: pixdrop --serve [--port P] [--dir DIR] [--count N] [--timeout S] [--share PATH]...\r\n       pixdrop --hotspot on|off|status\r\n       pixdrop --firewall\r\n"); return 1; }

    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    typedef BOOL (WINAPI *SDAC)(HANDLE); SDAC sdac = (SDAC)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
    if (!sdac || !sdac((HANDLE)-4)) SetProcessDPIAware();
    typedef UINT (WINAPI *GDFS)(void); GDFS gdfs = (GDFS)GetProcAddress(u32, "GetDpiForSystem");
    UINT dpi = gdfs ? gdfs() : 96;
    scale = dpi / 96 < 1 ? 1 : (int)(dpi / 96);

    ui_init();
    log_add(L"APP", L"%ls %ls started", APP_NAME, APP_VERSION);
    { static const float ok[] = {523.25f, 659.25f, 783.99f, 1046.5f}, er[] = {311.13f, 207.65f}, in[] = {659.25f, 987.77f, 1318.5f};
      synth(wavOk, ok, 4, 0.09f); synth(wavErr, er, 2, 0.18f); synth(wavIn, in, 3, 0.06f); }

    BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER), WIN_W, -(WIN_H0 + LOGS_H), 1, 32, BI_RGB}};
    fbdc = CreateCompatibleDC(NULL);
    fbbmp = CreateDIBSection(fbdc, &bi, DIB_RGB_COLORS, (void **)&fbpx, NULL, 0);
    SelectObject(fbdc, fbbmp);

    WNDCLASSEXW wc = {sizeof wc};
    wc.style = CS_DROPSHADOW; wc.lpfnWndProc = wndproc; wc.hInstance = hi;
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1)); wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW); wc.lpszClassName = L"PixdropWnd";
    RegisterClassExW(&wc);
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int W = WIN_W * scale, Hh = WIN_H0 * scale;
    g_hwnd = CreateWindowExW(WS_EX_ACCEPTFILES | WS_EX_APPWINDOW, wc.lpszClassName, APP_NAME, WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
                             wa.left + (wa.right - wa.left - W) / 2, wa.top + (wa.bottom - wa.top - Hh - LOGS_H * scale) / 2, W, Hh, NULL, NULL, hi, NULL);
    typedef BOOL (WINAPI *CWMFE)(HWND, UINT, DWORD, void *);
    CWMFE cw = (CWMFE)GetProcAddress(u32, "ChangeWindowMessageFilterEx");
    if (cw) { cw(g_hwnd, WM_DROPFILES, 1, NULL); cw(g_hwnd, WM_COPYDATA, 1, NULL); cw(g_hwnd, 0x0049, 1, NULL); }
    taskbarMsg = RegisterWindowMessageW(L"TaskbarButtonCreated");
    if (cw) cw(g_hwnd, taskbarMsg, 1, NULL);
    DragAcceptFiles(g_hwnd, TRUE);
    HttpCallbacks cb = {cb_done, cb_phone};
    load_key();
    int started = http_start(&cb, 0);
    if (started) { save_key(); mdns_start(MDNS_NAME); }
    if (!started) ui_set_status(ST_ERR, L"%ls", L3(L"НЕ УДАЛОСЬ ЗАПУСТИТЬ СЕРВЕР (СМ. ЛОГ)", L"SERVER START FAILED (SEE LOG)", L"服务器启动失败（见日志）"));
    A.fw = -1; A.hs = HSU_NONE;
    CloseHandle(CreateThread(NULL, 0, fw_thread, NULL, 0, NULL));
    wakeEv = CreateEventW(NULL, FALSE, FALSE, NULL);
    CloseHandle(CreateThread(NULL, 0, worker, NULL, 0, NULL));
    timeBeginPeriod(1);
    SetTimer(g_hwnd, 1, 15, NULL);
    if (argc > 1) add_paths(argv + 1, argc - 1);
    ShowWindow(g_hwnd, show);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    timeEndPeriod(1);
    return 0;
}
