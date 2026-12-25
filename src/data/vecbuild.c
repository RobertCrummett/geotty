#include "data/vecbuild.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "platform/platform.h"
#include "util/util.h"

/* Beyond any position on this planet in any unit; see gty_xyz_open, which has
   the argument for the number. */
#define VB_FAR 1e12

/* What the table of values may take.  Forty-eight columns over a file of
   short lines is the case that matters: the text is bounded and the table it
   describes is up to fifty times the size. */
#define VB_MAX_TABLE (4LL * 1024 * 1024 * 1024)

void gty_vb_free(gty_vecbuild *b)
{
    int i;

    free(b->x);
    free(b->y);
    free(b->z);
    free(b->feat);
    for (i = 0; i < b->nf; i++) free(b->col[i]);
    free(b->words);
    free(b->said);
    gty_meta_free(b->meta);
    memset(b, 0, sizeof *b);
}

/* ----------------------------------------------------------- the geometry */

static void push(gty_vecbuild *b, double x, double y, double z)
{
    if (b->npts == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 1024;
        b->x = gty_xrealloc(b->x, (size_t)b->cap * sizeof *b->x);
        b->y = gty_xrealloc(b->y, (size_t)b->cap * sizeof *b->y);
        b->z = gty_xrealloc(b->z, (size_t)b->cap * sizeof *b->z);
    }
    if (fabs(x) <= VB_FAR && fabs(y) <= VB_FAR) b->placed++;
    else x = y = NAN;                      /* NaN fails the test above too */
    b->x[b->npts] = x;
    b->y[b->npts] = y;
    b->z[b->npts] = (float)z;
    b->npts++;
}

static void feature(gty_vecbuild *b)
{
    gty_vfeature *ft;

    if (b->nfeat == b->fcap) {
        b->fcap = b->fcap ? b->fcap * 2 : 256;
        b->feat = gty_xrealloc(b->feat, (size_t)b->fcap * sizeof *b->feat);
    }
    ft = &b->feat[b->nfeat++];
    ft->first = b->npts;
    ft->n = 0;
    ft->id = b->rec;
}

void gty_vb_point(gty_vecbuild *b, double x, double y, double z)
{
    /* A feature each, including the points of one multipoint.  Whether
       consecutive points are joined is one flag for the whole dataset, so a
       multipoint kept as one feature would be drawn as a path in any file
       that also holds a line. */
    feature(b);
    push(b, x, y, z);
    b->feat[b->nfeat - 1].n = 1;
    b->in_path = 0;
}

void gty_vb_path(gty_vecbuild *b)
{
    b->in_path = 0;
}

void gty_vb_vertex(gty_vecbuild *b, double x, double y, double z)
{
    /* The feature is made by its first vertex, so an empty path -- which
       every one of these formats allows -- leaves nothing behind. */
    if (!b->in_path) {
        feature(b);
        b->in_path = 1;
        b->paths = 1;
    }
    push(b, x, y, z);
    b->feat[b->nfeat - 1].n++;
}

/* ------------------------------------------------------------- the values */

int gty_vb_field(gty_vecbuild *b, const char *name)
{
    char cut[GTY_VEC_NAMELEN];
    int  i;

    gty_utf8_copy_str(cut, sizeof cut, name);
    for (i = 0; i < b->nf; i++)
        if (strcmp(b->name[i], cut) == 0) return i;
    if (b->nf >= GTY_VEC_MAXFIELDS) {
        b->dropped = 1;
        gty_text_list(b->over, sizeof b->over, name);
        return -1;
    }
    memcpy(b->name[b->nf], cut, sizeof cut);
    {
        char unit[32];

        if (gty_text_unit(name, strlen(name), unit, sizeof unit))
            gty_meta_unit(&b->meta, b->nf, unit);
        if (strlen(name) > strlen(cut)) gty_meta_add(&b->meta, cut, name);
    }
    return b->nf++;
}

/* Values [from, to) of one column.  Points between the last one written and
   `from` had no value in this field, and get NaN rather than nought. */
