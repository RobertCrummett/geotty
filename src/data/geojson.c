/* geojson.c -- GeoJSON, from RFC 7946, and RFC 8142 for sequences of it.
 *
 * Everything in the format is one shape: an object with a "type", whose other
 * members say what is inside it.  A FeatureCollection holds features, a
 * feature holds a geometry, a GeometryCollection holds geometries.  So there
 * is one function for all of them, `thing`, and it reads an object in two
 * steps: where each member is, then what the type says to do with them.  Two
 * steps because the order is free -- "coordinates" may come before the "type"
 * that says how deep they go -- and nothing is allocated to hold the answer,
 * because the answer is a handful of pointers into the text.
 *
 * The cost is that text is walked once for every object it is inside.  That
 * is four times for an ordinary file, and MAX_DEPTH for a hostile one.
 *
 * Newline-delimited GeoJSON and RFC 8142 sequences are the same objects one
 * after another, so the outer loop reads things until there are no more.
 *
 * A file that stops short, or stops being JSON, is read as far as it goes and
 * :info says so: the features before the damage are real.
 */
#include "data/geojson.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "data/vecbuild.h"
#include "util/util.h"

/* Collections inside collections.  The RFC says not to nest them at all. */
#define MAX_DEPTH 16

/* The members of a collection that the RFC does not define.  Which object they
   are of is not known until its type is, so they are noted and then judged. */
#define MOST_FOREIGN 32

typedef struct {
    gty_vecbuild  b;
    struct { const char *key, *val; } foreign[MOST_FOREIGN];
    const char   *text;
    const char   *bad;          /* the first place it stopped being JSON */
    const char   *crs;          /* the value of a "crs" member, or NULL */
    const char   *end;
    int           known;        /* some object had a type of GeoJSON's */
    char          other[40];    /* and one that is not, if one was met */
} reader;

static const char *fail_at(reader *r, const char *p)
{
    if (!r->bad || p < r->bad) r->bad = p;
    return r->end;
}

static const char *blank(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t'))
        p++;
    return p;
}

/* ------------------------------------------------------------------ JSON */

static int hex4(const char *p, const char *end, unsigned *out)
{
    unsigned v = 0;
    int      i;

    if (end - p < 4) return 0;
    for (i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    *out = v;
    return 1;
}

/* A string, from its opening quote to past the closing one.  As much of it as
   fits is decoded into out, which may be NULL.  Escapes are worth decoding
   because Python writes every letter above ASCII as one, and those are
   column names. */
static const char *string(reader *r, const char *p, char *out, size_t outsz)
{
    const char *start = p++;
    size_t      n = 0;

    while (p < r->end && *p != '"' && *p != 0x1e) {
        unsigned u, lo;
        char     tmp[4];
        size_t   k = 1;

        tmp[0] = *p;
        if (*p == '\\') {
            if (++p >= r->end) break;
            tmp[0] = *p;
            if (*p == 'u') {
                if (!hex4(p + 1, r->end, &u)) return fail_at(r, p);
                p += 4;
                if (u >= 0xd800 && u < 0xdc00 && r->end - p > 6 &&
                    p[1] == '\\' && p[2] == 'u' &&
                    hex4(p + 3, r->end, &lo) && lo >= 0xdc00 && lo < 0xe000) {
                    u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00);
                    p += 6;
                }
                if (u >= 0xd800 && u < 0xe000) u = 0xfffd;   /* half a pair */
                if (u < 0x20) u = '?';
                if (u < 0x80) tmp[0] = (char)u;
                else if (u < 0x800) {
                    tmp[0] = (char)(0xc0 | (u >> 6));
                    tmp[1] = (char)(0x80 | (u & 63));
                    k = 2;
                } else if (u < 0x10000) {
                    tmp[0] = (char)(0xe0 | (u >> 12));
                    tmp[1] = (char)(0x80 | ((u >> 6) & 63));
                    tmp[2] = (char)(0x80 | (u & 63));
                    k = 3;
                } else {
                    tmp[0] = (char)(0xf0 | (u >> 18));
                    tmp[1] = (char)(0x80 | ((u >> 12) & 63));
                    tmp[2] = (char)(0x80 | ((u >> 6) & 63));
                    tmp[3] = (char)(0x80 | (u & 63));
                    k = 4;
                }
            } else if (strchr("bfnrt", *p)) {
                tmp[0] = ' ';
            }
        }
        if (out && n + k < outsz) { memcpy(out + n, tmp, k); n += k; }
        else outsz = 0;                   /* full, and not to be resumed */
        p++;
    }
    if (out) out[n] = 0;
    if (p >= r->end) return fail_at(r, start);
    if (*p != '"') return fail_at(r, p);     /* a record cut inside a string */
    return p + 1;
}

