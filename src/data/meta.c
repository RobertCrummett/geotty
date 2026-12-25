#include "data/meta.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/xml.h"
#include "platform/platform.h"
#include "util/util.h"

#define MAXKEY   96
#define MAXUNIT  32
#define MAXBANDS 65536
/* A companion file larger than this is data and not a description. */
#define MAXFILE  (4 << 20)

struct gty_meta {
    char **key, **value;
    int    n, cap, dropped;
    char (*unit)[MAXUNIT];
    int    nunits;
};

static int same_word(const char *a, const char *b)
{
    while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
        a++;
        b++;
    }
    return !*a && !*b;
}

static gty_meta *made(gty_meta **m)
{
    if (!*m) *m = gty_xcalloc(1, sizeof **m);
    return *m;
}

static char *keep(const char *s)
{
    size_t n = strlen(s) + 1;
    char  *p = gty_xmalloc(n);

    memcpy(p, s, n);
    return p;
}

/* Whether [p, end) starts a tag, as ESRI and some agencies put into the text
   of a description.  "a < b" is not one, and nor is "1969 <late>": it is
   only looked for in text that closes a tag somewhere. */
static const char *past_tag(const char *p, const char *end)
{
    const char *q = p + 1;

    if (q < end && *q == '/') q++;
    if (q >= end || !isalpha((unsigned char)*q)) return NULL;
    q = memchr(q, '>', (size_t)(end - q));
    return q ? q + 1 : NULL;
}

/* One line of it.  Returns its length; `cut` says whether some was left. */
static size_t tidy(char *out, size_t outsz, const char *s, size_t n, int *cut)
{
    const char *end = s + n, *t;
    char       *all = gty_xmalloc(n + 1);
    size_t      k = 0;
    int         gap = 0, marked = 0;

    for (t = s; t + 1 < end && !marked; t++) marked = t[0] == '<' && t[1] == '/';
    while (s < end && *s) {
        if (marked && *s == '<' && (t = past_tag(s, end)) != NULL) {
            gap = 1;
            s = t;
        } else if (isspace((unsigned char)*s)) {
            gap = 1;
            s++;
        } else {
            if (gap && k) all[k++] = ' ';
            gap = 0;
            all[k++] = *s++;
        }
    }
    all[k] = 0;
    *cut = k >= outsz;
    gty_utf8_copy(out, outsz, all, k);
    gty_text_scrub(out, strlen(out));
    free(all);
    return strlen(out);
}

void gty_meta_addn(gty_meta **mp, const char *key, const char *value, size_t n)
{
    char      k[MAXKEY], v[GTY_META_MAXVALUE + 8];
    gty_meta *m;
    size_t    len;
    int       cut;

    if (!key || !value || !n) return;
    if (!tidy(k, sizeof k, key, strlen(key), &cut)) return;
    len = tidy(v, GTY_META_MAXVALUE, value, n, &cut);
    if (!len) return;
    if (cut) {
        /* A thumbnail or a histogram in text: one word that never ends. */
        if (len > 200 && !strchr(v, ' ')) return;
        memcpy(v + len, " ...", 5);
    }
    m = made(mp);
    /* An ISO record says who to write to in four places. */
    for (cut = 0; cut < m->n; cut++)
        if (strcmp(m->key[cut], k) == 0 && strcmp(m->value[cut], v) == 0) return;
    if (m->n >= GTY_META_MAXENTRIES) { m->dropped++; return; }
    if (m->n == m->cap) {
        m->cap = m->cap ? m->cap * 2 : 16;
        m->key = gty_xrealloc(m->key, (size_t)m->cap * sizeof *m->key);
        m->value = gty_xrealloc(m->value, (size_t)m->cap * sizeof *m->value);
    }
    m->key[m->n] = keep(k);
    m->value[m->n++] = keep(v);
}

void gty_meta_add(gty_meta **m, const char *key, const char *value)
{
    if (value) gty_meta_addn(m, key, value, strlen(value));
}

void gty_meta_addf(gty_meta **m, const char *key, const char *fmt, ...)
{
    char    v[GTY_META_MAXVALUE + 64];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(v, sizeof v, fmt, ap);
    va_end(ap);
    gty_meta_add(m, key, v);
}

