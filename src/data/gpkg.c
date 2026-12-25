/* gpkg.c -- GeoPackage feature layers.
 *
 * A GeoPackage is an SQLite database whose tables follow a convention: three
 * of them say which of the others are layers, which column holds the shape
 * and what system it is in.  Each shape is well-known binary behind a short
 * header.  data/sqlite.c walks the tables; this reads what is in them.
 *
 * Written from OGC 12-128r18, "GeoPackage Encoding Standard" 1.3 (1.1.1.2 the
 * spatial reference systems, 1.1.3 the contents, 2.1.3 the geometry blob,
 * 2.1.5 the geometry columns), and from OGC 06-103r4 for well-known binary.
 *
 * The rows are walked twice, once to count and once to fill, by the same
 * code: a gty_vector is allocated at its final size, and a count taken by
 * different rules from the ones that fill it is how an array gets overrun.
 */
#include "data/gpkg.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "data/sqlite.h"
#include "data/vecbuild.h"
#include "data/vector.h"
#include "geo/proj.h"
#include "platform/platform.h"
#include "util/util.h"

/* What the readings may cost once they are in memory.  A survey is held
   whole, so this is a limit on the layer rather than on the file. */
#define MAX_HELD (4LL * 1024 * 1024 * 1024)
#define MAX_NEST 32

int gty_gpkg_looks_like(const uint8_t *m, size_t n)
{
    return n >= 16 && memcmp(m, "SQLite format 3", 16) == 0;
}

size_t gty_gpkg_split(const char *path)
{
    gty_file *f = gty_file_open_read(path);
    size_t   i;

    if (f) { gty_file_close(f); return 0; }
    /* Every colon is tried, because a layer's name may have one in it as well
       as the drive's letter before it.  What settles it is a database being
       there. */
    for (i = 1; path[i]; i++) {
        char    name[1024];
        uint8_t m[16];
        int     ok;

        if (path[i] != ':' || i >= sizeof name) continue;
        memcpy(name, path, i);
        name[i] = 0;
        f = gty_file_open_read(name);
        if (!f) continue;
        ok = gty_file_pread(f, m, sizeof m, 0) == 0 &&
             gty_gpkg_looks_like(m, sizeof m);
        gty_file_close(f);
        if (ok) return i;
    }
    return 0;
}

/* ------------------------------------------------------ the shapes, as WKB */

typedef struct {
    gty_vector *v;               /* NULL while counting */
    int64_t    npts, nfeat;
    int32_t    id;
    int        paths, arcs;
} sink;

typedef struct {
    const uint8_t *p, *end;
    int            big;
    int            dims;
} wkb;

