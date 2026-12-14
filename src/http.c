#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include "app.h"
#include "http.h"

#include "page.inc"
#include "webicon.inc"

#define CHUNK (1 << 20)
#define MAX_CONN 48

static HttpCallbacks CB;
static SOCKET lsock = INVALID_SOCKET;
static HANDLE hAccept, connSem;
static volatile int stop;
static volatile LONG cancelGen, conns;
static CRITICAL_SECTION cs;
static LARGE_INTEGER qf;
static double lastAct;
static int batchCount, batchId;

static double nowt(void) { LARGE_INTEGER q; QueryPerformanceCounter(&q); return (double)q.QuadPart / qf.QuadPart; }

const wchar_t *http_errstr(int e) {
    static __thread wchar_t buf[300];
    wchar_t m[256] = L"";
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, (DWORD)e, 0, m, 256, NULL);
    for (int i = (int)wcslen(m) - 1; i >= 0 && (m[i] == L'\r' || m[i] == L'\n' || m[i] == L'.' || m[i] == L' '); i--) m[i] = 0;
    swprintf(buf, 300, L"WIN %d: %ls", e, m);
    return buf;
}

static wchar_t *lpath(const wchar_t *p) {
    size_t n = wcslen(p);
    wchar_t *o = malloc((n + 12) * sizeof(wchar_t));
    if (n < 240 || !wcsncmp(p, L"\\\\?\\", 4)) wcscpy(o, p);
    else if (!wcsncmp(p, L"\\\\", 2)) { wcscpy(o, L"\\\\?\\UNC\\"); wcscat(o, p + 2); }
    else { wcscpy(o, L"\\\\?\\"); wcscat(o, p); }
    return o;
}

static void recount(void) { A.totalBytes = 0; for (int i = 0; i < A.nitems; i++) A.totalBytes += A.items[i].size; }

static int add_one(const wchar_t *path, const wchar_t *name, uint64_t size) {
    for (int i = 0; i < A.nitems; i++) if (!_wcsicmp(A.items[i].path, path)) return 0;
    if (A.nitems >= MAX_ITEMS) return 0;
    Item *it = &A.items[A.nitems];
    memset(it, 0, sizeof *it);
    wcsncpy(it->path, path, 519); wcsncpy(it->name, name, 259); it->size = size;
    A.nitems++;
    return 1;
}
static int walk(const wchar_t *dir, const wchar_t *rel, int depth) {
    if (depth > 32 || A.nitems >= MAX_ITEMS) return 0;
    wchar_t pat[1100]; swprintf(pat, 1100, L"%ls\\*", dir);
    wchar_t *lp = lpath(pat);
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileExW(lp, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    free(lp);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int n = 0;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..") || (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
        wchar_t src[1100], r[520];
        swprintf(src, 1100, L"%ls\\%ls", dir, fd.cFileName); swprintf(r, 520, L"%ls/%ls", rel, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) n += walk(src, r, depth + 1); }
        else n += add_one(src, r, (uint64_t)fd.nFileSizeHigh << 32 | fd.nFileSizeLow);
    } while (FindNextFileW(h, &fd) && A.nitems < MAX_ITEMS);
    FindClose(h);
    return n;
}
int share_add(const wchar_t *path) {
    wchar_t full[1024];
    if (!GetFullPathNameW(path, 1024, full, NULL)) return 0;
    size_t n = wcslen(full);
    while (n > 3 && (full[n - 1] == L'\\' || full[n - 1] == L'/')) full[--n] = 0;
    wchar_t *lp = lpath(full);
    WIN32_FILE_ATTRIBUTE_DATA fa; int ok = GetFileAttributesExW(lp, GetFileExInfoStandard, &fa);
    free(lp);
    if (!ok) { log_add(L"ERR", L"Cannot open %ls: %ls", full, http_errstr((int)GetLastError())); return 0; }
    const wchar_t *base = wcsrchr(full, L'\\'); base = base ? base + 1 : full;
    EnterCriticalSection(&cs);
    int added;
    if (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) added = walk(full, *base ? base : L"drive", 0);
    else added = add_one(full, base, (uint64_t)fa.nFileSizeHigh << 32 | fa.nFileSizeLow);
    recount(); A.itemsRev++;
    LeaveCriticalSection(&cs);
    if (added) log_add(L"ADD", L"%ls: %d file(s)", base, added);
    return added;
}
void share_remove(int i) {
    EnterCriticalSection(&cs);
    if (i >= 0 && i < A.nitems) { memmove(&A.items[i], &A.items[i + 1], (A.nitems - i - 1) * sizeof(Item)); A.nitems--; recount(); A.itemsRev++; }
    LeaveCriticalSection(&cs);
}
void share_clear(void) { EnterCriticalSection(&cs); A.nitems = 0; recount(); A.itemsRev++; LeaveCriticalSection(&cs); }

