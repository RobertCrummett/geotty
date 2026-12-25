/* gdf.c -- ASEG-GDF2, the Australian standard for located survey data.
 *
 * Written from the ASEG-GDF2 standard's own description of the DEFN record
 * (ASEG, "The ASEG-GDF2 Standard for Point Located Data", rev. 4, 2003, as
 * the USGS reprints it beside its data) and checked against files that were
 * delivered under it, which take liberties the standard does not mention.
 *
 * The definition file is a list of lines
 *
 *     DEFN 7 ST=RECD,RT=;EASTING:F10.1:UNITS=m,NULL=-9999,NAME=Easting MGA54
 *
 * one field or more to a line, each a name, a Fortran format and whatever
 * else.  RT names a record type.  The data file is records of those types
 * mixed together: COMM is comment, PROJ describes the projection, and the
 * type with no name -- or, in many files, one called DATA whose records do
 * not in fact begin with DATA -- is the readings.
 *
 * Which columns are the position
 * ------------------------------
 *
 * xyz.c works that out from the numbers because text has nothing else to go
 * on.  Here the columns are named, so the names are read: an easting and a
 * northing first, then a longitude and a latitude.  Files that carry both
 * are common, and the projected pair is the one the survey was laid out in.
 * If the names say neither the file is refused, naming what it does have.
 *
 * When the two halves disagree
 * ----------------------------
 *
 * They do.  A USGS delivery in this project's own samples defines its
 * depth-of-investigation column as F3.3 and writes it eight wide, so every
 * column after it is five characters from where the definition puts it.  A
 * fixed-width reader that trusts the definition returns numbers for those
 * columns, and they are wrong: "03.0" out of the middle of 203.080.
 *
 * So the first records are measured.  Records exactly as long as the
 * definition says are cut by width, which is the only way to read values
 * that touch.  Otherwise, if every record has as many blank-separated words
 * as there are columns, they are read as words, and `detail` says so.
 * Records short of the definition with no such agreement are taken to be
 * missing their last columns, provided every column still parses.  Anything
 * else is refused with both lengths.
 */
#include "data/gdf.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "data/vecbuild.h"
#include "data/vector.h"
#include "data/xyz.h"
#include "platform/platform.h"
#include "util/util.h"

#define DFN_MAX   (4 << 20)       /* a definition file, read whole          */
#define PRJ_MAX   (1 << 20)
#define COL_MAX   8192            /* columns once the arrays are opened out */
#define REC_MAX   65536           /* characters in a record                 */
#define TYPE_MAX  32              /* record types                           */
#define SAMPLE    32              /* records measured before deciding       */
/* What the readings may come to in memory.  The text itself is streamed. */
#define HELD_MAX  ((int64_t)1 << 30)
#define FAR_AWAY  1e12            /* not a position; xyz.c argues it        */

typedef struct {
    char   name[GTY_VEC_NAMELEN];
    char   note[256];             /* everything after the format            */
    int    off, width;
    char   kind;                  /* A D E F G I L, or X for a gap          */
    int    elem, repeat;          /* this one of how many                   */
    int    has_null;
    double null;
    int    word;                  /* its place among blank-separated words  */
} column;

typedef struct {
    char    name[16];             /* "" for the type that has none          */
    column *col;
    int     ncol, cap;
    int     width, words;
    int     ended;
} rectype;

typedef struct {
    rectype t[TYPE_MAX];
    int     nt;
    int     data;                 /* which one is the readings              */
    int     prefix;               /* its records do begin with its name     */
    int     x, y, line;           /* columns of it; line may be -1          */
    int     lonlat;
    int     gda94, gda2020;       /* named anywhere in the file             */
    char    system[64];           /* from a PROJ record                     */
    gty_meta *meta;               /* the records that are not readings      */
    int     remarks;
} defn;

/* Remarks kept, from the two files together.  They stand at the top. */
#define REMARKS 200

/* ------------------------------------------------------- text, any case */

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* strstr without case, over n bytes that need not end in a zero. */
static const char *find_ci(const char *s, size_t n, const char *want)
{
    size_t m = strlen(want), i, k;

    for (i = 0; i + m <= n; i++) {
        for (k = 0; k < m && lower(s[i + k]) == lower(want[k]); k++) { }
        if (k == m) return s + i;
    }
    return NULL;
}

static int same_ci(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) { a++; b++; }
    return *a == *b;
}

static void trim(const char **s, size_t *n)
{
    while (*n && (**s == ' ' || **s == '\t')) { (*s)++; (*n)--; }
    while (*n && ((*s)[*n - 1] == ' ' || (*s)[*n - 1] == '\t' ||
                  (*s)[*n - 1] == '\r')) (*n)--;
}

/* A number as Fortran prints one, which is as C reads one except for the D
   of a double-precision exponent.  The whole field or nothing: a column of
   asterisks is an overflow and not a zero.  A missing decimal point is not
   supplied from the format, which Fortran would do and no writer of these
   files means. */
static double number(const char *s, size_t n)
{
    char   buf[64], *end;
    size_t i;
    double v;

    trim(&s, &n);
    if (n == 0 || n >= sizeof buf) return NAN;
    for (i = 0; i < n; i++) {
        buf[i] = s[i] == 'D' || s[i] == 'd' ? 'e' : s[i];
        /* strtod also reads "nan", "inf" and hexadecimal, and would stop
           contented at a zero byte, which strchr finds in any string. */
        if (!buf[i] || !strchr("+-.eE0123456789", buf[i])) return NAN;
    }
    buf[n] = 0;
    v = strtod(buf, &end);
    return *end || end == buf || !isfinite(v) ? NAN : v;
}

/* ----------------------------------------------------- the definitions */

static rectype *type_named(defn *d, const char *s, size_t n)
{
    char name[16];
    int  i;

    trim(&s, &n);
    if (n >= sizeof name) n = sizeof name - 1;
    memcpy(name, s, n);
    name[n] = 0;
    for (i = 0; i < d->nt; i++)
        if (same_ci(d->t[i].name, name)) return &d->t[i];
    if (d->nt == TYPE_MAX) return NULL;
    memcpy(d->t[d->nt].name, name, n + 1);
    return &d->t[d->nt++];
}

/* "30E15.6" into its three parts.  Returns how much of `s` it was, or 0 if
   this is not a format. */