/* Past one value of any kind, without a stack: only the depth of the brackets
   matters for finding the end of it, and a hostile file may have a million. */
static const char *skip(reader *r, const char *p)
{
    int64_t depth = 0;

    do {
        p = blank(p, r->end);
        if (p >= r->end) return fail_at(r, p);
        if (*p == '"') p = string(r, p, NULL, 0);
        else if (*p == '{' || *p == '[') { depth++; p++; }
        else if (*p == '}' || *p == ']') {
            if (depth == 0) return fail_at(r, p);
            depth--;
            p++;
        }
        else if (depth && (*p == ',' || *p == ':')) p++;
        else {
            const char *q = p;
            while (q < r->end && ((*q >= '0' && *q <= '9') ||
                                  (*q >= 'a' && *q <= 'z') ||
                                  (*q >= 'A' && *q <= 'Z') ||
                                  *q == '-' || *q == '+' || *q == '.')) q++;
            if (q == p) return fail_at(r, p);
            p = q;
        }
    } while (depth);
    return p;
}

/* After an element: the next one, or NULL at the closing bracket.  Either way
   *pp is past what was read. */
static const char *more(reader *r, const char **pp, char close)
{
    const char *p = blank(*pp, r->end);

    if (p < r->end && *p == ',') {
        p = blank(p + 1, r->end);
        *pp = p;
        if (p < r->end) return p;
    } else if (p < r->end && *p == close) {
        *pp = p + 1;
        return NULL;
    }
    *pp = fail_at(r, p);
    return NULL;
}

/* The first element of an array or object, or NULL if it is empty. */
static const char *first(reader *r, const char **pp, char close)
{
    const char *p = blank(*pp + 1, r->end);

    *pp = p;
    if (p >= r->end) { *pp = fail_at(r, p); return NULL; }
    if (*p != close) return p;
    *pp = p + 1;
    return NULL;
}

/* A member's name and the start of its value. */
static const char *member(reader *r, const char *p, char *key, size_t keysz)
{
    if (*p != '"') return fail_at(r, p);
    p = blank(string(r, p, key, keysz), r->end);
    if (p >= r->end || *p != ':') return fail_at(r, p);
    p = blank(p + 1, r->end);
    return p < r->end ? p : fail_at(r, p);
}

/* -------------------------------------------------------------- geometry */

enum { LOOSE, JOINED };

/* `level` arrays deep, positions at the bottom.  LineString is 1 and joined,
   MultiPoint is 1 and loose, Polygon 2, MultiPolygon 3. */
static const char *coordinates(reader *r, const char *p, int level, int joined)
{
    const char *at;

    if (p >= r->end || *p != '[') return fail_at(r, p);

    if (level == 0) {
        double v[3] = { NAN, NAN, NAN };
        int    n = 0;

        for (at = first(r, &p, ']'); at; at = more(r, &p, ']'), n++) {
            double d;

            p = gty_text_scan_number(at, r->end, &d);
            if (p == at) return fail_at(r, at);
            if (n < 3) v[n] = d;
        }
        if (p == r->end && r->bad) return p;     /* half a position is none */
        if (n == 0) return p;                    /* a point that is nowhere */
        if (n < 2) return fail_at(r, p);
        if (joined) gty_vb_vertex(&r->b, v[0], v[1], v[2]);
        else        gty_vb_point(&r->b, v[0], v[1], v[2]);
        return p;
    }
    if (level == 1) gty_vb_path(&r->b);
    for (at = first(r, &p, ']'); at; at = more(r, &p, ']'))
        p = coordinates(r, at, level - 1, joined);
    return p;
}

/* A value that is not a number, said of the feature being read.  A list or an
   object is given as it is written, which is short or is cut. */
static const char *words(reader *r, const char *at, const char *key)
{
    char        s[400];
    const char *p;

    if (*at == '"') {
        p = string(r, at, s, sizeof s);
        gty_vb_say(&r->b, key, s, strlen(s));
        return p;
    }
    p = skip(r, at);
    if (!r->bad && *at != 'n') gty_vb_say(&r->b, key, at, (size_t)(p - at));
    return p;
}

/* A foreign member: a string or a number is itself, and an object is as many
   entries as it has members, which is how a server describes its answer. */
static void described(reader *r, const char *key, const char *at, int depth)
{
    char        s[GTY_META_MAXVALUE + 8], name[96], full[200];
    const char *p = at;

    if (*at == '"') {
        string(r, at, s, sizeof s);
        gty_meta_add(&r->b.meta, key, s);
    } else if (*at == '{' && depth < 3) {
        for (at = first(r, &p, '}'); at; at = more(r, &p, '}')) {
            at = member(r, at, name, sizeof name);
            if (at >= r->end) return;
            snprintf(full, sizeof full, "%.90s/%s", key, name);
            described(r, full, at, depth + 1);
            p = skip(r, at);
        }
    } else if (*at != 'n') {
        p = skip(r, at);
        if (!r->bad)
            gty_meta_addn(&r->b.meta, key, at,
                          GTY_MIN((size_t)(p - at), 4 * GTY_META_MAXVALUE));
    }
}