static int client_touch(uint32_t ip, const char *ua) {
    double t = nowt();
    int k = -1, isNew = 0;
    EnterCriticalSection(&cs);
    for (int i = 0; i < A.nclients; i++) if (A.clients[i].ip == ip) k = i;
    if (k < 0) {
        if (A.nclients < MAX_CLIENTS) k = A.nclients++;
        else { k = 0; for (int i = 1; i < A.nclients; i++) if (A.clients[i].seen < A.clients[k].seen) k = i; }
        Client *c = &A.clients[k]; memset(c, 0, sizeof *c);
        c->ip = ip; c->first = t;
        const char *kinds[] = {"iPhone", "iPad", "Android", "Mac", "Windows", "Linux"};
        const wchar_t *kn[] = {L"iPhone", L"iPad", L"Android", L"Mac", L"Windows", L"Linux"};
        int kind = -1;
        for (int i = 0; i < 6 && ua; i++) if (strstr(ua, kinds[i])) { kind = i; break; }
        c->kind = kind;
        swprintf(c->name, 48, L"%ls %u", kind >= 0 ? kn[kind] : L"Browser", ip >> 24);
        isNew = 1;
    } else if (t - A.clients[k].seen > 30) isNew = 1;
    A.clients[k].seen = t;
    LeaveCriticalSection(&cs);
    if (isNew && CB.phone) CB.phone(k);
    return k;
}

static void hist_add(int dir, int ok, const wchar_t *name, const wchar_t *who, uint64_t bytes, const wchar_t *path) {
    EnterCriticalSection(&cs);
    if (A.nhist == MAX_HIST) A.nhist--;
    memmove(&A.hist[1], &A.hist[0], A.nhist * sizeof(Hist));
    Hist *h = &A.hist[0]; memset(h, 0, sizeof *h);
    h->dir = dir; h->ok = ok; wcsncpy(h->name, name, 259); wcsncpy(h->who, who, 47); h->bytes = bytes; if (path) wcsncpy(h->path, path, 519);
    A.nhist++;
    LeaveCriticalSection(&cs);
}

static void xfer_begin(int dir, const wchar_t *name, uint64_t size, int bid, int bcount, uint64_t btotal, const wchar_t *who) {
    EnterCriticalSection(&cs);
    if (!A.busy || A.dir != dir) {
        A.busy = 1; A.dir = dir; A.result = RES_NONE; A.done = 0; A.total = 0; A.fileIdx = 0; A.fileCount = 0;
        A.okCount = 0; A.errCount = 0; A.jobMsg[0] = 0; A.speed = 0; A.eta = 0; batchId = 0; batchCount = 0;
        wcsncpy(A.jobWho, who, 47);
    }
    if (dir == DIR_UP && bid) {
        if (bid != batchId) { batchId = bid; batchCount += bcount; A.fileCount += bcount; A.total += btotal; }
    } else { A.fileCount++; A.total += size; }
    A.fileIdx++;
    A.active++;
    wcsncpy(A.curFile, name, 259);
    lastAct = nowt();
    LeaveCriticalSection(&cs);
}
static void xfer_end(int ok, const wchar_t *msg) {
    EnterCriticalSection(&cs);
    A.active--;
    if (ok) A.okCount++; else { A.errCount++; if (msg && msg[0]) wcsncpy(A.jobMsg, msg, 255); }
    lastAct = nowt();
    LeaveCriticalSection(&cs);
}

void http_tick(double dt) {
    static uint64_t lastD; static double sp;
    int fin = 0, res = RES_NONE;
    EnterCriticalSection(&cs);
    if (A.busy && A.active == 0) {
        double idle = nowt() - lastAct;
        int complete = A.dir == DIR_DOWN || A.fileIdx >= A.fileCount;
        if ((complete && idle > 1.2) || idle > 6) {
            fin = 1;
            if (cancelGen && A.errCount) res = RES_CANCEL;
            else if (A.errCount || !complete) res = RES_ERR;
            else res = RES_OK;
            if (res == RES_OK) {
                wchar_t sz[32]; double v = (double)A.done;
                if (v >= 1 << 30) swprintf(sz, 32, L"%.1f GB", v / (1 << 30)); else if (v >= 1 << 20) swprintf(sz, 32, L"%.1f MB", v / (1 << 20)); else swprintf(sz, 32, L"%.0f KB", v / 1024);
                swprintf(A.jobMsg, 256, L"%ls %u %ls, %ls", T(A.dir == DIR_UP ? S_ST_GOT : S_ST_SENT), A.okCount, T(S_FILES_N), sz);
            } else if (!complete && !A.jobMsg[0]) swprintf(A.jobMsg, 256, L"%ls", L3(L"Телефон прервал передачу", L"The phone stopped the transfer", L"手机中断了传输"));
            A.busy = 0; cancelGen = 0;
        }
    }
    LeaveCriticalSection(&cs);
    if (fin) { log_add(res == RES_OK ? L" OK" : L"ERR", L"%ls", A.jobMsg); if (CB.job_done) CB.job_done(res); }
    if (!A.busy || dt <= 0) { lastD = A.done; sp = 0; A.speed = 0; A.eta = 0; return; }
    uint64_t dn = A.done;
    if (dn < lastD) lastD = dn;
    double inst = (double)(dn - lastD) / dt, k = 1 - exp(-dt * 1.5);
    sp += (inst - sp) * k; lastD = dn;
    A.speed = sp / 1048576.0;
    A.eta = sp > 1024 && A.total > dn ? (double)(A.total - dn) / sp : 0;
}
void http_cancel(void) { if (A.busy) InterlockedIncrement(&cancelGen); }

