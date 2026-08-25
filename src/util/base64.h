/* base64.h -- the iTerm2 image protocol carries its payload as base64. */
#ifndef SC_BASE64_H
#define SC_BASE64_H

#include <stddef.h>

/* Number of bytes sc_base64_encode writes for `n` input bytes (no NUL). */
size_t sc_base64_len(size_t n);

/* Encodes `n` bytes of `src` into `dst`, which must hold sc_base64_len(n)
   bytes.  Returns the number of bytes written. */
size_t sc_base64_encode(const void *src, size_t n, char *dst);

#endif /* SC_BASE64_H */
