#include "util/base64.h"

#include <stdint.h>

static const char TAB[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t gty_base64_len(size_t n) { return ((n + 2) / 3) * 4; }

size_t gty_base64_encode(const void *src, size_t n, char *dst)
{
    const uint8_t *s = (const uint8_t *)src;
    char *o = dst;
    size_t i = 0;

    for (; i + 3 <= n; i += 3) {
        uint32_t v = ((uint32_t)s[i] << 16) | ((uint32_t)s[i + 1] << 8) | s[i + 2];
        *o++ = TAB[(v >> 18) & 63];
        *o++ = TAB[(v >> 12) & 63];
        *o++ = TAB[(v >> 6) & 63];
        *o++ = TAB[v & 63];
    }
    if (i < n) {
        uint32_t v = (uint32_t)s[i] << 16;
        int rem = (int)(n - i);
        if (rem == 2) v |= (uint32_t)s[i + 1] << 8;
        *o++ = TAB[(v >> 18) & 63];
        *o++ = TAB[(v >> 12) & 63];
        *o++ = rem == 2 ? TAB[(v >> 6) & 63] : '=';
        *o++ = '=';
    }
    return (size_t)(o - dst);
}