typedef struct {
    SOCKET s; uint32_t ip;
    char method[8], path[2048], cookie[256], ua[256], range[64];
    int64_t clen;
    char *buf; int blen, bpos;
} Req;

static int send_all(SOCKET s, const void *b, int n) {
    const char *p = b;
    while (n > 0) { int k = send(s, p, n, 0); if (k <= 0) return 0; p += k; n -= k; }
    return 1;
}
static void respond(SOCKET s, int code, const char *ctype, const char *extra, const void *body, int64_t len) {
    const char *msg = code == 200 ? "OK" : code == 206 ? "Partial Content" : code == 302 ? "Found" : code == 400 ? "Bad Request" : code == 403 ? "Forbidden" : code == 404 ? "Not Found" : code == 409 ? "Conflict" : code == 416 ? "Range Not Satisfiable" : code == 500 ? "Internal Server Error" : code == 507 ? "Insufficient Storage" : "Error";
    char h[1400];
    int n = snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lld\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n%s\r\n",
                     code, msg, ctype, (long long)len, extra ? extra : "");
    send_all(s, h, n);
    if (body && len > 0) send_all(s, body, (int)len);
}
static void json(SOCKET s, int code, const char *j) { respond(s, code, "application/json; charset=utf-8", NULL, j, (int64_t)strlen(j)); }

static int read_headers(Req *r) {
    r->buf = malloc(16384); r->blen = 0; r->bpos = 0;
    int end = -1;
    while (r->blen < 16383) {
        int k = recv(r->s, r->buf + r->blen, 16383 - r->blen, 0);
        if (k <= 0) return 0;
        r->blen += k; r->buf[r->blen] = 0;
        char *e = strstr(r->buf, "\r\n\r\n");
        if (e) { end = (int)(e - r->buf) + 4; break; }
    }
    if (end < 0) return 0;
    r->bpos = end;
    if (sscanf(r->buf, "%7s %2047s", r->method, r->path) != 2) return 0;
    r->clen = -1;
    for (char *l = strstr(r->buf, "\r\n"); l && l < r->buf + end - 2; l = strstr(l + 2, "\r\n")) {
        char *v = l + 2, *c = strchr(v, ':'), *e = strstr(v, "\r\n");
        if (!c || !e || c > e) continue;
        int kl = (int)(c - v); c++; while (*c == ' ') c++;
        int vl = (int)(e - c);
        if (kl == 14 && !_strnicmp(v, "Content-Length", 14)) r->clen = _strtoi64(c, NULL, 10);
        else if (kl == 6 && !_strnicmp(v, "Cookie", 6)) snprintf(r->cookie, sizeof r->cookie, "%.*s", vl, c);
        else if (kl == 10 && !_strnicmp(v, "User-Agent", 10)) snprintf(r->ua, sizeof r->ua, "%.*s", vl, c);
        else if (kl == 5 && !_strnicmp(v, "Range", 5)) snprintf(r->range, sizeof r->range, "%.*s", vl, c);
    }
    return 1;
}
static int body_read(Req *r, char *dst, int want) {
    if (r->bpos < r->blen) {
        int k = r->blen - r->bpos; if (k > want) k = want;
        memcpy(dst, r->buf + r->bpos, k); r->bpos += k; return k;
    }
    return recv(r->s, dst, want, 0);
}

static int qparam(const char *path, const char *key, char *o, int n);

static int authed(Req *r) {
    char k[64];
    if (qparam(r->path, "k", k, sizeof k) && !strcmp(k, A.token)) return 1;
    char want[40]; snprintf(want, sizeof want, "pxd=%s", A.token);
    for (const char *p = r->cookie; (p = strstr(p, want)); p++) {
        char after = p[strlen(want)];
        if ((p == r->cookie || p[-1] == ' ' || p[-1] == ';') && (after == 0 || after == ';')) return 1;
    }
    return 0;
}

static void pct_decode(const char *s, char *o, int n) {
    int k = 0;
    for (; *s && k < n - 1; s++) {
        if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) { char h[3] = {s[1], s[2], 0}; o[k++] = (char)strtol(h, NULL, 16); s += 2; }
        else if (*s == '+') o[k++] = ' ';
        else o[k++] = *s;
    }
    o[k] = 0;
}
static int qparam(const char *path, const char *key, char *o, int n) {
    const char *q = strchr(path, '?');
    if (!q) return 0;
    size_t kl = strlen(key);
    for (const char *p = q + 1; p && *p; ) {
        const char *amp = strchr(p, '&');
        size_t len = amp ? (size_t)(amp - p) : strlen(p);
        if (len > kl && !strncmp(p, key, kl) && p[kl] == '=') {
            char raw[2048]; size_t vl = len - kl - 1; if (vl >= sizeof raw) vl = sizeof raw - 1;
            memcpy(raw, p + kl + 1, vl); raw[vl] = 0;
            pct_decode(raw, o, n);
            return 1;
        }
        p = amp ? amp + 1 : NULL;
    }
    return 0;
}