void gty_meta_unit(gty_meta **mp, int band, const char *unit)
{
    static const char *const NOT[] = {
        "1", "none", "unknown", "unitless", "dimensionless", "n/a", "na",
        "null", "-", "undefined", "unspecified"
    };
    char      u[MAXUNIT];
    gty_meta *m;
    size_t    i;
    int       cut;

    if (!unit || band < 0 || band >= MAXBANDS) return;
    if (!tidy(u, sizeof u, unit, strlen(unit), &cut) || cut) return;
    for (i = 0; i < sizeof NOT / sizeof NOT[0]; i++)
        if (same_word(u, NOT[i])) return;
    m = made(mp);
    if (band >= m->nunits) {
        int want = band + 1;

        m->unit = gty_xrealloc(m->unit, (size_t)want * sizeof *m->unit);
        memset(m->unit + m->nunits, 0,
               (size_t)(want - m->nunits) * sizeof *m->unit);
        m->nunits = want;
    }
    snprintf(m->unit[band], sizeof m->unit[band], "%s", u);
}

const char *gty_meta_unit_of(const gty_meta *m, int band)
{
    if (!m || band < 0 || band >= m->nunits || !m->unit[band][0]) return NULL;
    return m->unit[band];
}

/* ---------------------------------------------------------------- XML */

#define DEEP 32

/* ISO 19139's type names say nothing the element round them did not. */
static int only_a_type(const char *s, size_t n)
{
    static const char *const T[] = {
        "CharacterString", "Date", "DateTime", "Decimal", "Integer", "Real",
        "Boolean", "Distance", "Measure", "Anchor", "URL", "LocalName"
    };
    size_t i;

    if (n > 3 && isupper((unsigned char)s[0]) && isupper((unsigned char)s[1]) &&
        s[2] == '_') return 1;
    for (i = 0; i < sizeof T / sizeof T[0]; i++)
        if (strlen(T[i]) == n && memcmp(s, T[i], n) == 0) return 1;
    return 0;
}

/* The attributes of an element that has nothing else to say, but for the ones
   that are about the document. */
static void attributes(const gty_xml *x, char *out, size_t outsz)
{
    const char *p = x->attrs, *end = x->attrs_end;

    out[0] = 0;
    while (p < end) {
        char        name[64], val[256];
        const char *k;
        size_t      n, at = strlen(out);
        char        q;

        while (p < end && isspace((unsigned char)*p)) p++;
        k = p;
        while (p < end && *p != '=' && !isspace((unsigned char)*p)) p++;
        n = (size_t)(p - k);
        while (p < end && *p != '"' && *p != '\'') p++;
        if (p >= end || !n) return;
        q = *p++;
        while (p < end && *p != q) p++;
        p++;
        if (n >= sizeof name || memchr(k, ':', n) ||
            (n >= 5 && memcmp(k, "xmlns", 5) == 0)) continue;
        memcpy(name, k, n);
        name[n] = 0;
        if (!gty_xml_attr(x, name, val, sizeof val) || !val[0]) continue;
        snprintf(out + at, outsz - at, "%s%s=%s", at ? " " : "", name, val);
    }
}

typedef struct {
    const char *s;                             /* its name, in the text     */
    size_t      n;
    char        said[256];                     /* its attributes            */
    char        name[96];                      /* <Item name="">: its key   */
    int         done;                          /* nothing more to say of it */
} element;

/* The last four names that mean something: enough to tell a contact's city
   from a survey's.  The outermost is the document and is left out. */
static void key_of(const element *at, int d, char *key, size_t keysz)
{
    int i, k = 0;

    for (i = d; i > 0; i--)
        if (!only_a_type(at[i].s, at[i].n) && ++k == 4) break;
    key[0] = 0;
    for (i = i > 0 ? i : (d > 0 ? 1 : 0); i <= d; i++) {
        size_t len = strlen(key);

        if (only_a_type(at[i].s, at[i].n)) continue;
        snprintf(key + len, keysz - len, "%s%.*s", len ? "/" : "",
                 (int)GTY_MIN(at[i].n, 60), at[i].s);
    }
}