static size_t parse_format(const char *s, size_t n, int *rep, char *kind,
                           int *width)
{
    size_t i = 0;
    int    r = 0, w = 0, any = 0;

    while (i < n && s[i] == ' ') i++;
    for (; i < n && isdigit((unsigned char)s[i]); i++, any = 1)
        if ((r = r * 10 + (s[i] - '0')) > COL_MAX) return 0;
    if (i == n) return 0;
    *kind = (char)toupper((unsigned char)s[i++]);
    if (!*kind || !strchr("ADEFGILX", *kind)) return 0;
    *rep = any ? r : 1;
    if (*kind == 'X') {                   /* nX is one gap, n wide */
        *width = *rep;
        *rep = 1;
        return *width > 0 ? i : 0;
    }
    for (; i < n && isdigit((unsigned char)s[i]); i++)
        if ((w = w * 10 + (s[i] - '0')) > REC_MAX) return 0;
    if (i < n && s[i] == '.')
        for (i++; i < n && isdigit((unsigned char)s[i]); i++) { }
    if (i < n && !strchr(" :,\t\r", s[i])) return 0;
    *width = w;
    return *rep > 0 && w > 0 ? i : 0;
}

/* One field definition, between semicolons.  What does not look like one is
   passed over: a comment with a semicolon in it comes apart into pieces
   that arrive here, and if a real field were lost this way the record
   lengths would no longer agree. */
static int add_field(rectype *t, const char *s, size_t n)
{
    const char *colon = memchr(s, ':', n), *name = s, *note;
    size_t      nn = colon ? (size_t)(colon - s) : 0, used, rest;
    const char *fmt = colon ? colon + 1 : s, *p;
    int         rep, width, i, has_null = 0;
    double      null = 0.0;
    char        kind;

    used = parse_format(fmt, n - (size_t)(fmt - s), &rep, &kind, &width);
    if (used == 0 || (!colon && kind != 'X')) return 0;
    note = fmt + used;
    rest = n - (size_t)(note - s);
    if ((p = memchr(name, '*', nn)) != NULL) nn = (size_t)(p - name);
    trim(&name, &nn);

    p = find_ci(note, rest, "NULL");
    if (p) {
        const char *e = note + rest;

        for (p += 4; p < e && (*p == ' ' || *p == '=' || *p == ':'); p++) { }
        for (i = 0; p + i < e && p[i] != ',' && p[i] != ':'; i++) { }
        null = number(p, (size_t)i);
        has_null = isfinite(null);
    }

    if (rep > COL_MAX - t->ncol || width > REC_MAX ||
        (int64_t)rep * width > REC_MAX - t->width) return -1;
    for (i = 0; i < rep; i++) {
        column *c;

        if (t->ncol == t->cap) {
            t->cap = t->cap ? 2 * t->cap : 32;
            t->col = gty_xrealloc(t->col, (size_t)t->cap * sizeof *t->col);
        }
        c = &t->col[t->ncol++];
        memset(c, 0, sizeof *c);
        gty_utf8_copy(c->name, sizeof c->name, name, nn);
        gty_utf8_copy(c->note, sizeof c->note, note, rest);
        c->off = t->width;
        c->width = width;
        c->kind = kind;
        c->elem = i + 1;
        c->repeat = rep;
        c->has_null = has_null;
        c->null = null;
        c->word = kind == 'X' ? -1 : t->words++;
        t->width += width;
    }
    return 0;
}

/* A name with the parts that say which grid rather than which axis taken
   out, so that EASTMGA56, GDA94LONG, MGA_E and Easting are four spellings
   of two words. */
static void axis_word(char *out, size_t outsz, const char *s)
{
    static const char *const NOT_AXIS[] = {
        "wgs", "gda", "agd", "nad", "utm", "mga", "amg", "gps", "coord",
        "deg", "dec", "zone", 0
    };
    size_t n = 0, w, m;

    for (; *s && *s != '(' && n + 1 < outsz; s++)
        if (isalpha((unsigned char)*s)) out[n++] = (char)lower(*s);
    out[n] = 0;
    for (w = 0; NOT_AXIS[w]; w++) {
        char *p;

        m = strlen(NOT_AXIS[w]);
        while ((p = strstr(out, NOT_AXIS[w])) != NULL)
            memmove(p, p + m, strlen(p + m) + 1);
    }
}

/* What NAME= or, in the files that skip it, the comment calls the column.
   The field name proper was once limited to eight characters. */
static void long_name(char *out, size_t outsz, const column *c)
{
    const char *p = find_ci(c->note, strlen(c->note), "NAME");
    size_t      n;

    out[0] = 0;
    if (!p) return;
    for (p += 4; *p == ' ' || *p == '='; p++) { }
    n = strcspn(p, ",:;");
    gty_utf8_copy(out, outsz, p, n);
}

static int is_number_kind(char k) { return strchr("DEFGI", k) != NULL; }

/* The column whose name, or failing that whose longer name, is one of the
   words, which are in order of how surely they mean it: a file with an
   EASTING and a component called X has one easting.  A column that is called
   a latitude is not made an easting by its longer name: a survey published
   as an example of the format has LAT_GDA94 with NAME=Easting, and degrees
   in it. */
static int find_column(const rectype *t, const char *const *words, int text)
{
    char buf[160], full[160];
    int  pass, i, k, found, best = -1;

    for (pass = 0; pass < 2 && best < 0; pass++)
        for (i = 0, found = 99; i < t->ncol; i++) {
            const column *c = &t->col[i];

            if (c->repeat != 1 || c->kind == 'X' ||
                (!text && !is_number_kind(c->kind))) continue;
            if (pass) {
                axis_word(buf, sizeof buf, c->name);
                if (!strncmp(buf, "lat", 3) || !strncmp(buf, "lon", 3))
                    continue;
                long_name(full, sizeof full, c);
            }
            axis_word(buf, sizeof buf, pass ? full : c->name);
            for (k = 0; k < found && words[k]; k++)
                if (strcmp(buf, words[k]) == 0) { found = k; best = i; }
        }
    return best;
}

/* The first two columns whose names end in these words and begin alike:
   heli_easting and heli_northing, where an airborne survey gives the
   aircraft, the loop below it and the magnetometer a position each. */
static int find_pair(const rectype *t, const char *xw, const char *yw,
                     int *x, int *y)
{
    char   a[160], b[160];
    size_t n, m, nx = strlen(xw), ny = strlen(yw);
    int    i, k;

    for (i = 0; i < t->ncol; i++) {
        if (t->col[i].repeat != 1 || !is_number_kind(t->col[i].kind)) continue;
        axis_word(a, sizeof a, t->col[i].name);
        n = strlen(a);
        if (n < nx || strcmp(a + n - nx, xw) != 0) continue;
        for (k = 0; k < t->ncol; k++) {
            if (t->col[k].repeat != 1 || !is_number_kind(t->col[k].kind))
                continue;
            axis_word(b, sizeof b, t->col[k].name);
            m = strlen(b);
            if (m < ny || m - ny != n - nx || strcmp(b + m - ny, yw) != 0 ||
                memcmp(a, b, n - nx) != 0) continue;
            *x = i;
            *y = k;
            return 1;
        }
    }
    return 0;
}

