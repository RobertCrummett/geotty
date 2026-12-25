#include "data/xml.h"

#include <string.h>

#include "util/util.h"

static int blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

void gty_xml_init(gty_xml *x, const char *text, size_t n)
{
    memset(x, 0, sizeof *x);
    x->p = x->start = text;
    x->end = text + n;
}

static int starts(const gty_xml *x, const char *w)
{
    size_t n = strlen(w);
    return (size_t)(x->end - x->p) >= n && memcmp(x->p, w, n) == 0;
}

/* Past the next occurrence of w, or NULL. */
static const char *after(const char *p, const char *end, const char *w)
{
    size_t n = strlen(w);

    while ((p = memchr(p, w[0], (size_t)(end - p))) != NULL) {
        if ((size_t)(end - p) < n) return NULL;
        if (memcmp(p, w, n) == 0) return p + n;
        p++;
    }
    return NULL;
}

/* Past the '>' that ends a tag, or NULL.  One inside quotes does not. */
static const char *tag_end(const char *p, const char *end)
{
    char q = 0;

    for (; p < end; p++) {
        if (q) { if (*p == q) q = 0; }
        else if (*p == '"' || *p == '\'') q = *p;
        else if (*p == '>') return p + 1;
    }
    return NULL;
}

static int stop(gty_xml *x)
{
    x->cut = 1;
    x->p = x->end;
    return GTY_XML_END;
}

int gty_xml_next(gty_xml *x)
{
    if (x->empty) {
        x->empty = 0;
        x->depth--;
        return GTY_XML_CLOSE;
    }
    for (;;) {
        const char *e, *name;

        x->start = x->p;
        if (x->p >= x->end) {
            if (x->depth > 0) x->cut = 1;
            return GTY_XML_END;
        }
        if (*x->p != '<') {
            e = memchr(x->p, '<', (size_t)(x->end - x->p));
            x->s = x->p;
            x->p = e ? e : x->end;
            x->n = (size_t)(x->p - x->s);
            x->raw = 0;
            /* Text that the end of the file cut off is cut back to the last
               blank: "-116.2,3" was going to be a latitude of 36. */
            if (!e && x->depth > 0)
                while (x->n > 0 && !blank(x->s[x->n - 1])) x->n--;
            return GTY_XML_TEXT;
        }
        if (starts(x, "<!--")) {
            e = after(x->p + 4, x->end, "-->");
            if (!e) return stop(x);
            x->p = e;
            continue;
        }
        if (starts(x, "<![CDATA[")) {
            e = after(x->p + 9, x->end, "]]>");
            if (!e) return stop(x);
            x->s = x->p + 9;
            x->n = (size_t)(e - 3 - x->s);
            x->p = e;
            x->raw = 1;
            return GTY_XML_TEXT;
        }
        if (starts(x, "<?")) {
            e = after(x->p + 2, x->end, "?>");
            if (!e) return stop(x);
            x->p = e;
            continue;
        }
        if (starts(x, "<!")) {
            /* A DOCTYPE, which may hold declarations in square brackets, and
               those have tags of their own. */
            int depth = 0;

            for (e = x->p; e < x->end && (*e != '>' || depth); e++)
                depth += *e == '[' ? 1 : *e == ']' ? -1 : 0;
            if (e >= x->end) return stop(x);
            x->p = e + 1;
            continue;
        }

        e = tag_end(x->p, x->end);
        if (!e) return stop(x);
        name = x->p + 1;
        x->p = e;
        if (*name == '/') {
            x->s = ++name;
            while (name < e - 1 && !blank(*name)) {
                if (*name++ == ':') x->s = name;
            }
            x->n = (size_t)(name - x->s);
            x->depth--;
            return GTY_XML_CLOSE;
        }
        x->s = name;
        while (name < e - 1 && !blank(*name) && *name != '/') {
            if (*name++ == ':') x->s = name;
        }
        x->n = (size_t)(name - x->s);
        x->attrs = name;
        x->attrs_end = e - 1;
        x->empty = e[-2] == '/' && e - 2 >= name;
        x->depth++;
        return GTY_XML_OPEN;
    }
}

int gty_xml_is(const gty_xml *x, const char *name)
{
    return x->n == strlen(name) && memcmp(x->s, name, x->n) == 0;
}

/* Adds [s, s+n) to a string, with the five entities XML has of its own and
   the numbered ones turned into what they stand for.  Stops at a character
   boundary when it runs out of room. */
static void add(char *out, size_t outsz, const char *s, size_t n, int raw)
{
    static const struct { const char *is; char c; } E[] = {
        { "amp;", '&' }, { "lt;", '<' }, { "gt;", '>' }, { "quot;", '"' },
        { "apos;", '\'' },
    };
    size_t at = strlen(out), i, k;
    char   tmp[256];
    size_t t = 0;

    for (i = 0; i < n && t < sizeof tmp - 1; i++) {
        tmp[t] = s[i];
        if (s[i] == '&' && !raw) {
            for (k = 0; k < sizeof E / sizeof E[0]; k++) {
                size_t m = strlen(E[k].is);
                if (n - i > m && memcmp(s + i + 1, E[k].is, m) == 0) {
                    tmp[t] = E[k].c;
                    i += m;
                    break;
                }
            }
        }
        t++;
    }
    if (at < outsz) gty_utf8_copy(out + at, outsz - at, tmp, t);
}

int gty_xml_attr(const gty_xml *x, const char *name, char *out, size_t outsz)
{
    const char *p = x->attrs, *end = x->attrs_end;
    size_t      want = strlen(name);

    out[0] = 0;
    while (p < end) {
        const char *key, *val;
        size_t      klen;
        char        q;

        while (p < end && blank(*p)) p++;
        key = p;
        while (p < end && *p != '=' && !blank(*p)) p++;
        klen = (size_t)(p - key);
        while (p < end && blank(*p)) p++;
        if (p >= end || *p != '=') return 0;
        p++;
        while (p < end && blank(*p)) p++;
        if (p >= end || (*p != '"' && *p != '\'')) return 0;
        q = *p++;
        val = p;
        while (p < end && *p != q) p++;
        if (klen == want && memcmp(key, name, want) == 0) {
            add(out, outsz, val, (size_t)(p - val), 0);
            return 1;
        }
        p++;
    }
    return 0;
}

void gty_xml_text(const gty_xml *x, char *out, size_t outsz)
{
    add(out, outsz, x->s, x->n, x->raw);
}

int gty_xml_root(const void *head, size_t n, char *out, size_t outsz)
{
    const char *p = head;
    gty_xml     x;
    int         k;

    out[0] = 0;
    if (n >= 3 && memcmp(p, "\xef\xbb\xbf", 3) == 0) { p += 3; n -= 3; }
    while (n > 0 && blank(*p)) { p++; n--; }
    if (n == 0 || *p != '<') return 0;

    gty_xml_init(&x, p, n);
    while ((k = gty_xml_next(&x)) != GTY_XML_END)
        if (k == GTY_XML_OPEN) break;
    if (k != GTY_XML_OPEN) {
        /* The root tag may be longer than what was read: a GPX file declares
           a namespace and a schema for every extension it uses.  Its name is
           at the front of it. */
        const char *e = x.start + 1;

        if (!x.cut || (size_t)(x.end - x.start) < 2 || *x.start != '<')
            return 0;
        x.s = e;
        while (e < x.end && !blank(*e) && *e != '>') {
            if (*e++ == ':') x.s = e;
        }
        if (e >= x.end) return 0;
        x.n = (size_t)(e - x.s);
    }
    add(out, outsz, x.s, x.n, 1);
    return 1;
}