static void json_str(char *o, size_t cap, size_t *pos, const char *s) {
    if (*pos + 2 >= cap) return;
    o[(*pos)++] = '"';
    for (; *s && *pos + 8 < cap; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { o[(*pos)++] = '\\'; o[(*pos)++] = (char)c; }
        else if (c < 0x20) *pos += (size_t)snprintf(o + *pos, cap - *pos, "\\u%04x", c);
        else o[(*pos)++] = (char)c;
    }
    o[(*pos)++] = '"'; o[*pos] = 0;
}
static void utf8(char *o, int n, const wchar_t *s) { if (!WideCharToMultiByte(CP_UTF8, 0, s, -1, o, n, NULL, NULL)) o[0] = 0; o[n - 1] = 0; }

static const char *lang_code(void) { return A.lang == 2 ? "zh" : A.lang == 1 ? "en" : "ru"; }

static void api_state(Req *r) {
    size_t cap = 256 + (size_t)A.nitems * 900, pos = 0;
    char *o = malloc(cap), tmp[800];
    utf8(tmp, sizeof tmp, A.myName);
    pos += (size_t)snprintf(o, cap, "{\"pc\":");
    json_str(o, cap, &pos, tmp);
    pos += (size_t)snprintf(o + pos, cap - pos, ",\"lang\":\"%s\",\"rev\":%d,\"busy\":%d,\"files\":[", lang_code(), A.itemsRev, A.busy);
    EnterCriticalSection(&cs);
    for (int i = 0; i < A.nitems; i++) {
        utf8(tmp, sizeof tmp, A.items[i].name);
        pos += (size_t)snprintf(o + pos, cap - pos, "%s{\"i\":%d,\"s\":%llu,\"n\":", i ? "," : "", i, (unsigned long long)A.items[i].size);
        json_str(o, cap, &pos, tmp);
        if (pos + 2 < cap) { o[pos++] = '}'; o[pos] = 0; }
    }
    LeaveCriticalSection(&cs);
    pos += (size_t)snprintf(o + pos, cap - pos, "]}");
    json(r->s, 200, o);
    free(o);
}

