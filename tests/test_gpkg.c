/* test_gpkg.c -- GeoPackage layers, and the SQLite pages they are kept in.
 *
 * The fixtures are written here, by the small writer below: pages of 512
 * bytes, so that a table of a few hundred rows is already a tree and a line
 * of forty points already overflows.  A writer and a reader by one hand can
 * agree about a mistake, so a file of this writer's was put through SQLite's
 * own integrity check, and the reader was compared point by point with files
 * from ogr2ogr and from Python's sqlite3; docs/FORMATS.md has the counts.
 */
#include "test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/app.h"
#include "data/gpkg.h"
#include "data/raster.h"
#include "data/sqlite.h"
#include "data/vector.h"
#include "platform/platform.h"
#include "util/util.h"

#define GFILE "gty_test.gpkg"
#define PS    512
#define NPAGE 600

/* ------------------------------------------------------------ the writer */

static uint8_t g_db[NPAGE * PS];
static int     g_pages;

typedef struct { uint8_t b[16384]; int n; } bytes;

static void put(bytes *o, const void *p, int n)
{
    if (o->n + n > (int)sizeof o->b) n = 0;
    memcpy(o->b + o->n, p, (size_t)n);
    o->n += n;
}

static void put8(bytes *o, int v) { uint8_t b = (uint8_t)v; put(o, &b, 1); }

static void put_be(bytes *o, uint64_t v, int n)
{
    while (n--) put8(o, (int)((v >> (8 * n)) & 0xff));
}

static void put_varint(bytes *o, uint64_t v)
{
    int shift = 49;

    if (v >> 56) {                      /* nine bytes: eight bits in the last */
        for (; shift >= 0; shift -= 7)
            put8(o, (int)((v >> (shift + 8)) & 0x7f) | 0x80);
        put8(o, (int)(v & 0xff));
        return;
    }
    while (shift > 0 && !(v >> shift)) shift -= 7;
    for (; shift > 0; shift -= 7) put8(o, (int)((v >> shift) & 0x7f) | 0x80);
    put8(o, (int)(v & 0x7f));
}

/* A value at a time: the serial types and the bodies, joined at the end. */
typedef struct { bytes types, body; } record;

static void r_null(record *r) { put_varint(&r->types, 0); }

static void r_int(record *r, int64_t v)
{
    put_varint(&r->types, 6);
    put_be(&r->body, (uint64_t)v, 8);
}

static void r_small(record *r, int serial, int64_t v, int n)
{
    put_varint(&r->types, (uint64_t)serial);
    put_be(&r->body, (uint64_t)v, n);
}

static void r_real(record *r, double d)
{
    uint64_t u;

    memcpy(&u, &d, 8);
    put_varint(&r->types, 7);
    put_be(&r->body, u, 8);
}

static void r_text(record *r, const char *s)
{
    int n = (int)strlen(s);

    put_varint(&r->types, (uint64_t)n * 2 + 13);
    put(&r->body, s, n);
}

static void r_blob(record *r, const bytes *b)
{
    put_varint(&r->types, (uint64_t)b->n * 2 + 12);
    put(&r->body, b->b, b->n);
}

/* A table being written: its leaves so far, and the page being filled. */
typedef struct {
    int     root, leaf, ncell, top;
    int     child[NPAGE];
    int64_t last[NPAGE];
    int     nchild;
    int64_t rowid;
} table;

static uint8_t *page_at(int pg) { return g_db + (size_t)(pg - 1) * PS; }

static int new_page(void)
{
    if (g_pages >= NPAGE) return NPAGE;
    memset(page_at(++g_pages), 0, PS);
    return g_pages;
}

