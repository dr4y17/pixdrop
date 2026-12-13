#pragma once
#include <wchar.h>
enum { HS_UNKNOWN = 0, HS_ON = 1, HS_OFF = 2, HS_TRANSITION = 3 };
typedef struct {
    int avail, cap, state, clients, maxClients, opStatus;
    wchar_t ssid[64], pass[80], err[160];
} HsInfo;
int hs_query(HsInfo *h);
int hs_start(HsInfo *h);
int hs_stop(HsInfo *h);
