#include "util/util.h"

#include <stdarg.h>
#include <string.h>

static void (*g_cleanup)(void);

void gty_fatal_set_cleanup(void (*fn)(void)) { g_cleanup = fn; }

void gty_fatal(const char *fmt, ...)
{
    va_list ap;
    if (g_cleanup) g_cleanup();
    fputs("geotty: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

void *gty_xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) gty_fatal("out of memory (%zu bytes)", n);
    return p;
}

void *gty_xcalloc(size_t n, size_t size)
{
    void *p = calloc(n ? n : 1, size ? size : 1);
    if (!p) gty_fatal("out of memory (%zu x %zu bytes)", n, size);
    return p;
}

void *gty_xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n ? n : 1);
    if (!q) gty_fatal("out of memory (%zu bytes)", n);
    return q;
}

void gty_buf_free(gty_buf *b)
{
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

void gty_buf_clear(gty_buf *b) { b->len = 0; }

void gty_buf_reserve(gty_buf *b, size_t extra)
{
    size_t need = b->len + extra + 1;
    if (need <= b->cap) return;
    size_t cap = b->cap ? b->cap : 256;
    while (cap < need) cap *= 2;
    b->data = gty_xrealloc(b->data, cap);
    b->cap = cap;
}

void gty_buf_append(gty_buf *b, const void *p, size_t n)
{
    gty_buf_reserve(b, n);
    memcpy(b->data + b->len, p, n);
    b->len += n;
    b->data[b->len] = 0;
}

void gty_buf_puts(gty_buf *b, const char *s) { gty_buf_append(b, s, strlen(s)); }

void gty_buf_printf(gty_buf *b, const char *fmt, ...)
{
    va_list ap;
    int n;

    for (;;) {
        size_t avail = b->cap - b->len;
        va_start(ap, fmt);
        n = vsnprintf(b->data ? b->data + b->len : NULL, avail, fmt, ap);
        va_end(ap);
        if (n < 0) return;
        if ((size_t)n < avail) {
            b->len += (size_t)n;
            return;
        }
        gty_buf_reserve(b, (size_t)n + 1);
    }
}


/* Damerau-Levenshtein, bounded and case-folded.  Two rows rather than a
   matrix; the names this is asked about are single words. */
#define NEAR_MAX 32          /* longer than any name we compare against */

static int fold(int c)
{
    return (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c;
}

static int edits(const char *a, const char *b)
{
    int la = (int)strlen(a), lb = (int)strlen(b);
    int prev2[NEAR_MAX + 1], prev[NEAR_MAX + 1], cur[NEAR_MAX + 1];
    int i, j;

    if (la > NEAR_MAX || lb > NEAR_MAX) return NEAR_MAX + 1;

    for (j = 0; j <= lb; j++) prev[j] = j;
    for (i = 1; i <= la; i++) {
        cur[0] = i;
        for (j = 1; j <= lb; j++) {
            int cost = fold(a[i - 1]) == fold(b[j - 1]) ? 0 : 1;
            int best = prev[j] + 1;                 /* delete      */
            if (cur[j - 1] + 1 < best) best = cur[j - 1] + 1;      /* insert */
            if (prev[j - 1] + cost < best) best = prev[j - 1] + cost;
            /* A transposition is one mistake, not two: `viridsi` for
               `viridis` should be as close as `viridas` is. */
            if (i > 1 && j > 1 &&
                fold(a[i - 1]) == fold(b[j - 2]) &&
                fold(a[i - 2]) == fold(b[j - 1]) &&
                prev2[j - 2] + 1 < best)
                best = prev2[j - 2] + 1;
            cur[j] = best;
        }
        memcpy(prev2, prev, sizeof(int) * (size_t)(lb + 1));
        memcpy(prev, cur, sizeof(int) * (size_t)(lb + 1));
    }
    return la == 0 ? lb : prev[lb];
}

/* One already-laid-out line, broken only if it is too wide for the window.
   Continuations keep the line's own indentation so a wrapped table row still
   reads as belonging to the row above it. */
void gty_wrap_line(gty_buf *dst, const char *p, size_t len, int indent,
                     int width)
{
    const char *stop = p + len;
    int first = 1;

    while (p < stop) {
        int avail = width - (first ? 0 : indent);
        const char *brk;

        if (!first) {
            int k;
            for (k = 0; k < indent; k++) gty_buf_append(dst, " ", 1);
            while (p < stop && *p == ' ') p++;   /* no leading gap */
        }
        if (avail < 1) avail = 1;
        if (stop - p <= avail) {
            gty_buf_append(dst, p, (size_t)(stop - p));
            gty_buf_append(dst, "\n", 1);
            return;
        }
        /* Back up to a space; if there is none, break mid-word rather than
           overflowing. */
        brk = p + avail;
        while (brk > p && *brk != ' ') brk--;
        if (brk == p) brk = p + avail;

        gty_buf_append(dst, p, (size_t)(brk - p));
        gty_buf_append(dst, "\n", 1);
        p = brk;
        first = 0;
    }
}

void gty_utf8_copy(char *out, size_t outsz, const char *s, size_t n)
{
    if (!out || outsz == 0) return;
    if (!s) { out[0] = 0; return; }
    if (n > outsz - 1) {
        n = outsz - 1;
        /* If the byte that would be dropped first is a continuation --
           10xxxxxx -- the cut is inside a character, so walk back to that
           character's lead byte.  The lead is then at index n and copying
           n bytes leaves it out, which drops the whole character rather
           than half of it.  At most three steps: a sequence is four bytes. */
        while (n > 0 && ((unsigned char)s[n] & 0xc0) == 0x80) n--;
    }
    memcpy(out, s, n);
    out[n] = 0;
}

void gty_text_scrub(char *s, size_t n)
{
    unsigned char *p = (unsigned char *)s;
    size_t i;

    for (i = 0; i < n; i++) {
        if ((p[i] < 0x20 && p[i] != '\n' && p[i] != '\t') || p[i] == 0x7f) {
            p[i] = '?';
        } else if (p[i] == 0xc2 && i + 1 < n &&
                   p[i + 1] >= 0x80 && p[i + 1] <= 0x9f) {
            p[i] = '?';
            p[i + 1] = '?';
            i++;
        }
    }
}

void gty_utf8_copy_str(char *out, size_t outsz, const char *s)
{
    gty_utf8_copy(out, outsz, s, s ? strlen(s) : 0);
}

void gty_human_bytes(char *out, size_t outsz, double n)
{
    if (n >= 1024.0 * 1024.0 * 1024.0)
        snprintf(out, outsz, "%.1f GB", n / (1024.0 * 1024.0 * 1024.0));
    else if (n >= 1024.0 * 1024.0)
        snprintf(out, outsz, "%.1f MB", n / (1024.0 * 1024.0));
    else if (n >= 1024.0)
        snprintf(out, outsz, "%.1f kB", n / 1024.0);
    else
        snprintf(out, outsz, "%.0f bytes", n);
}

const char *gty_nearest_name(const char *want, const char *const *names, int n)
{
    const char *best = NULL;
    int bestd = 0, i, len;

    if (!want || !*want || !names) return NULL;
    len = (int)strlen(want);

    /* How wrong a word may be and still be the same word.  One edit in a
       short name, two in a longer one; beyond that the user meant something
       else and a suggestion would only mislead. */
    bestd = len >= 4 ? 3 : 2;

    for (i = 0; i < n; i++) {
        int d = edits(want, names[i]);
        if (d < bestd) { bestd = d; best = names[i]; }
    }
    return best;
}
