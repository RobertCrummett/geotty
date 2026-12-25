/* wkt.c -- a table whose geometry is well-known text.
 *
 * The grammar is OGC 06-103r4, section 7, and PostGIS's SRID=nnnn; in front
 * of it.  What the table around it looks like is RFC 4180 as widely
 * interpreted: any of four separators, quotes doubled inside quotes, line
 * breaks allowed in them.
 *
 * It is beside xyz.c rather than in it because the two have nothing to share.
 * That reader's whole work is finding out which columns are coordinates, by
 * holding every number in memory and looking at how they are spread; here one
 * column says so in words, and a row is finished with as soon as it is read.
 *
 * One trick carries the parsing: the shape of the brackets says what the
 * geometry is, so the type is needed only to know whether positions in a list
 * are joined.  A bracket followed by a bracket is a list of parts, a bracket
 * followed by a number is a list of positions, and that is POLYGON, MULTI-
 * everything, TIN and both ways MULTIPOINT is written, without a case each.
 */
#include "data/wkt.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "data/vecbuild.h"
#include "util/util.h"

#define MAX_DEPTH 16
#define MAX_COLS  1024

enum { LOOSE, JOINED, HOLDS, CURVED };

static const struct { const char *word; int kind; } WORDS[] = {
    { "POINT", LOOSE },              { "MULTIPOINT", LOOSE },
    { "LINESTRING", JOINED },        { "MULTILINESTRING", JOINED },
    { "LINEARRING", JOINED },
    { "POLYGON", JOINED },           { "MULTIPOLYGON", JOINED },
    { "TRIANGLE", JOINED },          { "TIN", JOINED },
    { "POLYHEDRALSURFACE", JOINED }, { "GEOMETRYCOLLECTION", HOLDS },
    /* The control points of an arc are not points along it, and joining them
       draws a shape that is not in the file.  Recognized, counted, left out. */
    { "CIRCULARSTRING", CURVED },    { "COMPOUNDCURVE", CURVED },
    { "CURVEPOLYGON", CURVED },      { "MULTICURVE", CURVED },
    { "MULTISURFACE", CURVED },
};

static int blank_at(const char *p, const char *end)
{
    return p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n');
}

static const char *blank(const char *p, const char *end)
{
    while (blank_at(p, end)) p++;
    return p;
}

static char upper(char c)
{
    return (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
}

static int starts(const char *p, const char *w, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) if (upper(p[i]) != w[i]) return 0;
    return 1;
}

/* Is the word at p this one, up to something that is not a letter? */
static int word_is(const char *p, const char *end, const char *w)
{
    size_t n = strlen(w);

    if ((size_t)(end - p) < n || !starts(p, w, n)) return 0;
    if (p + n == end) return 1;
    return !(upper(p[n]) >= 'A' && upper(p[n]) <= 'Z');
}

/* The type at the front of a geometry: POINT, POINT Z, POINTZ, point zm.
   Returns the place after it -- a bracket or EMPTY, or this is some other
   word -- or NULL.  `m` is set when the third number is a measure. */
static const char *geometry_word(const char *p, const char *end,
                                 int *kind, int *m)
{
    const char *q, *dim;
    size_t      i, n = 0, w;

    p = blank(p, end);
    while (p + n < end && upper(p[n]) >= 'A' && upper(p[n]) <= 'Z') n++;
    for (i = 0; ; i++) {
        if (i == sizeof WORDS / sizeof WORDS[0]) return NULL;
        w = strlen(WORDS[i].word);
        if (n < w || n > w + 2 || !starts(p, WORDS[i].word, w)) continue;
        dim = p + w;                       /* the letters left over, if any */
        n -= w;
        if (n == 0 || (n == 1 && (upper(*dim) == 'Z' || upper(*dim) == 'M')) ||
            (n == 2 && starts(dim, "ZM", 2))) break;
        n += w;
    }
    q = blank(dim + n, end);
    if (n == 0) {
        dim = q;
        if (word_is(q, end, "Z") || word_is(q, end, "M")) n = 1;
        else if (word_is(q, end, "ZM")) n = 2;
        q = blank(q + n, end);
    }
    *m = n == 1 && upper(*dim) == 'M';
    if (q < end && *q != '(' && !word_is(q, end, "EMPTY")) return NULL;
    *kind = WORDS[i].kind;
    return q;
}

/* SRID=26911; in front, as PostGIS writes it.  Returns the place after it, or
   p.  A geometry whose system is unknown has an SRID of nought. */