static void w16(uint8_t *p, int v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void w32(uint8_t *p, uint32_t v) { w16(p, (int)(v >> 16)); w16(p + 2, (int)(v & 0xffff)); }

static void leaf_start(table *t)
{
    /* A table begins as its root, and page 1 is written over a child: SQLite
       takes an interior page of no cells there and nowhere else. */
    t->leaf = t->nchild == 0 && t->root != 1 ? t->root : new_page();
    t->ncell = 0;
    t->top = PS;
}

static void leaf_end(table *t)
{
    uint8_t *p;

    if (t->leaf == t->root) {
        t->leaf = new_page();
        memcpy(page_at(t->leaf), page_at(t->root), PS);
        memset(page_at(t->root), 0, PS);
    }
    p = page_at(t->leaf);
    p[0] = 0x0d;
    w16(p + 3, t->ncell);
    w16(p + 5, t->top);
    t->child[t->nchild] = t->leaf;
    t->last[t->nchild++] = t->rowid;
}

static void t_start(table *t, int root)
{
    memset(t, 0, sizeof *t);
    t->root = root;
    leaf_start(t);
}

static void t_row(table *t, int64_t rowid, const record *r)
{
    static bytes pay, cell;
    int X = PS - 35, local, next = 0;

    pay.n = cell.n = 0;
    put_varint(&pay, (uint64_t)r->types.n + 1);     /* short headers only */
    put(&pay, r->types.b, r->types.n);
    put(&pay, r->body.b, r->body.n);

    local = pay.n;
    if (pay.n > X) {
        int M = (PS - 12) * 32 / 255 - 23;

        local = M + (pay.n - M) % (PS - 4);
        if (local > X) local = M;
    }
    put_varint(&cell, (uint64_t)pay.n);
    put_varint(&cell, (uint64_t)rowid);
    put(&cell, pay.b, local);
    if (local < pay.n) {
        int at = local, prev = 0;

        while (at < pay.n) {
            int pg = new_page(), n = pay.n - at;

            if (n > PS - 4) n = PS - 4;
            memcpy(page_at(pg) + 4, pay.b + at, (size_t)n);
            if (prev) w32(page_at(prev), (uint32_t)pg); else next = pg;
            prev = pg;
            at += n;
        }
        put_be(&cell, (uint64_t)next, 4);
    }
    if (8 + 2 * (t->ncell + 1) + cell.n > t->top) {
        leaf_end(t);
        leaf_start(t);
    }
    t->top -= cell.n;
    memcpy(page_at(t->leaf) + t->top, cell.b, (size_t)cell.n);
    w16(page_at(t->leaf) + 8 + 2 * t->ncell++, t->top);
    t->rowid = rowid;
}

/* Interior pages over the leaves: one level, or two when they do not fit. */
static void t_end(table *t)
{
    int at = t->root == 1 ? 100 : 0, i, k, per = 40;
    int nup = 0, up[NPAGE];
    int64_t uplast[NPAGE];

    if (t->leaf == t->root) {
        uint8_t *p = page_at(t->root);

        p[0] = 0x0d;
        w16(p + 3, t->ncell);
        w16(p + 5, t->top);
        return;
    }
    leaf_end(t);
    if (t->nchild > per) {
        for (i = 0; i < t->nchild; i += k) {
            int      pg = new_page(), top = PS;
            uint8_t *p = page_at(pg);

            k = t->nchild - i < per ? t->nchild - i : per;
            p[0] = 0x05;
            w16(p + 3, k - 1);
            w32(p + 8, (uint32_t)t->child[i + k - 1]);
            {
                int j;
                for (j = 0; j < k - 1; j++) {
                    static bytes c;
                    c.n = 0;
                    put_be(&c, (uint64_t)t->child[i + j], 4);
                    put_varint(&c, (uint64_t)t->last[i + j]);
                    top -= c.n;
                    memcpy(p + top, c.b, (size_t)c.n);
                    w16(p + 12 + 2 * j, top);
                }
            }
            w16(p + 5, top);
            up[nup] = pg;
            uplast[nup++] = t->last[i + k - 1];
        }
        memcpy(t->child, up, sizeof(int) * (size_t)nup);
        memcpy(t->last, uplast, sizeof(int64_t) * (size_t)nup);
        t->nchild = nup;
    }
    {
        uint8_t *p = page_at(t->root);
        int      top = PS;

        p[at] = 0x05;
        w16(p + at + 3, t->nchild - 1);
        w32(p + at + 8, (uint32_t)t->child[t->nchild - 1]);
        for (i = 0; i < t->nchild - 1; i++) {
            static bytes c;
            c.n = 0;
            put_be(&c, (uint64_t)t->child[i], 4);
            put_varint(&c, (uint64_t)t->last[i]);
            top -= c.n;
            memcpy(p + top, c.b, (size_t)c.n);
            w16(p + at + 12 + 2 * i, top);
        }
        w16(p + at + 5, top);
    }
}

/* The schema is kept until the end, since page 1 is written with it. */
static struct { char type[8], name[64]; char sql[900]; int root; } g_schema[24];
static int g_nschema;

static void db_start(void)
{
    memset(g_db, 0, sizeof g_db);
    g_pages = 0;
    g_nschema = 0;
    new_page();
}

static int db_table(const char *type, const char *name, const char *sql)
{
    int root = strcmp(type, "view") == 0 ? 0 : new_page();

    snprintf(g_schema[g_nschema].type, 8, "%s", type);
    snprintf(g_schema[g_nschema].name, 64, "%s", name);
    snprintf(g_schema[g_nschema].sql, 900, "%s", sql);
    g_schema[g_nschema++].root = root;
    return root;
}

static void db_end(void)
{
    static table  t;
    static record r;
    uint8_t      *h = g_db;
    int           i;

    t_start(&t, 1);
    for (i = 0; i < g_nschema; i++) {
        memset(&r, 0, sizeof r);
        r_text(&r, g_schema[i].type);
        r_text(&r, g_schema[i].name);
        r_text(&r, g_schema[i].name);
        r_int(&r, g_schema[i].root);
        r_text(&r, g_schema[i].sql);
        t_row(&t, i + 1, &r);
    }
    t_end(&t);
    memcpy(h, "SQLite format 3", 16);
    w16(h + 16, PS);
    h[18] = h[19] = 1;
    h[21] = 64; h[22] = 32; h[23] = 32;
    w32(h + 24, 1);
    w32(h + 28, (uint32_t)g_pages);
    w32(h + 40, 1);
    w32(h + 44, 4);
    w32(h + 56, 1);
    w32(h + 92, 1);
    w32(h + 96, 3043001);
}

static int write_bytes(const char *path, const void *p, size_t n)
{
    FILE *f = fopen(path, "wb");

    if (!f) return -1;
    if (n) fwrite(p, 1, n, f);
    fclose(f);
    return 0;
}

static int db_write(const char *path)
{
    return write_bytes(path, g_db, (size_t)g_pages * PS);
}

/* ------------------------------------------------------- the shapes to put */

static void w_f64(bytes *o, int big, double d)
{
    uint64_t u;
    int      i;

    memcpy(&u, &d, 8);
    for (i = 0; i < 8; i++)
        put8(o, (int)((u >> (big ? 56 - 8 * i : 8 * i)) & 0xff));
}

static void w_u32(bytes *o, int big, uint32_t v)
{
    int i;

    for (i = 0; i < 4; i++)
        put8(o, (int)((v >> (big ? 24 - 8 * i : 8 * i)) & 0xff));
}

static void w_type(bytes *o, int big, uint32_t type)
{
    put8(o, big ? 0 : 1);
    w_u32(o, big, type);
}

/* `n` positions along a diagonal from (x, y), each `dims` numbers wide with
   a height nobody should mistake for a place. */
static void w_pts(bytes *o, int big, int n, int dims, double x, double y)
{
    int i, k;

    for (i = 0; i < n; i++) {
        w_f64(o, big, x + 10 * i);
        w_f64(o, big, y + 10 * i);
        for (k = 2; k < dims; k++) w_f64(o, big, -9e6);
    }
}

static void gp_header(bytes *o, int flags)
{
    static const int ENV[8] = { 0, 4, 6, 6, 8, 0, 0, 0 };
    int i;

    put(o, "GP", 2);
    put8(o, 0);
    put8(o, flags);
    w_u32(o, 0, 32611);
    for (i = 0; i < ENV[(flags >> 1) & 7]; i++) w_f64(o, 0, 5.5e5);
}

static void gp_point(bytes *o, double x, double y)
{
    o->n = 0;
    gp_header(o, 1);
    w_type(o, 0, 1);
    w_f64(o, 0, x);
    w_f64(o, 0, y);
}

/* ------------------------------------------------- the tables around them */

static const char WKT_11N[] =
    "PROJCS[\"WGS 84 / UTM zone 11N\",GEOGCS[\"WGS 84\",DATUM[\"WGS_1984\","
    "SPHEROID[\"WGS 84\",6378137,298.257223563]],PRIMEM[\"Greenwich\",0],"
    "UNIT[\"degree\",0.0174532925199433]],PROJECTION[\"Transverse_Mercator\"],"
    "PARAMETER[\"latitude_of_origin\",0],PARAMETER[\"central_meridian\",-117],"
    "PARAMETER[\"scale_factor\",0.9996],PARAMETER[\"false_easting\",500000],"
    "PARAMETER[\"false_northing\",0],UNIT[\"metre\",1]]";

typedef struct { const char *name, *kind; int srs; } entry;

static void system_tables(const entry *e, int n)
{
    static table  t;
    static record r;
    int i, root;

    /* The key is the second column, as it is in every real file: its value
       is not in the row, and reading it as the NULL that is there finds no
       system for any layer. */
    root = db_table("table", "gpkg_spatial_ref_sys",
        "CREATE TABLE gpkg_spatial_ref_sys (srs_name TEXT NOT NULL,"
        "srs_id INTEGER NOT NULL PRIMARY KEY,organization TEXT NOT NULL,"
        "organization_coordsys_id INTEGER NOT NULL,definition  TEXT NOT NULL,"
        "description TEXT)");
    t_start(&t, root);
    memset(&r, 0, sizeof r);
    r_text(&r, "Undefined geographic SRS"); r_null(&r); r_text(&r, "NONE");
    r_int(&r, 0); r_text(&r, "undefined"); r_null(&r);
    t_row(&t, 0, &r);
    memset(&r, 0, sizeof r);
    r_text(&r, "WGS 84 / UTM zone 11N"); r_null(&r); r_text(&r, "epsg");
    r_int(&r, 32611); r_text(&r, WKT_11N); r_null(&r);
    t_row(&t, 32611, &r);
    memset(&r, 0, sizeof r);
    r_text(&r, "Mine grid"); r_null(&r); r_text(&r, "NONE");
    r_int(&r, 7); r_text(&r, "undefined"); r_null(&r);
    t_row(&t, 100000, &r);
    t_end(&t);

    root = db_table("table", "gpkg_contents",
        /* Without the keys a real one has: each would need an index, which
           this writer does not make and nothing here reads. */
        "CREATE TABLE gpkg_contents (table_name TEXT NOT NULL,"
        "data_type TEXT NOT NULL,identifier TEXT,last_change DATETIME "
        "NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ','now')),"
        "srs_id INTEGER,CONSTRAINT fk_gc_r_srs_id FOREIGN KEY (srs_id) "
        "REFERENCES gpkg_spatial_ref_sys(srs_id))");
    t_start(&t, root);
    for (i = 0; i < n; i++) {
        memset(&r, 0, sizeof r);
        r_text(&r, e[i].name); r_text(&r, e[i].kind); r_text(&r, e[i].name);
        r_text(&r, "2026-12-24T00:00:00Z"); r_int(&r, e[i].srs);
        t_row(&t, i + 1, &r);
    }
    t_end(&t);

    root = db_table("table", "gpkg_geometry_columns",
        "CREATE TABLE gpkg_geometry_columns (table_name TEXT NOT NULL,"
        "column_name TEXT NOT NULL,geometry_type_name TEXT NOT NULL,"
        "srs_id INTEGER NOT NULL,z TINYINT NOT NULL,m TINYINT NOT NULL)");
    t_start(&t, root);
    for (i = 0; i < n; i++) {
        if (strcmp(e[i].kind, "features") != 0) continue;
        memset(&r, 0, sizeof r);
        r_text(&r, e[i].name); r_text(&r, "geom"); r_text(&r, "GEOMETRY");
        r_int(&r, e[i].srs); r_small(&r, 8, 0, 0); r_small(&r, 9, 0, 0);
        t_row(&t, i + 1, &r);
    }
    t_end(&t);
}

#define NROW 300
#define EAST(i)  (500000.0 + 25.0 * (i))
#define NORTH(i) (6100000.0 - 10.0 * ((i) % 7))

/* Three hundred stations.  Every value says which row it belongs to. */
static void stations(const char *name, int nrow)
{
    static table  t;
    static record r;
    static bytes  b;
    char sql[400];
    int  i, root;

    snprintf(sql, sizeof sql,
        "CREATE TABLE \"%s\" ( \"fid\" INTEGER PRIMARY KEY AUTOINCREMENT NOT "
        "NULL, \"geom\" POINT, \"k (pct)\" DOUBLE, \"note, or not\" TEXT(7), "
        "\"count\" MEDIUMINT, \"seen\" DATE, \"flag\" BOOLEAN)", name);
    root = db_table("table", name, sql);
    t_start(&t, root);
    for (i = 0; i < nrow; i++) {
        memset(&r, 0, sizeof r);
        r_null(&r);
        gp_point(&b, EAST(i), NORTH(i));
        r_blob(&r, &b);
        r_real(&r, i * 0.5);
        r_text(&r, "12.5");
        if (i % 10 == 3) r_null(&r);
        else r_small(&r, 3, -100000 - i, 3);
        r_text(&r, "2026-12-24");
        r_small(&r, i & 1 ? 9 : 8, 0, 0);
        t_row(&t, i + 1, &r);
    }
    t_end(&t);
}

/* What the metadata says under a name, or "" for nothing. */
static const char *told(const gty_raster *r, const char *key)
{
    int i;

    for (i = 0; i < gty_meta_count(r->meta); i++)
        if (strcmp(gty_meta_key(r->meta, i), key) == 0)
            return gty_meta_value(r->meta, i);
    return "";
}

static void is(const char *got, const char *want)
{
    if (!got) got = "nothing";
    if (strcmp(got, want) != 0) printf("  said: %s\n  not:  %s\n", got, want);
    CHECK(strcmp(got, want) == 0);
}

/* What is said of the feature a point is in. */
static const char *said(const gty_vector *v, int64_t point)
{
    const char *s = gty_vector_said_at(v, point);

    return s ? s : "";
}

/* The tables a file may have about itself, all of them optional. */
static void described(void)
{
    static table  t;
    static record r;
    static const struct { int id; const char *text; } DOC[] = {
        { 1, "<qgis><title>ours</title></qgis>" },
        { 2, "<a><b>another layer's</b></a>" }, { 3, "plain words" }
    };
    static const char *const REF[3] = { "stations", "scratch", NULL };
    int i;

    t_start(&t, db_table("table", "gpkg_data_columns",
        "CREATE TABLE gpkg_data_columns (table_name TEXT, column_name TEXT, "
        "name TEXT, title TEXT, description TEXT)"));
    memset(&r, 0, sizeof r);
    r_text(&r, "stations"); r_text(&r, "count"); r_text(&r, "count");
    r_text(&r, "Total count [cps]"); r_text(&r, "all windows");
    t_row(&t, 1, &r);
    memset(&r, 0, sizeof r);
    r_text(&r, "scratch"); r_text(&r, "flag"); r_text(&r, "no");
    r_text(&r, "no [m]"); r_null(&r);
    t_row(&t, 2, &r);
    t_end(&t);

    t_start(&t, db_table("table", "gpkg_metadata",
        "CREATE TABLE gpkg_metadata (id INTEGER PRIMARY KEY, md_scope TEXT, "
        "metadata TEXT)"));
    for (i = 0; i < 3; i++) {
        memset(&r, 0, sizeof r);
        r_null(&r); r_text(&r, "dataset"); r_text(&r, DOC[i].text);
        t_row(&t, DOC[i].id, &r);
    }
    t_end(&t);
    t_start(&t, db_table("table", "gpkg_metadata_reference",
        "CREATE TABLE gpkg_metadata_reference (reference_scope TEXT, "
        "table_name TEXT, md_file_id INTEGER)"));
    for (i = 0; i < 3; i++) {
        memset(&r, 0, sizeof r);
        r_text(&r, "table");
        if (REF[i]) r_text(&r, REF[i]); else r_null(&r);
        r_int(&r, DOC[i].id);
        t_row(&t, i + 1, &r);
    }
    t_end(&t);
}

static void build_stations(void)
{
    static const entry E[] = { { "stations", "features", 32611 } };

    db_start();
    system_tables(E, 1);
    stations("stations", NROW);
    db_end();
}

/* A layer of shapes, one to a row, with a line number each. */
static void build_shapes(const bytes *shape, int n)
{
    static const entry E[] = { { "shapes", "features", 32611 } };
    static table  t;
    static record r;
    int i, root;

    db_start();
    system_tables(E, 1);
    root = db_table("table", "shapes", "CREATE TABLE shapes (geom GEOMETRY, "
                    "line INT, fid INTEGER, PRIMARY KEY(fid ASC))");
    t_start(&t, root);
    for (i = 0; i < n; i++) {
        memset(&r, 0, sizeof r);
        if (shape[i].n) r_blob(&r, &shape[i]); else r_null(&r);
        r_small(&r, 2, 1000 + 10 * i, 2);
        r_null(&r);
        t_row(&t, i + 1, &r);
    }
    t_end(&t);
    db_end();
}

/* ------------------------------------------------------------- the checks */

static void test_stations(void)
{
    char        err[256] = { 0 };
    gty_raster *r;
    gty_vector *v;
    int         i, good = 1;

    gty_test_group("gpkg stations");
    build_stations();
    CHECK(g_pages > 50);                /* a tree of trees, not one page */
    CHECK(db_write(GFILE) == 0);
    r = gty_raster_open(GFILE, err, sizeof err);
    if (!r) printf("  %s\n", err);
    CHECK(r != NULL);
    if (!r) return;
    v = gty_raster_vector(r);
    CHECK(v != NULL);
    CHECK(v->npts == NROW && v->nfeat == NROW && !v->lines);

    /* The numbers and only them, by their declared types: DATE is stored as
       text, and TEXT(7) stays text when what is in it reads as a number. */
    CHECK(v->nfields == 3);
    CHECK(strcmp(v->name[0], "k (pct)") == 0);
    CHECK(strcmp(v->name[1], "count") == 0);
    CHECK(strcmp(v->name[2], "flag") == 0);
    for (i = 0; i < NROW; i++) {
        if (v->x[i] != EAST(i) || v->y[i] != NORTH(i)) good = 0;
        if (gty_vector_value(v, 0, i) != (float)(i * 0.5)) good = 0;
        if (i % 10 == 3) {
            if (!isnan(gty_vector_value(v, 1, i))) good = 0;
        } else if (gty_vector_value(v, 1, i) != (float)(-100000 - i)) good = 0;
        if (gty_vector_value(v, 2, i) != (float)(i & 1)) good = 0;
        if (v->feat[i].id != i + 1) good = 0;
    }
    CHECK(good);
    CHECK(strcmp(r->crs, "EPSG:32611") == 0);
    CHECK(r->has_proj && r->proj.lon0 == -117.0);
    CHECK(strcmp(r->name, GFILE) == 0);         /* one layer, no choice */
    CHECK(strcmp(r->detail,
                 "GeoPackage, 300 points in 300 shapes, 3 fields") == 0);
    CHECK(r->nbeside == 2 && strcmp(r->beside[0], GFILE "-wal") == 0 &&
          strcmp(r->beside[1], GFILE "-journal") == 0);
    gty_raster_close(r);

    /* A journal with its header on: somebody was part way through. */
    CHECK(write_bytes(GFILE "-journal", "\xd9\xd5\x05\xf9\x20\xa1\x63\xd7", 8)
          == 0);
    r = gty_raster_open(GFILE, err, sizeof err);
    CHECK(r && strstr(r->detail, "mid-write"));
    gty_raster_close(r);
    CHECK(write_bytes(GFILE "-journal", "\0\0\0\0\0\0\0\0", 8) == 0);
    r = gty_raster_open(GFILE, err, sizeof err);
    CHECK(r && !strstr(r->detail, "mid-write"));
    gty_raster_close(r);
    gty_file_remove(GFILE "-journal");
    gty_file_remove(GFILE);
}

/* Every kind of shape, in both byte orders and both spellings of a height. */
static void test_shapes(void)
{
    enum { N = 23 };
    static bytes s[N];
    static const struct { int npts, nfeat; } WANT[N] = {
        { 1, 1 }, { 1, 1 }, { 1, 1 }, { 1, 1 }, { 2, 1 },   /* 0-4 */
        { 40, 1 }, { 9, 2 }, { 3, 3 }, { 5, 2 }, { 8, 2 },  /* 5-9 */
        { 4, 2 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 },   /* 10-14 */
        { 5, 2 }, { 4, 1 }, { 3, 1 }, { 4, 1 }, { 2, 1 },   /* 15-19 */
        { 0, 0 }, { 0, 0 }, { 0, 0 }                        /* 20-22 */
    };
    char        err[256] = { 0 };
    gty_raster *r;
    gty_vector *v;
    int64_t     at = 0;
    int         i, k = 0, f = 0, good = 1;

    gty_test_group("gpkg shapes");
    memset(s, 0, sizeof s);
#define START(big, flags) gp_header(&s[k], flags)
#define X0 (500000.0 + 1000.0 * k)
#define Y0 6100000.0
    START(0, 1);  w_type(&s[k], 0, 1);  w_pts(&s[k], 0, 1, 2, X0, Y0); k++;
    START(1, 0);  w_type(&s[k], 1, 1);  w_pts(&s[k], 1, 1, 2, X0, Y0); k++;
    START(0, 3);  w_type(&s[k], 0, 1001); w_pts(&s[k], 0, 1, 3, X0, Y0); k++;
    START(0, 5);  w_type(&s[k], 0, 3001); w_pts(&s[k], 0, 1, 4, X0, Y0); k++;
    /* 4: the older spelling, with a system of its own in front */
    START(0, 9);  w_type(&s[k], 0, 0xa0000002u); w_u32(&s[k], 0, 4326);
                  w_u32(&s[k], 0, 2); w_pts(&s[k], 0, 2, 3, X0, Y0); k++;
    /* 5: long enough to overflow its page twice over */
    START(0, 1);  w_type(&s[k], 0, 2002); w_u32(&s[k], 0, 40);
                  w_pts(&s[k], 0, 40, 3, X0, Y0); k++;
    /* 6: a polygon and its hole */
    START(1, 0);  w_type(&s[k], 1, 3); w_u32(&s[k], 1, 2);
                  w_u32(&s[k], 1, 5); w_pts(&s[k], 1, 5, 2, X0, Y0);
                  w_u32(&s[k], 1, 4); w_pts(&s[k], 1, 4, 2, X0 + 50, Y0 + 50);
                  k++;
    /* 7: three places in one row; 8: two lines; 9: two polygons */
    START(0, 1);  w_type(&s[k], 0, 4); w_u32(&s[k], 0, 3);
    for (i = 0; i < 3; i++) { w_type(&s[k], 0, 1);
                              w_pts(&s[k], 0, 1, 2, X0 + 10 * i, Y0 + 10 * i); }
    k++;
    START(0, 1);  w_type(&s[k], 0, 5); w_u32(&s[k], 0, 2);
                  w_type(&s[k], 0, 2); w_u32(&s[k], 0, 3);
                  w_pts(&s[k], 0, 3, 2, X0, Y0);
                  w_type(&s[k], 1, 2); w_u32(&s[k], 1, 2);
                  w_pts(&s[k], 1, 2, 2, X0 + 30, Y0 + 30); k++;
    START(0, 1);  w_type(&s[k], 0, 6); w_u32(&s[k], 0, 2);
    for (i = 0; i < 2; i++) { w_type(&s[k], 0, 3); w_u32(&s[k], 0, 1);
                              w_u32(&s[k], 0, 4);
                              w_pts(&s[k], 0, 4, 2, X0 + 40 * i, Y0 + 40 * i); }
    k++;
    /* 10: a point, and a line inside a collection inside it */
    START(0, 1);  w_type(&s[k], 0, 7); w_u32(&s[k], 0, 2);
                  w_type(&s[k], 0, 1); w_pts(&s[k], 0, 1, 2, X0, Y0);
                  w_type(&s[k], 0, 7); w_u32(&s[k], 0, 1);
                  w_type(&s[k], 0, 2); w_u32(&s[k], 0, 3);
                  w_pts(&s[k], 0, 3, 2, X0 + 10, Y0 + 10); k++;
    /* 11-14: nothing, said four ways: the flag, not-a-number, a count of
       zero, and no value at all */
    START(0, 0x11); w_type(&s[k], 0, 1); w_pts(&s[k], 0, 1, 2, X0, Y0); k++;
    START(0, 1);  w_type(&s[k], 0, 1); w_f64(&s[k], 0, NAN);
                  w_f64(&s[k], 0, NAN); k++;
    START(0, 1);  w_type(&s[k], 0, 2); w_u32(&s[k], 0, 0); k++;
    k++;
    /* 15: a compound curve of a line and an arc; 16: a curve polygon;
       17: a triangle; 18: a surface of one face; 19: a triangulation */
    START(0, 1);  w_type(&s[k], 0, 9); w_u32(&s[k], 0, 2);
                  w_type(&s[k], 0, 2); w_u32(&s[k], 0, 2);
                  w_pts(&s[k], 0, 2, 2, X0, Y0);
                  w_type(&s[k], 0, 8); w_u32(&s[k], 0, 3);
                  w_pts(&s[k], 0, 3, 2, X0 + 20, Y0 + 20); k++;
    START(0, 1);  w_type(&s[k], 0, 10); w_u32(&s[k], 0, 1);
                  w_type(&s[k], 0, 2); w_u32(&s[k], 0, 4);
                  w_pts(&s[k], 0, 4, 2, X0, Y0); k++;
    START(0, 1);  w_type(&s[k], 0, 17); w_u32(&s[k], 0, 1);
                  w_u32(&s[k], 0, 3); w_pts(&s[k], 0, 3, 2, X0, Y0); k++;
    START(0, 1);  w_type(&s[k], 0, 1015); w_u32(&s[k], 0, 1);
                  w_type(&s[k], 0, 1003); w_u32(&s[k], 0, 1);
                  w_u32(&s[k], 0, 4); w_pts(&s[k], 0, 4, 3, X0, Y0); k++;
    START(0, 1);  w_type(&s[k], 0, 16); w_u32(&s[k], 0, 1);
                  w_type(&s[k], 0, 17); w_u32(&s[k], 0, 1);
                  w_u32(&s[k], 0, 2); w_pts(&s[k], 0, 2, 2, X0, Y0); k++;
    /* 20-22: broken: a count nothing could back, a good line followed by a
       bad one -- which has to take the good one with it, or half a shape is
       drawn as a whole one -- and collections nested past any use */
    START(0, 1);  w_type(&s[k], 0, 2); w_u32(&s[k], 0, 0x7fffffff);
                  w_pts(&s[k], 0, 2, 2, X0, Y0); k++;
    START(0, 1);  w_type(&s[k], 0, 5); w_u32(&s[k], 0, 2);
                  w_type(&s[k], 0, 2); w_u32(&s[k], 0, 2);
                  w_pts(&s[k], 0, 2, 2, X0, Y0);
                  w_type(&s[k], 0, 99); w_u32(&s[k], 0, 1); k++;
    START(0, 1);
    for (i = 0; i < 200; i++) { w_type(&s[k], 0, 7); w_u32(&s[k], 0, 1); }
    w_type(&s[k], 0, 1); w_pts(&s[k], 0, 1, 2, X0, Y0); k++;
#undef START
#undef X0
    CHECK(k == N);

    build_shapes(s, N);
    CHECK(db_write(GFILE) == 0);
    r = gty_raster_open(GFILE, err, sizeof err);
    if (!r) printf("  %s\n", err);
    CHECK(r != NULL);
    if (!r) return;
    v = gty_raster_vector(r);
    CHECK(v->lines);
    CHECK(v->nfields == 1 && strcmp(v->name[0], "line") == 0);
    for (i = 0; i < N; i++) {
        int j, sum = 0;

        for (j = 0; j < WANT[i].nfeat; j++, f++) {
            int p;

            if (f >= v->nfeat || v->feat[f].id != i + 1 ||
                v->feat[f].first != at) { good = 0; break; }
            for (p = 0; p < v->feat[f].n; p++, at++, sum++) {
                double x0 = 500000.0 + 1000.0 * i;
                double dx = v->x[at] - x0, dy = v->y[at] - 6100000.0;

                /* Each shape is on its own diagonal, so a height read as an
                   easting, or a byte order guessed wrong, is miles off it. */
                if (dx != dy || dx < 0 || dx > 400) good = 0;
                if (gty_vector_value(v, 0, at) != (float)(1000 + 10 * i))
                    good = 0;
            }
        }
        if (sum != WANT[i].npts) {
            printf("  shape %d: %d points, not %d\n", i, sum, WANT[i].npts);
            good = 0;
        }
    }
    CHECK(good);
    CHECK(at == v->npts && f == v->nfeat);
    CHECK(strstr(r->detail, "3 shapes unreadable") != NULL);
    CHECK(strstr(r->detail, "1 arcs as chords") != NULL);
    gty_raster_close(r);
    gty_file_remove(GFILE);
}

static int one_row(void *ctx, int64_t rowid, const gty_sqvalue *v)
{
    *(int64_t *)ctx = v[8].type == GTY_SQ_INT && v[8].i == rowid ? rowid : 0;
    return 1;
}

/* The CREATE TABLE statements people write, and rows older than a column. */
static void test_columns(void)
{
    static table  t;
    static record r;
    gty_sqtable   got;
    gty_sqlite   *db;
    char          err[256];
    int           i, root;
    int64_t       key = 0;

    gty_test_group("gpkg columns");
    db_start();
    root = db_table("table", "odd (one)",
        "CREATE TABLE \"odd (one)\" (\n"
        "  [a b] real, -- a comment, with a comma\n"
        "  'it''s' DECIMAL(10,2) CHECK (\"it's\" > 0 AND 1 IN (1, 2)),\n"
        "  /* and, another ( */ `c` DOUBLE PRECISION DEFAULT -2.5,\n"
        "  d INTEGER GENERATED ALWAYS AS (1 + 2) VIRTUAL,\n"
        "  e INT AS (c * 2) STORED NOT NULL,\n"
        "  f, g BLOB DEFAULT 'x', h FLOAT DEFAULT 1.5e-3,\n"
        "  \"primary\" INTEGER,\n"
        "  CONSTRAINT pk PRIMARY KEY (\"primary\" DESC),\n"
        "  UNIQUE (c, h), FOREIGN KEY (c) REFERENCES x(y))");
    t_start(&t, root);
    memset(&r, 0, sizeof r);
    r_real(&r, 1.25); r_real(&r, 2.25);
    for (i = 0; i < 6; i++) r_null(&r);
    t_row(&t, -77, &r);                 /* nine bytes of varint */
    t_end(&t);
    db_table("table", "desc_key",
             "CREATE TABLE desc_key (a INTEGER PRIMARY KEY DESC, b INT)");
    db_table("table", "two_keys", "CREATE TABLE two_keys (a INTEGER, b INT, "
             "PRIMARY KEY (a, b)) WITHOUT ROWID");
    db_table("table", "int_key",
             "CREATE TABLE int_key (a INT PRIMARY KEY, b INT)");
    db_table("view", "v", "CREATE VIEW v AS SELECT 1");
    db_end();
    CHECK(db_write(GFILE) == 0);
    db = gty_sqlite_open(GFILE, err, sizeof err);
    CHECK(db != NULL);
    if (!db) return;

    CHECK(gty_sqlite_table(db, "ODD (one)", &got) == 0);
    CHECK(got.ncol == 9);
    if (got.ncol == 9) {
        CHECK(strcmp(got.col[0].name, "a b") == 0);
        CHECK(strcmp(got.col[0].type, "REAL") == 0);
        CHECK(strcmp(got.col[1].name, "it's") == 0);
        CHECK(strcmp(got.col[1].type, "DECIMAL") == 0);
        CHECK(strcmp(got.col[2].type, "DOUBLE") == 0);
        CHECK(got.col[2].def == -2.5);
        CHECK(!got.col[3].stored && got.col[4].stored);
        CHECK(strcmp(got.col[5].name, "f") == 0 && !got.col[5].type[0]);
        CHECK(isnan(got.col[6].def) && got.col[7].def == 1.5e-3);
        CHECK(got.col[8].rowid && !got.without_rowid);
        CHECK(gty_sqlite_column(&got, "IT'S") == 1);
        CHECK(gty_sqlite_column(&got, "it") == -1);
    }
    CHECK(gty_sqlite_scan(db, &got, one_row, &key) == 0 && key == -77);
    gty_sqlite_table_free(&got);
    CHECK(gty_sqlite_table(db, "desc_key", &got) == 0 && !got.col[0].rowid);
    gty_sqlite_table_free(&got);
    CHECK(gty_sqlite_table(db, "two_keys", &got) == 0 && got.without_rowid &&
          !got.col[0].rowid && !got.col[1].rowid);
    gty_sqlite_table_free(&got);
    CHECK(gty_sqlite_table(db, "int_key", &got) == 0 && !got.col[0].rowid);
    gty_sqlite_table_free(&got);
    CHECK(gty_sqlite_table(db, "v", &got) == 0 && got.root == 0);
    gty_sqlite_table_free(&got);
    CHECK(gty_sqlite_table(db, "od", &got) == -1);
    gty_sqlite_close(db);
    gty_file_remove(GFILE);
}

/* ALTER TABLE ADD COLUMN writes no rows, so the old ones are short. */
static void test_short_rows(void)
{
    static const entry E[] = { { "grown", "features", 100000 } };
    static table  t;
    static record r;
    static bytes  b;
    char          err[256] = { 0 };
    gty_raster   *ra;
    int           i, root;

    gty_test_group("gpkg short rows");
    db_start();
    system_tables(E, 1);
    root = db_table("table", "grown", "CREATE TABLE grown (geom POINT, a REAL,"
                    " b INTEGER DEFAULT 7, c REAL)");
    t_start(&t, root);
    for (i = 0; i < 4; i++) {
        memset(&r, 0, sizeof r);
        gp_point(&b, 100.0 * i, 0);
        r_blob(&r, &b);
        r_real(&r, i);
        if (i > 1) { r_int(&r, 40); r_real(&r, 9); }
        t_row(&t, i + 1, &r);
    }
    t_end(&t);
    db_end();
    CHECK(db_write(GFILE) == 0);
    ra = gty_raster_open(GFILE, err, sizeof err);
    CHECK(ra != NULL);
    if (ra) {
        const gty_vector *v = gty_raster_vector(ra);

        CHECK(gty_vector_value(v, 1, 0) == 7.0f);
        CHECK(gty_vector_value(v, 1, 3) == 40.0f);
        CHECK(isnan(gty_vector_value(v, 2, 1)));
        CHECK(gty_vector_value(v, 2, 2) == 9.0f);
        /* No code and no definition: the name is all there is to say. */
        CHECK(strcmp(ra->crs, "Mine grid") == 0 && !ra->has_proj);
        gty_raster_close(ra);
    }
    gty_file_remove(GFILE);
}

static void test_metadata(void)
{
    static const entry E[] = { { "stations", "features", 32611 },
                               { "scratch", "features", 32611 } };
    char        err[256] = { 0 };
    gty_raster *r;
    gty_vector *v;

    gty_test_group("gpkg metadata");
    db_start();
    system_tables(E, 2);
    stations("stations", 20);
    stations("scratch", 0);
    described();
    db_end();
    CHECK(db_write(GFILE) == 0);
    r = gty_raster_open(GFILE, err, sizeof err);
    CHECK(r != NULL);
    if (!r) { printf("  %s\n", err); return; }
    v = gty_raster_vector(r);
    /* A word by the column it is in, a date as it is stored. */
    is(said(v, 0), "note, or not=12.5  seen=2026-12-24");
    is(said(v, 19), "note, or not=12.5  seen=2026-12-24");
    is(told(r, "text fields"), "note, or not, seen");
    is(told(r, "last_change"), "2026-12-24T00:00:00Z");
    is(told(r, "also in the file"), "scratch (features)");
    /* Its 1 for measures is that every shape has them. */
    is(told(r, "geometry_type_name"),
       "GEOMETRY, with measures that are not drawn");
    /* The identifier is the table's name, and said already. */
    is(told(r, "identifier"), "");
    is(told(r, "count/name"), "");
    is(told(r, "count/title"), "Total count [cps]");
    is(told(r, "count/description"), "all windows");
    is(gty_meta_unit_of(r->meta, 1), "cps");
    is(told(r, "flag/title"), "");
    CHECK(gty_meta_unit_of(r->meta, 2) == NULL);
    is(told(r, "title"), "ours");
    is(told(r, "metadata"), "plain words");
    is(told(r, "b"), "");
    is(told(r, "srs"), "");
    gty_raster_close(r);
    gty_file_remove(GFILE);
}

static void test_layers(void)
{
    static const entry E[] = {
        { "photo",    "tiles",      32611 }, { "scratch", "features", 32611 },
        { "stations", "features",   32611 }, { "notes",   "attributes", 0 },
        { "Wells: 2", "features",   0 },     { "ghost",   "features", 32611 },
        { "seen",     "features",   32611 }
    };
    char        err[512] = { 0 };
    gty_raster *r;
    uint64_t    sz = 0, tm = 0, sz2 = 0, tm2 = 0;
    gty_app        app;
    gty_app_config cfg;

    gty_test_group("gpkg layers");
    db_start();
    system_tables(E, 7);
    stations("scratch", 0);
    stations("stations", 20);
    stations("Wells: 2", 5);
    db_table("view", "seen", "CREATE VIEW seen AS SELECT * FROM stations");
    db_end();
    CHECK(db_write(GFILE) == 0);

    /* The first is pictures and the second has nothing in it. */
    r = gty_raster_open(GFILE, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        CHECK(gty_raster_vector(r)->npts == 20);
        CHECK(strcmp(r->name, GFILE ":stations") == 0);
        CHECK(strcmp(r->path, GFILE) == 0);
        CHECK(strstr(r->detail, "; also photo, scratch") != NULL);
        CHECK(strstr(r->detail, " +") != NULL);
        CHECK(gty_raster_stamp(r, &sz, &tm) == 0);
        gty_raster_close(r);
    }
    /* Named, with a colon of its own and in the wrong case. */
    CHECK(gty_gpkg_split(GFILE ":wells: 2") == strlen(GFILE));
    CHECK(gty_gpkg_split(GFILE) == 0);
    CHECK(gty_gpkg_split("nothing_here:wells") == 0);
    r = gty_raster_open(GFILE ":wells: 2", err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        CHECK(gty_raster_vector(r)->npts == 5);
        CHECK(strcmp(r->name, GFILE ":Wells: 2") == 0);
        CHECK(strcmp(r->path, GFILE ":wells: 2") == 0);
        /* 0 is the standard's word for not saying which system. */
        CHECK(!r->crs[0] && !r->has_proj);
        /* And the file is what is watched, or it would look deleted. */
        CHECK(gty_raster_stamp(r, &sz2, &tm2) == 0);
        CHECK(sz == sz2 && tm == tm2);
        CHECK(write_bytes(GFILE "-wal", "x", 1) == 0);
        CHECK(gty_raster_stamp(r, &sz2, &tm2) == 0 && sz2 != sz);
        gty_file_remove(GFILE "-wal");
        gty_raster_close(r);
    }
    /* A buffer of its own is opened by another road, which asks first
       whether the file is a session. */
    memset(&cfg, 0, sizeof cfg);
    cfg.path = GFILE;
    if (gty_app_open(&app, &cfg, err, sizeof err) == 0) {
        CHECK(gty_buffer_open(&app, GFILE ":wells: 2", err, sizeof err) == 0);
        CHECK(app.raster && strcmp(app.raster->name, GFILE ":Wells: 2") == 0);
        gty_app_close(&app);
    } else CHECK(!"the app opens");

#define REFUSED(suffix, a, b) do {                                          \
        err[0] = 0;                                                          \
        r = gty_raster_open(GFILE suffix, err, sizeof err);                  \
        CHECK(r == NULL);                                                    \
        if (r) gty_raster_close(r);                                          \
        if (!strstr(err, a) || !strstr(err, b)) printf("  %s\n", err);       \
        CHECK(strstr(err, a) != NULL && strstr(err, b) != NULL);             \
    } while (0)
    REFUSED(":nosuch", "no layer called \"nosuch\"",
            "photo, scratch, stations, Wells: 2, ghost, seen");
    REFUSED(":scratch", "scratch", "empty");
    REFUSED(":ghost", "ghost", "missing");
    REFUSED(":seen", "a view", "ogr2ogr");
    REFUSED(":photo", "raster tiles",
            "gdal_translate -of GTiff GPKG:" GFILE ":photo");
    gty_file_remove(GFILE);
}