static int bad_name(const wchar_t *c) {
    static const wchar_t *res[] = {L"CON", L"PRN", L"AUX", L"NUL", L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7", L"COM8", L"COM9",
                                   L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9"};
    wchar_t stem[8] = L""; size_t k = 0;
    while (c[k] && c[k] != L'.' && k < 7) { stem[k] = c[k]; k++; }
    stem[k] = 0;
    if (!c[k] || c[k] == L'.') for (unsigned i = 0; i < sizeof res / sizeof res[0]; i++) if (!_wcsicmp(stem, res[i])) return 1;
    return 0;
}
static void safe_name(wchar_t *o, int n, const char *u8) {
    wchar_t w[300]; int k = MultiByteToWideChar(CP_UTF8, 0, u8, -1, w, 300); if (k <= 0) w[0] = 0; w[299] = 0;
    const wchar_t *b = w;
    for (const wchar_t *p = w; *p; p++) if (*p == L'/' || *p == L'\\') b = p + 1;
    int j = 0;
    for (; *b && j < n - 8 && j < 200; b++) o[j++] = (*b < 32 || wcschr(L"<>:\"|?*", *b)) ? L'_' : *b;
    o[j] = 0;
    while (j && (o[j - 1] == L'.' || o[j - 1] == L' ')) o[--j] = 0;
    while (o[0] == L' ') memmove(o, o + 1, wcslen(o) * sizeof(wchar_t));
    if (!o[0] || !wcscmp(o, L".") || !wcscmp(o, L"..")) wcscpy(o, L"file");
    if (bad_name(o)) { memmove(o + 1, o, (wcslen(o) + 1) * sizeof(wchar_t)); o[0] = L'_'; }
}
static int exists(const wchar_t *p) { wchar_t *lp = lpath(p); int e = GetFileAttributesW(lp) != INVALID_FILE_ATTRIBUTES; free(lp); return e; }
static int mkdirs(const wchar_t *p) {
    wchar_t *lp = lpath(p);
    DWORD at = GetFileAttributesW(lp);
    if (at != INVALID_FILE_ATTRIBUTES) { free(lp); return (at & FILE_ATTRIBUTE_DIRECTORY) != 0; }
    free(lp);
    wchar_t *c = _wcsdup(p), *s = wcsrchr(c, L'\\');
    int ok = 1;
    if (s && s > c + 2) { *s = 0; ok = mkdirs(c); }
    free(c);
    if (!ok) return 0;
    lp = lpath(p);
    ok = CreateDirectoryW(lp, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
    free(lp);
    return ok;
}

static CRITICAL_SECTION nameCs;

static void api_upload(Req *r, int ci) {
    char nm[1024] = "", v[64];
    int64_t size = -1, btotal = 0; int bid = 0, bcount = 1;
    qparam(r->path, "n", nm, sizeof nm);
    if (qparam(r->path, "s", v, sizeof v)) size = _strtoi64(v, NULL, 10);
    if (qparam(r->path, "b", v, sizeof v)) bid = atoi(v);
    if (qparam(r->path, "c", v, sizeof v)) bcount = atoi(v);
    if (qparam(r->path, "t", v, sizeof v)) btotal = _strtoi64(v, NULL, 10);
    if (size < 0 || r->clen != size || bcount < 1 || bcount > 100000 || btotal < size) { json(r->s, 400, "{\"ok\":0,\"err\":\"bad\"}"); return; }
    wchar_t name[260]; safe_name(name, 260, nm);
    wchar_t who[48]; wcsncpy(who, A.clients[ci].name, 47); who[47] = 0;
    if (!mkdirs(A.recvDir)) { json(r->s, 500, "{\"ok\":0,\"err\":\"write\"}"); log_add(L"ERR", L"Cannot use folder %ls", A.recvDir); return; }
    ULARGE_INTEGER fr; wchar_t *ld = lpath(A.recvDir);
    int okSpace = !GetDiskFreeSpaceExW(ld, &fr, NULL, NULL) || fr.QuadPart >= (uint64_t)size + (16ull << 20);
    free(ld);
    if (!okSpace) { json(r->s, 507, "{\"ok\":0,\"err\":\"nospace\"}"); log_add(L"ERR", L"Not enough space for %ls", name); return; }
    LONG gen = cancelGen;
    xfer_begin(DIR_UP, name, (uint64_t)size, bid, bcount, (uint64_t)btotal, who);
    wchar_t final[900], part[920];
    EnterCriticalSection(&nameCs);
    swprintf(final, 900, L"%ls\\%ls", A.recvDir, name);
    const wchar_t *dot = wcsrchr(name, L'.');
    for (int k = 2; exists(final) || (swprintf(part, 920, L"%ls.pxpart", final), exists(part)); k++) {
        if (dot && dot != name) swprintf(final, 900, L"%ls\\%.*ls (%d)%ls", A.recvDir, (int)(dot - name), name, k, dot);
        else swprintf(final, 900, L"%ls\\%ls (%d)", A.recvDir, name, k);
    }
    swprintf(part, 920, L"%ls.pxpart", final);
    wchar_t *lp = lpath(part);
    HANDLE f = CreateFileW(lp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    free(lp);
    LeaveCriticalSection(&nameCs);
    wchar_t msg[300] = L"";
    int ok = 0;
    if (f == INVALID_HANDLE_VALUE) { swprintf(msg, 300, L"%ls: %ls", name, http_errstr((int)GetLastError())); json(r->s, 500, "{\"ok\":0,\"err\":\"write\"}"); goto done; }
    char *buf = malloc(CHUNK);
    int64_t left = size; int werr = 0;
    while (left > 0) {
        if (cancelGen != gen || stop) { swprintf(msg, 300, L"%ls", T(S_CANCELLED)); break; }
        int want = left > CHUNK ? CHUNK : (int)left, got = 0;
        while (got < want) { int k = body_read(r, buf + got, want - got); if (k <= 0) break; got += k; A.done += (uint64_t)k; }
        if (got <= 0) break;
        DWORD wr = 0;
        if (!WriteFile(f, buf, (DWORD)got, &wr, NULL) || wr != (DWORD)got) { werr = (int)GetLastError(); break; }
        left -= got;
        if (got < want) break;
    }
    free(buf);
    CloseHandle(f);
    wchar_t *l1 = lpath(part), *l2 = lpath(final);
    if (!left && MoveFileExW(l1, l2, 0)) {
        ok = 1;
        char out[1024], j[1200]; utf8(out, sizeof out, wcsrchr(final, L'\\') + 1);
        size_t pos = 0; pos += (size_t)snprintf(j, sizeof j, "{\"ok\":1,\"name\":"); json_str(j, sizeof j, &pos, out); snprintf(j + pos, sizeof j - pos, "}");
        json(r->s, 200, j);
        log_add(L"RCV", L"%ls (%lld bytes) from %ls", wcsrchr(final, L'\\') + 1, (long long)size, who);
        wcsncpy(A.lastFile, final, 519);
    } else {
        DeleteFileW(l1);
        if (werr) { swprintf(msg, 300, L"%ls: %ls", name, http_errstr(werr)); json(r->s, 500, "{\"ok\":0,\"err\":\"write\"}"); }
        else if (!msg[0]) swprintf(msg, 300, L"%ls: %ls", name, L3(L"соединение прервано", L"connection lost", L"连接中断"));
        if (msg[0] && !werr) json(r->s, 409, "{\"ok\":0,\"err\":\"cancel\"}");
    }
    free(l1); free(l2);
done:
    if (!ok) log_add(L"ERR", L"%ls", msg);
    hist_add(DIR_UP, ok, ok ? wcsrchr(final, L'\\') + 1 : name, who, (uint64_t)size, ok ? final : NULL);
    xfer_end(ok, msg);
}

static const char *mime(const wchar_t *n) {
    const wchar_t *d = wcsrchr(n, L'.');
    if (!d) return "application/octet-stream";
    static const struct { const wchar_t *e; const char *m; } T2[] = {
        {L".jpg", "image/jpeg"}, {L".jpeg", "image/jpeg"}, {L".png", "image/png"}, {L".gif", "image/gif"}, {L".webp", "image/webp"},
        {L".heic", "image/heic"}, {L".mp4", "video/mp4"}, {L".mov", "video/quicktime"}, {L".mp3", "audio/mpeg"}, {L".m4a", "audio/mp4"},
        {L".pdf", "application/pdf"}, {L".txt", "text/plain; charset=utf-8"}, {L".zip", "application/zip"}, {L".apk", "application/vnd.android.package-archive"}};
    for (unsigned i = 0; i < sizeof T2 / sizeof T2[0]; i++) if (!_wcsicmp(d, T2[i].e)) return T2[i].m;
    return "application/octet-stream";
}

static void api_file(Req *r, int ci) {
    int idx = atoi(r->path + 3);
    char rv[16];
    if (qparam(r->path, "r", rv, sizeof rv) && atoi(rv) != A.itemsRev) { respond(r->s, 409, "text/plain; charset=utf-8", NULL, "list changed, reload", 20); return; }
    Item it;
    EnterCriticalSection(&cs);
    int ok = idx >= 0 && idx < A.nitems;
    if (ok) it = A.items[idx];
    LeaveCriticalSection(&cs);
    if (!ok) { respond(r->s, 404, "text/plain", NULL, "gone", 4); return; }
    wchar_t *lp = lpath(it.path);
    HANDLE f = CreateFileW(lp, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    free(lp);
    LARGE_INTEGER fs;
    if (f == INVALID_HANDLE_VALUE || !GetFileSizeEx(f, &fs)) { if (f != INVALID_HANDLE_VALUE) CloseHandle(f); respond(r->s, 404, "text/plain", NULL, "missing", 7); return; }
    int64_t size = fs.QuadPart, a = 0, b = size - 1;
    int partial = 0;
    if (r->range[0] && !_strnicmp(r->range, "bytes=", 6) && !strchr(r->range, ',')) {
        const char *p = r->range + 6;
        if (*p == '-') { int64_t n = _strtoi64(p + 1, NULL, 10); a = n >= size ? 0 : size - n; }
        else { char *e; a = _strtoi64(p, &e, 10); if (*e == '-' && e[1]) b = _strtoi64(e + 1, NULL, 10); }
        if (b >= size) b = size - 1;
        if (a < 0 || a > b) { char ex[64]; snprintf(ex, sizeof ex, "Content-Range: bytes */%lld\r\n", (long long)size); respond(r->s, 416, "text/plain", ex, NULL, 0); CloseHandle(f); return; }
        partial = 1;
    }
    const wchar_t *bn = wcsrchr(it.name, L'/'); bn = bn ? bn + 1 : it.name;
    char u8[800], enc[2400], ascii[300]; utf8(u8, sizeof u8, bn);
    int k = 0, m = 0;
    for (const unsigned char *p = (const unsigned char *)u8; *p && k < (int)sizeof enc - 4; p++) {
        if (isalnum(*p) || strchr("-._~", *p)) enc[k++] = (char)*p; else k += snprintf(enc + k, sizeof enc - k, "%%%02X", *p);
        if (m < (int)sizeof ascii - 1) ascii[m++] = *p < 0x80 && *p >= 0x20 && *p != '"' && *p != '\\' ? (char)*p : '_';
    }
    enc[k] = 0; ascii[m] = 0;
    char ex[3400];
    int n = snprintf(ex, sizeof ex, "Accept-Ranges: bytes\r\nContent-Disposition: attachment; filename=\"%s\"; filename*=UTF-8''%s\r\n", ascii, enc);
    if (partial) snprintf(ex + n, sizeof ex - n, "Content-Range: bytes %lld-%lld/%lld\r\n", (long long)a, (long long)b, (long long)size);
    int64_t len = size ? b - a + 1 : 0;
    respond(r->s, partial ? 206 : 200, mime(bn), ex, NULL, len);
    if (!strcmp(r->method, "HEAD") || len <= 0) { CloseHandle(f); return; }
    LARGE_INTEGER off; off.QuadPart = a; SetFilePointerEx(f, off, NULL, FILE_BEGIN);
    wchar_t who[48]; wcsncpy(who, A.clients[ci].name, 47); who[47] = 0;
    int track = len > 65536 || !partial;
    LONG gen = cancelGen;
    if (track) xfer_begin(DIR_DOWN, bn, (uint64_t)len, 0, 1, 0, who);
    char *buf = malloc(CHUNK);
    int64_t left = len; wchar_t msg[300] = L"";
    while (left > 0) {
        if (cancelGen != gen || stop) { swprintf(msg, 300, L"%ls", T(S_CANCELLED)); break; }
        DWORD want = left > CHUNK ? CHUNK : (DWORD)left, got = 0;
        if (!ReadFile(f, buf, want, &got, NULL) || !got) { swprintf(msg, 300, L"%ls: %ls", bn, http_errstr((int)GetLastError())); break; }
        if (!send_all(r->s, buf, (int)got)) break;
        left -= got;
        if (track) A.done += got;
    }
    free(buf); CloseHandle(f);
    ok = left == 0;
    if (!ok && !msg[0]) swprintf(msg, 300, L"%ls: %ls", bn, L3(L"телефон прервал загрузку", L"the phone stopped the download", L"手机中断了下载"));
    if (track) {
        if (ok) log_add(L"SND", L"%ls → %ls", bn, who); else log_add(L"WRN", L"%ls", msg);
        hist_add(DIR_DOWN, ok, bn, who, (uint64_t)len, it.path);
        xfer_end(ok, msg);
    }
}

static const char DENIED[] = "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>PixDrop</title>"
    "<body style='background:#000;color:#ff8a1e;font:700 18px monospace;text-align:center;padding:60px 20px;text-transform:uppercase'>"
    "<div style='font-size:34px;letter-spacing:4px'>PIXDROP</div><p>Отсканируйте QR-код в окне PixDrop ещё раз</p><p>Scan the QR code in the PixDrop window again</p><p>请重新扫描 PixDrop 窗口中的二维码</p>";

static const char CSP[] = "Content-Security-Policy: default-src 'self'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; img-src 'self' data: http://" MDNS_NAME ".local http://" MDNS_NAME ".local:*; manifest-src 'self'\r\n";
static const unsigned char PING_GIF[] = {0x47,0x49,0x46,0x38,0x39,0x61,1,0,1,0,0x80,0,0,0,0,0,0xff,0xff,0xff,0x21,0xf9,4,1,0,0,0,0,0x2c,0,0,0,0,1,0,1,0,0,2,2,0x44,1,0,0x3b};

static DWORD WINAPI conn_thread(void *pv) {
    Req *r = pv;
    DWORD to = 60000; setsockopt(r->s, SOL_SOCKET, SO_RCVTIMEO, (char *)&to, sizeof to); setsockopt(r->s, SOL_SOCKET, SO_SNDTIMEO, (char *)&to, sizeof to);
    int sb = 1 << 20; setsockopt(r->s, SOL_SOCKET, SO_SNDBUF, (char *)&sb, sizeof sb); setsockopt(r->s, SOL_SOCKET, SO_RCVBUF, (char *)&sb, sizeof sb);
    if (!read_headers(r)) goto out;
    char tokpath[40]; snprintf(tokpath, sizeof tokpath, "/s/%s", A.token);
    if (!strcmp(r->method, "GET") && !strncmp(r->path, tokpath, strlen(tokpath)) && (r->path[strlen(tokpath)] == 0 || r->path[strlen(tokpath)] == '?')) {
        char ex[480]; snprintf(ex, sizeof ex, "Set-Cookie: pxd=%s; Path=/; HttpOnly; SameSite=Lax\r\nSet-Cookie: pxl=%s; Path=/; SameSite=Lax\r\nReferrer-Policy: no-referrer\r\n%s", A.token, lang_code(), CSP);
        respond(r->s, 200, "text/html; charset=utf-8", ex, PAGE, (int64_t)sizeof PAGE - 1);
        client_touch(r->ip, r->ua);
        goto out;
    }
    if (!strcmp(r->path, "/favicon.ico")) { respond(r->s, 404, "text/plain", NULL, NULL, 0); goto out; }
    if (!strcmp(r->path, "/icon-180.png")) { respond(r->s, 200, "image/png", NULL, ICON180, sizeof ICON180); goto out; }
    if (!strcmp(r->path, "/icon-192.png")) { respond(r->s, 200, "image/png", NULL, ICON192, sizeof ICON192); goto out; }
    if (!strcmp(r->path, "/icon-512.png")) { respond(r->s, 200, "image/png", NULL, ICON512, sizeof ICON512); goto out; }
    if (!authed(r)) { respond(r->s, 403, "text/html; charset=utf-8", NULL, DENIED, (int64_t)strlen(DENIED)); goto out; }
    int ci = client_touch(r->ip, r->ua);
    if (!strcmp(r->method, "GET") && (!strcmp(r->path, "/") || !strncmp(r->path, "/?", 2))) {
        char ex[400]; snprintf(ex, sizeof ex, "Set-Cookie: pxl=%s; Path=/; SameSite=Lax\r\n%s", lang_code(), CSP);
        respond(r->s, 200, "text/html; charset=utf-8", ex, PAGE, (int64_t)sizeof PAGE - 1);
    }
    else if (!strcmp(r->method, "GET") && !strncmp(r->path, "/ping.gif", 9)) respond(r->s, 200, "image/gif", NULL, PING_GIF, sizeof PING_GIF);
    else if (!strcmp(r->method, "GET") && !strncmp(r->path, "/manifest.json", 14)) {
        char m[600]; int n = snprintf(m, sizeof m, "{\"name\":\"PixDrop\",\"short_name\":\"PixDrop\",\"start_url\":\"/s/%s\",\"scope\":\"/\",\"display\":\"standalone\",\"background_color\":\"#000000\",\"theme_color\":\"#000000\",\"icons\":[{\"src\":\"/icon-192.png\",\"sizes\":\"192x192\",\"type\":\"image/png\"},{\"src\":\"/icon-512.png\",\"sizes\":\"512x512\",\"type\":\"image/png\",\"purpose\":\"any maskable\"}]}", A.token);
        respond(r->s, 200, "application/manifest+json", NULL, m, n);
    }
    else if (!strcmp(r->method, "GET") && !strncmp(r->path, "/api/state", 10)) api_state(r);
    else if (!strcmp(r->method, "POST") && !strncmp(r->path, "/api/up?", 8)) api_upload(r, ci);
    else if ((!strcmp(r->method, "GET") || !strcmp(r->method, "HEAD")) && !strncmp(r->path, "/f/", 3)) api_file(r, ci);
    else respond(r->s, 404, "text/plain", NULL, "not found", 9);
out:
    shutdown(r->s, SD_SEND);
    { char d[512]; u_long nb = 1; ioctlsocket(r->s, FIONBIO, &nb); DWORD t0 = GetTickCount(); while (GetTickCount() - t0 < 200 && recv(r->s, d, sizeof d, 0) > 0) {} }
    closesocket(r->s);
    free(r->buf); free(r);
    InterlockedDecrement(&conns);
    ReleaseSemaphore(connSem, 1, NULL);
    return 0;
}

static DWORD WINAPI accept_thread(void *arg) {
    (void)arg;
    while (!stop) {
        fd_set rs; FD_ZERO(&rs); FD_SET(lsock, &rs);
        struct timeval tv = {0, 250000};
        if (select(0, &rs, NULL, NULL, &tv) <= 0) continue;
        struct sockaddr_in from; int fl = sizeof from;
        SOCKET c = accept(lsock, (struct sockaddr *)&from, &fl);
        if (c == INVALID_SOCKET) continue;
        if (WaitForSingleObject(connSem, 0) != WAIT_OBJECT_0) { closesocket(c); continue; }
        Req *r = calloc(1, sizeof *r); r->s = c; r->ip = from.sin_addr.s_addr;
        InterlockedIncrement(&conns);
        HANDLE h = CreateThread(NULL, 0, conn_thread, r, 0, NULL);
        if (h) CloseHandle(h); else { closesocket(c); free(r); InterlockedDecrement(&conns); ReleaseSemaphore(connSem, 1, NULL); }
    }
    return 0;
}

static void make_token(void) {
    static const char al[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    HMODULE adv = LoadLibraryW(L"advapi32.dll");
    typedef BOOLEAN (WINAPI *RGR)(void *, ULONG);
    RGR rg = adv ? (RGR)GetProcAddress(adv, "SystemFunction036") : NULL;
    uint8_t b[10];
    if (!rg || !rg(b, sizeof b)) { LARGE_INTEGER q; QueryPerformanceCounter(&q); srand((unsigned)q.QuadPart ^ GetCurrentProcessId()); for (int i = 0; i < 10; i++) b[i] = (uint8_t)rand(); }
    for (int i = 0; i < 10; i++) A.token[i] = al[b[i] & 31];
    A.token[10] = 0;
}

int http_start(const HttpCallbacks *cb, uint16_t port) {
    CB = *cb;
    QueryPerformanceFrequency(&qf);
    InitializeCriticalSection(&cs); InitializeCriticalSection(&nameCs);
    connSem = CreateSemaphoreW(NULL, MAX_CONN, MAX_CONN, NULL);
    WSADATA wd; if (WSAStartup(MAKEWORD(2, 2), &wd)) return 0;
    if (strlen(A.token) != 10) make_token();
    lsock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    BOOL ex = TRUE; setsockopt(lsock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char *)&ex, sizeof ex);
    struct sockaddr_in a = {0}; a.sin_family = AF_INET;
    uint16_t base = port ? port : HTTP_PORT;
    A.port = 0;
    if (!port) { a.sin_port = htons(80); if (!bind(lsock, (struct sockaddr *)&a, sizeof a)) A.port = 80; }
    for (int i = 0; i < 20 && !A.port; i++) {
        a.sin_port = htons((uint16_t)(base + i));
        if (!bind(lsock, (struct sockaddr *)&a, sizeof a)) { A.port = (uint16_t)(base + i); break; }
        if (port) break;
    }
    if (!A.port || listen(lsock, 32)) { log_add(L"ERR", L"HTTP listen failed: %ls", http_errstr(WSAGetLastError())); return 0; }
    log_add(L"NET", L"HTTP server on port %u", A.port);
    hAccept = CreateThread(NULL, 0, accept_thread, NULL, 0, NULL);
    return 1;
}
void http_stop(void) {
    if (!hAccept) return;
    stop = 1;
    WaitForSingleObject(hAccept, 2000);
    closesocket(lsock);
    for (int i = 0; i < 30 && conns > 0; i++) Sleep(100);
    hAccept = NULL;
}