static uint32_t get32(wkb *w)
{
    const uint8_t *p = w->p;

    w->p += 4;
    return w->big ? ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
                    ((uint32_t)p[2] << 8) | p[3]
                  : ((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) |
                    ((uint32_t)p[1] << 8) | p[0];
}

static double get64(const wkb *w, const uint8_t *p)
{
    uint64_t u = 0;
    double   d;
    int      i;

    for (i = 0; i < 8; i++) u = (u << 8) | p[w->big ? i : 7 - i];
    memcpy(&d, &u, sizeof d);
    return d;
}

/* `n` positions as one feature.  Height and measure are stepped over. */
static int points(wkb *w, sink *s, uint32_t n)
{
    size_t   step = 8 * (size_t)w->dims;
    uint32_t i;

    if (n > (size_t)(w->end - w->p) / step || n > 0x7fffffffu) return -1;
    if (n == 0) return 0;
    if (s->v) {
        gty_vector *v = s->v;

        /* Only if the file changed between the two passes. */
        if (s->npts + n > v->npts || s->nfeat >= v->nfeat) return -1;
        for (i = 0; i < n; i++) {
            v->x[s->npts + i] = get64(w, w->p + step * i);
            v->y[s->npts + i] = get64(w, w->p + step * i + 8);
        }
        v->feat[s->nfeat].first = s->npts;
        v->feat[s->nfeat].n = (int32_t)n;
        v->feat[s->nfeat].id = s->id;
    }
    w->p += step * n;
    s->npts += n;
    s->nfeat++;
    return 0;
}

static int geometry(wkb *w, sink *s, int depth)
{
    enum { POINT = 1, LINE, POLYGON, MPOINT, MLINE, MPOLYGON, COLLECTION,
           CIRCULAR, COMPOUND, CURVEPOLYGON, MCURVE, MSURFACE, CURVE, SURFACE,
           POLYHEDRAL, TIN, TRIANGLE };
    uint32_t t, n, i;

    if (depth > MAX_NEST || w->end - w->p < 5) return -1;
    if (*w->p > 1) return -1;
    w->big = *w->p++ == 0;
    t = get32(w);

    /* Two ways of saying there is a height or a measure: ISO adds a thousand
       to the type for each combination, and the older one PostGIS and early
       writers use sets high bits.  The second may also carry a system. */
    w->dims = 2;
    if (t & 0x80000000u) w->dims++;
    if (t & 0x40000000u) w->dims++;
    if (t & 0x20000000u) {
        if (w->end - w->p < 4) return -1;
        w->p += 4;
    }
    t &= 0x1fffffffu;
    if (t >= 4000) return -1;
    if (t >= 1000) w->dims = t >= 3000 ? 4 : 3;
    t %= 1000;

    if (t == POINT) {
        /* An empty point has no count to be zero, so it is written as one
           that is not a number. */
        if (w->end - w->p < 8 * w->dims) return -1;
        if (!isfinite(get64(w, w->p)) || !isfinite(get64(w, w->p + 8))) {
            w->p += 8 * w->dims;
            return 0;
        }
        return points(w, s, 1);
    }

    if (w->end - w->p < 4) return -1;
    n = get32(w);
    switch (t) {
    case CIRCULAR:
        /* Joined through its own three points at a time rather than drawn
           round: every vertex is then one the file has. */
        if (n) s->arcs++;
        /* fall through */
    case LINE:
        if (n) s->paths = 1;
        return points(w, s, n);
    case POLYGON:
    case TRIANGLE:
        /* Rings are features of their own, as they are in a shapefile:
           joining the end of one to the start of the next would draw a line
           that is not in the file. */
        for (i = 0; i < n; i++) {
            uint32_t m;

            if (w->end - w->p < 4) return -1;
            m = get32(w);
            if (points(w, s, m) != 0) return -1;
            if (m) s->paths = 1;
        }
        return 0;
    case MPOINT: case MLINE: case MPOLYGON: case COLLECTION: case COMPOUND:
    case CURVEPOLYGON: case MCURVE: case MSURFACE: case POLYHEDRAL: case TIN:
        /* The count is not trusted for anything but stopping: each member
           costs at least five bytes, and running out is an error. */
        for (i = 0; i < n; i++)
            if (geometry(w, s, depth + 1) != 0) return -1;
        return 0;
    default:
        return -1;
    }
}

/* The header GeoPackage puts in front: "GP", a version, flags, the system's
   number, and a bounding box whose size the flags give. */
static int blob(const uint8_t *p, size_t n, sink *s)
{
    static const int ENVELOPE[8] = { 0, 32, 48, 48, 64, -1, -1, -1 };
    sink was = *s;
    wkb  w;
    int  flags, env;

    if (n < 8 || p[0] != 'G' || p[1] != 'P') return -1;
    flags = p[3];
    env = ENVELOPE[(flags >> 1) & 7];
    /* 0x20 is an extension's own encoding rather than WKB. */
    if (env < 0 || (flags & 0x20) || n < 8 + (size_t)env) return -1;
    if (flags & 0x10) return 0;                     /* says it is empty */
    memset(&w, 0, sizeof w);
    w.p = p + 8 + env;
    w.end = p + n;
    if (geometry(&w, s, 0) != 0) {
        *s = was;
        return -1;
    }
    return 0;
}

/* -------------------------------------------------------------- the layers */

typedef struct {
    char    name[128];
    char    shown[44];          /* the same, short enough for a message */
    int64_t srs;
    int     tiles;
} layer;

typedef struct {
    gty_sqlite *db;
    layer      *l;
    int         n, cap, nfeatures;

    /* One layer, once chosen. */
    gty_sqtable t;
    int         geom;
    int         field[GTY_VEC_MAXFIELDS], nf, nnumeric;
    sink        s;
    char        texts[900], over[900], blobs[300];   /* columns, by kind */
    int64_t     none, bad;       /* rows with no shape, and with a bad one */
    int64_t     hurt;            /* pages the walk had to pass over */
} gpkg;

static void text(const gty_sqvalue *v, char *out, size_t outsz)
{
    size_t n = v->type == GTY_SQ_TEXT ? v->n : 0;

    if (n >= outsz) n = outsz - 1;
    if (n) memcpy(out, v->p, n);
    out[n] = 0;
}

/* The columns a system table is asked for, wherever it keeps them. */
typedef struct { gpkg *g; int c[5]; char *out; size_t outsz;
                 const char *key; int64_t id; int found; gty_vector *v; } lookup;

static int find_columns(const gty_sqtable *t, lookup *q,
                        const char *const *names)
{
    int i;

    for (i = 0; names[i]; i++)
        if ((q->c[i] = gty_sqlite_column(t, names[i])) < 0) return -1;
    return 0;
}

static int contents_row(void *ctx, int64_t rowid, const gty_sqvalue *v)
{
    lookup *q = ctx;
    gpkg   *g = q->g;
    char    kind[32];
    layer  *l;
    int     tiles;

    (void)rowid;
    text(&v[q->c[1]], kind, sizeof kind);
    tiles = gty_sqlite_same(kind, "tiles") ||
            gty_sqlite_same(kind, "2d-gridded-coverage");
    if (!tiles && !gty_sqlite_same(kind, "features")) return 0;
    if (g->n == g->cap) {
        g->cap = g->cap ? g->cap * 2 : 8;
        g->l = gty_xrealloc(g->l, (size_t)g->cap * sizeof *g->l);
    }
    l = &g->l[g->n++];
    memset(l, 0, sizeof *l);
    text(&v[q->c[0]], l->name, sizeof l->name);
    gty_utf8_copy_str(l->shown, sizeof l->shown, l->name);
    l->tiles = tiles;
    if (!tiles) g->nfeatures++;
    return 0;
}

static int geometry_columns_row(void *ctx, int64_t rowid, const gty_sqvalue *v)
{
    lookup *q = ctx;
    char    name[128];

    (void)rowid;
    text(&v[q->c[0]], name, sizeof name);
    if (!gty_sqlite_same(name, q->key)) return 0;
    text(&v[q->c[1]], q->out, q->outsz);
    q->id = v[q->c[2]].type == GTY_SQ_INT ? v[q->c[2]].i : 0;
    q->found = 1;
    return 1;
}

/* gpkg_spatial_ref_sys: the code is what the projection layer looks up and
   the WKT is what places a reading, the same two things a .prj gives. */
static int srs_row(void *ctx, int64_t rowid, const gty_sqvalue *v)
{
    lookup     *q = ctx;
    gty_vector *vec = q->v;
    char        org[32], *wkt;
    const gty_sqvalue *def = &v[q->c[3]];
    int64_t     code = v[q->c[2]].type == GTY_SQ_INT ? v[q->c[2]].i : 0;

    (void)rowid;
    if (v[q->c[0]].type != GTY_SQ_INT || v[q->c[0]].i != q->id) return 0;
    text(&v[q->c[1]], org, sizeof org);
    if (code > 0 && gty_sqlite_same(org, "EPSG"))
        snprintf(vec->crs, sizeof vec->crs, "EPSG:%lld", (long long)code);
    else if (v[q->c[4]].type == GTY_SQ_TEXT)
        gty_utf8_copy(vec->crs, sizeof vec->crs, (const char *)v[q->c[4]].p,
                      v[q->c[4]].n);
    if (def->type == GTY_SQ_TEXT) {
        wkt = gty_xmalloc(def->n + 1);
        memcpy(wkt, def->p, def->n);
        wkt[def->n] = 0;
        if (gty_proj_from_wkt(&vec->proj, wkt) == 0) vec->has_proj = 1;
        free(wkt);
    }
    return 1;
}

static void read_srs(gpkg *g, int64_t id, gty_vector *v)
{
    static const char *const C[] = { "srs_id", "organization",
                                     "organization_coordsys_id",
                                     "definition", "srs_name", NULL };
    gty_sqtable t;
    lookup      q = { 0 };

    /* 0 and -1 are the standard's own "undefined", geographic and not.  They
       have a row, whose name is not the name of a system. */
    if (id == 0 || id == -1) return;
    if (gty_sqlite_table(g->db, "gpkg_spatial_ref_sys", &t) != 0) return;
    q.g = g;
    q.id = id;
    q.v = v;
    if (find_columns(&t, &q, C) == 0) gty_sqlite_scan(g->db, &t, srs_row, &q);
    gty_sqlite_table_free(&t);
}

static int is_number(const char *type)
{
    static const char *const T[] = {
        "BOOLEAN", "TINYINT", "SMALLINT", "MEDIUMINT", "INT", "INTEGER",
        "FLOAT", "DOUBLE", "REAL",
        /* Not in the standard's list, and written anyway by hand and by
           programs that think in another database's types. */
        "BIGINT", "NUMERIC", "DECIMAL", NULL };
    int i;

    for (i = 0; T[i]; i++) if (strcmp(type, T[i]) == 0) return 1;
    return 0;
}

/* Finds the layer's table, its shape column and its numbers.  Returns 0, or
   -1 with a reason that begins with the layer's name. */
static int choose(gpkg *g, layer *l, char *why, int whysz)
{
    static const char *const C[] = { "table_name", "column_name", "srs_id",
                                     NULL };
    char        column[128] = { 0 };
    gty_sqtable t;
    lookup      q = { 0 };
    int         i;

    gty_sqlite_table_free(&g->t);
    g->nf = g->nnumeric = 0;
    if (gty_sqlite_table(g->db, "gpkg_geometry_columns", &t) == 0) {
        q.key = l->name;
        q.out = column;
        q.outsz = sizeof column;
        if (find_columns(&t, &q, C) == 0)
            gty_sqlite_scan(g->db, &t, geometry_columns_row, &q);
        gty_sqlite_table_free(&t);
    }
    if (!q.found) {
        snprintf(why, (size_t)whysz, "%s has no row in "
                 "gpkg_geometry_columns, so which column is its shape is "
                 "not known", l->shown);
        return -1;
    }
    l->srs = q.id;
    if (gty_sqlite_table(g->db, l->name, &g->t) != 0) {
        snprintf(why, (size_t)whysz, "the table %s is missing or damaged",
                 l->shown);
        return -1;
    }
    if (g->t.root < 1 || g->t.without_rowid) {
        snprintf(why, (size_t)whysz, "%s is %s rather than a plain table "
                 "-- ogr2ogr out.gpkg FILE %s makes it one", l->shown,
                 g->t.without_rowid ? "a table without rowids" : "a view",
                 l->name);
        return -1;
    }
    g->geom = gty_sqlite_column(&g->t, column);
    if (g->geom < 0) {
        snprintf(why, (size_t)whysz, "%s has no column %.40s, which is "
                 "where its shapes should be", l->shown, column);
        return -1;
    }
    for (i = 0; i < g->t.ncol; i++) {
        const gty_sqcolumn *c = &g->t.col[i];

        if (i == g->geom || c->rowid || !c->stored || !is_number(c->type))
            continue;
        g->nnumeric++;
        if (g->nf < GTY_VEC_MAXFIELDS) g->field[g->nf++] = i;
    }
    /* Nothing to color by but the key, which at least answers which feature
       is under the cursor. */
    if (!g->nf)
        for (i = 0; i < g->t.ncol; i++)
            if (g->t.col[i].rowid) { g->field[g->nf++] = i; break; }
    return 0;
}

/* The columns of a row that are no channel: words and dates, and the numbers
   there was no room for.  By what is in the row and not by what the column was
   declared as, because SQLite lets a column of numbers hold a word. */
static void say_row(gpkg *g, const gty_sqvalue *v, int64_t from)
{
    int     i, f, pass;
    int64_t k;

    for (pass = 0; pass < 2; pass++)
        for (i = f = 0; i < g->t.ncol; i++) {
            const gty_sqcolumn *c = &g->t.col[i];
            const gty_sqvalue  *a = &v[i];
            char                s[300], key[64];
            int                 channel = f < g->nf && g->field[f] == i;

            if (channel) f++;
            if (i == g->geom || !c->stored || a->type == GTY_SQ_NULL ||
                gty_text_is_name(c->name) != !pass) continue;
            if (a->type == GTY_SQ_BLOB) {
                gty_text_list(g->blobs, sizeof g->blobs, c->name);
                continue;
            }
            if (a->type == GTY_SQ_TEXT) {
                gty_text_list(g->texts, sizeof g->texts, c->name);
                gty_text_clean(s, sizeof s, (const char *)a->p,
                               GTY_MIN(a->n, 4000));
            } else {
                if (channel || c->rowid) continue;
                if (is_number(c->type))
                    gty_text_list(g->over, sizeof g->over, c->name);
                snprintf(s, sizeof s, "%.15g", a->d);
            }
            gty_utf8_copy_str(key, sizeof key, c->name);
            for (k = from; k < g->s.nfeat; k++)
                gty_vector_say(g->s.v, k, key, s);
        }
}

static int feature_row(void *ctx, int64_t rowid, const gty_sqvalue *v)
{
    gpkg              *g = ctx;
    const gty_sqvalue *b = &v[g->geom];
    int64_t            start = g->s.npts, feat = g->s.nfeat, k;
    int                i;

    g->s.id = rowid >= 0 && rowid <= 0x7fffffff ? (int32_t)rowid : -1;
    if (b->type == GTY_SQ_NULL) { g->none++; return 0; }
    if (b->type != GTY_SQ_BLOB || blob(b->p, b->n, &g->s) != 0) {
        g->bad++;
        return 0;
    }
    if (g->s.npts == start) g->none++;
    if (!g->s.v) return 0;

    /* A row's values belong to every point of its shape. */
    for (i = 0; i < g->nf; i++) {
        const gty_sqvalue *c = &v[g->field[i]];
        float *to = g->s.v->val + (size_t)i * (size_t)g->s.v->npts;
        float  f = c->type == GTY_SQ_INT || c->type == GTY_SQ_REAL
                 ? (float)c->d : (float)NAN;

        for (k = start; k < g->s.npts; k++) to[k] = f;
    }
    if (g->s.nfeat > feat) say_row(g, v, feat);
    return 0;
}

static int pass(gpkg *g, gty_vector *v)
{
    memset(&g->s, 0, sizeof g->s);
    g->s.v = v;
    g->none = g->bad = 0;
    if (gty_sqlite_scan(g->db, &g->t, feature_row, g) != 0) return -1;
    g->hurt = gty_sqlite_damaged(g->db);
    return 0;
}

/* Adds to a line only what fits whole, so a list is cut between names. */
static int add(char *out, size_t outsz, const char *s)
{
    size_t at = strlen(out), n = strlen(s);

    if (at + n >= outsz) return -1;
    memcpy(out + at, s, n + 1);
    return 0;
}

/* "a, b, c +2", leaving out `but`. */
static void name_layers(const gpkg *g, int but, char *out, size_t outsz)
{
    int  i, left = g->n - (but >= 0 ? 1 : 0), any = 0;
    char one[160], more[24];

    for (i = 0; i < g->n; i++) {
        char nm[128];

        if (i == but) continue;
        gty_utf8_copy_str(nm, sizeof nm, g->l[i].name);
        snprintf(one, sizeof one, "%s%s", any ? ", " : "", nm);
        if (add(out, outsz > 8 ? outsz - 8 : 0, one) != 0) break;
        any = 1;
        left--;
    }
    if (left > 0) {
        snprintf(more, sizeof more, "%s+%d", any ? " " : "", left);
        add(out, outsz, more);
    }
}

static void describe(const gpkg *g, int which, const gty_vector *v,
                     const char *file, char *out, size_t outsz)
{
    char     part[64], side[1100];
    uint8_t  m[8];
    gty_file *f;

    snprintf(out, outsz, "GeoPackage, %lld point%s in %lld %s%s, %d field%s",
             (long long)v->npts, v->npts == 1 ? "" : "s", (long long)v->nfeat,
             v->lines ? "line" : "shape", v->nfeat == 1 ? "" : "s", v->nfields,
             v->nfields == 1 ? "" : "s");
    if (g->nnumeric > g->nf) {
        snprintf(part, sizeof part, " of %d", g->nnumeric);
        add(out, outsz, part);
    }
    /* In the order they matter, since the end is what gets left out. */
    if (gty_sqlite_missing(g->db)) add(out, outsz, " -- truncated");
    if (g->hurt) {
        snprintf(part, sizeof part, " -- %lld damaged pages",
                 (long long)g->hurt);
        add(out, outsz, part);
    }
    if (g->bad) {
        snprintf(part, sizeof part, ", %lld shapes unreadable",
                 (long long)g->bad);
        add(out, outsz, part);
    }
    /* A rollback journal with its header on is a write that has not ended:
       the pages it covers may be half new.  SQLite would undo it first,
       which is writing, so it is said instead. */
    snprintf(side, sizeof side, "%s-journal", file);
    f = strcmp(file, "-") == 0 ? NULL : gty_file_open_read(side);
    if (f) {
        if (gty_file_pread(f, m, 8, 0) == 0 &&
            memcmp(m, "\xd9\xd5\x05\xf9\x20\xa1\x63\xd7", 8) == 0)
            add(out, outsz, ", mid-write");
        gty_file_close(f);
    }
    if (gty_sqlite_wal_pages(g->db)) {
        snprintf(part, sizeof part, ", %lld pages from -wal",
                 (long long)gty_sqlite_wal_pages(g->db));
        add(out, outsz, part);
    }
    if (g->s.arcs) {
        snprintf(part, sizeof part, ", %d arcs as chords", g->s.arcs);
        add(out, outsz, part);
    }
    if (g->none) {
        snprintf(part, sizeof part, ", %lld empty", (long long)g->none);
        add(out, outsz, part);
    }
    if (g->n > 1 && add(out, outsz, "; also ") == 0)
        name_layers(g, which, out, outsz);
}

/* ------------------------------------------------ what it says of itself */

/* gpkg_metadata is a table of documents and gpkg_metadata_reference says what
   each is about, so the ones about another layer can be left to it. */
#define MOST_DOCS 64
#define DOC_BYTES (256u * 1024u)   /* of all of them, and QGIS writes 5 kB */

typedef struct {
    gpkg       *g;
    const char *layer;
    gty_meta  **m;
    int         c[6];
    int64_t     doc[MOST_DOCS];
    int8_t      ours[MOST_DOCS];
    int         ndoc;
    size_t      left;
} telling;

static int optional(const gty_sqtable *t, telling *q, const char *const *names)
{
    int i;

    for (i = 0; names[i]; i++) q->c[i] = gty_sqlite_column(t, names[i]);
    return q->c[0] < 0 ? -1 : 0;
}

/* One table of these, when the file has it: every one of them is optional and
   so is most of what is in them. */
static void ask(gpkg *g, telling *q, const char *table,
                const char *const *columns, gty_sqrow fn)
{
    gty_sqtable t;

    if (gty_sqlite_table(g->db, table, &t) != 0) return;
    if (optional(&t, q, columns) == 0) gty_sqlite_scan(g->db, &t, fn, q);
    gty_sqlite_table_free(&t);
}

static void tell(telling *q, const char *key, const gty_sqvalue *v, int c)
{
    if (c >= 0 && v[c].type == GTY_SQ_TEXT)
        gty_meta_addn(q->m, key, (const char *)v[c].p, GTY_MIN(v[c].n, 8000));
}

static int tell_contents(void *ctx, int64_t rowid, const gty_sqvalue *v)
{
    telling *q = ctx;
    char     name[128], kind[32], more[200], line[400];

    (void)rowid;
    text(&v[q->c[0]], name, sizeof name);
    if (gty_sqlite_same(name, q->layer)) {
        char id[128] = "";

        if (q->c[1] >= 0) text(&v[q->c[1]], id, sizeof id);
        if (strcmp(id, name) != 0) tell(q, "identifier", v, q->c[1]);
        tell(q, "description", v, q->c[2]);
        tell(q, "last_change", v, q->c[3]);
        return 0;
    }
    kind[0] = more[0] = 0;
    if (q->c[4] >= 0) text(&v[q->c[4]], kind, sizeof kind);
    if (q->c[2] >= 0) text(&v[q->c[2]], more, sizeof more);
    snprintf(line, sizeof line, "%s (%s)%s%s", name, kind, more[0] ? ": " : "",
             more);
    gty_meta_add(q->m, "also in the file", line);
    return 0;
}

static int tell_reference(void *ctx, int64_t rowid, const gty_sqvalue *v)
{
    telling *q = ctx;
    char     table[128] = "";
    int      i;

    (void)rowid;
    if (v[q->c[0]].type != GTY_SQ_INT) return 0;
    if (q->c[1] >= 0) text(&v[q->c[1]], table, sizeof table);
    for (i = 0; i < q->ndoc; i++) if (q->doc[i] == v[q->c[0]].i) break;
    if (i == MOST_DOCS) return 1;
    if (i == q->ndoc) { q->doc[q->ndoc++] = v[q->c[0]].i; q->ours[i] = 0; }
    if (!table[0] || gty_sqlite_same(table, q->layer)) q->ours[i] = 1;
    return 0;
}

static int tell_document(void *ctx, int64_t rowid, const gty_sqvalue *v)
{
    telling           *q = ctx;
    const gty_sqvalue *a = &v[q->c[0]];
    int64_t            id = rowid;
    size_t             i, n = a->n;

    if (q->c[1] >= 0 && v[q->c[1]].type == GTY_SQ_INT) id = v[q->c[1]].i;
    for (i = 0; i < (size_t)q->ndoc; i++)
        if (q->doc[i] == id && !q->ours[i]) return 0;
    if (a->type != GTY_SQ_TEXT || n > q->left) return 0;
    q->left -= n;
    for (i = 0; i < n && (a->p[i] <= ' ' || a->p[i] >= 0x80); i++) { }
    if (i < n && a->p[i] == '<') gty_meta_xml(q->m, (const char *)a->p, n);
    else gty_meta_addn(q->m, "metadata", (const char *)a->p, n);
    return 0;
}

/* gpkg_data_columns: what a column is called in full, and what it holds. */
static int tell_column(void *ctx, int64_t rowid, const gty_sqvalue *v)
{
    static const char *const WHAT[] = { "name", "title", "description" };
    telling *q = ctx;
    char     name[128], column[128], key[200], s[300], was[300];
    int      i, f;

    (void)rowid;
    if (q->c[1] < 0) return 0;
    text(&v[q->c[0]], name, sizeof name);
    if (!gty_sqlite_same(name, q->layer)) return 0;
    text(&v[q->c[1]], column, sizeof column);
    snprintf(was, sizeof was, "%s", column);
    for (i = 0; i < 3; i++) {
        char unit[32];

        if (q->c[2 + i] < 0) continue;
        text(&v[q->c[2 + i]], s, sizeof s);
        /* Most programs write one of the three and copy it to the others. */
        if (!s[0] || strcmp(s, column) == 0 || strcmp(s, was) == 0) continue;
        memcpy(was, s, sizeof was);
        snprintf(key, sizeof key, "%s/%s", column, WHAT[i]);
        gty_meta_add(q->m, key, s);
        if (!gty_text_unit(s, strlen(s), unit, sizeof unit)) continue;
        for (f = 0; f < q->g->nf; f++)
            if (gty_sqlite_same(q->g->t.col[q->g->field[f]].name, column))
                gty_meta_unit(q->m, f, unit);
    }
    return 0;
}

static int tell_geometry(void *ctx, int64_t rowid, const gty_sqvalue *v)
{
    telling *q = ctx;
    char     name[128], kind[32];
    int      i, z[2] = { 0, 0 };

    (void)rowid;
    text(&v[q->c[0]], name, sizeof name);
    if (!gty_sqlite_same(name, q->layer) || q->c[1] < 0) return 0;
    text(&v[q->c[1]], kind, sizeof kind);
    /* 1 is mandatory and 2 is optional, so only 1 says there are any. */
    for (i = 0; i < 2; i++)
        z[i] = q->c[2 + i] >= 0 && v[q->c[2 + i]].type == GTY_SQ_INT &&
               v[q->c[2 + i]].i == 1;
    gty_meta_addf(q->m, "geometry_type_name", "%s%s%s", kind,
                  z[0] ? ", with heights that are not drawn" : "",
                  z[1] ? ", with measures that are not drawn" : "");
    return 1;
}

static void tell_all(gpkg *g, const layer *l, gty_vector *v)
{
    static const char *const CONTENTS[] = { "table_name", "identifier",
        "description", "last_change", "data_type", NULL };
    static const char *const REFERENCE[] = { "md_file_id", "table_name", NULL };
    static const char *const DOCUMENT[] = { "metadata", "id", NULL };
    static const char *const COLUMNS[] = { "table_name", "column_name", "name",
        "title", "description", NULL };
    static const char *const GEOMETRY[] = { "table_name",
        "geometry_type_name", "z", "m", NULL };
    telling q;
    int     i;

    memset(&q, 0, sizeof q);
    q.g = g;
    q.layer = l->name;
    q.m = &v->meta;
    q.left = DOC_BYTES;
    ask(g, &q, "gpkg_contents", CONTENTS, tell_contents);
    ask(g, &q, "gpkg_geometry_columns", GEOMETRY, tell_geometry);
    if (l->srs == 0 || l->srs == -1)
        gty_meta_add(q.m, "srs", l->srs ? "undefined, and not geographic"
                                        : "undefined, and geographic");
    for (i = 0; i < g->nf; i++) {
        const char *name = g->t.col[g->field[i]].name;
        char        unit[32];

        if (gty_text_unit(name, strlen(name), unit, sizeof unit))
            gty_meta_unit(q.m, i, unit);
    }
    gty_meta_add(q.m, "text fields", g->texts);
    gty_meta_add(q.m, "numbers past the first 48 fields", g->over);
    gty_meta_add(q.m, "binary fields, not read", g->blobs);
    ask(g, &q, "gpkg_data_columns", COLUMNS, tell_column);
    ask(g, &q, "gpkg_metadata_reference", REFERENCE, tell_reference);
    ask(g, &q, "gpkg_metadata", DOCUMENT, tell_document);
}

/* A database that is not a GeoPackage, or one with nothing but pictures. */
static void refuse_other(gpkg *g, const char *file, char *why, int whysz)
{
    static const char *const ASK[] = { "tiles", "metadata",
                                       "geometry_columns" };
    int         has[3], i;
    gty_sqtable t;

    for (i = 0; i < 3; i++) {
        has[i] = gty_sqlite_table(g->db, ASK[i], &t) == 0;
        gty_sqlite_table_free(&t);
    }
    if (has[0] && has[1])
        snprintf(why, (size_t)whysz, "MBTiles, a pyramid of pictures -- "
                 "gdal_translate -of GTiff %s out.tif converts it", file);
    else if (has[2])
        snprintf(why, (size_t)whysz, "an SQLite database with shapes in it "
                 "but not a GeoPackage -- ogr2ogr -f GPKG out.gpkg %s "
                 "converts it", file);
    else if (gty_sqlite_missing(g->db))
        snprintf(why, (size_t)whysz, "an SQLite database cut short -- its "
                 "last %lld pages are not here, and what it holds was "
                 "described in them", (long long)gty_sqlite_missing(g->db));
    else
        snprintf(why, (size_t)whysz, "an SQLite database that is not a "
                 "GeoPackage -- it has no gpkg_contents table%s",
                 gty_sqlite_damaged(g->db) ? ", or that part is damaged" : "");
}

static void refuse_tiles(const layer *l, const char *file, char *why, int whysz)
{
    snprintf(why, (size_t)whysz, "%s is raster tiles, which this does not "
             "read -- gdal_translate -of GTiff GPKG:%s:%s out.tif converts "
             "it", l->shown, file, l->name);
}

static int find_layers(gpkg *g, const char *file, char *why, int whysz)
{
    static const char *const C[] = { "table_name", "data_type", NULL };
    gty_sqtable t;
    lookup      q = { 0 };

    if (gty_sqlite_table(g->db, "gpkg_contents", &t) != 0) {
        refuse_other(g, file, why, whysz);
        return -1;
    }
    q.g = g;
    if (find_columns(&t, &q, C) != 0 ||
        gty_sqlite_scan(g->db, &t, contents_row, &q) != 0) {
        snprintf(why, (size_t)whysz, "a GeoPackage whose gpkg_contents "
                 "cannot be read, so what it holds is not known");
        gty_sqlite_table_free(&t);
        return -1;
    }
    gty_sqlite_table_free(&t);
    if (!g->n)
        snprintf(why, (size_t)whysz, "a GeoPackage with no layers in it");
    else if (!g->nfeatures)
        refuse_tiles(&g->l[0], file, why, whysz);
    return g->nfeatures ? 0 : -1;
}

/* The layer to show and its points counted: the one asked for, or the first
   with anything in it.  A program that writes an empty layer beside a full
   one is common enough -- a template, a digitizing scratch -- that the first
   of all is often a refusal. */
static int pick(gpkg *g, const char *want, const char *file,
                char *why, int whysz)
{
    int i, found = 0;

    snprintf(why, (size_t)whysz, "a GeoPackage with no shapes in it");
    for (i = 0; i < g->n; i++) {
        layer *l = &g->l[i];

        if (want ? !gty_sqlite_same(want, l->name) : l->tiles) continue;
        found = 1;
        if (l->tiles) {
            refuse_tiles(l, file, why, whysz);
            continue;
        }
        if (choose(g, l, why, whysz) != 0) continue;
        if (pass(g, NULL) != 0) {
            snprintf(why, (size_t)whysz, "the table %s is damaged from "
                     "its first page", l->shown);
            continue;
        }
        if (g->s.npts > 0) return i;
        if (g->hurt)
            snprintf(why, (size_t)whysz, "the rows of %s are damaged or "
                     "missing%s", l->shown, gty_sqlite_missing(g->db)
                     ? ", in a file that is cut short" : "");
        else if (g->bad)
            snprintf(why, (size_t)whysz, "not one of the %lld shapes in "
                     "%s could be read", (long long)g->bad, l->shown);
        else if (want)
            snprintf(why, (size_t)whysz, "the layer %s is empty", l->shown);
    }
    if (!found) {
        char list[150] = { 0 };

        name_layers(g, -1, list, sizeof list);
        snprintf(why, (size_t)whysz, "no layer called \"%.40s\" -- it has %s",
                 want ? want : "", list);
    }
    return -1;
}

gty_raster *gty_gpkg_open(const char *path, char *err, int errsz)
{
    char        file[1024], side[1100], why[400] = { 0 };
    const char *want = NULL;
    size_t      cut = gty_gpkg_split(path);
    gpkg        g;
    gty_vector *v = NULL;
    gty_raster *r = NULL;
    int         which, i, nf;
    int64_t     npts, held;

    memset(&g, 0, sizeof g);
    snprintf(file, sizeof file, "%s", path);
    if (cut) {
        file[cut] = 0;
        want = path + cut + 1;
    }

    g.db = gty_sqlite_open(file, why, sizeof why);
    if (!g.db) goto done;
    if (find_layers(&g, file, why, sizeof why) != 0) goto done;
    which = pick(&g, want, file, why, sizeof why);
    if (which < 0) goto done;

    npts = g.s.npts;
    nf = g.nf ? g.nf : 1;
    held = npts * (16 + 4 * (int64_t)nf) + g.s.nfeat * (int64_t)sizeof *v->feat;
    if (held > MAX_HELD) {
        snprintf(why, sizeof why, "%lld points with %d fields each would take "
                 "%lld MB -- ogr2ogr -select or -spat cuts it down",
                 (long long)npts, nf, (long long)(held >> 20));
        goto done;
    }
    v = gty_vector_create(npts, g.s.nfeat, nf);
    if (!v || pass(&g, v) != 0 || g.s.npts != npts || g.s.nfeat != v->nfeat) {
        /* The two passes read the same pages by the same code, so the file is
           not the one that was counted. */
        snprintf(why, sizeof why, "changed while it was being read -- "
                 "open it again");
        gty_vector_free(v);
        v = NULL;
        goto done;
    }
    v->lines = g.s.paths;
    for (i = 0; i < g.nf; i++)
        gty_utf8_copy_str(v->name[i], GTY_VEC_NAMELEN,
                          g.t.col[g.field[i]].name);
    if (!g.nf) snprintf(v->name[0], GTY_VEC_NAMELEN, "position");
    read_srs(&g, g.l[which].srs, v);
    gty_vector_finish(v);
    describe(&g, which, v, file, v->detail, sizeof v->detail);
    tell_all(&g, &g.l[which], v);

    r = gty_vector_as_raster(v, path, err, errsz);
    if (r) {
        r->path_len = cut;
        /* Which layer, wherever there was a choice, so that the status line
           says it whether or not anybody made one. */
        if (cut || g.nfeatures > 1) {
            char nm[256];

            snprintf(nm, sizeof nm, "%.120s:%s", gty_path_basename(file),
                     g.l[which].name);
            gty_utf8_copy_str(r->name, sizeof r->name, nm);
        }
        snprintf(side, sizeof side, "%s-wal", file);
        gty_raster_beside(r, side);
        snprintf(side, sizeof side, "%s-journal", file);
        gty_raster_beside(r, side);
    }

done:
    if (why[0] && !r && !v) snprintf(err, (size_t)errsz, "%s: %s", path, why);
    gty_sqlite_table_free(&g.t);
    free(g.l);
    gty_sqlite_close(g.db);
    return r;
}
