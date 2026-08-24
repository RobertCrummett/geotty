#include "util/util.h"

#include <stdarg.h>

static void (*g_cleanup)(void);

void sc_fatal_set_cleanup(void (*fn)(void)) { g_cleanup = fn; }

void sc_fatal(const char *fmt, ...)
{
    va_list ap;
    if (g_cleanup) g_cleanup();
    fputs("scintilla: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

void *sc_xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) sc_fatal("out of memory (%zu bytes)", n);
    return p;
}

void *sc_xcalloc(size_t n, size_t size)
{
    void *p = calloc(n ? n : 1, size ? size : 1);
    if (!p) sc_fatal("out of memory (%zu x %zu bytes)", n, size);
    return p;
}

void *sc_xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n ? n : 1);
    if (!q) sc_fatal("out of memory (%zu bytes)", n);
    return q;
}

char *sc_xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = sc_xmalloc(n);
    memcpy(p, s, n);
    return p;
}

void sc_buf_free(sc_buf *b)
{
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

void sc_buf_clear(sc_buf *b) { b->len = 0; }

void sc_buf_reserve(sc_buf *b, size_t extra)
{
    size_t need = b->len + extra + 1;
    if (need <= b->cap) return;
    size_t cap = b->cap ? b->cap : 256;
    while (cap < need) cap *= 2;
    b->data = sc_xrealloc(b->data, cap);
    b->cap = cap;
}

void sc_buf_append(sc_buf *b, const void *p, size_t n)
{
    sc_buf_reserve(b, n);
    memcpy(b->data + b->len, p, n);
    b->len += n;
    b->data[b->len] = 0;
}

void sc_buf_puts(sc_buf *b, const char *s) { sc_buf_append(b, s, strlen(s)); }

void sc_buf_printf(sc_buf *b, const char *fmt, ...)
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
        sc_buf_reserve(b, (size_t)n + 1);
    }
}
