/* sqlite.c -- see sqlite.h for what this is and where it was read from.
 *
 * Three rules keep a hostile file from costing anything.  No page is used
 * before its number is checked.  A scan may visit no more pages, b-tree and
 * overflow together, than the database has, which is what stops a tree that
 * points at itself without having to remember where it has been.  And the
 * cells of one page may not claim more bytes than the page holds, or a page
 * of thirty thousand pointers to one cell would be thirty thousand rows.
 */
#include "data/sqlite.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/platform.h"
#include "util/util.h"

/* SQLite's own bound on the depth of a tree. */
#define MAX_DEPTH 20
/* And its default bounds on the columns of a table and the length of a row. */
#define MAX_COLS  2000
#define MAX_ROW   1000000000

enum { PG_INTERIOR = 0x05, PG_LEAF = 0x0d };
enum { WAL_HDR = 32, FRAME_HDR = 24 };

typedef struct { uint32_t page; uint32_t frame; } wal_page;

struct gty_sqlite {
    gty_file *f;
    int      page;              /* bytes in a page */
    int      usable;            /* less what an extension reserved */
    int64_t  filepages, npages;
    int64_t  missing;

    gty_file *wal;
    uint8_t  salt[8];
    wal_page *wp;               /* sorted by page, then by frame */
    int64_t  nwp, nwal;         /* entries, and distinct pages among them */

    uint8_t *buf[MAX_DEPTH];    /* one page per level of the walk */
    uint8_t *over;              /* an overflow page */
    uint8_t *row;               /* a row gathered from its overflow chain */
    size_t   rowcap;
    int64_t  damaged;
};

static uint32_t be16(const uint8_t *p) { return ((uint32_t)p[0] << 8) | p[1]; }

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

/* One to nine bytes, seven bits each and eight in the ninth.  Returns how
   many, or 0 when it runs off the end. */