static int find_position(defn *d, const rectype *t)
{
    static const char *const E[]   = { "easting", "eastings", "east", "e",
                                       "x", 0 };
    static const char *const N[]   = { "northing", "northings", "north", "n",
                                       "y", 0 };
    static const char *const LON[] = { "longitude", "long", "lon", "lng",
                                       "llg", 0 };
    static const char *const LAT[] = { "latitude", "lat", 0 };
    static const char *const LN[]  = { "line", "lineno", "linenumber",
                                       "linenum", "fltline", "flightline",
                                       "linename", "lineid", 0 };

    d->lonlat = 0;
    d->x = find_column(t, E, 0);
    d->y = find_column(t, N, 0);
    if (d->x < 0 || d->y < 0) {
        d->lonlat = 1;
        d->x = find_column(t, LON, 0);
        d->y = find_column(t, LAT, 0);
    }
    if (d->x < 0 || d->y < 0)
        d->lonlat = !find_pair(t, "easting", "northing", &d->x, &d->y) &&
                    find_pair(t, "longitude", "latitude", &d->x, &d->y);
    d->line = find_column(t, LN, 1);
    return d->x >= 0 && d->y >= 0;
}

static void note_projection(defn *d, const char *s, size_t n);

/* Which record type a line of the data file is.  By the name it starts
   with, and otherwise the readings. */
static int type_of(const defn *d, const char *s, size_t n)
{
    int i;

    for (i = 0; i < d->nt; i++) {
        size_t m = strlen(d->t[i].name);

        if (m == 0 || n < m) continue;
        if (memcmp(s, d->t[i].name, m) == 0) return i;
    }
    /* COMM is in the standard, and in the data, and not always defined. */
    if (n >= 4 && memcmp(s, "COMM", 4) == 0) return -1;
    return d->data >= 0 && d->prefix ? -1 : d->data;
}

static void defn_free(defn *d)
{
    int i;

    for (i = 0; i < d->nt; i++) free(d->t[i].col);
    gty_meta_free(d->meta);
    memset(d, 0, sizeof *d);
}

/* A record that is not a reading, by the name it begins with. */
static void remark(defn *d, const char *s, size_t n)
{
    char   key[16];
    size_t k = 0;

    trim(&s, &n);
    while (k < n && k + 1 < sizeof key && s[k] != ' ' && s[k] != '\t' &&
           s[k] != ':' && s[k] != ';') { key[k] = s[k]; k++; }
    key[k] = 0;
    /* COMM is four characters, and what follows may touch it. */
    if (n >= 4 && (memcmp(s, "COMM", 4) == 0 || memcmp(s, "PROJ", 4) == 0))
        key[k = 4] = 0;
    if (!k || d->remarks >= REMARKS) return;
    d->remarks++;
    for (s += k, n -= k; n && strchr(" \t:;", *s); s++, n--) { }
    gty_meta_addn(&d->meta, key, s, n);
}

/* UNIT=m, UNITS = m, UNIT:metres.  Not the word in a sentence, which has
   neither sign after it. */
static void note_unit(char *out, size_t outsz, const char *note)
{
    const char *p = note, *e;

    out[0] = 0;
    while ((p = find_ci(p, strlen(p), "UNIT")) != NULL) {
        p += 4;
        if (lower(*p) == 's') p++;
        while (*p == ' ') p++;
        if (*p != '=' && *p != ':') continue;
        for (p++; *p == ' '; p++) { }
        for (e = p; *e && !strchr(",:;", *e); e++) { }
        gty_utf8_copy(out, outsz, p, (size_t)(e - p));
        return;
    }
}

/* Every column in the definition's own words, the position and the letters
   among them: the names alone are often eight characters. */
static void describe(const rectype *t, gty_meta **m)
{
    int i;

    for (i = 0; i < t->ncol; i++) {
        const column *c = &t->col[i];
        const char   *s = c->note;
        size_t        n;
        char          key[GTY_VEC_NAMELEN + 16];

        if (c->elem != 1 || c->kind == 'X') continue;
        s += strspn(s, " :,");
        n = strlen(s);
        trim(&s, &n);
        if (c->repeat > 1)
            snprintf(key, sizeof key, "%s[%d]", c->name, c->repeat);
        else
            snprintf(key, sizeof key, "%s", c->name);
        gty_meta_addn(m, key, s, n);
    }
}

/* Returns 0, or -1 with the reason. */
static int defn_parse(defn *d, const char *s, size_t n, const char *path,
                      char *err, int errsz)
{
    const char *end = s + n, *e;
    int         i;

    memset(d, 0, sizeof *d);
    d->data = -1;
    d->gda94   = find_ci(s, n, "GDA94") || find_ci(s, n, "MGA94");
    d->gda2020 = find_ci(s, n, "GDA2020") || find_ci(s, n, "MGA2020");

    for (; s < end; s = e + 1) {
        const char *p, *semi, *stop;
        rectype    *t;

        for (e = s; e < end && *e != '\n'; e++) { }
        for (p = s; p < e && (*p == ' ' || *p == '\t'); p++) { }
        if (e - p < 4 || memcmp(p, "DEFN", 4) != 0) {
            /* A PROJ record is often left here rather than in the data. */
            note_projection(d, p, (size_t)(e - p));
            if (e - p > 4 && (memcmp(p, "COMM", 4) == 0 ||
                              memcmp(p, "PROJ", 4) == 0))
                remark(d, p, (size_t)(e - p));
            continue;
        }
        stop = memchr(p, ';', (size_t)(e - p));
        if (!stop) continue;
        semi = find_ci(p, (size_t)(stop - p), "RT=");
        semi = semi ? semi + 3 : stop;
        t = type_named(d, semi, (size_t)(stop - semi));
        if (!t) continue;
        for (p = stop + 1; p < e; p = stop + 1) {
            const char *f = p;
            size_t      fn;

            stop = memchr(p, ';', (size_t)(e - p));
            if (!stop) stop = e;
            fn = (size_t)(stop - p);
            trim(&f, &fn);
            if (fn >= 8 && find_ci(f, 8, "END DEFN")) { t->ended = 1; break; }
            if (fn && add_field(t, f, fn) != 0) {
                snprintf(err, (size_t)errsz,
                         "%s: the definition is of a record longer than %d "
                         "characters or %d columns", path, REC_MAX, COL_MAX);
                return -1;
            }
        }
    }

    /* The readings: the type with no name if it has a position in it, and
       otherwise whichever does. */
    for (i = 0; i < d->nt; i++)
        if (!d->t[i].name[0] && find_position(d, &d->t[i])) break;
    if (i == d->nt)
        for (i = 0; i < d->nt; i++)
            if (find_position(d, &d->t[i])) break;
    if (i < d->nt) { d->data = i; return 0; }

    {
        const rectype *most = NULL;
        char           has[80] = "";
        int            k, at = 0;

        for (i = 0; i < d->nt; i++)
            if (!most || d->t[i].ncol > most->ncol) most = &d->t[i];
        for (k = 0; most && k < most->ncol && at < 60; k++)
            if (most->col[k].elem == 1 && most->col[k].kind != 'X')
                at += snprintf(has + at, sizeof has - (size_t)at, "%s%.16s",
                               at ? ", " : "", most->col[k].name);
        snprintf(err, (size_t)errsz,
                 "%s: no easting and northing, and no longitude and "
                 "latitude, among the columns it defines%s%s", path,
                 at ? ": " : "", has);
    }
    return -1;
}