static const char *srid_prefix(const char *p, const char *end, long *srid)
{
    const char *q = blank(p, end);
    long        n = 0;
    int         digits = 0;

    if (!word_is(q, end, "SRID")) return p;
    q = blank(q + 4, end);
    if (q >= end || *q != '=') return p;
    q = blank(q + 1, end);
    for (; q < end && *q >= '0' && *q <= '9' && digits < 9; q++, digits++)
        n = n * 10 + (*q - '0');
    q = blank(q, end);
    if (!digits || q >= end || *q != ';') return p;
    *srid = n;
    return q + 1;
}

/* Where a geometry in the open ends: past the bracket that matches its first,
   or past EMPTY.  NULL if what is here is not a geometry.  Its commas are its
   own, and this is how a file that does not quote them is still read. */
static const char *geometry_span(const char *p, const char *end)
{
    long srid;
    int  kind, m;
    int64_t depth = 0;

    p = geometry_word(srid_prefix(p, end, &srid), end, &kind, &m);
    if (!p || p >= end) return NULL;
    if (*p != '(') return p + 5;
    for (; p < end && *p != '\n'; p++) {
        if (*p == '(') depth++;
        else if (*p == ')' && --depth == 0) return p + 1;
    }
    return p;
}

/* ----------------------------------------------------------- a geometry */

typedef struct {
    gty_vecbuild b;
    int64_t      curved, broken;
    long         srid, other_srid;
} reader;

static const char *geometry(reader *r, const char *p, const char *end,
                            int depth);

/* What is inside one pair of brackets.  Returns the place past the closing
   one, or NULL if it is not there. */
static const char *body(reader *r, const char *p, const char *end,
                        int kind, int m, int depth)
{
    if (depth > MAX_DEPTH) return NULL;
    if (word_is(p, end, "EMPTY")) return p + 5;
    if (p >= end || *p != '(') return NULL;
    p = blank(p + 1, end);
    gty_vb_path(&r->b);

    for (;;) {
        if (kind == HOLDS) {
            p = geometry(r, p, end, depth + 1);
        } else if (p < end && (*p == '(' || word_is(p, end, "EMPTY"))) {
            p = body(r, p, end, kind, m, depth + 1);
        } else {
            double v[4];
            int    n;

            for (n = 0; n < 4; n++) {
                const char *q = blank(p, end);
                const char *e = gty_text_scan_number(q, end, &v[n]);

                if (e == q) break;
                p = e;
            }
            /* Nothing after the last number means the file stopped inside
               it, or may have. */
            if (n < 2 || blank(p, end) >= end) return NULL;
            if (n < 3 || m) v[2] = NAN;
            if (kind == JOINED) gty_vb_vertex(&r->b, v[0], v[1], v[2]);
            else                gty_vb_point(&r->b, v[0], v[1], v[2]);
        }
        if (!p) return NULL;
        p = blank(p, end);
        if (p < end && *p == ')') return p + 1;
        if (p >= end || *p != ',') return NULL;
        p = blank(p + 1, end);
    }
}

static const char *geometry(reader *r, const char *p, const char *end,
                            int depth)
{
    int kind, m;

    p = geometry_word(p, end, &kind, &m);
    if (!p) return NULL;
    if (kind == CURVED) {
        int64_t level = 0;

        r->curved++;
        for (; p < end; p++) {
            if (*p == '(') level++;
            else if (*p == ')' && --level == 0) return p + 1;
            else if (level == 0) return p + 5;                   /* EMPTY */
        }
        return NULL;
    }
    return body(r, p, end, kind, m, depth);
}

/* ------------------------------------------------------------ the table */

/* One field: where it starts and ends, without its quotes, and whether it had
   any.  Returns the place of the separator or line break after it. */
static const char *field(const char *p, const char *end, char delim,
                         const char **s, size_t *n, int *quoted)
{
    const char *q = p;

    while (q < end && (*q == ' ' || (*q == '\t' && delim != '\t'))) q++;
    *quoted = q < end && *q == '"';
    if (*quoted) {
        *s = ++q;
        while (q < end && (*q != '"' || (q + 1 < end && q[1] == '"')))
            q += *q == '"' ? 2 : 1;
        if (q > end) q = end;
        *n = (size_t)(q - *s);
    } else {
        const char *g = geometry_span(q, end);

        *s = q;
        if (g) q = g;
        else while (q < end && *q != delim && *q != '\n') q++;
        *n = (size_t)(q - *s);
    }
    /* Whatever follows a closing quote or bracket belongs to nobody. */
    while (q < end && *q != delim && *q != '\n') q++;
    return q;
}