static void properties(reader *r, const char *p)
{
    const char *at;
    char        key[128];     /* cut to a name's length by gty_vb_field */

    if (p >= r->end || *p != '{') return;                  /* null is usual */
    for (at = first(r, &p, '}'); at; at = more(r, &p, '}')) {
        double d;

        at = member(r, at, key, sizeof key);
        if (at >= r->end) return;
        p = gty_text_scan_number(at, r->end, &d);
        if (p != at) {
            int f = gty_vb_field(&r->b, key);

            gty_vb_set(&r->b, f, d);
            if (f < 0) gty_vb_say(&r->b, key, at, (size_t)(p - at));
        }
        else p = words(r, at, key);
    }
}

static const char *thing(reader *r, const char *p, int depth);

static void things(reader *r, const char *p, int depth)
{
    const char *at;

    if (p >= r->end || *p != '[') { fail_at(r, p); return; }
    for (at = first(r, &p, ']'); at; at = more(r, &p, ']'))
        p = thing(r, at, depth);
}

static const char *thing(reader *r, const char *p, int depth)
{
    static const struct { const char *type; int level, joined; } GEOM[] = {
        { "Point", 0, LOOSE },        { "MultiPoint", 1, LOOSE },
        { "LineString", 1, JOINED },  { "MultiLineString", 2, JOINED },
        { "Polygon", 2, JOINED },     { "MultiPolygon", 3, JOINED },
    };
    const char *at, *coords = NULL, *parts = NULL, *geom = NULL, *props = NULL;
    const char *id = NULL, *name;
    int         nf = 0;
    char        type[40] = "", key[32];
    size_t      i;

    if (p >= r->end) return p;
    if (*p != '{') return skip(r, p);                 /* a null in the list */
    if (depth > MAX_DEPTH) return fail_at(r, p);

    for (at = first(r, &p, '}'); at; at = more(r, &p, '}')) {
        name = at;
        at = member(r, at, key, sizeof key);
        if (at >= r->end) { p = at; break; }
        if (strcmp(key, "type") == 0 && *at == '"') {
            p = string(r, at, type, sizeof type);
            continue;
        }
        if (strcmp(key, "coordinates") == 0) coords = at;
        else if (strcmp(key, "features") == 0 ||
                 strcmp(key, "geometries") == 0) parts = at;
        else if (strcmp(key, "geometry") == 0) geom = at;
        else if (strcmp(key, "properties") == 0) props = at;
        else if (strcmp(key, "crs") == 0) { if (!r->crs) r->crs = at; }
        else if (strcmp(key, "id") == 0) id = at;
        else if (depth == 0 && nf < MOST_FOREIGN && strcmp(key, "bbox") != 0) {
            r->foreign[nf].key = name;
            r->foreign[nf++].val = at;
        }
        p = skip(r, at);
    }

    if (strcmp(type, "Feature") == 0) {
        r->known = 1;
        if (id && (*id == '"' || *id == '-' || (*id >= '0' && *id <= '9')))
            words(r, id, "id");
        if (props) properties(r, props);
        if (geom && *geom == '{') thing(r, geom, depth + 1);
        gty_vb_end_record(&r->b);
        return p;
    }
    if (strcmp(type, "FeatureCollection") == 0 ||
        strcmp(type, "GeometryCollection") == 0) {
        r->known = 1;
        for (i = 0; depth == 0 && !r->bad && i < (size_t)nf; i++) {
            char full[96];

            string(r, r->foreign[i].key, full, sizeof full);
            described(r, full, r->foreign[i].val, 0);
        }
        if (parts) things(r, parts, depth + 1);
        return p;
    }
    for (i = 0; i < sizeof GEOM / sizeof GEOM[0]; i++)
        if (strcmp(type, GEOM[i].type) == 0) {
            r->known = 1;
            if (coords && *coords == '[')
                coordinates(r, coords, GEOM[i].level, GEOM[i].joined);
            return p;
        }
    if (!r->other[0] && type[0]) memcpy(r->other, type, sizeof type);
    return p;
}

/* ------------------------------------------------------------ the system */

/* The 2008 "crs" member, which RFC 7946 took out and ogr2ogr still writes for
 * anything that is not WGS 84.  Its name is an authority and a code dressed in
 * one of several ways -- EPSG:26911, urn:ogc:def:crs:EPSG::26911, a URL --
 * and the code is the digits at the end of all of them.  Whatever the
 * authority thinks of axis order, the 2008 text says x comes first.
 *
 * Returns 0 when it leaves the system unknown, which "crs": null means and an
 * unrecognized name comes to. */