/* ------------------------------------------------- the coordinate system */

/* The zone after MGA or AMG, with the datum years, "zone" and punctuation
   that may stand between them passed over. */
static int zone_after(const char *s, const char *grid)
{
    const char *p = s;

    while ((p = find_ci(p, strlen(p), grid)) != NULL) {
        for (p += 3; *p; ) {
            char *e;
            long  v;

            if (!isdigit((unsigned char)*p)) {
                if (!strchr(" _-/zoneZONE", *p)) break;
                p++;
                continue;
            }
            v = strtol(p, &e, 10);
            if (v >= 46 && v <= 59) return (int)v;
            if (v != 94 && v != 2020 && v != 66 && v != 84) break;
            p = e;
        }
    }
    return 0;
}

/* The Australian grid a phrase names, given which datums are in question.
   0 when it names none, or leaves the datum open. */
static int grid_code(const char *s, int gda94, int gda2020)
{
    size_t n = strlen(s);
    char   name[48];
    int    zone, d66, d84;

    if ((zone = zone_after(s, "MGA")) != 0) {
        if (!gda94 == !gda2020) return 0;
        return (gda94 ? 28300 : 7800) + zone;      /* as EPSG numbered them */
    }
    zone = zone_after(s, "AMG");
    d66 = find_ci(s, n, "AGD66") || find_ci(s, n, "AMG66");
    d84 = find_ci(s, n, "AGD84") || find_ci(s, n, "AMG84");
    if (zone == 0 || d66 == d84) return 0;
    snprintf(name, sizeof name, "%s / AMG zone %d", d66 ? "AGD66" : "AGD84",
             zone);
    return gty_proj_epsg_from_name(name);
}

/* A PROJ record: the name of the system is its first field after its own
   type name, which in every example seen is "GDA94 / MGA zone 54". */
static void note_projection(defn *d, const char *s, size_t n)
{
    int i, k;

    if (d->system[0] || n < 5 || memcmp(s, "PROJ", 4) != 0) return;
    for (i = 0; i < d->nt; i++) {
        const rectype *t = &d->t[i];

        if (!same_ci(t->name, "PROJ")) continue;
        for (k = 0; k < t->ncol; k++) {
            const column *c = &t->col[k];
            int           at = c->off;
            const char   *p;
            size_t        m;

            if (c->kind != 'A' || same_ci(c->name, "RT")) continue;
            if (!same_ci(t->col[0].name, "RT")) at += 4;
            if ((size_t)at >= n) return;
            p = s + at;
            m = GTY_MIN((size_t)c->width, n - (size_t)at);
            trim(&p, &m);
            gty_utf8_copy(d->system, sizeof d->system, p, m);
            return;
        }
    }
}

static void set_code(gty_vector *v, int code)
{
    snprintf(v->crs, sizeof v->crs, "EPSG:%d", code);
    v->has_proj = gty_proj_from_epsg(&v->proj, code) == 0;
}

/* From the strongest statement to the weakest: the .prj, the PROJ record,
   then what the coordinate columns say about themselves.  Nothing is
   assumed: MGA zone 54 is a different place on GDA94 and on GDA2020, by the
   better part of two meters, and if the file never says which the answer is
   that it is not known. */
static void place(gty_vector *v, const defn *d, const char *wkt)
{
    const column *x = &d->t[d->data].col[d->x];
    char          text[200];
    int           code;

    if (wkt) {
        v->has_proj = gty_proj_from_wkt_horizontal(&v->proj, wkt, v->crs,
                                                  (int)sizeof v->crs) == 0;
        /* A geographic .prj beside eastings describes something else, and
           so does a projected one beside degrees. */
        if (v->crs[0] &&
            (v->has_proj && v->proj.kind == GTY_PROJ_LATLON) == d->lonlat)
            return;
        v->crs[0] = 0;
        v->has_proj = 0;
    }
    snprintf(text, sizeof text, "%s %s", x->name, x->note);

    if (d->lonlat) {
        if (find_ci(text, strlen(text), "GDA2020"))     set_code(v, 7844);
        else if (find_ci(text, strlen(text), "GDA94"))  set_code(v, 4283);
        else if (find_ci(text, strlen(text), "WGS84") ||
                 find_ci(text, strlen(text), "WGS 84")) set_code(v, 4326);
        else {
            snprintf(v->crs, sizeof v->crs, "%s", GTY_CRS_DEGREES);
            (void)gty_proj_from_epsg(&v->proj, 4326);
            v->proj.epsg = 0;
            snprintf(v->proj.name, sizeof v->proj.name, "%s",
                     GTY_CRS_DEGREES);
            v->has_proj = 1;
        }
        return;
    }

    if (d->system[0]) {
        size_t m = strlen(d->system);

        code = gty_proj_epsg_from_name(d->system);
        if (code == 0)
            code = grid_code(d->system,
                             find_ci(d->system, m, "GDA94") != NULL,
                             find_ci(d->system, m, "GDA2020") != NULL);
        if (code > 0) set_code(v, code);
        else snprintf(v->crs, sizeof v->crs, "%s", d->system);
        return;
    }
    code = grid_code(text, d->gda94, d->gda2020);
    if (code > 0) set_code(v, code);
}

/* ------------------------------------------------------ the other half */