static int is_geometry(const char *s, size_t n)
{
    return geometry_span(s, s + n) != NULL;
}

static int is_comment(const char *p)
{
    return *p == '#' || *p == '%' || *p == '!';
}

/* The separator, from the first line: whichever of the four there are most of
   outside its quotes and brackets. */
static char pick_delim(const char *p, const char *end)
{
    static const char CAND[] = ",;\t|";
    int count[4] = { 0, 0, 0, 0 }, i, best = 0, start = 1, inside = 0;

    while (p < end && (inside || *p != '\n')) {
        const char *g = start && !inside ? geometry_span(p, end) : NULL;

        start = 0;
        if (g) { p = g; continue; }
        if (*p == '"') inside = !inside;
        for (i = 0; i < 4 && !inside; i++)
            if (*p == CAND[i]) { count[i]++; start = 1; }
        p++;
    }
    for (i = 1; i < 4; i++) if (count[i] > count[best]) best = i;
    return CAND[best];
}

/* The next line with something on it that is not a comment. */
static const char *next_row(const char *p, const char *end)
{
    while (p < end) {
        const char *q = p;

        while (q < end && (*q == ' ' || *q == '\t' || *q == '\r')) q++;
        if (q < end && *q != '\n' && !is_comment(q)) return p;
        while (q < end && *q != '\n') q++;
        p = q < end ? q + 1 : end;
    }
    return end;
}

/* A field that is words, its doubled quotes made single. */
static void say(gty_vecbuild *b, const char *name, const char *s, size_t n,
                int quoted)
{
    char   t[400];
    size_t i, k = 0;

    for (i = 0; i < n && k < sizeof t; i++) {
        t[k++] = s[i];
        if (quoted && s[i] == '"') i++;
    }
    gty_vb_say(b, name, t, k);
}

/* The remarks before the table. */
#define REMARKS 100

static void remarks(gty_vecbuild *b, const char *p, const char *end)
{
    int k;

    for (k = 0; k < REMARKS && p < end; k++) {
        const char *e = memchr(p, '\n', (size_t)(end - p));

        if (!e) e = end;
        p = blank(p, e);
        while (p < e && is_comment(p)) p++;
        gty_meta_addn(&b->meta, "comment", p, (size_t)(e - p));
        p = e + 1;
    }
}

int gty_wkt_looks_like(const uint8_t *m, size_t n)
{
    const char *p = (const char *)m, *end = p + n;
    size_t      i;
    int         row = 0;
    char        delim;

    for (i = 0; i < n; i++)
        if (m[i] < 0x20 && m[i] != '\n' && m[i] != '\r' && m[i] != '\t')
            return 0;
    if (n >= 3 && memcmp(m, "\xef\xbb\xbf", 3) == 0) p += 3;
    p = next_row(p, end);
    delim = pick_delim(p, end);

    while (p < end) {
        const char *s;
        size_t      len;
        int         quoted;

        p = field(p, end, delim, &s, &len, &quoted);
        while (len > 0 && s[len - 1] == '\r') len--;
        if (row == 0 && len == 3 && word_is(s, s + 3, "WKT")) return 1;
        /* A bracket with a number in it, or EMPTY, so that a sentence with
           the word "point (" in it is still a sentence. */
        if (is_geometry(s, len)) {
            const char *q = s;

            while (q < s + len && *q != '(') q++;
            while (q < s + len && (*q == '(' || blank_at(q, s + len))) q++;
            if (q == s + len || *q == '-' || *q == '+' || *q == '.' ||
                (*q >= '0' && *q <= '9') ||
                word_is(q, s + len, "EMPTY") ||
                is_geometry(q, (size_t)(s + len - q))) return 1;
        }
        if (p < end && *p == '\n') row++;
        p++;
    }
    return 0;
}

/* Do these look like degrees?  xyz.c's test, for its reasons: a CSV cannot
   name its system, so the numbers are all there is, and naming the wrong one
   puts a plausible place on the status line. */
static int looks_like_degrees(const gty_vecbuild *b)
{
    double  x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    int64_t i;
    int     any = 0, fx = 0, fy = 0;

    for (i = 0; i < b->npts; i++) {
        double x = b->x[i], y = b->y[i];

        if (!isfinite(x)) continue;
        if (!any) { x0 = x1 = x; y0 = y1 = y; any = 1; }
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
        fx |= x != floor(x);
        fy |= y != floor(y);
    }
    return fx && fy && x0 >= -180.0 && x1 <= 180.0 && y0 >= -90.0 &&
           y1 <= 90.0 && x1 - x0 < 90.0 && y1 - y0 < 90.0;
}

