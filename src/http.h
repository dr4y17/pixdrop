#pragma once
#include <stdint.h>
#include <wchar.h>
#define HTTP_PORT 47830
#define MDNS_NAME "pixdrop"
typedef struct { void (*job_done)(int result); void (*phone)(int idx); } HttpCallbacks;
int  http_start(const HttpCallbacks *cb, uint16_t port);
void http_stop(void);
void http_tick(double dt);
void http_cancel(void);
int  share_add(const wchar_t *path);
void share_remove(int i);
void share_clear(void);
const wchar_t *http_errstr(int code);