static void fill(gty_vecbuild *b, int f, int64_t from, int64_t to, double v)
{
    int64_t i;

    if (to > b->room[f]) {
        int64_t want = b->cap, all = 0;
        int     k;

        for (k = 0; k < b->nf; k++) all += b->room[k];
        if ((all + want) * (int64_t)sizeof(float) > VB_MAX_TABLE)
            b->too_big = 1;
        if (b->too_big) return;
        b->col[f] = gty_xrealloc(b->col[f], (size_t)want * sizeof(float));
        b->room[f] = want;
    }
    for (i = b->have[f]; i < from; i++) b->col[f][i] = (float)NAN;
    for (i = from; i < to; i++) b->col[f][i] = (float)v;
    if (to > b->have[f]) b->have[f] = to;
}

void gty_vb_set(gty_vecbuild *b, int field, double v)
{
    if (field < 0 || field >= b->nf) return;
    b->pend[field] = v;
    b->pending[field] = 1;
}

void gty_vb_set_last(gty_vecbuild *b, int field, double v)
{
    if (field < 0 || field >= b->nf || b->npts < 1) return;
    fill(b, field, b->npts - 1, b->npts, v);
}

/* What a record may say, and all of them together.  gty_vector_say keeps less
   of a feature than the first; the second is its bound too. */
#define SAY_RECORD 2000
#define SAY_ALL    (32u << 20)

void gty_vb_say(gty_vecbuild *b, const char *key, const char *value, size_t n)
{
    char   k[64], v[160];
    size_t nk, nv;

    if (!gty_text_clean(k, sizeof k, key, strlen(key)) ||
        !gty_text_clean(v, sizeof v, value, n)) return;
    gty_text_list(b->texts, sizeof b->texts, k);
    nk = strlen(k) + 1;
    nv = strlen(v) + 1;
    if (b->wlen - b->wrec + nk + nv > SAY_RECORD || b->wlen > SAY_ALL) return;
    if (b->wlen + nk + nv > b->wcap) {
        b->wcap = b->wcap ? b->wcap * 2 : 4096;      /* past SAY_RECORD */
        b->words = gty_xrealloc(b->words, b->wcap);
    }
    memcpy(b->words + b->wlen, k, nk);
    memcpy(b->words + b->wlen + nk, v, nv);
    b->wlen += nk + nv;
}