/* Databases that are something else, each told what it is. */
static void test_refusals(void)
{
    static const entry TILES[] = { { "photo", "tiles", 32611 } };
    char        err[512] = { 0 };
    gty_raster *r;

    gty_test_group("gpkg refusals");
    db_start();
    db_table("table", "metadata", "CREATE TABLE metadata (name text, value text)");
    db_table("view", "tiles", "CREATE VIEW tiles AS SELECT 1");
    db_end();
    CHECK(db_write(GFILE) == 0);
    REFUSED("", "MBTiles", "gdal_translate -of GTiff " GFILE);

    db_start();
    db_table("table", "geometry_columns", "CREATE TABLE geometry_columns (a INT)");
    db_end();
    CHECK(db_write(GFILE) == 0);
    REFUSED("", "not a GeoPackage", "ogr2ogr -f GPKG out.gpkg " GFILE);

    db_start();
    db_table("table", "bookmarks", "CREATE TABLE bookmarks (a INT)");
    db_end();
    CHECK(db_write(GFILE) == 0);
    REFUSED("", "not a GeoPackage", "gpkg_contents");

    db_start();
    system_tables(TILES, 1);
    db_end();
    CHECK(db_write(GFILE) == 0);
    REFUSED("", "raster tiles", "GPKG:" GFILE ":photo");

    db_start();
    system_tables(TILES, 0);
    db_end();
    CHECK(db_write(GFILE) == 0);
    REFUSED("", "no layers", GFILE);

    build_stations();
    w32(g_db + 56, 2);
    CHECK(db_write(GFILE) == 0);
    REFUSED("", "UTF-16", "ogr2ogr");
    w32(g_db + 56, 1);
    w16(g_db + 16, 511);
    CHECK(db_write(GFILE) == 0);
    REFUSED("", "damaged", "511");
    gty_file_remove(GFILE);
}