/* survey.dat and ".dfn" to survey.dfn.  Returns 0 when it does not fit. */
static int with_ext(char *out, size_t outsz, const char *path, const char *ext)
{
    const char *base = gty_path_basename(path), *dot = strrchr(base, '.');
    size_t      n = dot ? (size_t)(dot - path) : strlen(path);

    if (n + strlen(ext) + 1 > outsz) return 0;
    memcpy(out, path, n);
    snprintf(out + n, outsz - n, "%s", ext);
    return 1;
}

static int exists(const char *path)
{
    uint64_t a, b;

    return gty_file_stamp(path, &a, &b) == 0;
}

/* The only file in path's directory with this extension, for a pair whose
   halves were renamed apart -- which is how a survey split into blocks
   arrives, one definition and a data file with a name of its own. */
#define DIR_MOST 512
static int only_one(char *out, size_t outsz, const char *path, const char *ext)
{
    const char *base = gty_path_basename(path);
    size_t      dn = (size_t)(base - path), m = strlen(ext);
    char       *names[DIR_MOST], dir[1024];
    int         n, i, found = 0;

    if (dn >= sizeof dir) return 0;
    memcpy(dir, path, dn);
    dir[dn] = 0;
    n = gty_dir_list(dir, "", names, DIR_MOST);
    for (i = 0; i < n; i++) {
        size_t len = strlen(names[i]);

        if (len > m && same_ci(names[i] + len - m, ext) &&
            dn + len < outsz && ++found == 1)
            snprintf(out, outsz, "%s%s", dir, names[i]);
        free(names[i]);
    }
    /* A directory too full to list is one where "the only" is not known. */
    return found == 1 && n < DIR_MOST;
}

static int has_ext(const char *path, const char *ext)
{
    const char *dot = strrchr(gty_path_basename(path), '.');

    return dot && same_ci(dot, ext);
}

/* The coordinate system beside either half.  A .prj under another name is
   taken only when that name begins the definition's or the data's own:
   Survey.prj goes with Survey_EM.dfn, and other.prj goes with neither. */
static int find_prj(char *out, size_t outsz, const char *dat, const char *dfn)
{
    char        one[1024];
    const char *b;
    size_t      n, i;

    if (with_ext(out, outsz, dat, ".prj") && exists(out)) return 1;
    if (with_ext(out, outsz, dfn, ".prj") && exists(out)) return 1;
    if (!only_one(one, sizeof one, dfn, ".prj")) return 0;
    b = gty_path_basename(one);
    n = strlen(b) - 4;
    for (i = 0; i < 2; i++) {
        const char *h = gty_path_basename(i ? dat : dfn);

        if (strlen(h) > n && find_ci(h, n, b) == NULL) {
            size_t k = 0;

            while (k < n && lower(h[k]) == lower(b[k])) k++;
            if (k == n) { snprintf(out, outsz, "%s", one); return 1; }
        }
    }
    return 0;
}

static char *slurp(const char *path, int64_t most, size_t *len)
{
    gty_file *f = gty_file_open_read(path);
    int64_t   size;
    char     *s;

    if (!f) return NULL;
    size = gty_file_size(f);
    if (size <= 0 || size > most) { gty_file_close(f); return NULL; }
    s = gty_xmalloc((size_t)size + 1);
    if (gty_file_pread(f, s, (size_t)size, 0) != 0) {
        free(s);
        s = NULL;
    } else {
        s[size] = 0;
        *len = (size_t)size;
    }
    gty_file_close(f);
    return s;
}

/* ------------------------------------------------------------ records */

/* The data file a line at a time, without holding it. */
typedef struct {
    gty_file *f;
    int64_t   size, next;         /* the file, and where to read from next */
    char     *buf;
    size_t    at, have;
    int       bad;                /* a read failed */
} lines;

static int lines_open(lines *l, const char *path)
{
    memset(l, 0, sizeof *l);
    l->f = gty_file_open_read(path);
    if (!l->f) return -1;
    l->size = gty_file_size(l->f);
    l->buf = gty_xmalloc(16 * REC_MAX);
    return 0;
}

static void lines_close(lines *l)
{
    if (l->f) gty_file_close(l->f);
    free(l->buf);
    memset(l, 0, sizeof *l);
}

static void lines_rewind(lines *l) { l->next = 0; l->at = l->have = 0; }

/* The next line that is not blank, less its ending.  `cut` is set when the
   file stopped before the line did.  A line longer than any record is handed
   over in pieces, which are then records of the wrong shape. */
static int lines_next(lines *l, const char **s, size_t *n, int *cut)
{
    for (;;) {
        char  *p = l->buf + l->at, *e = NULL;
        size_t left = l->have - l->at;

        if (left) e = memchr(p, '\n', left);
        if (!e && left < REC_MAX && l->next < l->size) {
            size_t want;

            memmove(l->buf, p, left);
            l->at = 0;
            l->have = left;
            want = (size_t)GTY_MIN((int64_t)(16 * REC_MAX - left),
                                   l->size - l->next);
            if (gty_file_pread(l->f, l->buf + left, want,
                               (uint64_t)l->next) != 0) {
                l->bad = 1;
                return 0;
            }
            l->next += (int64_t)want;
            l->have += want;
            continue;
        }
        if (!e && left == 0) return 0;
        *cut = !e;
        *n = e ? (size_t)(e - p) : GTY_MIN(left, (size_t)REC_MAX);
        *s = p;
        l->at += *n + (e ? 1 : 0);
        while (*n && ((*s)[*n - 1] == '\r' || (*s)[*n - 1] == 0x1a)) (*n)--;
        {
            const char *q = *s;
            size_t      m = *n;

            trim(&q, &m);
            if (m) return 1;
        }
    }
}

typedef struct { int off, len; } word;

/* Blank-separated words, up to `max`; returns how many there are. */
static int split(const char *s, size_t n, word *w, int max)
{
    size_t i = 0;
    int    k = 0;

    for (;;) {
        size_t a;

        while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
        if (i == n) return k;
        for (a = i; i < n && s[i] != ' ' && s[i] != '\t'; i++) { }
        if (k < max) { w[k].off = (int)a; w[k].len = (int)(i - a); }
        k++;
    }
}

/* How the records are cut up.  See the top of the file. */
enum { BY_WIDTH, BY_WORD, NO_FIT };

typedef struct {
    int    how;
    int    skip;                  /* characters of type name before column 0 */
    int    length;                /* of the first record */
    size_t whole;                 /* a last record under this was cut short */
} layout;

static int all_parse(const rectype *t, const char *s, size_t n, int skip)
{
    int i;

    for (i = 0; i < t->ncol; i++) {
        const column *c = &t->col[i];
        size_t        at = (size_t)(c->off + skip), m = (size_t)c->width;
        const char   *p = s + at;

        if (at >= n) break;
        if (at + m > n) return 0;                /* ends inside a column */
        if (!is_number_kind(c->kind)) continue;
        trim(&p, &m);
        if (m && p[0] != '*' && !isfinite(number(p, m))) return 0;
    }
    return 1;
}

