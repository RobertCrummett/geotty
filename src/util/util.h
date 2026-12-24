/* util.h -- tiny shared helpers.  No dependencies beyond the C library. */
#ifndef GTY_UTIL_H
#define GTY_UTIL_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GTY_MIN(a, b)       ((a) < (b) ? (a) : (b))
#define GTY_MAX(a, b)       ((a) > (b) ? (a) : (b))
#define GTY_CLAMP(v, lo, hi) GTY_MIN(GTY_MAX((v), (lo)), (hi))
#define GTY_COUNT(a)        ((int)(sizeof(a) / sizeof((a)[0])))
#define GTY_UNUSED(x)       ((void)(x))

/* Allocation wrappers that abort rather than return NULL.  geotty has no
   meaningful recovery path for a failed small allocation; large speculative
   allocations (tile cache) use plain malloc and check. */
void *gty_xmalloc(size_t n);
void *gty_xcalloc(size_t n, size_t size);
void *gty_xrealloc(void *p, size_t n);

/* Restores the terminal (if the terminal layer is live) and exits(1). */
void gty_fatal(const char *fmt, ...);

/* Registered by the terminal layer so gty_fatal can leave a sane console. */
void gty_fatal_set_cleanup(void (*fn)(void));

/* The name in `names` closest to `want`, or NULL if none is close enough to
   be worth suggesting.  For turning "unknown colormap: virdis" into a message
   that also says `viridis` -- a typo is the usual reason to be here, and the
   list of valid names is not always short enough to print in full.

   Case is folded, and a transposition counts as one edit rather than two, so
   `veridis` and `viridsi` both land.  Anything further away is treated as a
   different word and gets NULL, because a confident wrong suggestion is worse
   than none. */
const char *gty_nearest_name(const char *want, const char *const *names, int n);

/* A byte count in the unit somebody would say it in: GB, MB, kB, or bytes.
 *
 * Here rather than in a reader because two of them tell the same story --
 * "this file is shorter than it says it is" -- and one of them told it
 * badly.  ers.c had this; native.c formatted in megabytes whatever the size,
 * so a twenty-kilobyte fragment of a survey read as "the file has 0.0 MB",
 * which is true to one decimal place and says nothing.  Two mechanisms for
 * one job, and this is the better one. */
void gty_human_bytes(char *out, size_t outsz, double n);

/* Copies `n` bytes of `s` into `out`, cutting to fit `outsz` without
   leaving half a character behind.
 *
   A name too long for its buffer used to be cut by byte count, and a cut
   that lands inside a UTF-8 sequence puts a byte on the terminal that is
   not a character: :info showed a column called
   "abcdefghijklmnopqrstuvwxyz1234\xc3", a lone lead byte with nothing
   after it.  Nothing downstream can repair that -- gty_term_put_clipped
   knows where characters end, but only in a string that has them.

   The cut moves back to a character boundary rather than forward, so what
   comes out is always shorter than the limit and never longer. */
void gty_utf8_copy(char *out, size_t outsz, const char *s, size_t n);

/* The same, for a string that ends where it says it does.  Five readers
   copy a basename into a fixed field this way and a survey's name is the
   one piece of text in this program that a user chose. */
void gty_utf8_copy_str(char *out, size_t outsz, const char *s);

/* Makes text that came out of a file safe to hand to a terminal.
 *
 * A channel name, a band name, a datum, a cell type that is not one: all of
 * it is read from the dataset and all of it is shown, in a panel, on the
 * status line and in every refusal.  A file is not a trusted author.  One
 * whose header says `CellType = Sig<ESC>[2J<ESC>]0;owned<BEL>ned` was
 * refused, correctly, with a message that cleared the screen and retitled
 * the window on its way past -- found by fuzzing the ERS reader, which
 * printed a damaged header's bytes into its own complaint.
 *
 * So every control byte becomes `?`, in place: C0 except newline and tab,
 * DEL, and the C1 range as UTF-8 writes it (C2 80 .. C2 9F), which is how
 * an eight-bit CSI arrives in a UTF-8 stream.  A question mark rather than
 * nothing, because a name with a hole in it should look like one.
 *
 * Applied where text leaves the program rather than where it enters.
 * There are seven readers and a dozen fields in each; there are four ways
 * out, and a sixth reader would have had to remember. */
void gty_text_scrub(char *s, size_t n);

/* Growable byte buffer, used for building escape-sequence output. */
typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} gty_buf;

void gty_buf_free(gty_buf *b);
void gty_buf_clear(gty_buf *b);
void gty_buf_reserve(gty_buf *b, size_t extra);
void gty_buf_append(gty_buf *b, const void *p, size_t n);

/* Appends one already-laid-out line to `dst`, broken only if it is wider
   than `width`.  Continuations are indented by `indent`, so a wrapped table
   row still reads as belonging to the row above it, and a wrapped sentence
   still reads as one sentence.  Always ends in a newline.

   Truncating instead would be four lines rather than thirty, and would lose
   text silently in a narrow window -- which is the one situation where
   somebody is most likely to be reading this on a machine they do not
   control.  Used for the help panel, the metadata panel, and the errors this
   program prints before it has a window at all. */
void gty_wrap_line(gty_buf *dst, const char *p, size_t len, int indent,
                  int width);

void gty_buf_puts(gty_buf *b, const char *s);
void gty_buf_printf(gty_buf *b, const char *fmt, ...);

#endif /* GTY_UTIL_H */