void gty_vb_value(gty_vecbuild *b, const char *name, const char *s, size_t n)
{
    double d;
    int    f = -1, code;

    while (n > 0 && (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r')) {
        s++;
        n--;
    }
    if (gty_text_number(s, n, &d)) {
        f = gty_vb_field(b, name);
        gty_vb_set(b, f, d);
    }
    /* 0021 is not twenty-one: the noughts in front are how a code is told
       from a quantity, and a number has nowhere to keep them. */
    code = n > 1 && s[0] == '0' && s[1] >= '0' && s[1] <= '9';
    if (f < 0 || code) gty_vb_say(b, name, s, n);
}

/* What the record just ended said goes to the features it made, or nowhere if
   it made none. */
static void keep_words(gty_vecbuild *b)
{
    if (b->wlen > b->wrec && b->nfeat > b->rec_feat) {
        if (b->nsaid == b->saidcap) {
            b->saidcap = b->saidcap ? b->saidcap * 2 : 256;
            b->said = gty_xrealloc(b->said,
                                   (size_t)b->saidcap * sizeof *b->said);
        }
        b->said[b->nsaid].from = b->rec_feat;
        b->said[b->nsaid].to = b->nfeat;
        b->said[b->nsaid].at = b->wrec;
        b->said[b->nsaid++].end = b->wlen;
        b->wrec = b->wlen;
    }
    b->wlen = b->wrec;
    b->rec_feat = b->nfeat;
}

static void say_words(const gty_vecbuild *b, gty_vector *v)
{
    int64_t i, k;
    int     pass;

    for (i = 0; i < b->nsaid; i++)
        for (k = b->said[i].from; k < b->said[i].to; k++)
            for (pass = 0; pass < 2; pass++) {
                const char *p = b->words + b->said[i].at;

                while (p < b->words + b->said[i].end) {
                    const char *key = p, *val = p + strlen(p) + 1;

                    if (gty_text_is_name(key) == !pass)
                        gty_vector_say(v, k, key, val);
                    p = val + strlen(val) + 1;
                }
            }
}

void gty_vb_end_record(gty_vecbuild *b)
{
    int i;

    /* Held until here because a file may put the values before the geometry
       or after it, and GeoJSON written by hand does both. */
    for (i = 0; i < b->nf; i++) {
        if (b->pending[i] && b->npts > b->rec_first)
            fill(b, i, b->rec_first, b->npts, b->pend[i]);
        b->pending[i] = 0;
    }
    b->rec_first = b->npts;
    b->in_path = 0;
    keep_words(b);
    if (b->rec < INT32_MAX) b->rec++;
}

/* ------------------------------------------------------------- finishing */

/* Which field to show first: one that says something.
 *
 * The first column of a table exported from a GIS is its record number, and
 * after that come flags that hold one value throughout.  The first is a
 * picture of the order the file was written in and the second is one flat
 * color -- both are there to be chosen with :band, and neither is what
 * anybody opened the file to see. */
static int first_worth_showing(const gty_vector *v)
{
    int f, varies_at = -1;

    for (f = 0; f < v->nfields; f++) {
        const float *c = v->val + (size_t)f * (size_t)v->npts;
        double  prev = 0.0, step = 0.0;
        int64_t k, steps = 0;
        int     any = 0, even = 1;

        for (k = 0; k < v->npts; k++) {
            double d;

            if (!isfinite(c[k])) continue;
            if (!any) { prev = c[k]; any = 1; continue; }
            d = c[k] - prev;
            if (d == 0.0) continue;
            if (steps++ == 0) step = d;
            else if (d != step) { even = 0; break; }
            prev = c[k];
        }
        if (!steps) continue;
        if (varies_at < 0) varies_at = f;
        if (!even || steps < 2) return f;
    }
    return varies_at < 0 ? 0 : varies_at;
}

gty_raster *gty_vb_finish(gty_vecbuild *b, const char *path, const char *what,
                          const char *zname, const char *crs,
                          const char *note, char *err, int errsz)
{
    gty_vector *v;
    int64_t     i;
    int         f, nf, use_z = 0, table;

    if (b->too_big) {
        snprintf(err, (size_t)errsz,
                 "%s: %lld points with %d fields each is past what this holds "
                 "in memory -- ogr2ogr -select FIELD,FIELD keeps the ones "
                 "wanted", path, (long long)b->npts, b->nf);
        gty_vb_free(b);
        return NULL;
    }
    if (b->placed < 1) {
        snprintf(err, (size_t)errsz,
                 "%s: %s with no points, lines or polygons in it%s%s", path,
                 what, note[0] ? " -- " : "", note);
        gty_vb_free(b);
        return NULL;
    }

    /* Heights are a field if any of them is not nought: Google Earth and
       ogr2ogr both write ",0" after every position of a flat drawing. */
    for (i = 0; i < b->npts && !use_z; i++)
        use_z = isfinite(b->z[i]) && b->z[i] != 0.0f;
    if (b->nf >= GTY_VEC_MAXFIELDS && use_z) { use_z = 0; b->dropped = 1; }
    for (f = 0; f < b->nf && use_z; f++)
        if (strcmp(b->name[f], zname) == 0) use_z = 0;

    table = b->nf;
    nf = table + use_z;
    v = gty_vector_create(b->npts, b->nfeat, nf > 0 ? nf : 1);
    if (!v) {                             /* only for a count that is not one */
        snprintf(err, (size_t)errsz, "%s: could not be held in memory", path);
        gty_vb_free(b);
        return NULL;
    }
    memcpy(v->x, b->x, (size_t)b->npts * sizeof *v->x);
    memcpy(v->y, b->y, (size_t)b->npts * sizeof *v->y);
    memcpy(v->feat, b->feat, (size_t)b->nfeat * sizeof *v->feat);
    v->lines = b->paths;

    for (f = 0; f < table; f++) {
        float *dst = v->val + (size_t)f * (size_t)b->npts;

        memcpy(v->name[f], b->name[f], GTY_VEC_NAMELEN);
        if (b->have[f]) memcpy(dst, b->col[f],
                               (size_t)b->have[f] * sizeof *dst);
        for (i = b->have[f]; i < b->npts; i++) dst[i] = (float)NAN;
        free(b->col[f]);                 /* so the two are not held together */
        b->col[f] = NULL;
    }
    if (use_z) {
        gty_utf8_copy_str(v->name[table], GTY_VEC_NAMELEN, zname);
        memcpy(v->val + (size_t)table * (size_t)b->npts, b->z,
               (size_t)b->npts * sizeof *b->z);
    }
    if (nf == 0) snprintf(v->name[0], GTY_VEC_NAMELEN, "position");

    snprintf(v->crs, sizeof v->crs, "%s", crs);
    gty_vector_finish(v);
    v->field = first_worth_showing(v);
    snprintf(v->detail, sizeof v->detail,
             "%s, %lld point%s in %lld %s%s, %d field%s%s%s%s", what,
             (long long)b->npts, b->npts == 1 ? "" : "s",
             (long long)b->nfeat, b->paths ? "line" : "shape",
             b->nfeat == 1 ? "" : "s", nf, nf == 1 ? "" : "s", b->dropped ? " (more not read)" : "",
             note[0] ? " -- " : "", note);
    gty_meta_add(&b->meta, "text fields", b->texts);
    gty_meta_add(&b->meta, "numbers past the first 48 fields", b->over);
    v->meta = b->meta;
    b->meta = NULL;
    say_words(b, v);
    gty_vb_free(b);
    return gty_vector_as_raster(v, path, err, errsz);
}

/* ----------------------------------------------------------- the columns */

/* Are the n letters at `a` this word? */
static int same_word(const char *a, const char *b, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        char c = a[i], d = b[i];

        if (c >= 'A' && c <= 'Z') c += 32;
        if (d >= 'A' && d <= 'Z') d += 32;
        if (c != d) return 0;
    }
    return b[n] == 0;
}