/* Measures the first records.  Returns 0 when there are none. */
static int measure(lines *l, defn *d, layout *y)
{
    const rectype *t = &d->t[d->data];
    const char    *s;
    size_t         n;
    int            cut, k, seen = 0;
    int            exact = 1, words = 1, shorter = 1;

    memset(y, 0, sizeof *y);
    y->how = NO_FIT;

    /* Whether a type that has a name writes it.  The standard says it must,
       and exporters that call the readings DATA do not. */
    d->prefix = 0;
    if (t->name[0]) {
        size_t m = strlen(t->name);

        lines_rewind(l);
        for (k = 0; k < SAMPLE && lines_next(l, &s, &n, &cut); k++)
            if (n >= m && memcmp(s, t->name, m) == 0) { d->prefix = 1; break; }
        if (d->prefix && !same_ci(t->col[0].name, "RT")) y->skip = (int)m;
    }

    lines_rewind(l);
    while (seen < SAMPLE && lines_next(l, &s, &n, &cut)) {
        size_t full = (size_t)(t->width + y->skip), last = n;

        if (type_of(d, s, n) != d->data) continue;
        /* One cut off by the end of the file is no evidence of the shape,
           unless it is all there is. */
        if (cut && seen) break;
        while (last && (s[last - 1] == ' ' || s[last - 1] == '\t')) last--;
        if (!seen++) { y->length = (int)last; y->whole = last; }
        if (last < y->whole) y->whole = last;
        if (last > full || n < full) exact = 0;
        if (split(s + GTY_MIN((size_t)y->skip, n),
                  n - GTY_MIN((size_t)y->skip, n), NULL, 0) != t->words)
            words = 0;
        if (last > full || !all_parse(t, s, n, y->skip)) shorter = 0;
    }
    if (!seen) return 0;
    if (exact) y->whole = (size_t)(t->width + y->skip);
    y->how = exact ? BY_WIDTH : words ? BY_WORD : shorter ? BY_WIDTH : NO_FIT;
    return 1;
}

/* The characters of one column of a record, or NULL past its end. */
static const char *cell(const column *c, const layout *y, const char *s,
                        size_t n, const word *w, int nw, size_t *len)
{
    size_t at;

    if (y->how == BY_WORD) {
        if (c->word < 0 || c->word >= nw) return NULL;
        *len = (size_t)w[c->word].len;
        return s + w[c->word].off;
    }
    at = (size_t)(c->off + y->skip);
    if (at >= n) return NULL;
    *len = GTY_MIN((size_t)c->width, n - at);
    return s + at;
}

static double value(const column *c, const layout *y, const char *s, size_t n,
                    const word *w, int nw)
{
    size_t      m;
    const char *p = cell(c, y, s, n, w, nw, &m);
    double      v;

    if (!p) return NAN;
    if (!is_number_kind(c->kind)) {
        /* A line called "L10010" or "10010.1A": its digits. */
        size_t k = 0;

        while (k < m && !isdigit((unsigned char)p[k])) k++;
        p += k;
        m -= k;
        for (k = 0; k < m && isdigit((unsigned char)p[k]); k++) { }
        m = k;
    }
    v = number(p, m);
    return c->has_null && v == c->null ? NAN : v;
}

/* ------------------------------------------------------------- opening */

int gty_gdf_looks_like(const uint8_t *m, size_t n)
{
    size_t i = 0;

    while (i < n && (m[i] == ' ' || m[i] == '\r' || m[i] == '\n')) i++;
    return n - i >= 5 && memcmp(m + i, "DEFN", 4) == 0 &&
           !isalpha(m[i + 4]);
}

static int dfn_for(char *dfn, size_t sz, const char *path, int *same)
{
    *same = with_ext(dfn, sz, path, ".dfn") && exists(dfn);
    return *same || only_one(dfn, sz, path, ".dfn");
}

int gty_gdf_is_data(const char *path, const uint8_t *m, size_t n)
{
    char   dfn[1024], why[256], *text;
    defn   d;
    lines  l;
    layout y;
    size_t i, len = 0;
    int    ok = 0, same;

    memset(&d, 0, sizeof d);
    if (strcmp(path, "-") == 0) return 0;
    for (i = 0; i < n; i++)
        if (m[i] < 0x20 && m[i] != '\n' && m[i] != '\r' && m[i] != '\t')
            return 0;
    if (!dfn_for(dfn, sizeof dfn, path, &same)) return 0;
    /* The same name and the right ending is the pair itself: if its halves
       disagree the answer is to say so, not to guess at the columns. */
    if (same && has_ext(path, ".dat")) return 1;

    /* Otherwise the records have to fit, since a spreadsheet's export may
       be sitting in the same directory. */
    text = slurp(dfn, DFN_MAX, &len);
    if (!text) return 0;
    if (gty_gdf_looks_like((const uint8_t *)text, len) &&
        defn_parse(&d, text, len, dfn, why, (int)sizeof why) == 0) {
        if (lines_open(&l, path) == 0) {
            ok = measure(&l, &d, &y) && y.how != NO_FIT;
            lines_close(&l);
        }
    }
    defn_free(&d);
    free(text);
    return ok;
}

/* The columns of letters: a station's name, the date a line was flown. */
#define MOST_WORDS 16
#define WORD_LEN   64
#define MOST_TOLD  500000         /* stations, or lines, with words kept */

typedef struct { int64_t feat; int col; char s[WORD_LEN]; } told;

typedef struct {
    int     col[MOST_WORDS], n;
    char    now[MOST_WORDS][WORD_LEN];
    int     same[MOST_WORDS];     /* all of this line has had one word */
    int64_t feat, ntold, cap;
    told   *t;
} letters;

/* The feature just finished: a word that every reading of it has is the
   feature's, and one that changes along it is not. */
static void letters_end(letters *w)
{
    int i;

    for (i = 0; i < w->n && w->ntold < MOST_TOLD; i++) {
        if (!w->same[i] || !w->now[i][0]) continue;
        if (w->ntold == w->cap) {
            w->cap = w->cap ? 2 * w->cap : 256;
            w->t = gty_xrealloc(w->t, (size_t)w->cap * sizeof *w->t);
        }
        w->t[w->ntold].feat = w->feat;
        w->t[w->ntold].col = w->col[i];
        memcpy(w->t[w->ntold++].s, w->now[i], WORD_LEN);
    }
    w->feat++;
}

