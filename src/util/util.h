/* util.h -- tiny shared helpers.  No dependencies beyond the C library. */
#ifndef SC_UTIL_H
#define SC_UTIL_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SC_MIN(a, b)       ((a) < (b) ? (a) : (b))
#define SC_MAX(a, b)       ((a) > (b) ? (a) : (b))
#define SC_CLAMP(v, lo, hi) SC_MIN(SC_MAX((v), (lo)), (hi))
#define SC_COUNT(a)        ((int)(sizeof(a) / sizeof((a)[0])))
#define SC_UNUSED(x)       ((void)(x))

/* Allocation wrappers that abort rather than return NULL.  scintilla has no
   meaningful recovery path for a failed small allocation; large speculative
   allocations (tile cache) use plain malloc and check. */
void *sc_xmalloc(size_t n);
void *sc_xcalloc(size_t n, size_t size);
void *sc_xrealloc(void *p, size_t n);

/* Restores the terminal (if the terminal layer is live) and exits(1). */
void sc_fatal(const char *fmt, ...);

/* Registered by the terminal layer so sc_fatal can leave a sane console. */
void sc_fatal_set_cleanup(void (*fn)(void));

/* The name in `names` closest to `want`, or NULL if none is close enough to
   be worth suggesting.  For turning "unknown colormap: virdis" into a message
   that also says `viridis` -- a typo is the usual reason to be here, and the
   list of valid names is not always short enough to print in full.

   Case is folded, and a transposition counts as one edit rather than two, so
   `veridis` and `viridsi` both land.  Anything further away is treated as a
   different word and gets NULL, because a confident wrong suggestion is worse
   than none. */
const char *sc_nearest_name(const char *want, const char *const *names, int n);

/* A byte count in the unit somebody would say it in: GB, MB, kB, or bytes.
 *
 * Here rather than in a reader because two of them tell the same story --
 * "this file is shorter than it says it is" -- and one of them told it
 * badly.  ers.c had this; rvr.c formatted in megabytes whatever the size,
 * so a twenty-kilobyte fragment of a survey read as "the file has 0.0 MB",
 * which is true to one decimal place and says nothing.  Two mechanisms for
 * one job, and this is the better one. */
void sc_human_bytes(char *out, size_t outsz, double n);

/* Copies `n` bytes of `s` into `out`, cutting to fit `outsz` without
   leaving half a character behind.
 *
   A name too long for its buffer used to be cut by byte count, and a cut
   that lands inside a UTF-8 sequence puts a byte on the terminal that is
   not a character: :info showed a column called
   "abcdefghijklmnopqrstuvwxyz1234\xc3", a lone lead byte with nothing
   after it.  Nothing downstream can repair that -- sc_term_put_clipped
   knows where characters end, but only in a string that has them.

   The cut moves back to a character boundary rather than forward, so what
   comes out is always shorter than the limit and never longer. */
void sc_utf8_copy(char *out, size_t outsz, const char *s, size_t n);

/* The same, for a string that ends where it says it does.  Five readers
   copy a basename into a fixed field this way and a survey's name is the
   one piece of text in this program that a user chose. */
void sc_utf8_copy_str(char *out, size_t outsz, const char *s);

/* Growable byte buffer, used for building escape-sequence output. */
typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} sc_buf;

void sc_buf_free(sc_buf *b);
void sc_buf_clear(sc_buf *b);
void sc_buf_reserve(sc_buf *b, size_t extra);
void sc_buf_append(sc_buf *b, const void *p, size_t n);

/* Appends one already-laid-out line to `dst`, broken only if it is wider
   than `width`.  Continuations are indented by `indent`, so a wrapped table
   row still reads as belonging to the row above it, and a wrapped sentence
   still reads as one sentence.  Always ends in a newline.

   Truncating instead would be four lines rather than thirty, and would lose
   text silently in a narrow window -- which is the one situation where
   somebody is most likely to be reading this on a machine they do not
   control.  Used for the help panel, the metadata panel, and the errors this
   program prints before it has a window at all. */
void sc_wrap_line(sc_buf *dst, const char *p, size_t len, int indent,
                  int width);

void sc_buf_puts(sc_buf *b, const char *s);
void sc_buf_printf(sc_buf *b, const char *fmt, ...);

#endif /* SC_UTIL_H */
