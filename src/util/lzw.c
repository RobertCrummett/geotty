#include "util/lzw.h"

#include <string.h>

#define CLEAR_CODE 256
#define EOI_CODE   257
#define FIRST_CODE 258
#define MAX_CODE   4096         /* 12 bits is as wide as TIFF's LZW goes */

/* Each table entry is a byte appended to an earlier entry, so a string is a
 * chain walked backwards.  Storing the length as well means the output can be
 * written directly at the right offset rather than reversed afterwards. */
typedef struct {
    uint16_t prefix;
    uint16_t len;
    uint8_t  suffix;
} entry;

typedef struct {
    const uint8_t *src;
    size_t         len, pos;
    uint32_t       acc;         /* bit accumulator, most significant first */
    int            nbits;
} msbreader;

static int next_code(msbreader *b, int width)
{
    while (b->nbits < width) {
        if (b->pos >= b->len) return -1;
        b->acc = (b->acc << 8) | b->src[b->pos++];
        b->nbits += 8;
    }
    b->nbits -= width;
    return (int)((b->acc >> b->nbits) & ((1u << width) - 1u));
}

/* Writes the string for `code` at dst[at..], which the caller has already
   checked will fit.  Returns 0, or -1 if the chain is broken -- which a
   corrupt stream can produce and which must not become an infinite loop. */
static int emit_string(const entry *tab, int code, uint8_t *dst, size_t at,
                       uint16_t len)
{
    size_t i = at + len;
    int    guard = MAX_CODE + 1;

    while (code >= 0 && guard-- > 0) {
        if (code < 256) {
            if (i == at) return -1;
            dst[--i] = (uint8_t)code;
            return i == at ? 0 : -1;
        }
        if (code < FIRST_CODE || code >= MAX_CODE) return -1;
        if (i == at) return -1;
        dst[--i] = tab[code].suffix;
        code = tab[code].prefix;
    }
    return -1;
}

int64_t sc_lzw_decode(const void *src, size_t srclen, void *dst, size_t dstcap)
{
    entry     tab[MAX_CODE];
    msbreader b;
    uint8_t  *out = dst;
    size_t    n = 0;
    int       width = 9, next = FIRST_CODE, prev = -1;

    memset(&b, 0, sizeof b);
    b.src = src;
    b.len = srclen;

    for (;;) {
        int code = next_code(&b, width);
        uint16_t len;
        int      first;

        if (code < 0) break;                  /* ran out: treat as the end */
        if (code == EOI_CODE) break;
        if (code == CLEAR_CODE) {
            width = 9;
            next = FIRST_CODE;
            prev = -1;
            continue;
        }

        if (code < 256) {
            len = 1;
        } else if (code < next) {
            len = tab[code].len;
        } else if (code == next && prev >= 0) {
            /* The one case that looks like a corrupt stream and is not: the
               encoder emitted a code it defined with this very symbol, which
               happens whenever the input repeats a run.  The string is the
               previous one plus its own first byte. */
            len = (uint16_t)((prev < 256 ? 1 : tab[prev].len) + 1);
        } else {
            return -1;                        /* genuinely out of sequence */
        }

        if (n + len > dstcap) return -1;

        if (code < 256) {
            out[n] = (uint8_t)code;
        } else if (code < next) {
            if (emit_string(tab, code, out, n, len) != 0) return -1;
        } else {
            uint16_t plen = (uint16_t)(prev < 256 ? 1 : tab[prev].len);
            if (prev < 256) out[n] = (uint8_t)prev;
            else if (emit_string(tab, prev, out, n, plen) != 0) return -1;
            out[n + plen] = out[n];
        }
        first = out[n];
        n += len;

        /* Every code after the first defines one new string. */
        if (prev >= 0 && next < MAX_CODE) {
            tab[next].prefix = (uint16_t)prev;
            tab[next].suffix = (uint8_t)first;
            tab[next].len = (uint16_t)((prev < 256 ? 1 : tab[prev].len) + 1);
            next++;
        }
        prev = code;

        /* And the width grows one code early, which is TIFF's ancient bug and
           now its specification.  Off by one here decodes the whole rest of
           the stream as garbage rather than failing. */
        if (next + 1 >= (1 << width) && width < 12) width++;
    }

    return (int64_t)n;
}
