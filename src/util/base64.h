/* base64.h -- the iTerm2 image protocol carries its payload as base64. */
#ifndef GTY_BASE64_H
#define GTY_BASE64_H

#include <stddef.h>

/* Number of bytes gty_base64_encode writes for `n` input bytes (no NUL). */
size_t gty_base64_len(size_t n);

/* Encodes `n` bytes of `src` into `dst`, which must hold gty_base64_len(n)
   bytes.  Returns the number of bytes written. */
size_t gty_base64_encode(const void *src, size_t n, char *dst);

#endif /* GTY_BASE64_H */