/* ------------------------------------------------------- the write-ahead log */

static uint8_t  g_wal[32 + 8 * (24 + PS)];
static int      g_walsz;
static uint32_t g_sum[2];

static void wal_sum(const uint8_t *p, int n)
{
    int i;

    for (i = 0; i < n; i += 8) {
        uint32_t a = ((uint32_t)p[i] << 24) | ((uint32_t)p[i + 1] << 16) |
                     ((uint32_t)p[i + 2] << 8) | p[i + 3];
        uint32_t b = ((uint32_t)p[i + 4] << 24) | ((uint32_t)p[i + 5] << 16) |
                     ((uint32_t)p[i + 6] << 8) | p[i + 7];
        g_sum[0] += a + g_sum[1];
        g_sum[1] += b + g_sum[0];
    }
}

static void wal_start(void)
{
    uint8_t *h = g_wal;

    memset(g_wal, 0, sizeof g_wal);
    w32(h, 0x377f0683);
    w32(h + 4, 3007000);
    w32(h + 8, PS);
    w32(h + 16, 0x1234);
    w32(h + 20, 0x5678);
    g_sum[0] = g_sum[1] = 0;
    wal_sum(h, 24);
    w32(h + 24, g_sum[0]);
    w32(h + 28, g_sum[1]);
    g_walsz = 32;
}