gty_raster *gty_wkt_open(const char *path, char *err, int errsz)
{
    reader      r;
    const char *text, *p, *end;
    size_t      len;
    char       *buf, crs[64] = "", note[64] = "", delim;
    char        (*name)[96];
    int        *slot, i, row = 0;

    memset(&r, 0, sizeof r);
    buf = gty_text_slurp(path, &text, &len, err, errsz);
    if (!buf) return NULL;
    end = text + len;
    p = next_row(text, end);
    remarks(&r.b, text, p);
    delim = pick_delim(p, end);

    name = gty_xcalloc(MAX_COLS, sizeof *name);
    slot = gty_xcalloc(MAX_COLS, sizeof *slot);
    for (i = 0; i < MAX_COLS; i++) {
        snprintf(name[i], sizeof name[i], "column %d", i + 1);
        slot[i] = -1;
    }

    for (; p < end; row++) {
        int geom_seen = 0, col = 0, header = 0;

        p = next_row(p, end);
        if (p >= end) break;
        if (row == 0) {
            /* A header is a first line with no geometry in it. */
            const char *q = p;

            header = 1;
            for (;;) {
                const char *s;
                size_t      n;
                int         quoted;

                q = field(q, end, delim, &s, &n, &quoted);
                if (is_geometry(s, n)) header = 0;
                if (q >= end || *q == '\n') break;
                q++;
            }
        }
        for (;; col++) {
            const char *s;
            size_t      n;
            int         quoted;
            double      d;

            p = field(p, end, delim, &s, &n, &quoted);
            while (n > 0 && blank_at(s + n - 1, end)) n--;
            if (header) {
                if (col < MAX_COLS && n > 0)
                    gty_utf8_copy(name[col], sizeof name[col], s, n);
            } else if (is_geometry(s, n)) {
                /* The first geometry of the row.  A second is usually the
                   label point or the bounding box of the first. */
                if (!geom_seen) {
                    long        id = 0;
                    const char *g = srid_prefix(s, s + n, &id);

                    if (id && !r.srid) r.srid = id;
                    else if (id && id != r.srid) r.other_srid = id;
                    if (!geometry(&r, g, s + n, 0)) r.broken++;
                    geom_seen = 1;
                }
            } else if (col < MAX_COLS && gty_text_number(s, n, &d)) {
                if (slot[col] < 0) slot[col] = gty_vb_field(&r.b, name[col]);
                gty_vb_set(&r.b, slot[col], d);
                /* Past the fields there is room for, or a code: see
                   gty_vb_value. */
                if (slot[col] < 0 ||
                    (n > 1 && s[0] == '0' && s[1] >= '0' && s[1] <= '9'))
                    gty_vb_say(&r.b, name[col], s, n);
            } else if (col < MAX_COLS && n > 0) {
                say(&r.b, name[col], s, n, quoted);
            }
            if (p >= end || *p == '\n') break;
            p++;
        }
        if (p < end) p++;
        if (!header) gty_vb_end_record(&r.b);
    }
    free(name);
    free(slot);
    free(buf);

    if (r.other_srid) {
        snprintf(err, (size_t)errsz,
                 "%s: geometries in both EPSG:%ld and EPSG:%ld, which do not "
                 "go in one picture -- ST_Transform or ogr2ogr -t_srs puts "
                 "them in one system", path, r.srid, r.other_srid);
        gty_vb_free(&r.b);
        return NULL;
    }
    if (r.curved && r.b.placed == 0) {
        snprintf(err, (size_t)errsz,
                 "%s: nothing in it but curves, which are not drawn -- "
                 "ogr2ogr -nlt CONVERT_TO_LINEAR turns them into lines", path);
        gty_vb_free(&r.b);
        return NULL;
    }
    if (r.broken)
        snprintf(note, sizeof note, "%lld geometr%s cut short",
                 (long long)r.broken, r.broken == 1 ? "y" : "ies");
    else if (r.curved)
        snprintf(note, sizeof note, "%lld curve%s not drawn",
                 (long long)r.curved, r.curved == 1 ? "" : "s");

    if (r.srid) snprintf(crs, sizeof crs, "EPSG:%ld", r.srid);
    else if (looks_like_degrees(&r.b)) snprintf(crs, sizeof crs, "EPSG:4326");
    return gty_vb_finish(&r.b, path, "text with WKT", "z", crs, note,
                         err, errsz);
}
