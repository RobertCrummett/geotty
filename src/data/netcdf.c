/* netcdf.c -- the header and the samples of a NetCDF classic file.
 *
 * Written from "The NetCDF Classic Format Specification" (Unidata, NetCDF
 * Users Guide, appendix on file formats), which covers CDF-1, the 64-bit
 * offsets of CDF-2 and the 64-bit counts of CDF-5.
 *
 * The whole format is: a header, big-endian throughout, naming dimensions,
 * attributes and variables; then each fixed-size variable in one piece at the
 * offset the header gives; then the records, in which every variable that
 * varies along the one unlimited dimension has a slab, interleaved.
 */
#include "data/netcdf.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/cf.h"
#include "platform/platform.h"
#include "util/util.h"

/* Far past any real header; what they stop is a damaged count becoming an
   allocation. */
enum { MAX_LIST = 65536, MAX_NAME = 1024 };

/* ----------------------------------------------------- walking the header */

typedef struct {
    gty_file *f;
    uint64_t  size, at;
    int       version;
    const char *bad;               /* the first thing that went wrong      */
    uint64_t  wat;                 /* where the window starts              */
    size_t    wn;
    uint8_t   win[8192];
} cursor;

/* The next n bytes, n no more than the window; NULL once anything is wrong. */
static const uint8_t *take(cursor *c, size_t n)
{
    const uint8_t *p;

    if (c->bad) return NULL;
    if (n > c->size - c->at) {
        c->bad = "the header runs off the end of the file";
        return NULL;
    }
    if (c->at < c->wat || c->at + n > c->wat + c->wn) {
        uint64_t left = c->size - c->at;

        c->wat = c->at;
        c->wn  = left < sizeof c->win ? (size_t)left : sizeof c->win;
        if (gty_file_pread(c->f, c->win, c->wn, c->wat) != 0) {
            c->wn = 0;
            c->bad = "the header could not be read";
            return NULL;
        }
    }
    p = c->win + (c->at - c->wat);
    c->at += n;
    return p;
}

static uint64_t be(const uint8_t *p, int n)
{
    uint64_t v = 0;

    while (n-- > 0) v = v << 8 | *p++;
    return v;
}

static uint32_t take32(cursor *c)
{
    const uint8_t *p = take(c, 4);
    return p ? (uint32_t)be(p, 4) : 0;
}

/* A count or a length: 4 bytes until CDF-5 made them 8. */
static uint64_t take_count(cursor *c)
{
    int            n = c->version == 5 ? 8 : 4;
    const uint8_t *p = take(c, (size_t)n);
    return p ? be(p, n) : 0;
}

/* How many entries the list that starts here has.  An empty one is written
   as two zeros in place of its tag and its count. */
static int take_list(cursor *c, uint32_t tag)
{
    uint32_t t = take32(c);
    uint64_t n = take_count(c);

    if (c->bad) return 0;
    if (t == 0 && n == 0) return 0;
    if (t != tag) { c->bad = "the header's lists are out of order"; return 0; }
    if (n > MAX_LIST) { c->bad = "the header lists an impossible number of things"; return 0; }
    return (int)n;
}

static char *take_name(cursor *c)
{
    uint64_t n = take_count(c);
    const uint8_t *p;
    char *s;

    if (c->bad) return NULL;
    if (n == 0 || n > MAX_NAME) { c->bad = "a name has an impossible length"; return NULL; }
    p = take(c, (size_t)(n + 3) & ~(size_t)3);
    if (!p) return NULL;
    s = gty_xmalloc((size_t)n + 1);
    memcpy(s, p, (size_t)n);
    s[n] = 0;
    return s;
}

static gty_nc_type type_of(uint32_t t)
{
    static const gty_nc_type T[] = {
        GTY_NC_NONE, GTY_NC_I8,  GTY_NC_CHAR, GTY_NC_I16, GTY_NC_I32,
        GTY_NC_F32,  GTY_NC_F64, GTY_NC_U8,   GTY_NC_U16, GTY_NC_U32,
        GTY_NC_I64,  GTY_NC_U64
    };
    return t < sizeof T / sizeof T[0] ? T[t] : GTY_NC_NONE;
}

