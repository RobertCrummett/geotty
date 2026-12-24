#include "util/packbits.h"

#include <string.h>

int64_t gty_packbits_decode(const void *src, size_t srclen, void *dst,
                           size_t dstcap)
{
    const uint8_t *in = src;
    uint8_t       *out = dst;
    size_t         pos = 0, made = 0;

    while (made < dstcap) {
        int    n;
        size_t run;

        if (pos >= srclen) return -1;
        n = (int8_t)in[pos++];

        /* -128 is a no-operation.  The specification says so, encoders do not
           write it, and a decoder that reads it as a run of 129 turns a
           damaged stream into a plausible one. */
        if (n == -128) continue;

        /* A run that overshoots what is left is clipped rather than refused.
           Encoders that treat each row as its own little stream pad the last
           one, and the block still decodes to exactly the samples it owes;
           the caller compares the total against what it expected, so a stream
           that ends *short* -- the failure that matters -- is still caught. */
        if (n >= 0) {
            run = (size_t)n + 1;
            if (pos + run > srclen) return -1;
            if (run > dstcap - made) run = dstcap - made;
            memcpy(out + made, in + pos, run);
            pos += (size_t)n + 1;
        } else {
            run = (size_t)(1 - n);
            if (pos >= srclen) return -1;
            if (run > dstcap - made) run = dstcap - made;
            memset(out + made, in[pos++], run);
        }
        made += run;
    }
    return (int64_t)made;
}