static int varint(const uint8_t *p, const uint8_t *end, uint64_t *v)
{
    uint64_t u = 0;
    int      i;

    for (i = 0; i < 9; i++) {
        if (p + i >= end) return 0;
        if (i == 8) { *v = (u << 8) | p[i]; return 9; }
        u = (u << 7) | (p[i] & 0x7f);
        if (!(p[i] & 0x80)) { *v = u; return i + 1; }
    }
    return 0;
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

int gty_sqlite_same(const char *a, const char *b)
{
    while (*a && lower((uint8_t)*a) == lower((uint8_t)*b)) { a++; b++; }
    return *a == *b;
}

/* ----------------------------------------------------- the write-ahead log */

/* The log's running checksum, over a whole number of 8-byte steps. */
static void wal_sum(const uint8_t *p, size_t n, int big, uint32_t s[2])
{
    size_t i;

    for (i = 0; i + 8 <= n; i += 8) {
        uint32_t a = be32(p + i), b = be32(p + i + 4);

        if (!big) {
            a = (a >> 24) | ((a >> 8) & 0xff00) | ((a << 8) & 0xff0000) | (a << 24);
            b = (b >> 24) | ((b >> 8) & 0xff00) | ((b << 8) & 0xff0000) | (b << 24);
        }
        s[0] += a + s[1];
        s[1] += b + s[0];
    }
}

static int by_page(const void *a, const void *b)
{
    const wal_page *p = a, *q = b;

    if (p->page != q->page) return p->page < q->page ? -1 : 1;
    return p->frame < q->frame ? -1 : p->frame > q->frame;
}

/* Transactions a writer has committed and not yet copied into the database
 * are in FILE-wal, a page at a time, and a program holding the file open --
 * QGIS is the usual one -- leaves them there for as long as it likes.  The
 * database alone is then the survey as it was, and nothing in it says so.
 *
 * So the log is read, by the rule SQLite recovers one with: frames count
 * while their salt and running checksum hold, up to the last that ends a
 * transaction.  Anything past that is a write nobody finished, or left from
 * before the log was last reset, and is not part of the database. */
static void wal_open(gty_sqlite *db, const char *path)
{
    char     name[1100];
    uint8_t  hdr[WAL_HDR], *fr;
    uint32_t s[2] = { 0, 0 };
    int64_t  size, i, n, good = 0, cap = 0, len = 0, pages = 0;
    size_t   fsz = (size_t)db->page + FRAME_HDR;
    int      big;

    if (strcmp(path, "-") == 0) return;
    snprintf(name, sizeof name, "%s-wal", path);
    db->wal = gty_file_open_read(name);
    if (!db->wal) return;
    size = gty_file_size(db->wal);
    if (size < WAL_HDR || gty_file_pread(db->wal, hdr, WAL_HDR, 0) != 0) return;
    if ((be32(hdr) & ~1u) != 0x377f0682u || be32(hdr + 8) != (uint32_t)db->page)
        return;
    big = (int)(be32(hdr) & 1);
    wal_sum(hdr, 24, big, s);
    if (s[0] != be32(hdr + 24) || s[1] != be32(hdr + 28)) return;
    memcpy(db->salt, hdr + 16, 8);

    n = (size - WAL_HDR) / (int64_t)fsz;
    if (n > 0x7fffffff) n = 0x7fffffff;
    fr = gty_xmalloc(fsz);
    for (i = 0; i < n; i++) {
        if (gty_file_pread(db->wal, fr, fsz,
                           (uint64_t)WAL_HDR + (uint64_t)i * fsz) != 0) break;
        if (memcmp(fr + 8, db->salt, 8) != 0 || be32(fr) == 0) break;
        wal_sum(fr, 8, big, s);
        wal_sum(fr + FRAME_HDR, (size_t)db->page, big, s);
        if (s[0] != be32(fr + 16) || s[1] != be32(fr + 20)) break;
        if (len == cap) {
            cap = cap ? cap * 2 : 256;
            db->wp = gty_xrealloc(db->wp, (size_t)cap * sizeof *db->wp);
        }
        db->wp[len].page = be32(fr);
        db->wp[len].frame = (uint32_t)i;
        len++;
        if (be32(fr + 4)) { good = len; pages = be32(fr + 4); }
    }
    free(fr);
    if (!good) return;

    db->nwp = good;
    qsort(db->wp, (size_t)good, sizeof *db->wp, by_page);
    for (i = 0; i < good; i++)
        if (i == 0 || db->wp[i].page != db->wp[i - 1].page) db->nwal++;
    /* The size the last transaction left.  Bounded by the pages there are to
       read, since it is also the bound on how far a scan may go. */
    if (pages > db->filepages + db->nwal) pages = db->filepages + db->nwal;
    db->npages = pages;
}

/* ------------------------------------------------------------------ pages */

static int read_page(gty_sqlite *db, int64_t pg, uint8_t *out)
{
    int64_t lo = 0, hi = db->nwp;

    if (pg < 1 || pg > db->npages) return -1;

    /* The last entry not past this page is its latest frame. */
    while (lo < hi) {
        int64_t mid = (lo + hi) / 2;
        if (db->wp[mid].page <= (uint64_t)pg) lo = mid + 1; else hi = mid;
    }
    if (lo > 0 && db->wp[lo - 1].page == (uint64_t)pg) {
        uint64_t at = (uint64_t)WAL_HDR + (uint64_t)db->wp[lo - 1].frame *
                      ((uint64_t)db->page + FRAME_HDR);
        uint8_t  h[FRAME_HDR];

        /* Asked again, because a writer may have copied the log into the
           database and begun it over since it was read. */
        if (gty_file_pread(db->wal, out, (size_t)db->page, at + FRAME_HDR) != 0 ||
            gty_file_pread(db->wal, h, sizeof h, at) != 0 ||
            be32(h) != (uint64_t)pg || memcmp(h + 8, db->salt, 8) != 0)
            return -1;
        return 0;
    }
    if (pg > db->filepages) return -1;
    return gty_file_pread(db->f, out, (size_t)db->page,
                          (uint64_t)(pg - 1) * (uint64_t)db->page);
}

gty_sqlite *gty_sqlite_open(const char *path, char *err, int errsz)
{
    gty_sqlite *db;
    uint8_t     h[100];
    gty_file   *f = gty_file_open_read(path);
    int64_t     size;
    int         page;

    if (!f) {
        gty_file_why(path, err, errsz);
        return NULL;
    }
    size = gty_file_size(f);
    if (size < 100 || gty_file_pread(f, h, sizeof h, 0) != 0 ||
        memcmp(h, "SQLite format 3", 16) != 0) {
        snprintf(err, (size_t)errsz, "an SQLite database cut off in its "
                 "header");
        gty_file_close(f);
        return NULL;
    }
    page = (int)be16(h + 16);
    if (page == 1) page = 65536;
    if (page < 512 || (page & (page - 1)) || page - h[20] < 480 ||
        size < page) {
        snprintf(err, (size_t)errsz,
                 "a damaged SQLite database -- its header gives pages of %d "
                 "bytes with %d reserved, in a file of %lld",
                 page, h[20], (long long)size);
        gty_file_close(f);
        return NULL;
    }
    /* 2 and 3 are UTF-16.  Every name in the schema would have to be decoded
       before it could be looked up, for a file nobody has been seen to make:
       a GeoPackage writer has to ask for it before the first table. */
    if (be32(h + 56) > 1) {
        snprintf(err, (size_t)errsz,
                 "an SQLite database with its text in UTF-16, which this does "
                 "not read -- ogr2ogr -f GPKG out.gpkg FILE writes UTF-8");
        gty_file_close(f);
        return NULL;
    }

    db = gty_xcalloc(1, sizeof *db);
    db->f = f;
    db->page = page;
    db->usable = page - h[20];
    db->filepages = db->npages = size / page;
    /* The count is only kept by writers since 2010, which also sign it. */
    if (memcmp(h + 24, h + 92, 4) == 0 && (int64_t)be32(h + 28) > db->npages)
        db->missing = (int64_t)be32(h + 28) - db->npages;
    db->over = gty_xmalloc((size_t)page);
    wal_open(db, path);
    if (db->nwal) db->missing = 0;      /* those may be in the log */
    return db;
}

void gty_sqlite_close(gty_sqlite *db)
{
    int i;

    if (!db) return;
    for (i = 0; i < MAX_DEPTH; i++) free(db->buf[i]);
    free(db->over);
    free(db->row);
    free(db->wp);
    if (db->wal) gty_file_close(db->wal);
    gty_file_close(db->f);
    free(db);
}

int64_t gty_sqlite_damaged(const gty_sqlite *db)   { return db->damaged; }
int64_t gty_sqlite_missing(const gty_sqlite *db)   { return db->missing; }
int64_t gty_sqlite_wal_pages(const gty_sqlite *db) { return db->nwal; }

/* ------------------------------------------------------------------- rows */

typedef struct {
    gty_sqlite        *db;
    const gty_sqtable *t;
    gty_sqrow          fn;
    void              *ctx;
    gty_sqvalue       *v;
    int64_t            budget;      /* pages this scan may still visit */
} scan;

/* The big-endian integers a record stores: 1, 2, 3, 4, 6 or 8 bytes. */
static int64_t record_int(const uint8_t *p, int n)
{
    uint64_t u = (p[0] & 0x80) ? ~(uint64_t)0 : 0;
    int      i;

    for (i = 0; i < n; i++) u = (u << 8) | p[i];
    return (int64_t)u;
}

/* A record is a header of serial types and then the values, end to end.  A
   row written before ALTER TABLE added a column is short, and SQLite answers
   the column's default for what is missing. */
static int record(const scan *s, int64_t rowid, const uint8_t *p, size_t n)
{
    static const int SIZE[10] = { 0, 1, 2, 3, 4, 6, 8, 8, 0, 0 };
    const uint8_t *end = p + n, *h = p, *hend, *b;
    uint64_t hlen;
    int      k = varint(p, end, &hlen), c;

    if (!k || hlen < (uint64_t)k || hlen > n) return -1;
    h += k;
    hend = b = p + hlen;

    for (c = 0; c < s->t->ncol; c++) {
        gty_sqvalue *v = &s->v[c];
        uint64_t     st;

        memset(v, 0, sizeof *v);
        if (!s->t->col[c].stored) continue;
        if (h >= hend) {
            if (isfinite(s->t->col[c].def)) {
                v->type = GTY_SQ_REAL;
                v->d = s->t->col[c].def;
            }
            continue;
        }
        k = varint(h, hend, &st);
        if (!k) return -1;
        h += k;
        if (st < 10) {
            int sz = SIZE[st];

            if (end - b < sz) return -1;
            if (st == 7) {
                uint64_t u = (uint64_t)record_int(b, 8);

                v->type = GTY_SQ_REAL;
                memcpy(&v->d, &u, 8);
            } else if (st) {
                v->type = GTY_SQ_INT;
                v->i = st >= 8 ? (int64_t)st - 8 : record_int(b, sz);
                v->d = (double)v->i;
            }
            b += sz;
        } else {
            uint64_t len = (st - 12) / 2;

            if (st < 12 || len > (uint64_t)(end - b)) return -1;
            v->type = (st & 1) ? GTY_SQ_TEXT : GTY_SQ_BLOB;
            v->p = b;
            v->n = (size_t)len;
            b += len;
        }
        /* The column is there and holds NULL; the number is the key. */
        if (s->t->col[c].rowid && v->type == GTY_SQ_NULL) {
            v->type = GTY_SQ_INT;
            v->i = rowid;
            v->d = (double)rowid;
        }
    }
    return 0;
}

/* The rest of a row too long for its page. */
static int gather(scan *s, const uint8_t *local, size_t nlocal, size_t want,
                  int64_t next)
{
    gty_sqlite *db = s->db;
    size_t      have = nlocal;

    if (want > db->rowcap) {
        db->rowcap = want + want / 2;
        db->row = gty_xrealloc(db->row, db->rowcap);
    }
    memcpy(db->row, local, nlocal);
    while (have < want) {
        size_t n = (size_t)db->usable - 4;

        if (s->budget-- <= 0 || read_page(db, next, db->over) != 0) return -1;
        if (n > want - have) n = want - have;
        memcpy(db->row + have, db->over + 4, n);
        have += n;
        next = be32(db->over);
    }
    return 0;
}

/* Returns 1 when the callback asked to stop, -1 when this page is no use. */
static int walk(scan *s, int64_t pg, int depth)
{
    gty_sqlite    *db = s->db;
    const uint8_t *p, *end;
    size_t         at = pg == 1 ? 100 : 0, claimed = 0;
    uint32_t       n, i;
    int            leaf;

    if (depth >= MAX_DEPTH || s->budget-- <= 0) return -1;
    if (!db->buf[depth]) db->buf[depth] = gty_xmalloc((size_t)db->page);
    if (read_page(db, pg, db->buf[depth]) != 0) return -1;
    p = db->buf[depth];
    end = p + db->usable;

    if (p[at] != PG_LEAF && p[at] != PG_INTERIOR) return -1;
    leaf = p[at] == PG_LEAF;
    n = be16(p + at + 3);
    at += leaf ? 8 : 12;
    if (at + 2 * (size_t)n > (size_t)db->usable) return -1;

    for (i = 0; i <= n; i++) {
        uint32_t       off;
        const uint8_t *c;
        uint64_t       len, key = 0;
        size_t         X = (size_t)db->usable - 35, local;
        int            k, r;

        if (i == n) {
            /* An interior page has one child more than it has cells. */
            if (leaf) break;
            r = walk(s, be32(p + at - 4), depth + 1);
            if (r > 0) return 1;
            if (r < 0) db->damaged++;
            break;
        }
        off = be16(p + at + 2 * i);
        if (off + 4 > (uint32_t)db->usable) { db->damaged++; return 0; }
        c = p + off;
        if (!leaf) {
            r = walk(s, be32(c), depth + 1);
            if (r > 0) return 1;
            if (r < 0) db->damaged++;
            /* A tree that points at itself has used the scan up, and there is
               nothing to be had from asking for the rest. */
            if (s->budget <= 0) return 0;
            continue;
        }

        k = varint(c, end, &len);
        c += k;
        r = k ? varint(c, end, &key) : 0;
        c += r;
        if (!k || !r || len > MAX_ROW) { db->damaged++; return 0; }
        local = (size_t)len;
        if (len > X) {
            size_t U = (size_t)db->usable, M = (U - 12) * 32 / 255 - 23;

            local = M + ((size_t)len - M) % (U - 4);
            if (local > X) local = M;
        }
        claimed += local + (size_t)(k + r) + (len > X ? 4 : 0);
        if ((size_t)(end - c) < local + (len > X ? 4 : 0) ||
            claimed > (size_t)db->usable) {
            db->damaged++;
            return 0;
        }
        if (len > X) {
            if (len / (uint64_t)db->usable > (uint64_t)db->npages ||
                gather(s, c, local, (size_t)len, be32(c + local)) != 0) {
                db->damaged++;
                continue;
            }
            c = db->row;
        }
        if (record(s, (int64_t)key, c, (size_t)len) != 0) {
            db->damaged++;
            continue;
        }
        if (s->fn(s->ctx, (int64_t)key, s->v) != 0) return 1;
    }
    return 0;
}

int gty_sqlite_scan(gty_sqlite *db, const gty_sqtable *t, gty_sqrow fn,
                    void *ctx)
{
    scan s;
    int  r;

    if (t->root < 1 || t->without_rowid || t->ncol < 1) return -1;
    s.db = db;
    s.t = t;
    s.fn = fn;
    s.ctx = ctx;
    s.budget = db->npages;
    db->damaged = 0;
    s.v = gty_xcalloc((size_t)t->ncol, sizeof *s.v);
    r = walk(&s, t->root, 0);
    free(s.v);
    return r < 0 ? -1 : 0;
}

/* ------------------------------------------------------------- the schema */

/* The next word, name, number or mark of a CREATE TABLE statement, into out.
   Returns 'w' for a bare word, 'q' for a quoted one, the character itself
   for punctuation, and 0 at the end. */
static int token(const char **at, char *out, size_t outsz)
{
    const char *p = *at;
    size_t      n = 0;

    for (;;) {
        while (*p == ' ' || (*p >= '\t' && *p <= '\r')) p++;
        if (p[0] == '-' && p[1] == '-') {
            while (*p && *p != '\n') p++;
        } else if (p[0] == '/' && p[1] == '*') {
            const char *e = strstr(p + 2, "*/");
            p = e ? e + 2 : p + strlen(p);
        } else break;
    }
    out[0] = 0;
    if (!*p) { *at = p; return 0; }

    if (*p == '"' || *p == '`' || *p == '\'' || *p == '[') {
        char close = *p == '[' ? ']' : *p;

        for (p++; *p; p++) {
            if (*p == close) {
                if (close == ']' || p[1] != close) { p++; break; }
                p++;                        /* doubled: one of itself */
            }
            if (n + 1 < outsz) out[n++] = *p;
        }
        out[n] = 0;
        *at = p;
        return 'q';
    }
    if (*p == '_' || *p == '$' || *p == '.' || (*p & 0x80) ||
        (*p >= '0' && *p <= '9') || (lower(*p) >= 'a' && lower(*p) <= 'z')) {
        while (*p == '_' || *p == '$' || *p == '.' || (*p & 0x80) ||
               (*p >= '0' && *p <= '9') ||
               (lower(*p) >= 'a' && lower(*p) <= 'z') ||
               /* the sign inside 1e-9 */
               ((*p == '-' || *p == '+') && n > 1 && out[0] < 'A' &&
                lower(p[-1]) == 'e')) {
            if (n + 1 < outsz) out[n++] = *p;
            p++;
        }
        out[n] = 0;
        *at = p;
        return 'w';
    }
    *at = p + 1;
    return *p;
}

static int one_of(const char *w, const char *const *set)
{
    for (; *set; set++) if (gty_sqlite_same(w, *set)) return 1;
    return 0;
}

/* Enough of CREATE TABLE to name the columns, in the order a row stores
 * them.  Not a parser of SQL: what is inside a CHECK or a REFERENCES is
 * stepped over by counting parentheses, and the statement is one SQLite
 * accepted before it was ever stored. */
static int parse_columns(const char *sql, gty_sqtable *t)
{
    static const char *const TABLE[] = { "CONSTRAINT", "PRIMARY", "UNIQUE",
                                         "CHECK", "FOREIGN", NULL };
    static const char *const COLUMN[] = { "CONSTRAINT", "PRIMARY", "NOT",
        "NULL", "UNIQUE", "CHECK", "DEFAULT", "COLLATE", "REFERENCES",
        "GENERATED", "AS", NULL };
    char w[128];
    int  k, cap = 0, i;

    do k = token(&sql, w, sizeof w); while (k && k != '(');
    if (!k) return -1;

    for (;;) {
        gty_sqcolumn *c = NULL;
        int depth = 0, typed = 0, computed = 0, kept = 0, nkey = 0, neg = 0;
        int key = 0;            /* 1 after PRIMARY, 2 inside its list */
        int def = 0, desc = 0;
        char keyname[128] = { 0 };

        k = token(&sql, w, sizeof w);
        if (k != 'w' && k != 'q') return -1;
        if (k == 'q' || !one_of(w, TABLE)) {
            if (t->ncol >= MAX_COLS) return -1;
            if (t->ncol == cap) {
                cap = cap ? cap * 2 : 16;
                t->col = gty_xrealloc(t->col, (size_t)cap * sizeof *t->col);
            }
            c = &t->col[t->ncol++];
            memset(c, 0, sizeof *c);
            snprintf(c->name, sizeof c->name, "%s", w);
            c->def = NAN;
            c->stored = 1;
            k = token(&sql, w, sizeof w);
        }

        for (;; k = token(&sql, w, sizeof w)) {
            if (!k) return -1;
            if (depth == 0 && (k == ',' || k == ')')) break;
            if (k == '(') {
                if (key == 1 && !c) key = 2;
                depth++;
                def = 0;
                continue;
            }
            if (k == ')') { depth--; if (key == 2) key = 3; continue; }
            if (key == 2 && depth == 1 && (k == 'w' || k == 'q')) {
                if (!nkey++) snprintf(keyname, sizeof keyname, "%s", w);
                else if (gty_sqlite_same(w, "ASC") || gty_sqlite_same(w, "DESC"))
                    nkey--;
                continue;
            }
            if (depth) continue;
            if (def) {
                if (k == '-') { neg = 1; continue; }
                if (k == '+') continue;
                if (k == 'w' && c) {
                    char  *e;
                    double d = strtod(w, &e);
                    if (e != w && !*e) c->def = neg ? -d : d;
                }
                def = 0;
                continue;
            }
            if (k == 'w' && one_of(w, COLUMN)) {
                typed = 1;
                if (gty_sqlite_same(w, "PRIMARY")) key = 1;
                if (gty_sqlite_same(w, "DEFAULT")) { def = 1; neg = 0; }
                if (gty_sqlite_same(w, "AS")) computed = 1;
                continue;
            }
            if (k != 'w' && k != 'q') continue;
            if (c && !typed && !c->type[0]) {
                for (i = 0; w[i] && i < (int)sizeof c->type - 1; i++)
                    c->type[i] = (char)(w[i] >= 'a' && w[i] <= 'z' ? w[i] - 32
                                                                   : w[i]);
            } else if (c && !typed) {
                /* A second word.  INTEGER is only the key when it is alone. */
                if (strcmp(c->type, "INTEGER") == 0) c->type[3] = 0;
            }
            if (gty_sqlite_same(w, "STORED")) kept = 1;
            if (key == 1 && gty_sqlite_same(w, "DESC")) desc = 1;
        }

        if (c && computed && !kept) c->stored = 0;
        /* INTEGER PRIMARY KEY DESC is, by an old mistake SQLite keeps, an
           ordinary column. */
        if (c && key && !desc && strcmp(c->type, "INTEGER") == 0) c->rowid = 1;
        if (!c && nkey == 1)
            for (i = 0; i < t->ncol; i++)
                if (gty_sqlite_same(t->col[i].name, keyname) &&
                    strcmp(t->col[i].type, "INTEGER") == 0)
                    t->col[i].rowid = 1;
        if (k == ')') break;
    }
    while ((k = token(&sql, w, sizeof w)) != 0)
        if (k == 'w' && gty_sqlite_same(w, "WITHOUT")) t->without_rowid = 1;
    return t->ncol > 0 ? 0 : -1;
}

typedef struct {
    const char  *name;
    gty_sqtable *t;
    int          found;
} finding;

/* type, name, tbl_name, rootpage, sql -- the five columns of the schema. */
static int find_row(void *ctx, int64_t rowid, const gty_sqvalue *v)
{
    finding *w = ctx;
    char    *sql;
    size_t   n = strlen(w->name), i;
    int      view;

    (void)rowid;
    if (v[0].type != GTY_SQ_TEXT || v[1].type != GTY_SQ_TEXT) return 0;
    view = v[0].n == 4 && memcmp(v[0].p, "view", 4) == 0;
    if (!view && !(v[0].n == 5 && memcmp(v[0].p, "table", 5) == 0)) return 0;
    if (v[1].n != n) return 0;
    for (i = 0; i < n; i++)
        if (lower(v[1].p[i]) != lower((uint8_t)w->name[i])) return 0;

    if (view) { w->found = 1; return 1; }
    if (v[3].type != GTY_SQ_INT || v[4].type != GTY_SQ_TEXT) return 1;
    sql = gty_xmalloc(v[4].n + 1);
    memcpy(sql, v[4].p, v[4].n);
    sql[v[4].n] = 0;
    w->found = parse_columns(sql, w->t) == 0;
    w->t->root = v[3].i;
    free(sql);
    return 1;
}

int gty_sqlite_table(gty_sqlite *db, const char *name, gty_sqtable *t)
{
    gty_sqcolumn five[5];
    gty_sqtable  schema;
    finding      w;
    int          i;

    memset(t, 0, sizeof *t);
    memset(five, 0, sizeof five);
    for (i = 0; i < 5; i++) { five[i].stored = 1; five[i].def = NAN; }
    memset(&schema, 0, sizeof schema);
    schema.col = five;
    schema.ncol = 5;
    schema.root = 1;
    w.name = name;
    w.t = t;
    w.found = 0;
    if (gty_sqlite_scan(db, &schema, find_row, &w) != 0 || !w.found) {
        gty_sqlite_table_free(t);
        return -1;
    }
    return 0;
}

void gty_sqlite_table_free(gty_sqtable *t)
{
    free(t->col);
    memset(t, 0, sizeof *t);
}

int gty_sqlite_column(const gty_sqtable *t, const char *name)
{
    int i;

    for (i = 0; i < t->ncol; i++)
        if (gty_sqlite_same(t->col[i].name, name)) return i;
    return -1;
}
