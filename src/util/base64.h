/* base64.h -- the iTerm2 image protocol carries its payload as base64. */
#ifndef RV_BASE64_H
#define RV_BASE64_H

#include <stddef.h>

/* Number of bytes rv_base64_encode writes for `n` input bytes (no NUL). */
size_t rv_base64_len(size_t n);

/* Encodes `n` bytes of `src` into `dst`, which must hold rv_base64_len(n)
   bytes.  Returns the number of bytes written. */
size_t rv_base64_encode(const void *src, size_t n, char *dst);

#endif /* RV_BASE64_H */