size_t gty_text_clean(char *out, size_t outsz, const char *s, size_t n)
{
    /* What a web page put in a description comes to in letters. */
    static const struct { const char *is, *was; } E[] = {
        { " ", "&nbsp;" }, { "\xc2\xb0", "&deg;" }, { "&", "&amp;" },
        { "<", "&lt;" },   { ">", "&gt;" },         { "\"", "&quot;" },
        { "'", "&#39;" }
    };
    const char *end = s + n, *q;
    size_t      k = 0, i, m;
    int         gap = 0;

    while (s < end && *s) {
        /* A tag has a letter after the bracket, so "a < b" is not one; and
           it closes, or it is only a bracket. */
        if (*s == '<' && end - s > 2 &&
            (((s[1] | 32) >= 'a' && (s[1] | 32) <= 'z') || s[1] == '/' ||
             s[1] == '!') &&
            (q = memchr(s, '>', (size_t)(end - s))) != NULL) {
            /* Of all of them only this one has something inside it that is
               not for reading. */
            if (end - s > 6 && same_word(s + 1, "style", 5) &&
                (s = memchr(q, '<', (size_t)(end - q))) == NULL) break;
            if (s < q) s = q + 1;
            gap = 1;
        } else if (*s == '&' && end - s >= 4) {
            for (i = 0; i < sizeof E / sizeof E[0]; i++) {
                m = strlen(E[i].was);
                if (m <= (size_t)(end - s) && memcmp(s, E[i].was, m) == 0)
                    break;
            }
            if (k + 4 >= outsz) break;
            if (i == sizeof E / sizeof E[0]) {
                if (gap && k) out[k++] = ' ';
                gap = 0;
                out[k++] = *s++;
                continue;
            }
            s += m;
            if (i == 0) { gap = 1; continue; }
            if (gap && k) out[k++] = ' ';
            gap = 0;
            memcpy(out + k, E[i].is, strlen(E[i].is));
            k += strlen(E[i].is);
        } else if ((unsigned char)*s <= ' ') {
            gap = 1;
            s++;
        } else {
            if (k + 2 >= outsz) break;
            if (gap && k) out[k++] = ' ';
            gap = 0;
            out[k++] = *s++;
        }
    }
    /* Cut inside a character: the bytes of it that fitted go too. */
    if (s && s < end && ((unsigned char)*s & 0xc0) == 0x80) {
        while (k > 0 && ((unsigned char)out[k - 1] & 0xc0) == 0x80) k--;
        if (k > 0) k--;
    }
    out[k] = 0;
    return k;
}