static void crs_member(reader *r, char *out, size_t outsz)
{
    const char *p = r->crs, *at, *props = NULL;
    char        key[32], name[64] = "";
    size_t      n;

    out[0] = 0;
    if (*p != '{') return;
    for (at = first(r, &p, '}'); at; at = more(r, &p, '}')) {
        at = member(r, at, key, sizeof key);
        if (at >= r->end) break;
        if (strcmp(key, "properties") == 0 && *at == '{') props = at;
        p = skip(r, at);
    }
    if (!props) return;
    p = props;
    for (at = first(r, &p, '}'); at; at = more(r, &p, '}')) {
        at = member(r, at, key, sizeof key);
        if (at >= r->end) break;
        if (strcmp(key, "name") == 0 && *at == '"')
            p = string(r, at, name, sizeof name);
        else
            p = skip(r, at);
    }
    n = strlen(name);
    while (n > 0 && name[n - 1] >= '0' && name[n - 1] <= '9') n--;
    if (strstr(name, "CRS84")) snprintf(out, outsz, "EPSG:4326");
    else if (strstr(name, "EPSG") && name[n] && n > 0 &&
             (name[n - 1] == ':' || name[n - 1] == '/'))
        snprintf(out, outsz, "EPSG:%s", name + n);
    else snprintf(out, outsz, "%s", name);
}

int gty_geojson_looks_like(const uint8_t *m, size_t n)
{
    size_t i = 0;

    if (n >= 3 && memcmp(m, "\xef\xbb\xbf", 3) == 0) i = 3;
    while (i < n && (m[i] == ' ' || m[i] == '\t' || m[i] == '\r' ||
                     m[i] == '\n' || m[i] == 0x1e)) i++;
    if (i >= n || m[i++] != '{') return 0;
    while (i < n && (m[i] == ' ' || m[i] == '\t' || m[i] == '\r' ||
                     m[i] == '\n')) i++;
    return i < n && m[i] == '"';
}

gty_raster *gty_geojson_open(const char *path, char *err, int errsz)
{
    reader      r;
    const char *p, *bad = NULL;
    size_t      len;
    char       *buf, crs[64], note[64] = "";
    int64_t     i;

    memset(&r, 0, sizeof r);
    buf = gty_text_slurp(path, &r.text, &len, err, errsz);
    if (!buf) return NULL;
    r.end = r.text + len;

    for (p = r.text; ; ) {
        while (p < r.end && (*p == 0x1e || *p == ' ' || *p == '\t' ||
                             *p == '\r' || *p == '\n')) p++;
        if (p >= r.end) break;
        p = *p == '{' ? thing(&r, p, 0) : fail_at(&r, p);
        /* A feature has ended its own record; a bare geometry has not. */
        if (r.b.npts > r.b.rec_first) gty_vb_end_record(&r.b);

        /* 0x1e starts each record of an RFC 8142 sequence so that a reader
           can find its place again after one that was cut short. */
        if (r.bad) {
            const char *rs = memchr(r.bad, 0x1e, (size_t)(r.end - r.bad));

            if (!bad) bad = r.bad;
            r.bad = NULL;
            if (p == r.end && rs) p = rs;
        }
    }

    if (bad)
        snprintf(note, sizeof note, "%s at byte %lld",
                 bad >= r.end ? "cut short" : "damaged",
                 (long long)(bad - buf));

    if (!r.known && !bad) {
        /* Sound JSON of some other kind.  TopoJSON names itself; the JSON an
           ArcGIS server answers with has no type member at all. */
        snprintf(err, (size_t)errsz,
                 "%s: JSON, but not GeoJSON%s%s.  ogr2ogr -f GeoJSON out.json "
                 "%s converts TopoJSON and Esri JSON", path,
                 r.other[0] ? " -- its type is " : "", r.other,
                 strcmp(path, "-") == 0 ? "FILE" : path);
        gty_vb_free(&r.b);
        free(buf);
        return NULL;
    }

    if (r.crs) crs_member(&r, crs, sizeof crs);
    else {
        /* WGS 84 by RFC 7946, unless the numbers say otherwise.  Projected
           coordinates in a file that names no system are a common mistake and
           calling them degrees would be a second one.  Longitude is allowed
           to 360 because files that cross the date line are written so. */
        snprintf(crs, sizeof crs, "EPSG:4326");
        for (i = 0; i < r.b.npts; i++)
            if (fabs(r.b.x[i]) > 360.0 || fabs(r.b.y[i]) > 90.0) {
                crs[0] = 0;
                if (!note[0])
                    snprintf(note, sizeof note, "not degrees, and no system "
                                                "named");
                break;
            }
    }
    free(buf);
    return gty_vb_finish(&r.b, path, "GeoJSON", "z", crs, note, err, errsz);
}