static void wal_frame(int pg, const uint8_t *page, int commit)
{
    uint8_t *f = g_wal + g_walsz;

    w32(f, (uint32_t)pg);
    w32(f + 4, (uint32_t)commit);
    w32(f + 8, 0x1234);
    w32(f + 12, 0x5678);
    memcpy(f + 24, page, PS);
    wal_sum(f, 8);
    wal_sum(f + 24, PS);
    w32(f + 16, g_sum[0]);
    w32(f + 20, g_sum[1]);
    g_walsz += 24 + PS;
}

/* The first reading's easting with this log beside the file, and whether the
   detail line said a log was used. */
static double first_x(int *said)
{
    char        err[256];
    gty_raster *r;
    double      x = -1;

    *said = 0;
    if (write_bytes(GFILE "-wal", g_wal, (size_t)g_walsz) != 0) return -2;
    r = gty_raster_open(GFILE, err, sizeof err);
    if (r) {
        x = gty_raster_vector(r)->x[0];
        *said = strstr(r->detail, "1 pages from -wal") != NULL;
        gty_raster_close(r);
    }
    return x;
}

static void test_wal(void)
{
    static const uint8_t FIRST[8] = { 0, 0, 0, 0, 0x80, 0x84, 0x1e, 0x41 };
    uint8_t two[PS], three[PS];
    int     pg, at = -1, i, said;

    gty_test_group("gpkg write-ahead log");
    build_stations();
    /* The page with the first reading on it: 500000.0, as WKB has it. */
    for (pg = 1; pg <= g_pages && at < 0; pg++)
        for (i = 0; i + 8 <= PS; i++)
            if (memcmp(page_at(pg) + i, FIRST, 8) == 0) { at = i; break; }
    pg--;
    CHECK(at >= 0);
    if (at < 0) return;
    CHECK(db_write(GFILE) == 0);
    memcpy(two, page_at(pg), PS);
    two[at + 4] = 0x90;                 /* 500004 */
    memcpy(three, page_at(pg), PS);
    three[at + 4] = 0xa0;               /* 500008 */

    /* One committed change; then two, of which the later wins; then the
       second never committed, which is not part of the database. */
    wal_start();
    wal_frame(pg, two, g_pages);
    CHECK(first_x(&said) == 500004.0 && said);
    wal_frame(pg, three, g_pages);
    CHECK(first_x(&said) == 500008.0 && said);
    wal_start();
    wal_frame(pg, two, g_pages);
    wal_frame(pg, three, 0);
    CHECK(first_x(&said) == 500004.0 && said);

    /* A frame whose checksum is wrong, and one from before the log was begun
       again, end it. */
    g_wal[32 + 24 + PS / 2] ^= 1;
    CHECK(first_x(&said) == 500000.0 && !said);
    g_wal[32 + 24 + PS / 2] ^= 1;
    g_wal[32 + 8] ^= 1;
    CHECK(first_x(&said) == 500000.0 && !said);
    g_wal[32 + 8] ^= 1;

    /* Cut anywhere, it is one of the two answers and nothing else. */
    wal_start();
    wal_frame(pg, two, g_pages);
    {
        int whole = g_walsz, good = 1;

        for (g_walsz = 0; g_walsz < whole; g_walsz += 13)
            if (first_x(&said) != 500000.0) good = 0;
        CHECK(good);
    }
    gty_file_remove(GFILE "-wal");
    gty_file_remove(GFILE);
}