static gty_nc_att *take_atts(cursor *c, int *natts)
{
    int         n = take_list(c, 12), i;
    gty_nc_att *att;

    if (c->bad || n == 0) return NULL;
    att = gty_xcalloc((size_t)n, sizeof *att);
    *natts = n;
    for (i = 0; i < n && !c->bad; i++) {
        gty_nc_att *a = &att[i];
        uint64_t    count, bytes;
        int         sz;

        a->name = take_name(c);
        a->type = type_of(take32(c));
        count   = take_count(c);
        if (c->bad) break;
        sz = gty_nc_type_size(a->type);
        if (sz == 0) { c->bad = "an attribute is of no type NetCDF has"; break; }
        if (count > (c->size - c->at) / (uint64_t)sz) {
            c->bad = "an attribute runs off the end of the file";
            break;
        }
        bytes = count * (uint64_t)sz;

        a->total = (int64_t)count;
        if (a->type == GTY_NC_CHAR) {
            size_t kept = (size_t)GTY_MIN(count, GTY_NC_MAXTEXT);

            a->text = gty_xcalloc(kept + 1, 1);
            a->cut  = kept < count;
            if (kept && gty_file_pread(c->f, a->text, kept, c->at) != 0)
                c->bad = "an attribute could not be read";
        } else if (count) {
            size_t         kept = (size_t)GTY_MIN(count, GTY_NC_MAXNUMS);
            const uint8_t *p = take(c, kept * (size_t)sz);

            if (!p) break;
            a->num = gty_xmalloc(kept * sizeof *a->num);
            gty_nc_decode(a->type, 1, p, (size_t)sz, (int64_t)kept, a->num);
            a->n = (int)kept;
            c->at -= kept * (size_t)sz;
        }
        c->at += bytes;
        /* The padding after the last attribute of a truncated file may not
           be there; take() says so on the next read. */
        c->at += (4 - bytes % 4) % 4;
        if (c->at > c->size) c->bad = "the header runs off the end of the file";
    }
    return att;
}

/* -------------------------------------------------------------- variables */

typedef struct {
    uint64_t begin;
    uint64_t step[GTY_NC_MAXDIMS];          /* bytes from one index to the
                                               next, along each dimension   */
    int64_t  len[GTY_NC_MAXDIMS];
} nc_priv;

/* a * b, or 0 with *over set.  Every size in the header is somebody else's
   number and the products of eight of them are not to be trusted. */
static uint64_t mul(uint64_t a, uint64_t b, int *over)
{
    if (b && a > INT64_MAX / b) { *over = 1; return 0; }
    return a * b;
}

static int nc_read(gty_nc *nc, const gty_nc_var *v, const int64_t *start,
                   const int64_t *count, double *dst)
{
    const nc_priv *p = v->priv;
    int            d;

    for (d = 0; d < v->ndims; d++)
        if (start[d] < 0 || count[d] < 1 || start[d] > p->len[d] - count[d])
            return -1;
    return gty_nc_read_box(nc->f, p->begin, v->type, 1, v->ndims, p->step,
                           start, count, dst);
}

static void nc_close(gty_nc *nc)
{
    int i;
    for (i = 0; i < nc->nvars; i++) free(nc->var[i].priv);
}

/* Where each variable's samples are, once the header is known in full: a
   record is as long as every record variable in it put together, so nothing
   along the unlimited dimension can be placed before the last of them. */
static void place_variables(gty_nc *nc, int recdim, uint64_t numrecs,
                            int streaming, uint64_t size)
{
    uint64_t recsize = 0, exact = 0, firstrec = UINT64_MAX;
    int      i, d, nrec = 0, lost = 0;      /* lost: no telling how long a
                                               record is                    */

    for (i = 0; i < nc->nvars; i++) {
        gty_nc_var *v = &nc->var[i];
        nc_priv    *p = v->priv;
        uint64_t    n = (uint64_t)gty_nc_type_size(v->type);
        int         rec = v->ndims > 0 && v->dim[0] == recdim, over = 0;

        /* More dimensions than are kept, so its share of a record is one
           nobody here can work out. */
        if (v->why[0]) { lost |= rec; continue; }
        for (d = v->ndims - 1; d >= 0; d--) {
            p->step[d] = n;
            if (v->dim[d] == recdim) break;
            p->len[d] = nc->dim[v->dim[d]].len;
            n = mul(n, (uint64_t)p->len[d], &over);
        }
        if (rec) {
            nrec++;
            exact = n;
            recsize += (n + 3) & ~(uint64_t)3;
            if (p->begin < firstrec) firstrec = p->begin;
            if (over || recsize > INT64_MAX) { lost = 1; recsize = 0; }
        } else if (over) {
            snprintf(v->why, sizeof v->why, "is larger than can be addressed");
        }
    }
    /* The one case with no padding: a single record variable, whose records
       are packed even when they are an odd number of bytes. */
    if (nrec == 1) recsize = exact;

    if (streaming)
        numrecs = recsize && firstrec < size ? (size - firstrec) / recsize : 0;
    if (recdim >= 0)
        nc->dim[recdim].len = numrecs > INT64_MAX ? 0 : (int64_t)numrecs;

    for (i = 0; i < nc->nvars; i++) {
        gty_nc_var *v = &nc->var[i];
        nc_priv    *p = v->priv;
        uint64_t    end;
        int         rec = v->ndims > 0 && v->dim[0] == recdim, bad = 0;

        if (v->why[0]) continue;
        if (rec && lost) {
            snprintf(v->why, sizeof v->why,
                     "is in records whose length cannot be worked out");
            continue;
        }
        if (rec) {
            p->len[0]  = nc->dim[recdim].len;
            p->step[0] = recsize;
        }
        /* The last byte of the last sample, not of its padding, which a
           writer may leave off the end of the file. */
        end = (uint64_t)gty_nc_type_size(v->type);
        for (d = 0; d < v->ndims; d++) {
            if (p->len[d] == 0) break;
            end += mul((uint64_t)p->len[d] - 1, p->step[d], &bad);
            if (end > INT64_MAX) bad = 1;
        }
        if (d < v->ndims) continue;                /* no samples to miss */
        if (bad || p->begin > size || end > size - p->begin)
            snprintf(v->why, sizeof v->why,
                     "is cut short -- it ends past the end of the file");
    }
}