void gty_text_list(char *list, size_t size, const char *name)
{
    size_t n = strlen(name), at = strlen(list);
    const char *p;

    if (!n) return;
    for (p = list; (p = strstr(p, name)) != NULL; p++)
        if ((p == list || p[-1] == ' ') && (p[n] == 0 || p[n] == ',')) return;
    if (at + n + 3 > size) return;
    snprintf(list + at, size - at, "%s%s", at ? ", " : "", name);
}

int gty_text_is_name(const char *key)
{
    return same_word(key, "name", strlen(key));
}

int gty_text_is_unit(const char *s, size_t n)
{
    static const char *const U[] = {
        "m", "km", "cm", "mm", "um", "nm", "ft", "feet", "foot", "usft",
        "meter", "meters", "metre", "metres", "mile", "miles", "ha", "acres",
        "deg", "degs", "degree", "degrees", "rad", "radians", "mrad",
        "s", "sec", "secs", "second", "seconds", "ms", "msec", "us", "usec",
        "ns", "min", "minutes", "h", "hr", "hrs", "hour", "hours", "days",
        "nt", "pt", "ut", "gamma", "gammas", "tesla",
        "mgal", "mgals", "ugal", "gal", "gu", "eotvos",
        "ppm", "ppb", "ppt", "pct", "percent", "%", "cps", "cpm", "counts",
        "kg", "g", "t", "pa", "hpa", "kpa", "mbar", "bar", "atm",
        "mv", "uv", "nv", "pv", "volt", "volts", "amp", "amps",
        "ohm", "ohms", "ohmm", "hz", "khz", "mhz", "si", "ev", "kev", "mev",
        "db", "dbm", "ngy", "gy", "bq", "nsv", "usv", "msv", "knots", "kn",
        "kph", "mph", "celsius", "kelvin", "degc", "degf", "liters", "litres",
        "\xc2\xb0", "\xc2\xb0" "c", "\xc2\xb0" "f", "\xc2\xb5" "m",
        "\xc2\xb5" "s", "\xc2\xb5" "t", "\xc2\xb5" "v", "\xce\xa9",
        "\xe2\x84\xa6", "\xce\xbc" "m", "\xce\xbc" "s"
    };
    size_t i = 0, k;
    int    sure = 0;

    if (n > 24) return 0;
    while (i < n) {
        size_t from = i;

        while (i < n && ((s[i] >= 'a' && s[i] <= 'z') || s[i] == '%' ||
                         (s[i] >= 'A' && s[i] <= 'Z') ||
                         ((unsigned char)s[i] >= 0x80 &&
                          /* the superscripts and the dot between units */
                          !(i + 1 < n && s[i] == '\xc2' &&
                            strchr("\xb2\xb3\xb9\xb7", s[i + 1]))))) i++;
        if (i == from) {
            if (!strchr(" /*.^-+()0123456789\xc2\xb2\xb3\xb9\xb7", s[i]))
                return 0;
            i += s[i] == '\xc2' ? 2 : 1;
            continue;
        }
        /* One capital is a unit only in company: "S/m" is one, and "(K)" is
           potassium at least as often as it is a temperature. */
        if (i - from == 1 && s[from] >= 'A' && s[from] <= 'Z') continue;
        for (k = 0; k < sizeof U / sizeof U[0]; k++)
            if (strlen(U[k]) == i - from && same_word(s + from, U[k], i - from))
                break;
        if (k == sizeof U / sizeof U[0]) return 0;
        sure = 1;
    }
    return sure;
}