static void letters_read(letters *w, const rectype *t, const layout *y,
                         const char *s, size_t n, const word *words, int nw,
                         int first)
{
    int i;

    for (i = 0; i < w->n; i++) {
        char        a[WORD_LEN];
        size_t      m = 0;
        const char *p = cell(&t->col[w->col[i]], y, s, n, words, nw, &m);

        if (!p) m = 0;
        else trim(&p, &m);
        gty_utf8_copy(a, sizeof a, p ? p : "", m);
        if (first) {
            memcpy(w->now[i], a, sizeof a);
            w->same[i] = 1;
        } else if (strcmp(a, w->now[i]) != 0) {
            w->same[i] = 0;
        }
    }
}

/* Channels, in the order they are kept when there are more than fit: every
   column that stands alone, then arrays from their first element.  A
   gamma-ray spectrum is 256 columns and would otherwise crowd out the
   potassium, uranium and thorium behind it. */
static int choose(const defn *d, int *pick, int *total)
{
    const rectype *t = &d->t[d->data];
    int            pass, i, n = 0;

    *total = 0;
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < t->ncol; i++) {
            const column *c = &t->col[i];

            if (!is_number_kind(c->kind) || i == d->x || i == d->y ||
                i == d->line || (c->repeat > 1) != pass) continue;
            ++*total;
            if (n < GTY_VEC_MAXFIELDS) pick[n++] = i;
        }
    return n;
}

/* The first channel worth looking at: a measurement, so a real rather than
   an integer, that varies and is not the clock. */
static int first_shown(const gty_vector *v, const rectype *t, const int *pick,
                       int nf)
{
    static const char *const CLOCK[] = { "fid", "time", "date", "utc", "lat",
                                         "lon", "east", "north", "bearing", 0 };
    int i, k;

    for (i = 0; i < nf; i++) {
        const column *c = &t->col[pick[i]];

        if (c->kind == 'I' || !(v->fmax[i] > v->fmin[i])) continue;
        for (k = 0; CLOCK[k]; k++)
            if (find_ci(c->name, strlen(c->name), CLOCK[k])) break;
        if (!CLOCK[k]) return i;
    }
    return 0;
}

/* Runs of one line number into features.  A line flown twice is two. */
static void group(gty_vector *v, const double *key)
{
    int64_t i, start = 0, n = 0, cap = 0;

    free(v->feat);
    v->feat = NULL;
    for (i = 1; i <= v->npts; i++) {
        if (i < v->npts && (key[i] == key[start] ||
                            (isnan(key[i]) && isnan(key[start])))) continue;
        if (n == cap) {
            cap = cap ? 2 * cap : 256;
            v->feat = gty_xrealloc(v->feat, (size_t)cap * sizeof *v->feat);
        }
        v->feat[n].first = start;
        v->feat[n].n = (int32_t)(i - start);
        v->feat[n].id = fabs(key[start]) < 2147483647.0
                        ? (int32_t)key[start] : -1;
        n++;
        start = i;
    }
    v->nfeat = n;
}

