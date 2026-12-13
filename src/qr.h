#pragma once
#include <stdint.h>
#define QR_MAX 57
int qr_encode(const char *text, uint8_t *out, int *size);