int gty_text_unit(const char *name, size_t n, char *out, size_t outsz)
{
    size_t from;
    char   open;

    while (n > 0 && (unsigned char)name[n - 1] <= ' ') n--;
    if (n < 4 || (name[n - 1] != ')' && name[n - 1] != ']')) return 0;
    open = name[n - 1] == ')' ? '(' : '[';
    for (from = n - 1; from > 0 && name[from - 1] != open; from--) { }
    if (from < 2 || !gty_text_is_unit(name + from, n - 1 - from)) return 0;
    gty_utf8_copy(out, outsz, name + from, n - 1 - from);
    return 1;
}

/* ------------------------------------------------------------ the text */

char *gty_text_slurp(const char *path, const char **text, size_t *len,
                     char *err, int errsz)
{
    gty_file *f = gty_file_open_read(path);
    int64_t   size;
    char     *buf;

    if (!f) {
        char why[160];
        gty_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", path, why);
        return NULL;
    }
    size = gty_file_size(f);
    if (size <= 0 || size > (int64_t)GTY_TEXT_MAX) {
        snprintf(err, (size_t)errsz,
                 "%s: %lld MB of text, and 512 is what this reads whole -- "
                 "ogr2ogr -spat XMIN YMIN XMAX YMAX cuts out a part", path,
                 (long long)(size / (1024 * 1024)));
        gty_file_close(f);
        return NULL;
    }
    buf = gty_xmalloc((size_t)size + 1);
    if (gty_file_pread(f, buf, (size_t)size, 0) != 0) {
        snprintf(err, (size_t)errsz, "%s: could not be read", path);
        gty_file_close(f);
        free(buf);
        return NULL;
    }
    gty_file_close(f);
    buf[size] = 0;
    *text = buf;
    *len = (size_t)size;
    if (size >= 3 && memcmp(buf, "\xef\xbb\xbf", 3) == 0) {
        *text += 3;
        *len -= 3;
    }
    return buf;
}

const char *gty_text_scan_number(const char *p, const char *end, double *out)
{
    static const double TEN[] = {
        1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
        1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22
    };
    const char *q = p;
    char       *stop;
    uint64_t    all = 0;
    int         digits = 0, places = 0;

    if (q < end && (*q == '-' || *q == '+')) q++;
    for (; q < end && *q >= '0' && *q <= '9'; q++, digits++)
        if (digits < 19) all = all * 10 + (uint64_t)(*q - '0');
    if (q < end && *q == '.')
        for (q++; q < end && *q >= '0' && *q <= '9'; q++, digits++, places++)
            if (digits < 19) all = all * 10 + (uint64_t)(*q - '0');
    if (!digits) return p;

    /* The ordinary number, exactly.  When the digits make an integer a double
       holds and the power of ten is one a double holds, the quotient is
       rounded once and so is the nearest double: what strtod answers, sooner.
       Opening a 93 MB GeoJSON of 6,979,331 points took 3.8 seconds through
       strtod and takes 2.0 with this in front of it.  Clinger, "How to read floating point numbers accurately". */
    if (digits <= 19 && all <= (1ULL << 53) && places <= 22 &&
        (q == end || (*q != 'e' && *q != 'E' && *q != 'x' && *q != 'X' &&
                      *q != 'd' && *q != 'D'))) {
        *out = (double)all / TEN[places];
        if (*p == '-') *out = -*out;
        return q;
    }
    if (q < end && (*q == 'e' || *q == 'E')) {
        const char *e = q + 1;

        if (e < end && (*e == '-' || *e == '+')) e++;
        if (e < end && *e >= '0' && *e <= '9') {
            while (e < end && *e >= '0' && *e <= '9') e++;
            q = e;
        }
    }
    *out = strtod(p, &stop);
    /* strtod knows spellings this does not -- 0x10 is sixteen to it -- and
       where the two disagree about the extent it is not a number here. */
    return stop == q ? q : p;
}

int gty_text_number(const char *s, size_t n, double *out)
{
    const char *end = s + n;

    while (s < end && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n'))
        s++;
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' ||
                       end[-1] == '\n')) end--;
    return s < end && gty_text_scan_number(s, end, out) == end;
}