gty_raster *gty_netcdf_open(const char *path, char *err, int errsz)
{
    cursor   *c = NULL;
    gty_nc   *nc;
    gty_file *f;
    uint64_t  numrecs;
    int       i, d, recdim = -1, streaming;
    const uint8_t *p;

    f = gty_file_open_read(path);
    if (!f) {
        char why[160];
        gty_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", path, why);
        return NULL;
    }
    nc = gty_xcalloc(1, sizeof *nc);
    nc->f      = f;
    nc->netcdf = 1;
    nc->read   = nc_read;
    nc->close  = nc_close;

    c = gty_xcalloc(1, sizeof *c);
    c->f    = f;
    c->size = gty_file_size(f) > 0 ? (uint64_t)gty_file_size(f) : 0;

    p = take(c, 4);
    if (!p) goto bad;
    c->version = p[3];
    if (c->version != 1 && c->version != 2 && c->version != 5) {
        c->bad = "it is of a version that is not 1, 2 or 5";
        goto bad;
    }
    snprintf(nc->kind, sizeof nc->kind, "NetCDF classic (CDF-%d)", c->version);

    /* All ones means the writer never came back to fill it in. */
    numrecs   = take_count(c);
    streaming = numrecs == (c->version == 5 ? UINT64_MAX : UINT32_MAX);

    nc->ndims = take_list(c, 10);
    if (nc->ndims) nc->dim = gty_xcalloc((size_t)nc->ndims, sizeof *nc->dim);
    for (i = 0; i < nc->ndims && !c->bad; i++) {
        uint64_t len;

        nc->dim[i].coord = -1;
        nc->dim[i].name  = take_name(c);
        len = take_count(c);
        if (len > INT64_MAX) { c->bad = "a dimension has an impossible length"; break; }
        nc->dim[i].len = (int64_t)len;
        if (len == 0 && !c->bad) {
            if (recdim >= 0) c->bad = "it has two unlimited dimensions";
            recdim = i;
        }
    }
    if (c->bad) goto bad;

    /* The file's own attributes: a title, a history, nothing that places or
       scales a variable. */
    nc->att = take_atts(c, &nc->natts);

    nc->nvars = take_list(c, 11);
    if (nc->nvars) nc->var = gty_xcalloc((size_t)nc->nvars, sizeof *nc->var);
    for (i = 0; i < nc->nvars && !c->bad; i++) {
        gty_nc_var    *v = &nc->var[i];
        nc_priv       *pr = gty_xcalloc(1, sizeof *pr);
        uint64_t       nd;

        v->priv = pr;
        v->name = take_name(c);
        nd = take_count(c);
        if (nd > MAX_LIST) { c->bad = "a variable has an impossible number of dimensions"; break; }
        if (nd > GTY_NC_MAXDIMS)
            snprintf(v->why, sizeof v->why,
                     "has %d dimensions, and %d is the most this reads",
                     (int)nd, GTY_NC_MAXDIMS);
        for (d = 0; d < (int)nd && !c->bad; d++) {
            uint64_t id = take_count(c);

            if (c->bad) break;
            if (id >= (uint64_t)nc->ndims) {
                c->bad = "a variable lies over a dimension that is not there";
                break;
            }
            if (d > 0 && (int)id == recdim) {
                c->bad = "a variable has the unlimited dimension inside another";
                break;
            }
            if (d < GTY_NC_MAXDIMS) v->dim[d] = (int)id;
        }
        v->ndims = nd > GTY_NC_MAXDIMS ? GTY_NC_MAXDIMS : (int)nd;
        v->att   = take_atts(c, &v->natts);
        v->type  = type_of(take32(c));
        /* vsize, which is redundant and is wrong by design for a variable
           over 4 GB.  Computed from the dimensions instead. */
        (void)take_count(c);
        p = take(c, c->version == 1 ? 4 : 8);
        if (!p) break;
        pr->begin = be(p, c->version == 1 ? 4 : 8);
        if (v->type == GTY_NC_NONE) {
            c->bad = "a variable is of no type NetCDF has";
            break;
        }
        /* A variable named for the one dimension it has gives its positions. */
        if (v->ndims == 1 && v->type != GTY_NC_CHAR &&
            strcmp(v->name, nc->dim[v->dim[0]].name) == 0)
            nc->dim[v->dim[0]].coord = i;
    }
    if (c->bad) goto bad;

    place_variables(nc, recdim, numrecs, streaming, c->size);
    free(c);
    return gty_cf_open(nc, path, err, errsz);

bad:
    snprintf(err, (size_t)errsz, "%s: a damaged NetCDF file -- %s", path, c->bad);
    free(c);
    gty_nc_free(nc);
    return NULL;
}