/* ------------------------------------------------------- damage, on purpose */

static int g_opened, g_refused;

static void poke(size_t n)
{
    char        err[512] = { 0 };
    gty_raster *r;

    if (write_bytes(GFILE, g_db, n) != 0) return;
    r = gty_raster_open(GFILE, err, sizeof err);
    if (r) {
        const gty_vector *v = gty_raster_vector(r);
        int64_t i;

        /* Whatever it made of it has to hang together. */
        for (i = 0; v && i < v->nfeat; i++)
            if (v->feat[i].first < 0 || v->feat[i].n < 1 ||
                v->feat[i].first + v->feat[i].n > v->npts) {
                CHECK(!"a feature inside its points");
                break;
            }
        g_opened++;
        gty_raster_close(r);
    } else {
        if (!err[0]) CHECK(!"a refusal with a reason");
        g_refused++;
    }
}

static void test_damage(void)
{
    static const entry E[] = { { "stations", "features", 32611 } };
    static uint8_t keep[NPAGE * PS];
    char        err[512];
    gty_raster *r;
    uint32_t    seed = 20261224;
    int         i, root, n;
    size_t      whole, k;

    gty_test_group("gpkg damage");
    /* Small, so that every prefix is affordable. */
    db_start();
    system_tables(E, 1);
    stations("stations", 12);
    db_end();
    root = g_schema[g_nschema - 1].root;
    whole = (size_t)g_pages * PS;
    memcpy(keep, g_db, whole);

    g_opened = g_refused = 0;
    for (k = 0; k < whole; k += 7) poke(k);
    /* Refused every time here: the schema's own pages were written last, and
       without them nothing in the file has a name. */
    CHECK(g_refused == (int)((whole + 6) / 7) && g_opened == 0);
    CHECK(write_bytes(GFILE, g_db, whole / 2 / PS * PS) == 0);
    REFUSED("", "cut short", "described in them");

    /* A byte at a time, anywhere: the headers of pages far more often than
       chance would, since the middle of a coordinate breaks nothing. */
    g_opened = g_refused = 0;
    for (i = 0; i < 6000; i++) {
        size_t at;

        seed = seed * 1664525u + 1013904223u;
        at = (seed >> 8) % whole;
        if (i & 1) at = at / PS * PS + at % 24;
        g_db[at] = (uint8_t)(seed >> 3);
        if (i % 3 == 2) {
            poke(whole);
            memcpy(g_db, keep, whole);
        }
    }
    CHECK(g_refused > 100 && g_opened > 100);

    /* A tree whose child is itself, which has no bottom. */
    memcpy(g_db, keep, whole);
    w32(page_at(root) + 8, (uint32_t)root);
    g_opened = g_refused = 0;
    poke(whole);
    CHECK(g_opened + g_refused == 1);

    /* And one page whose every cell is the same cell: thirty rows' worth of
       bytes claimed from a page that has not got them. */
    memcpy(g_db, keep, whole);
    {
        uint8_t *leaf = page_at(root + 1);
        int      off;

        CHECK(leaf[0] == 0x0d);
        off = leaf[8] << 8 | leaf[9];
        w16(leaf + 3, 100);
        for (i = 0; i < 100; i++) w16(leaf + 8 + 2 * i, off);
        CHECK(write_bytes(GFILE, g_db, whole) == 0);
        r = gty_raster_open(GFILE, err, sizeof err);
        n = r ? (int)gty_raster_vector(r)->npts : 0;
        CHECK(n < 20);
        CHECK(!r || strstr(r->detail, "damaged pages"));
        gty_raster_close(r);
    }

    /* The header counting more pages than came, with all that matter here. */
    memcpy(g_db, keep, whole);
    w32(g_db + 28, (uint32_t)(whole / PS) + 1);
    CHECK(write_bytes(GFILE, g_db, whole) == 0);
    r = gty_raster_open(GFILE, err, sizeof err);
    CHECK(r && strstr(r->detail, "-- truncated"));
    gty_raster_close(r);

    /* A leaf gone from the middle: the rest of the survey is still drawn,
       and it is said that it is not all of it. */
    memcpy(g_db, keep, whole);
    page_at(root + 2)[0] = 0;
    CHECK(write_bytes(GFILE, g_db, whole) == 0);
    r = gty_raster_open(GFILE, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        CHECK(gty_raster_vector(r)->npts > 4 && gty_raster_vector(r)->npts < 12);
        CHECK(strstr(r->detail, "-- 1 damaged pages") != NULL);
        gty_raster_close(r);
    }
    gty_file_remove(GFILE);

    /* Overflow pages in a ring. */
    {
        static bytes s[2];

        memset(s, 0, sizeof s);
        for (i = 0; i < 2; i++) {
            gp_header(&s[i], 1);
            w_type(&s[i], 0, 2);
            w_u32(&s[i], 0, 200);
            w_pts(&s[i], 0, 200, 2, 500000.0, 6100000.0 + i);
        }
        build_shapes(s, 2);
        whole = (size_t)g_pages * PS;
        root = g_schema[g_nschema - 1].root;
        CHECK(write_bytes(GFILE, g_db, whole) == 0);
        r = gty_raster_open(GFILE, err, sizeof err);
        CHECK(r && gty_raster_vector(r)->npts == 400);
        gty_raster_close(r);
        w32(page_at(root + 3), (uint32_t)(root + 2));
        g_opened = g_refused = 0;
        poke(whole);
        CHECK(g_opened + g_refused == 1);
    }
    gty_file_remove(GFILE);
}

void gty_tests_gpkg(void)
{
    test_stations();
    test_shapes();
    test_columns();
    test_short_rows();
    test_metadata();
    test_layers();
    test_refusals();
    test_wal();
    test_damage();
}
