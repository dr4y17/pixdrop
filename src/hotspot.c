#include <windows.h>
#include <stdio.h>
#include "hotspot.h"

typedef void *HSTG;
typedef HRESULT (WINAPI *PRoInit)(int);
typedef HRESULT (WINAPI *PRoFactory)(HSTG, REFIID, void **);
typedef HRESULT (WINAPI *PStrCreate)(const wchar_t *, UINT32, HSTG *);
typedef HRESULT (WINAPI *PStrDelete)(HSTG);
typedef const wchar_t *(WINAPI *PStrRaw)(HSTG, UINT32 *);

static PRoInit pRoInit; static PRoFactory pFactory; static PStrCreate pCreate; static PStrDelete pDelete; static PStrRaw pRaw;
static int loaded = -1;

static const GUID IID_NetInfoStatics = {0x5074f851, 0x950d, 0x4165, {0x9c, 0x15, 0x36, 0x56, 0x19, 0x48, 0x1e, 0xea}};
static const GUID IID_TetherStatics2 = {0x5b235412, 0x35f0, 0x49e7, {0x9b, 0x08, 0x16, 0xd2, 0x78, 0xfb, 0xaa, 0x42}};
static const GUID IID_AsyncInfo = {0x00000036, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

#define VT(o) (*(void ***)(o))
#define CALL(o, slot, T) ((T)VT(o)[slot])
typedef HRESULT (WINAPI *F0)(void *);
typedef HRESULT (WINAPI *F1)(void *, void *);
typedef HRESULT (WINAPI *F2)(void *, void *, void *);
typedef HRESULT (WINAPI *FQI)(void *, REFIID, void **);
typedef ULONG (WINAPI *FREL)(void *);

static void rel(void *o) { if (o) CALL(o, 2, FREL)(o); }

static int load(void) {
    if (loaded >= 0) return loaded;
    HMODULE m = LoadLibraryW(L"combase.dll");
    if (m) {
        pRoInit = (PRoInit)GetProcAddress(m, "RoInitialize");
        pFactory = (PRoFactory)GetProcAddress(m, "RoGetActivationFactory");
        pCreate = (PStrCreate)GetProcAddress(m, "WindowsCreateString");
        pDelete = (PStrDelete)GetProcAddress(m, "WindowsDeleteString");
        pRaw = (PStrRaw)GetProcAddress(m, "WindowsGetStringRawBuffer");
    }
    loaded = pRoInit && pFactory && pCreate && pDelete && pRaw;
    return loaded;
}

static void *factory(const wchar_t *cls, const GUID *iid) {
    HSTG s = NULL; void *f = NULL;
    if (FAILED(pCreate(cls, (UINT32)wcslen(cls), &s))) return NULL;
    if (FAILED(pFactory(s, iid, &f))) f = NULL;
    pDelete(s);
    return f;
}
static void hstr_copy(wchar_t *o, int n, HSTG s) {
    o[0] = 0;
    if (!s) return;
    UINT32 len = 0; const wchar_t *p = pRaw(s, &len);
    if (p) { if ((int)len >= n) len = n - 1; wmemcpy(o, p, len); o[len] = 0; }
    pDelete(s);
}

static HRESULT await(void *op, int ms) {
    void *ai = NULL;
    HRESULT hr = CALL(op, 0, FQI)(op, &IID_AsyncInfo, &ai);
    if (FAILED(hr)) return hr;
    int st = 0;
    for (int i = 0; i < ms / 50; i++) {
        CALL(ai, 7, F1)(ai, &st);
        if (st) break;
        Sleep(50);
    }
    HRESULT ec = S_OK;
    if (st == 3) CALL(ai, 8, F1)(ai, &ec);
    rel(ai);
    if (st == 0) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    if (st == 2) return E_ABORT;
    if (st == 3) return FAILED(ec) ? ec : E_FAIL;
    return S_OK;
}

static void *manager(HsInfo *h) {
    static int inited;
    if (!inited) { pRoInit(1); inited = 1; }
    void *nis = factory(L"Windows.Networking.Connectivity.NetworkInformation", &IID_NetInfoStatics);
    void *tms = factory(L"Windows.Networking.NetworkOperators.NetworkOperatorTetheringManager", &IID_TetherStatics2);
    void *mgr = NULL;
    h->cap = -1;
    if (!nis || !tms) { swprintf(h->err, 160, L"WinRT unavailable"); goto out; }
    void *prof = NULL;
    CALL(nis, 7, F1)(nis, &prof);
    if (prof) {
        int cap = -1; CALL(tms, 6, F2)(tms, prof, &cap); h->cap = cap;
        if (cap == 0) CALL(tms, 7, F2)(tms, prof, &mgr);
        rel(prof);
    }
    if (!mgr) {
        void *vec = NULL;
        CALL(nis, 6, F1)(nis, &vec);
        if (vec) {
            UINT32 n = 0; CALL(vec, 7, F1)(vec, &n);
            for (UINT32 i = 0; i < n && !mgr; i++) {
                void *p = NULL;
                if (SUCCEEDED(((HRESULT (WINAPI *)(void *, UINT32, void **))VT(vec)[6])(vec, i, &p)) && p) {
                    int cap = -1; CALL(tms, 6, F2)(tms, p, &cap);
                    if (cap == 0) { CALL(tms, 7, F2)(tms, p, &mgr); h->cap = 0; }
                    else if (h->cap < 0 || h->cap == 6) h->cap = cap;
                    rel(p);
                }
            }
            rel(vec);
        }
    }
    if (!mgr && !h->err[0]) swprintf(h->err, 160, L"%ls", h->cap < 0 ? L"no network connection" : L"tethering capability %d");
    if (!mgr && h->cap >= 0) { wchar_t t[160]; swprintf(t, 160, h->err, h->cap); wcscpy(h->err, t); }
out:
    rel(nis); rel(tms);
    return mgr;
}

static void read_state(void *mgr, HsInfo *h) {
    UINT32 v = 0; int st = 0;
    CALL(mgr, 6, F1)(mgr, &v); h->maxClients = (int)v;
    CALL(mgr, 7, F1)(mgr, &v); h->clients = (int)v;
    CALL(mgr, 8, F1)(mgr, &st); h->state = st;
    void *cfg = NULL;
    if (SUCCEEDED(CALL(mgr, 9, F1)(mgr, &cfg)) && cfg) {
        HSTG s = NULL;
        if (SUCCEEDED(CALL(cfg, 6, F1)(cfg, &s))) hstr_copy(h->ssid, 64, s);
        s = NULL;
        if (SUCCEEDED(CALL(cfg, 8, F1)(cfg, &s))) hstr_copy(h->pass, 80, s);
        rel(cfg);
    }
}

int hs_query(HsInfo *h) {
    memset(h, 0, sizeof *h); h->state = HS_UNKNOWN;
    if (!load()) { wcscpy(h->err, L"combase.dll"); return 0; }
    void *mgr = manager(h);
    if (!mgr) return 0;
    h->avail = 1;
    read_state(mgr, h);
    rel(mgr);
    return 1;
}

static int op_status(void *op, HsInfo *h) {
    int status = -1;
    HRESULT hr = await(op, 30000);
    if (FAILED(hr)) { swprintf(h->err, 160, L"0x%08lX", (unsigned long)hr); return -1; }
    void *res = NULL;
    if (SUCCEEDED(CALL(op, 8, F1)(op, &res)) && res) {
        CALL(res, 6, F1)(res, &status);
        HSTG s = NULL;
        if (SUCCEEDED(CALL(res, 7, F1)(res, &s))) hstr_copy(h->err, 160, s);
        rel(res);
    }
    return status;
}

static int run(HsInfo *h, int slot) {
    memset(h, 0, sizeof *h); h->state = HS_UNKNOWN;
    if (!load()) return -1;
    void *mgr = manager(h);
    if (!mgr) return -1;
    h->avail = 1;
    void *op = NULL; int st = -1;
    HRESULT hr = CALL(mgr, slot, F1)(mgr, &op);
    if (SUCCEEDED(hr) && op) { st = op_status(op, h); rel(op); }
    else swprintf(h->err, 160, L"0x%08lX", (unsigned long)hr);
    for (int i = 0; i < 40; i++) { read_state(mgr, h); if (h->state != HS_TRANSITION) break; Sleep(100); }
    rel(mgr);
    h->opStatus = st;
    return st;
}
int hs_start(HsInfo *h) { return run(h, 11); }
int hs_stop(HsInfo *h) { return run(h, 12); }