void gty_meta_xml(gty_meta **m, const char *text, size_t n)
{
    element at[DEEP];
    char    v[GTY_META_MAXVALUE * 2], key[256];
    gty_xml x;
    int     tok, d = 0, band = 0;

    if (n >= 3 && memcmp(text, "\xef\xbb\xbf", 3) == 0) { text += 3; n -= 3; }
    v[0] = 0;
    gty_xml_init(&x, text, n);
    while ((tok = gty_xml_next(&x)) != GTY_XML_END) {
        if (tok == GTY_XML_TEXT) {
            gty_xml_text(&x, v, sizeof v);
        } else if (tok == GTY_XML_OPEN) {
            /* What its parent said of itself comes before what is in it: who
               ran a process, and then the parameters. */
            if (d > 0 && d <= DEEP && at[d - 1].said[0]) {
                key_of(at, d - 1, key, sizeof key);
                gty_meta_add(m, key, at[d - 1].said);
                at[d - 1].said[0] = 0;
            }
            if (d < DEEP) {
                element *e = &at[d];

                e->s = x.s;
                e->n = x.n;
                e->done = 0;
                e->name[0] = 0;
                attributes(&x, e->said, sizeof e->said);
                /* GDAL's companion: which band what follows is about, and a
                   histogram, which is a picture written out in numbers. */
                if (gty_xml_is(&x, "PAMRasterBand")) {
                    band = gty_xml_attr(&x, "band", key, sizeof key)
                               ? atoi(key) : 0;
                    e->said[0] = 0;
                }
                if (band > 0 && band < 10000 &&
                    (gty_xml_is(&x, "HistItem") || gty_xml_is(&x, "HistCounts") ||
                     gty_xml_is(&x, "Histograms")))
                    e->done = 1;
                if (d > 0 && at[d - 1].done) e->done = 1;
                /* <Item name="k">v</Item>, <MDI key="k">v</MDI>, and
                   <parameter name="k" value="v"/>. */
                if (gty_xml_is(&x, "Item") || gty_xml_is(&x, "MDI") ||
                    gty_xml_is(&x, "parameter") || gty_xml_is(&x, "attribute")) {
                    char val[GTY_META_MAXVALUE];

                    if (!gty_xml_attr(&x, "name", e->name, sizeof e->name))
                        gty_xml_attr(&x, "key", e->name, sizeof e->name);
                    if (e->name[0]) e->said[0] = 0;
                    if (e->name[0] && gty_xml_attr(&x, "value", val, sizeof val)) {
                        gty_meta_add(m, e->name, val);
                        e->done = 1;
                    }
                }
            }
            d++;
            v[0] = 0;
        } else {
            if (d < 1) break;                      /* more closed than open */
            d--;
            if (d < DEEP && at[d].n == 13 &&
                memcmp(at[d].s, "PAMRasterBand", 13) == 0) {
                band = 0;                      /* its number has been used */
            } else if (d < DEEP && !at[d].done && band > 0 && at[d].n == 8 &&
                       memcmp(at[d].s, "UnitType", 8) == 0) {
                gty_meta_unit(m, band - 1, v);
            } else if (d < DEEP && !at[d].done) {
                key_of(at, d, key, sizeof key);
                if (band > 1) {                /* the second band's mean */
                    char of[sizeof key];

                    snprintf(of, sizeof of, "band %d/%.200s", band,
                             at[d].name[0] ? at[d].name : key);
                    snprintf(key, sizeof key, "%s", of);
                    at[d].name[0] = 0;
                }
                if (v[strspn(v, " \t\r\n")])
                    gty_meta_add(m, at[d].name[0] ? at[d].name : key, v);
                gty_meta_add(m, key, at[d].said);
            }
            v[0] = 0;
        }
    }
}

int gty_meta_xml_file(gty_meta **m, const char *path)
{
    gty_file *f = gty_file_open_read(path);
    char      root[64], *text;
    int64_t   size;
    int       ok;

    if (!f) return 0;
    size = gty_file_size(f);
    if (size < 8 || size > MAXFILE) { gty_file_close(f); return 0; }
    text = gty_xmalloc((size_t)size);
    ok = gty_file_pread(f, text, (size_t)size, 0) == 0 &&
         gty_xml_root(text, (size_t)GTY_MIN(size, 4096), root, sizeof root);
    gty_file_close(f);
    if (ok) gty_meta_xml(m, text, (size_t)size);
    free(text);
    return ok;
}

/* ------------------------------------------------------------- reading it */

int gty_meta_count(const gty_meta *m)   { return m ? m->n : 0; }
int gty_meta_dropped(const gty_meta *m) { return m ? m->dropped : 0; }

const char *gty_meta_key(const gty_meta *m, int i)   { return m->key[i]; }
const char *gty_meta_value(const gty_meta *m, int i) { return m->value[i]; }

void gty_meta_join(gty_meta **m, gty_meta *from)
{
    int i;

    if (!from) return;
    if (!*m) { *m = from; return; }
    for (i = 0; i < from->n; i++) gty_meta_add(m, from->key[i], from->value[i]);
    for (i = 0; i < from->nunits; i++) gty_meta_unit(m, i, from->unit[i]);
    (*m)->dropped += from->dropped;
    gty_meta_free(from);
}

void gty_meta_free(gty_meta *m)
{
    int i;

    if (!m) return;
    for (i = 0; i < m->n; i++) { free(m->key[i]); free(m->value[i]); }
    free(m->key);
    free(m->value);
    free(m->unit);
    free(m);
}