gty_raster *gty_gdf_open(const char *path, char *err, int errsz)
{
    char          dfn[1024], dat[1024], prj[1024];
    char         *text = NULL, *wkt = NULL;
    const char   *s;
    double       *key = NULL;
    word         *w = NULL;
    const rectype *t;
    gty_vector   *v = NULL;
    defn          d;
    lines         l;
    layout        y;
    size_t        n, len = 0;
    int64_t       rows = 0, k = 0;
    int           pick[GTY_VEC_MAXFIELDS], nf, total, i, cut, same, lost = 0;
    int           have_prj;
    letters       say;

    memset(&say, 0, sizeof say);
    memset(&d, 0, sizeof d);
    memset(&l, 0, sizeof l);

    if (strcmp(path, "-") == 0) {
        snprintf(err, (size_t)errsz,
                 "an ASEG-GDF2 definition on standard input, without the data "
                 "it defines -- open the .dat or the .dfn by name");
        return NULL;
    }
    {
        uint8_t   head[64];
        gty_file *f = gty_file_open_read(path);
        size_t    m = 0;

        if (f) {
            m = (size_t)GTY_MIN(gty_file_size(f), (int64_t)sizeof head);
            if (gty_file_pread(f, head, m, 0) != 0) m = 0;
            gty_file_close(f);
        }
        if (gty_gdf_looks_like(head, m)) {
            snprintf(dfn, sizeof dfn, "%s", path);
            if (!(with_ext(dat, sizeof dat, path, ".dat") && exists(dat)) &&
                !only_one(dat, sizeof dat, path, ".dat")) {
                snprintf(err, (size_t)errsz,
                         "%s: an ASEG-GDF2 definition, and its .dat is not "
                         "beside it -- this half says what the columns are "
                         "and holds no readings", path);
                return NULL;
            }
        } else {
            snprintf(dat, sizeof dat, "%s", path);
            if (!dfn_for(dfn, sizeof dfn, path, &same)) {
                snprintf(err, (size_t)errsz,
                         "%s: no .dfn beside it to say what its columns are",
                         path);
                return NULL;
            }
        }
    }

    text = slurp(dfn, DFN_MAX, &len);
    if (!text) {
        snprintf(err, (size_t)errsz, "%s: the definition could not be read",
                 dfn);
        return NULL;
    }
    if (defn_parse(&d, text, len, dfn, err, errsz) != 0) goto fail;
    t = &d.t[d.data];
    if (lines_open(&l, dat) != 0) {
        char why[160];
        gty_file_why(dat, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", dat, why);
        goto fail;
    }
    if (!measure(&l, &d, &y)) {
        snprintf(err, (size_t)errsz, "%s: no readings in it", dat);
        goto fail;
    }
    if (y.how == NO_FIT) {
        snprintf(err, (size_t)errsz,
                 "%s: its records are %d characters and %s defines %d in %d "
                 "columns, so where each column is cannot be told", dat,
                 y.length, gty_path_basename(dfn), t->width + y.skip,
                 t->words);
        goto fail;
    }

    lines_rewind(&l);
    while (lines_next(&l, &s, &n, &cut)) {
        if (type_of(&d, s, n) == d.data) rows++;
        else {
            note_projection(&d, s, n);
            remark(&d, s, n);
        }
    }
    nf = choose(&d, pick, &total);
    if (rows > INT32_MAX ||
        rows * (int64_t)(24 + 4 * GTY_MAX(nf, 1)) > HELD_MAX) {
        snprintf(err, (size_t)errsz,
                 "%s: %lld readings of %d channels is more than the %d MB "
                 "this holds -- cut it into blocks of lines, with awk or "
                 "grep, and keep the .dfn beside them", dat, (long long)rows,
                 nf, (int)(HELD_MAX >> 20));
        goto fail;
    }
    v = gty_vector_create(rows, 1, GTY_MAX(nf, 1));
    if (!v) {
        snprintf(err, (size_t)errsz, "%s: no readings in it", dat);
        goto fail;
    }
    key = gty_xmalloc((size_t)rows * sizeof *key);
    w = gty_xmalloc((size_t)t->words * sizeof *w);
    for (i = 0; i < t->ncol && say.n < MOST_WORDS; i++)
        if (!is_number_kind(t->col[i].kind) && t->col[i].kind != 'X' &&
            i != d.line && !same_ci(t->col[i].name, "RT"))
            say.col[say.n++] = i;

    lines_rewind(&l);
    while (k < rows && lines_next(&l, &s, &n, &cut)) {
        int nw = 0;

        if (type_of(&d, s, n) != d.data) continue;
        /* The last record of a file that stopped arriving.  Its last number
           may be the front of a longer one, so none of it is taken. */
        if (cut && n < y.whole && k > 0) { lost = 1; break; }
        if (y.how == BY_WORD) {
            size_t sk = GTY_MIN((size_t)y.skip, n);

            s += sk;
            n -= sk;
            nw = split(s, n, w, t->words);
            /* A damaged record has its words in the wrong columns. */
            if (nw != t->words) nw = 0;
        }
        v->x[k] = value(&t->col[d.x], &y, s, n, w, nw);
        v->y[k] = value(&t->col[d.y], &y, s, n, w, nw);
        if (!(fabs(v->x[k]) < FAR_AWAY) || !(fabs(v->y[k]) < FAR_AWAY))
            v->x[k] = v->y[k] = NAN;
        key[k] = d.line >= 0 ? value(&t->col[d.line], &y, s, n, w, nw) : 0.0;
        for (i = 0; i < nf; i++)
            v->val[(size_t)i * (size_t)rows + (size_t)k] =
                (float)value(&t->col[pick[i]], &y, s, n, w, nw);
        if (say.n) {
            /* The same change of line that group() will find. */
            int first = k == 0 || d.line < 0 ||
                        !(key[k] == key[k - 1] ||
                          (isnan(key[k]) && isnan(key[k - 1])));

            if (first && k) letters_end(&say);
            letters_read(&say, t, &y, s, n, w, nw, first);
        }
        k++;
    }
    if (say.n && k) letters_end(&say);
    if (l.bad) {
        snprintf(err, (size_t)errsz, "%s: could not be read to its end", dat);
        goto fail;
    }
    /* A record dropped at the end leaves its row with no position. */
    for (; k < rows; k++) {
        v->x[k] = v->y[k] = NAN;
        key[k] = k ? key[k - 1] : 0.0;
        for (i = 0; i < nf; i++)
            v->val[(size_t)i * (size_t)rows + (size_t)k] = (float)NAN;
    }

    for (i = 0; i < nf; i++) {
        const column *c = &t->col[pick[i]];

        if (c->repeat > 1)
            snprintf(v->name[i], GTY_VEC_NAMELEN, "%.24s[%d]", c->name,
                     c->elem);
        else
            snprintf(v->name[i], GTY_VEC_NAMELEN, "%s", c->name);
    }
    if (nf == 0) snprintf(v->name[0], GTY_VEC_NAMELEN, "position");

    if (d.line >= 0) group(v, key);
    else {
        v->feat[0].first = 0;
        v->feat[0].n = (int32_t)rows;
        v->feat[0].id = -1;
    }
    v->lines = d.line >= 0 && gty_runs_are_lines(v->x, v->y, key, rows);
    gty_vector_finish(v);
    v->field = first_shown(v, t, pick, nf);

    /* Stations with names are a feature each, or there would be nothing to
       say a name of.  Done after gty_vector_finish, which takes the spacing
       of the readings from their being in a row. */
    if (d.line < 0 && say.n) {
        free(v->feat);
        v->feat = gty_xmalloc((size_t)rows * sizeof *v->feat);
        v->nfeat = rows;
        for (k = 0; k < rows; k++) {
            v->feat[k].first = k;
            v->feat[k].n = 1;
            v->feat[k].id = -1;
        }
    }
    for (k = 0; k < say.ntold; k++)
        gty_vector_say(v, say.t[k].feat, t->col[say.t[k].col].name,
                       say.t[k].s);
    free(say.t);
    say.t = NULL;
    v->meta = d.meta;
    d.meta = NULL;
    {
        char names[900] = "", unit[32];

        for (i = 0; i < nf; i++) {
            note_unit(unit, sizeof unit, t->col[pick[i]].note);
            gty_meta_unit(&v->meta, i, unit);
        }
        for (i = 0; i < say.n; i++)
            gty_text_list(names, sizeof names, t->col[say.col[i]].name);
        gty_meta_add(&v->meta, "text fields", names);
        describe(t, &v->meta);
    }

    have_prj = find_prj(prj, sizeof prj, dat, dfn);
    if (have_prj) {
        wkt = slurp(prj, PRJ_MAX, &len);
    } else {
        (void)with_ext(prj, sizeof prj, dat, ".prj");
    }
    place(v, &d, wkt);

    /* The exceptions before the columns, because this is a line that gets
       cut at its end and they are the part that would be missed. */
    i = snprintf(v->detail, sizeof v->detail, "ASEG-GDF2, %lld readings",
                 (long long)(rows - lost));
    if (v->lines)
        i += snprintf(v->detail + i, sizeof v->detail - (size_t)i,
                      " on %lld line%s", (long long)v->nfeat,
                      v->nfeat == 1 ? "" : "s");
    if (lost)
        i += snprintf(v->detail + i, sizeof v->detail - (size_t)i,
                      ", truncated");
    if (y.how == BY_WORD)
        i += snprintf(v->detail + i, sizeof v->detail - (size_t)i,
                      ", .dfn widths wrong");
    if (total > nf)
        snprintf(v->detail + i, sizeof v->detail - (size_t)i,
                 ", %d of %d channels", nf, total);

    lines_close(&l);
    defn_free(&d);
    free(text);
    free(wkt);
    free(key);
    free(w);
    {
        gty_raster *r = gty_vector_as_raster(v, path, err, errsz);

        if (r) {
            gty_raster_beside(r, strcmp(path, dfn) == 0 ? dat : dfn);
            gty_raster_beside(r, prj);
        }
        return r;
    }

fail:
    free(say.t);
    gty_vector_free(v);
    lines_close(&l);
    defn_free(&d);
    free(text);
    free(key);
    free(w);
    return NULL;
}
