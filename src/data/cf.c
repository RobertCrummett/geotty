#include "data/cf.h"

#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/cftime.h"
#include "geo/proj.h"
#include "util/util.h"

#define OUT_TILE 256

/* The most bands one file is shown as, stated in :info when it bites.  A
   year of hourly fields is 8,760, and a list longer than this is not one
   anybody is going to read. */
#define MAX_BANDS 9999

/* A coordinate variable longer than this is not checked for evenness and so
   not used.  Sixty-four million positions along one axis is no real grid,
   and an unwritten HDF5 dimension of 2^60 costs nothing to declare. */
#define MAX_COORD (INT64_C(1) << 26)

/* How far a position may be from where even spacing puts it, in cells, and
   still be called even.  A Gaussian latitude axis is out by a fiftieth of a
   cell at the poles and belongs on the map; a pressure axis does not. */
#define EVEN_WITHIN 0.05

/* What :info and the readouts call degrees nobody attached a datum to.
   gty_crs_is_geographic knows it by its first word. */
#define BARE_DEGREES "degrees, datum not stated"

/* ------------------------------------------------------- types and samples */

int gty_nc_type_size(gty_nc_type t)
{
    switch (t) {
    case GTY_NC_I8:  case GTY_NC_U8:  case GTY_NC_CHAR: return 1;
    case GTY_NC_I16: case GTY_NC_U16:                   return 2;
    case GTY_NC_I32: case GTY_NC_U32: case GTY_NC_F32:  return 4;
    case GTY_NC_I64: case GTY_NC_U64: case GTY_NC_F64:  return 8;
    default:                                            return 0;
    }
}

static const char *type_name(gty_nc_type t)
{
    static const char *const N[] = {
        "", "int8", "uint8", "int16", "uint16", "int32", "uint32",
        "int64", "uint64", "float32", "float64", "char"
    };
    return N[t];
}

void gty_nc_decode(gty_nc_type t, int big, const uint8_t *src, size_t stride,
                   int64_t n, double *dst)
{
    int     sz = gty_nc_type_size(t), k;
    int64_t i;

    for (i = 0; i < n; i++, src += stride) {
        uint64_t u = 0;

        if (big) for (k = 0; k < sz; k++)      u = u << 8 | src[k];
        else     for (k = sz - 1; k >= 0; k--) u = u << 8 | src[k];
        switch (t) {
        case GTY_NC_I8:  dst[i] = (int8_t)u;  break;
        case GTY_NC_I16: dst[i] = (int16_t)u; break;
        case GTY_NC_I32: dst[i] = (int32_t)u; break;
        case GTY_NC_I64: dst[i] = (double)(int64_t)u; break;
        case GTY_NC_F32: {
            uint32_t w = (uint32_t)u;
            float    f;
            memcpy(&f, &w, sizeof f);
            dst[i] = f;
            break;
        }
        case GTY_NC_F64: memcpy(&dst[i], &u, sizeof u); break;
        default:         dst[i] = (double)u; break;
        }
    }
}

/* The largest run read in one go to pick samples out of; past it the samples
   are read one at a time. */
#define MAX_SPAN (16 << 20)

/* Walked along the innermost dimension with more than one index in the box,
   which is one read however many smaller dimensions lie inside:
   [lat][lon][band] has its samples a few bytes apart, and one read per sample
   would be 65,536 of them for a tile. */
int gty_nc_read_box(gty_file *f, uint64_t at, gty_nc_type type, int big, int nd,
                    const uint64_t *step, const int64_t *start,
                    const int64_t *count, double *dst)
{
    int      sz = gty_nc_type_size(type), k = GTY_MAX(nd - 1, 0), d;
    int64_t  i[GTY_NC_MAXDIMS] = { 0 }, run;
    uint64_t span;
    uint8_t *buf;

    if (nd < 1) {                                    /* one, with no index */
        uint8_t one[8];

        if (gty_file_pread(f, one, (size_t)sz, at) != 0) return -1;
        gty_nc_decode(type, big, one, (size_t)sz, 1, dst);
        return 0;
    }
    while (k > 0 && count[k] == 1) k--;
    run = count[k];
    if ((uint64_t)run > MAX_SPAN / step[k]) run = 1;
    span = (uint64_t)(run - 1) * step[k] + (uint64_t)sz;
    buf = malloc((size_t)span);
    if (!buf) return -1;

    for (;;) {
        uint64_t off = at;

        for (d = 0; d < nd; d++) off += (uint64_t)(start[d] + i[d]) * step[d];
        if (gty_file_pread(f, buf, (size_t)span, off) != 0) {
            free(buf);
            return -1;
        }
        gty_nc_decode(type, big, buf, (size_t)step[k], run, dst);
        dst += run;

        i[k] += run;
        for (d = k; i[d] == count[d]; d--) {
            if (d == 0) { free(buf); return 0; }
            i[d] = 0;
            i[d - 1]++;
        }
    }
}

/* -------------------------------------------------------------- the model */

static const gty_nc_att *find_att(const gty_nc_att *a, int n, const char *name)
{
    int i;
    for (i = 0; i < n; i++)
        if (a[i].name && strcmp(a[i].name, name) == 0) return &a[i];
    return NULL;
}

const gty_nc_att *gty_nc_find_att(const gty_nc_var *v, const char *name)
{
    return find_att(v->att, v->natts, name);
}

/* The text of an attribute, or "" -- never NULL, so a missing one compares
   unequal to everything instead of needing a test at every use.  One that was
   cut is as good as missing: half of a projection reads as another. */
static const char *att_text(const gty_nc_var *v, const char *name)
{
    const gty_nc_att *a = gty_nc_find_att(v, name);
    return a && a->text && !a->cut ? a->text : "";
}

static int att_num(const gty_nc_var *v, const char *name, double *out)
{
    const gty_nc_att *a = gty_nc_find_att(v, name);

    if (!a || a->n < 1 || !isfinite(a->num[0])) return 0;
    *out = a->num[0];
    return 1;
}

void gty_nc_free_atts(gty_nc_att *a, int n)
{
    int i;
    for (i = 0; a && i < n; i++) {
        free(a[i].name);
        free(a[i].num);
        free(a[i].text);
    }
    free(a);
}

void gty_nc_free(gty_nc *nc)
{
    int i;

    if (!nc) return;
    if (nc->close) nc->close(nc);
    for (i = 0; nc->dim && i < nc->ndims; i++) free(nc->dim[i].name);
    for (i = 0; nc->var && i < nc->nvars; i++) {
        free(nc->var[i].name);
        free(nc->var[i].said);
        gty_nc_free_atts(nc->var[i].att, nc->var[i].natts);
    }
    gty_nc_free_atts(nc->att, nc->natts);
    free(nc->dim);
    free(nc->var);
    gty_file_close(nc->f);
    free(nc);
}

static int64_t dim_len(const gty_nc *nc, const gty_nc_var *v, int d)
{
    return nc->dim[v->dim[d]].len;
}

/* The last part of an HDF5 path.  Names inside attributes are written
   relative to where they are, and matching on the last part finds them. */
static const char *leaf(const char *name)
{
    const char *s = strrchr(name, '/');
    return s ? s + 1 : name;
}

/* ------------------------------------------------------- what a number means */

typedef struct {
    double scale, offset;
    int    scaled;
    double wrap;                       /* added to negatives: _Unsigned     */
    double miss[4];
    int    nmiss;
    int    as_float;                   /* compare as the float32 they are   */
} meaning;

static void read_meaning(const gty_nc *nc, const gty_nc_var *v, meaning *m)
{
    static const char *const MISS[] = { "_FillValue", "missing_value" };
    double x;
    int    i, k, said = 0;

    memset(m, 0, sizeof *m);
    m->scale = 1.0;
    m->as_float = v->type == GTY_NC_F32;
    /* A scale of zero would flatten the variable to its offset, and is what
       a writer that meant "none" puts there. */
    if (att_num(v, "scale_factor", &x) && x != 0.0) m->scale = x;
    if (att_num(v, "add_offset", &x)) m->offset = x;
    m->scaled = m->scale != 1.0 || m->offset != 0.0;

    /* Classic files have no unsigned types beyond the byte, so the convention
       is to store the bits as signed and say so. */
    if (strcmp(att_text(v, "_Unsigned"), "true") == 0) {
        if (v->type == GTY_NC_I8)  m->wrap = 256.0;
        if (v->type == GTY_NC_I16) m->wrap = 65536.0;
        if (v->type == GTY_NC_I32) m->wrap = 4294967296.0;
    }

    for (i = 0; i < 2; i++) {
        const gty_nc_att *a = gty_nc_find_att(v, MISS[i]);

        if (!a) continue;
        for (k = 0; k < a->n && m->nmiss < 4; k++) {
            /* NaN is missing whether or not anybody says so. */
            if (a->num[k] != a->num[k]) { said = 1; continue; }
            m->miss[m->nmiss++] = a->num[k] < 0 ? a->num[k] + m->wrap
                                                : a->num[k];
            said = 1;
        }
    }
    /* What the library writes where nobody else did, so a file that never
       mentions a fill value still has one.  Not for bytes, where the
       documentation says every value is taken to be data. */
    if (!said && nc->netcdf) {
        double d = 0.0;

        switch (v->type) {
        case GTY_NC_I16: d = -32767.0; break;
        case GTY_NC_U16: d = 65535.0; break;
        case GTY_NC_I32: d = -2147483647.0; break;
        case GTY_NC_U32: d = 4294967295.0; break;
        case GTY_NC_I64: d = -9223372036854775806.0; break;
        case GTY_NC_U64: d = 18446744073709551614.0; break;
        case GTY_NC_F32: case GTY_NC_F64: d = 9.9692099683868690e+36; break;
        default: break;
        }
        if (d < 0) d += m->wrap;
        if (d != 0.0) m->miss[m->nmiss++] = d;
    }
}

/* A stored number as the value it stands for; NaN where it stands for none.
   Missing is asked of the stored number, which is what the convention writes
   the missing value in. */
static double meant(const meaning *m, double v)
{
    int k;

    if (v < 0) v += m->wrap;
    for (k = 0; k < m->nmiss; k++)
        if (m->as_float ? (float)v == (float)m->miss[k] : v == m->miss[k])
            return NAN;
    return m->scaled ? v * m->scale + m->offset : v;
}

/* ------------------------------------------------------------ coordinates */

static int is_degrees(const char *u, char way)
{
    /* "degrees_east" and the four other spellings CF allows, and no more: a
       bare "degrees" is also what a rotated pole's axes are in. */
    static const char *const STEM[] = { "degrees", "degree" };
    size_t      i, n;
    const char *full = way == 'E' ? "east" : "north";

    for (i = 0; i < 2; i++) {
        n = strlen(STEM[i]);
        if (strncmp(u, STEM[i], n) != 0) continue;
        u += n;
        if (*u == '_') u++;
        return strcmp(u, full) == 0 || (u[0] == way && u[1] == 0);
    }
    return 0;
}

/* 'X', 'Y', or 0 for an axis this cannot tell is either. */
static char axis_of(const gty_nc *nc, int dim)
{
    static const struct { const char *name; char axis; } STD[] = {
        { "longitude", 'X' }, { "latitude", 'Y' },
        { "projection_x_coordinate", 'X' }, { "projection_y_coordinate", 'Y' },
        { "projection_x_angular_coordinate", 'X' },
        { "projection_y_angular_coordinate", 'Y' },
        { "grid_longitude", 'X' }, { "grid_latitude", 'Y' },
        { "lon", 'X' }, { "lat", 'Y' }, { "x", 'X' }, { "y", 'Y' },
        { "Longitude", 'X' }, { "Latitude", 'Y' },
        { "easting", 'X' }, { "northing", 'Y' }
    };
    const gty_nc_dim *d = &nc->dim[dim];
    const char       *name = leaf(d->name), *std = "";
    size_t            i;

    if (d->coord >= 0) {
        const gty_nc_var *v = &nc->var[d->coord];
        const char       *a = att_text(v, "axis"), *u = att_text(v, "units");

        if (a[0] && !a[1]) {
            if (a[0] == 'X' || a[0] == 'x') return 'X';
            if (a[0] == 'Y' || a[0] == 'y') return 'Y';
            return 0;
        }
        if (is_degrees(u, 'E')) return 'X';
        if (is_degrees(u, 'N')) return 'Y';
        std = att_text(v, "standard_name");
    }
    for (i = 0; i < sizeof STD / sizeof STD[0]; i++)
        if (strcmp(std, STD[i].name) == 0 || strcmp(name, STD[i].name) == 0)
            return STD[i].axis;
    return 0;
}

/* Reads a coordinate variable and fits a line through it.  Its positions are
   the centers of the cells -- so CF says, and so GMT writes them in both of
   its registrations, node_offset saying only what the numbers were averages
   over.  Returns NULL, or what stops it being used. */
static const char *fit_axis(gty_nc *nc, int dim, double *first, double *step)
{
    const gty_nc_dim *d = &nc->dim[dim];
    const gty_nc_var *v;
    meaning           m;
    double           *buf, a, b, tol;
    int64_t           i, k, at, count;
    const char       *bad = NULL;

    if (d->coord < 0) return "has no positions";
    v = &nc->var[d->coord];
    if (v->why[0]) return "has positions that cannot be read";
    if (d->len < 2 || d->len > MAX_COORD) return "is too short or too long to place";
    read_meaning(nc, v, &m);

    count = 1;
    at = d->len - 1;
    k = 0;
    if (nc->read(nc, v, &k, &count, &a) != 0 ||
        nc->read(nc, v, &at, &count, &b) != 0)
        return "has positions that cannot be read";
    a = meant(&m, a);
    b = meant(&m, b);
    *first = a;
    *step  = (b - a) / (double)(d->len - 1);
    if (!isfinite(*step) || *step == 0.0) return "is not evenly spaced";
    tol = EVEN_WITHIN * fabs(*step);
    /* Positions kept as float32 are rounded, and at a northing of five
       million that is half a meter whatever the spacing is. */
    if (v->type == GTY_NC_F32) tol += 1.2e-7 * GTY_MAX(fabs(a), fabs(b));

    buf = malloc(4096 * sizeof *buf);
    if (!buf) return "has positions that cannot be read";
    for (at = 0; at < d->len && !bad; at += count) {
        count = GTY_MIN(d->len - at, 4096);
        if (nc->read(nc, v, &at, &count, buf) != 0) {
            bad = "has positions that cannot be read";
            break;
        }
        for (i = 0; i < count; i++)
            if (!(fabs(meant(&m, buf[i]) - (a + *step * (double)(at + i))) <= tol)) {
                bad = "is not evenly spaced";
                break;
            }
    }
    free(buf);
    return bad;
}

/* ------------------------------------------------------ the coordinate system */

/* The code hung on the whole system rather than on a part of it: every WKT
   gives its datum and its units codes too, so depth is what tells them
   apart.  WKT1 spells it AUTHORITY["EPSG","n"] and WKT2 ID["EPSG",n]. */
static int wkt_code(const char *s)
{
    int depth = 0, quoted = 0;

    for (; *s; s++) {
        if (*s == '"') quoted = !quoted;
        if (quoted) continue;
        if (*s == '[') depth++;
        if (*s == ']') depth--;
        if (depth == 1 && strncmp(s, "AUTHORITY[\"EPSG\",", 17) == 0)
            return atoi(s + (s[17] == '"' ? 18 : 17));
        if (depth == 1 && strncmp(s, "ID[\"EPSG\",", 10) == 0)
            return atoi(s + 10);
    }
    return 0;
}

/* Appends ` +key=value` from an attribute, times `by`.  Returns whether the
   attribute was there. */
static int put_param(gty_buf *b, const gty_nc_var *g, const char *att,
                     const char *key, double by)
{
    double v;

    if (!att_num(g, att, &v)) return 0;
    gty_buf_printf(b, " +%s=%.17g", key, v * by);
    return 1;
}

/* The CF names for a projection's parameters, as a PROJ string: the
   projection layer reads those already, and a second way in would be a
   second thing to get wrong.  Methods whose parameters CF and PROJ measure
   differently, or that the projection layer does not have, are left out and
   the system is then named and not placed. */
static int cf_to_proj4(const gty_nc_var *g, double unit, gty_buf *b)
{
    const char       *name = att_text(g, "grid_mapping_name");
    const gty_nc_att *sp = gty_nc_find_att(g, "standard_parallel");
    double            a, v;

    if (strcmp(name, "latitude_longitude") == 0) {
        gty_buf_puts(b, "+proj=longlat");
    } else if (strcmp(name, "transverse_mercator") == 0) {
        gty_buf_puts(b, "+proj=tmerc");
        put_param(b, g, "longitude_of_central_meridian", "lon_0", 1);
        put_param(b, g, "latitude_of_projection_origin", "lat_0", 1);
        put_param(b, g, "scale_factor_at_central_meridian", "k_0", 1);
    } else if (strcmp(name, "lambert_conformal_conic") == 0 ||
               strcmp(name, "albers_conical_equal_area") == 0) {
        if (!sp || sp->n < 1) return 0;
        gty_buf_printf(b, "+proj=%s +lat_1=%.17g +lat_2=%.17g",
                       name[0] == 'l' ? "lcc" : "aea", sp->num[0],
                       sp->n > 1 ? sp->num[1] : sp->num[0]);
        put_param(b, g, "longitude_of_central_meridian", "lon_0", 1);
        put_param(b, g, "latitude_of_projection_origin", "lat_0", 1);
    } else if (strcmp(name, "lambert_azimuthal_equal_area") == 0) {
        gty_buf_puts(b, "+proj=laea");
        put_param(b, g, "longitude_of_projection_origin", "lon_0", 1);
        put_param(b, g, "latitude_of_projection_origin", "lat_0", 1);
    } else if (strcmp(name, "polar_stereographic") == 0) {
        gty_buf_puts(b, "+proj=stere");
        if (!put_param(b, g, "straight_vertical_longitude_from_pole", "lon_0", 1))
            put_param(b, g, "longitude_of_projection_origin", "lon_0", 1);
        if (!put_param(b, g, "latitude_of_projection_origin", "lat_0", 1))
            return 0;
        if (!put_param(b, g, "standard_parallel", "lat_ts", 1))
            put_param(b, g, "scale_factor_at_projection_origin", "k_0", 1);
    } else if (strcmp(name, "stereographic") == 0) {
        gty_buf_puts(b, "+proj=stere");
        put_param(b, g, "longitude_of_projection_origin", "lon_0", 1);
        put_param(b, g, "latitude_of_projection_origin", "lat_0", 1);
        put_param(b, g, "scale_factor_at_projection_origin", "k_0", 1);
    } else if (strcmp(name, "mercator") == 0) {
        gty_buf_puts(b, "+proj=merc");
        put_param(b, g, "longitude_of_projection_origin", "lon_0", 1);
        if (!put_param(b, g, "standard_parallel", "lat_ts", 1))
            put_param(b, g, "scale_factor_at_projection_origin", "k_0", 1);
    } else if (strcmp(name, "lambert_cylindrical_equal_area") == 0) {
        gty_buf_puts(b, "+proj=cea");
        put_param(b, g, "longitude_of_central_meridian", "lon_0", 1);
        put_param(b, g, "standard_parallel", "lat_ts", 1);
    } else if (strcmp(name, "sinusoidal") == 0) {
        gty_buf_puts(b, "+proj=sinu");
        if (!put_param(b, g, "longitude_of_projection_origin", "lon_0", 1))
            put_param(b, g, "longitude_of_central_meridian", "lon_0", 1);
    } else {
        return 0;
    }
    put_param(b, g, "false_easting", "x_0", unit);
    put_param(b, g, "false_northing", "y_0", unit);
    gty_buf_printf(b, " +to_meter=%.17g", unit);

    /* The figure of the Earth, or nothing: a projection drawn on the wrong
       one is kilometers out and looks fine. */
    if (att_num(g, "semi_major_axis", &a) && a > 0.0) {
        if (att_num(g, "inverse_flattening", &v) && v > 0.0)
            gty_buf_printf(b, " +a=%.17g +rf=%.17g", a, v);
        else if (att_num(g, "semi_minor_axis", &v) && v > 0.0)
            gty_buf_printf(b, " +a=%.17g +b=%.17g", a, v);
        else if (gty_nc_find_att(g, "inverse_flattening"))
            gty_buf_printf(b, " +R=%.17g", a);        /* 0 means a sphere */
        else
            return 0;
        return 1;
    }
    return put_param(b, g, "earth_radius", "R", 1);
}

/* Meters in one of these, or 0. */
static double unit_meters(const char *u)
{
    static const struct { const char *name; double m; } U[] = {
        { "m", 1 }, { "meter", 1 }, { "meters", 1 }, { "metre", 1 },
        { "metres", 1 }, { "km", 1000 }, { "kilometer", 1000 },
        { "kilometers", 1000 }, { "kilometre", 1000 }, { "kilometres", 1000 },
        { "ft", 0.3048 }, { "foot", 0.3048 }, { "feet", 0.3048 },
        { "US_survey_foot", 1200.0 / 3937.0 }, { "us-ft", 1200.0 / 3937.0 },
        { "US survey foot", 1200.0 / 3937.0 }
    };
    size_t i;

    for (i = 0; i < sizeof U / sizeof U[0]; i++)
        if (strcmp(u, U[i].name) == 0) return U[i].m;
    return 0.0;
}

static const gty_nc_var *find_mapping(const gty_nc *nc, const gty_nc_var *v)
{
    const char *want = att_text(v, "grid_mapping");
    size_t      n = strcspn(want, ": ");
    int         i;

    if (n == 0) return NULL;
    for (i = 0; i < nc->nvars; i++) {
        const char *s = leaf(nc->var[i].name);
        if (strlen(s) == n && strncmp(s, want, n) == 0) return &nc->var[i];
    }
    return NULL;
}

/* The system `v` is in, given that its axes run over dimensions xd and yd. */
static void read_crs(const gty_nc *nc, const gty_nc_var *v, int xd, int yd,
                     gty_raster *r)
{
    const gty_nc_var *cx = &nc->var[nc->dim[xd].coord];
    const gty_nc_var *cy = &nc->var[nc->dim[yd].coord];
    const char       *ux = att_text(cx, "units"), *uy = att_text(cy, "units");
    const gty_nc_var *g = find_mapping(nc, v);
    int               degrees = is_degrees(ux, 'E') && is_degrees(uy, 'N');
    double            unit;
    gty_proj          p;
    const char       *wkt, *gname;
    char              code[32];
    gty_buf           b = { 0, 0, 0 };
    int               epsg, have = 0;

    /* "degrees" and nothing more, but standard names that say of what. */
    if (!degrees && strcmp(ux, "degrees") == 0 && strcmp(uy, "degrees") == 0 &&
        strcmp(att_text(cx, "standard_name"), "longitude") == 0 &&
        strcmp(att_text(cy, "standard_name"), "latitude") == 0)
        degrees = 1;

    if (!g) {
        if (degrees && gty_proj_from_proj4(&r->proj, "+proj=longlat",
                                           BARE_DEGREES) == 0) {
            r->has_proj = 1;
            snprintf(r->crs, sizeof r->crs, BARE_DEGREES);
        }
        return;
    }

    /* A projected system's coordinates are in meters unless their own units
       say otherwise, whatever unit the description was written in. */
    unit = *ux ? unit_meters(ux) : 1.0;
    gname = att_text(g, "grid_mapping_name");

    wkt = att_text(g, "crs_wkt");
    if (!*wkt) wkt = att_text(g, "spatial_ref");
    epsg = wkt_code(wkt);
    if (!epsg && sscanf(att_text(g, "epsg_code"), "EPSG:%d", &epsg) != 1)
        epsg = 0;

    memset(&p, 0, sizeof p);
    if (epsg > 0 && gty_proj_from_epsg(&p, epsg) == 0) {
        have = 1;
    } else if (*wkt && gty_proj_from_wkt(&p, wkt) == 0) {
        have = 1;
        epsg = 0;
    } else {
        epsg = 0;
        if (cf_to_proj4(g, unit > 0.0 ? unit : 1.0, &b) &&
            gty_proj_from_proj4(&p, b.data, *gname ? gname : NULL) == 0)
            have = 1;
        gty_buf_free(&b);
    }

    if (have && degrees != (p.kind == GTY_PROJ_LATLON)) {
        /* The description and the axes disagree about whether these are
           degrees.  The axes are what the numbers were written as. */
        have = 0;
        if (!degrees) return;
        gname = "";
    }
    if (have && p.kind != GTY_PROJ_LATLON) {
        if (unit == 0.0) {
            have = 0;                /* radians, or something never heard of */
        } else if ((p.unit > 0.0 ? p.unit : 1.0) != unit) {
            /* The code no longer names what the coordinates are in. */
            char was[sizeof p.name];

            memcpy(was, p.name, sizeof was);
            snprintf(p.name, sizeof p.name, "%.24s, in %.16s", was,
                     *ux ? ux : "m");
            p.unit = unit;
            epsg = 0;
        }
    }
    if (have) {
        if (p.kind == GTY_PROJ_LATLON && !epsg &&
            (!p.name[0] || strcmp(p.name, gname) == 0))
            snprintf(p.name, sizeof p.name, BARE_DEGREES);
        r->proj = p;
        r->has_proj = 1;
        snprintf(code, sizeof code, "EPSG:%d", epsg);
        snprintf(r->crs, sizeof r->crs, "%s", epsg ? code : p.name);
        return;
    }
    if (degrees) {
        if (gty_proj_from_proj4(&r->proj, "+proj=longlat", BARE_DEGREES) == 0)
            r->has_proj = 1;
        snprintf(r->crs, sizeof r->crs, BARE_DEGREES);
        return;
    }
    /* Named and not placed: it says what would have to be understood. */
    snprintf(r->crs, sizeof r->crs, "%s", *gname ? gname : "");
}

/* ---------------------------------------------------------------- the raster */

typedef struct {
    int     var;
    int64_t step;                      /* which index of the leading ones   */
    char    name[128];
} cf_band;

typedef struct {
    gty_nc  *nc;
    cf_band *band;
    int      cur;
    meaning  m;                        /* of the band being shown           */
    int      xd, yd;                   /* dimensions the picture lies over  */
    int      flipx, flipy;
    int      flat;                     /* GMT's old grids: one dimension,
                                          rows end to end from the north    */
} cf_impl;

/* Which of a variable's own dimensions is `dim`. */
static int place_of(const gty_nc_var *v, int dim)
{
    int d;
    for (d = v->ndims - 1; d > 0; d--)
        if (v->dim[d] == dim) break;
    return d;
}

static int cf_read_tile(gty_raster *r, int level, int64_t tx, int64_t ty,
                        float *dst)
{
    cf_impl          *im = r->impl;
    const cf_band    *b = &im->band[im->cur];
    const gty_nc_var *v = &im->nc->var[b->var];
    int64_t           n = (int64_t)r->tile_w * r->tile_h, i, j;
    int64_t           x0 = tx * r->tile_w, y0 = ty * r->tile_h, w, h;
    int64_t           start[GTY_NC_MAXDIMS] = { 0 }, count[GTY_NC_MAXDIMS];
    double           *buf;
    int               rc = 0;

    for (i = 0; i < n; i++) dst[i] = (float)NAN;
    if (level != 0) return -1;
    if (x0 >= r->width || y0 >= r->height) return 0;
    w = GTY_MIN(r->width - x0, r->tile_w);
    h = GTY_MIN(r->height - y0, r->tile_h);
    buf = malloc((size_t)(w * h) * sizeof *buf);
    if (!buf) return -1;

    if (im->flat) {
        for (j = 0; j < h && rc == 0; j++) {
            start[0] = (y0 + j) * r->width + x0;
            count[0] = w;
            rc = im->nc->read(im->nc, v, start, count, buf + j * w);
        }
    } else {
        int64_t rest = b->step;
        int     px = place_of(v, im->xd), py = place_of(v, im->yd), d;

        for (d = v->ndims - 1; d >= 0; d--) {
            int64_t len = dim_len(im->nc, v, d);

            count[d] = 1;
            if (d == px || d == py) continue;
            start[d] = rest % len;
            rest /= len;
        }
        start[px] = im->flipx ? r->width - x0 - w : x0;
        start[py] = im->flipy ? r->height - y0 - h : y0;
        count[px] = w;
        count[py] = h;
        rc = im->nc->read(im->nc, v, start, count, buf);
        if (rc == 0)
            for (j = 0; j < h; j++)
                for (i = 0; i < w; i++) {
                    int64_t fx = im->flipx ? w - 1 - i : i;
                    int64_t fy = im->flipy ? h - 1 - j : j;

                    dst[j * r->tile_w + i] = (float)meant(&im->m,
                        buf[px > py ? fy * w + fx : fx * h + fy]);
                }
    }
    if (rc == 0 && im->flat)
        for (j = 0; j < h; j++)
            for (i = 0; i < w; i++)
                dst[j * r->tile_w + i] = (float)meant(&im->m, buf[j * w + i]);
    free(buf);
    return rc == 0 ? 0 : -1;
}

static int cf_select_band(gty_raster *r, int band)
{
    cf_impl          *im = r->impl;
    const gty_nc_var *v = &im->nc->var[im->band[band].var];
    const gty_nc_att *a = gty_nc_find_att(v, "actual_range");
    int               d;

    im->cur = band;
    read_meaning(im->nc, v, &im->m);
    r->scaled = im->m.scaled;
    r->scale  = im->m.scale;
    r->offset = im->m.offset;
    r->has_nodata = im->m.nmiss > 0;
    r->nodata = im->m.nmiss ? im->m.miss[0] : 0.0;
    r->dt = gty_nc_type_size(v->type) > 4 ? GTY_DT_F64 : GTY_DT_F32;
    snprintf(r->dtname, sizeof r->dtname, "%s", type_name(v->type));

    /* The range the file gives, when it is a range of this picture: one that
       covers fifty levels of the atmosphere is not, and writers disagree on
       whether that of a packed variable is packed.  Nor is one of 1e-317 to
       1e-314 any range at all: that is a writer's integers read as doubles,
       and a survey of Colorado was drawn in one color for it. */
    r->has_range = 0;
    if (a && a->n >= 2 && !r->scaled && isfinite(a->num[0]) &&
        isfinite(a->num[1]) && a->num[1] - a->num[0] >= DBL_MIN) {
        int64_t others = 1;

        for (d = 0; !im->flat && d < v->ndims; d++)
            if (v->dim[d] != im->xd && v->dim[d] != im->yd)
                others *= dim_len(im->nc, v, d);
        if (others == 1) {
            r->has_range = 1;
            r->vmin = a->num[0];
            r->vmax = a->num[1];
        }
    }
    return 0;
}

static const char *cf_band_name(const gty_raster *r, int band)
{
    return ((const cf_impl *)r->impl)->band[band].name;
}

static void cf_close(gty_raster *r)
{
    cf_impl *im = r->impl;

    if (im) {
        gty_nc_free(im->nc);
        free(im->band);
        free(im);
    }
    free(r);
}

static const gty_raster_ops CF_OPS = {
    cf_read_tile, cf_close, cf_select_band, cf_band_name
};

/* ------------------------------------------------ what it says about itself */

/* What opening may cost beyond the picture: how many variables are asked for
   their values, and how many bytes may be unpacked to answer.  A radar volume
   has a few hundred numbers beside its sweeps; a chunk is megabytes when a
   writer let the library choose. */
enum { MOST_ASKED = 512, MOST_UNPACKED = 8 << 20 };

static void put_number(gty_buf *b, gty_nc_type t, double v)
{
    char s[40];

    if (t == GTY_NC_F32) {
        snprintf(s, sizeof s, "%.7g", v);
    } else if (t == GTY_NC_F64) {
        snprintf(s, sizeof s, "%.15g", v);
        if (strtod(s, NULL) != v) snprintf(s, sizeof s, "%.17g", v);
    } else {
        snprintf(s, sizeof s, "%.0f", v);
    }
    gty_buf_puts(b, s);
}

/* Attributes that say how the file is put together, or that :info has already
   said the meaning of.  A missing value is said there once, so one that is
   another number is not one of these. */
static int plumbing(const gty_nc_var *v, const gty_nc_att *a, const meaning *m)
{
    static const char *const N[] = {
        "_Netcdf4Dimid", "_Netcdf4Coordinates", "_nc3_strict", "_FillValue",
        "scale_factor", "add_offset", "DIMENSION_LIST", "REFERENCE_LIST"
    };
    int i;

    if (strcmp(a->name, "missing_value") == 0)
        return a->n == 1 && m->nmiss && a->num[0] == m->miss[0];
    if (strcmp(a->name, "CLASS") == 0 || strcmp(a->name, "NAME") == 0)
        return strcmp(att_text(v, "CLASS"), "DIMENSION_SCALE") == 0;
    for (i = 0; i < GTY_COUNT(N); i++)
        if (strcmp(a->name, N[i]) == 0)
            return a->text == NULL || a->name[0] == '_';
    return 0;
}

/* NASA's own notation, which HDF-EOS keeps a description of the whole file
   in: thousands of characters of GROUP = x, KEY = value and END_GROUP = x.
   Each group becomes an entry of what is directly in it.  Returns 0 for text
   that is something else. */
static int say_odl(gty_meta **m, const char *key, const char *s)
{
    enum { DEEP = 8 };
    char    at[DEEP][48];
    int     d = 0, any = 0;
    gty_buf b = { 0, 0, 0 };

    if (!strstr(s, "END_GROUP")) return 0;
    while (*s) {
        const char *e = s + strcspn(s, "\r\n"), *eq, *v;
        int         open, close;

        s += strspn(s, " \t");
        eq = s < e ? memchr(s, '=', (size_t)(e - s)) : NULL;
        open  = strncmp(s, "GROUP", 5) == 0 || strncmp(s, "OBJECT", 6) == 0;
        close = strncmp(s, "END_", 4) == 0;
        if ((open && eq) || close) {
            if (b.len) {
                char k[128];

                /* The grid it is about and the field itself.  What stands
                   round the grid and between the two only names kinds. */
                snprintf(k, sizeof k, "%s%s%s%s%s", leaf(key),
                         d > 0 ? "/" : "", d > 0 ? at[GTY_MIN(d - 1, 1)] : "",
                         d > 2 ? "/" : "", d > 2 ? at[GTY_MIN(d, DEEP) - 1] : "");
                gty_meta_addn(m, k, b.data, b.len);
                gty_buf_clear(&b);
                any = 1;
            }
            if (open) {
                v = eq + 1 + strspn(eq + 1, " \t\"");
                snprintf(at[GTY_MIN(d, DEEP - 1)], sizeof at[0], "%.*s",
                         (int)GTY_MIN((size_t)GTY_MAX(e - v, 0),
                                      strcspn(v, " \t\"\r\n")), v);
                d++;
            } else if (d > 0) {
                d--;
            }
        } else if (eq && strncmp(s, "NUM_VAL", 7) != 0) {
            v = eq + 1;
            if (b.len) gty_buf_puts(&b, ", ");
            if (strncmp(s, "VALUE", 5) == 0) {
                s = v + strspn(v, " \"");
                gty_buf_append(&b, s, GTY_MIN((size_t)GTY_MAX(e - s, 0),
                                              strcspn(s, "\"\r\n")));
            } else {
                gty_buf_append(&b, s, (size_t)(e - s));
            }
        } else if (!eq && e > s && b.len) {
            gty_buf_append(&b, s, (size_t)(e - s));
        }
        s = e + strspn(e, "\r\n");
    }
    gty_buf_free(&b);
    return any;
}

static void say_text(gty_meta **m, const char *key, const char *s)
{
    if (!say_odl(m, key, s)) gty_meta_add(m, key, s);
}

/* `of` is the variable an attribute belongs to, or "" for the file's. */
static void say_att(gty_meta **m, const char *of, const gty_nc_att *a)
{
    char    key[256];
    gty_buf b = { 0, 0, 0 };
    int     i;

    /* A key is cut to 96, and the end is the part that says what it is. */
    if (strlen(of) + strlen(a->name) > 90) of = leaf(of);
    snprintf(key, sizeof key, "%.*s%s%.120s",
             GTY_MAX(90 - (int)strlen(a->name), 0), of, *of ? "/" : "", a->name);
    if (a->text) { say_text(m, key, a->text); return; }
    for (i = 0; i < a->n && b.len < GTY_META_MAXVALUE; i++) {
        if (i) gty_buf_puts(&b, ", ");
        put_number(&b, a->type, a->num[i]);
    }
    if (i < a->total && b.len < GTY_META_MAXVALUE)
        gty_buf_printf(&b, ", ... %lld in all", (long long)a->total);
    if (b.len) gty_meta_addn(m, key, b.data, b.len);
    gty_buf_free(&b);
}

/* The unit of a variable, however its writer spelled the word. */
static const gty_nc_att *unit_att(const gty_nc_var *v)
{
    static const char *const N[] = { "units", "Units", "UNITS", "unit", "Unit" };
    int i;

    for (i = 0; i < GTY_COUNT(N); i++) {
        const gty_nc_att *a = gty_nc_find_att(v, N[i]);
        if (a && a->text && a->text[0]) return a;
    }
    return NULL;
}

/* The unit in a few characters, or "" where there is none worth writing after
   a number: "1", "level", "yyyymm", or a sentence. */
static const char *short_unit(const gty_nc_var *v)
{
    const gty_nc_att *a = unit_att(v);
    gty_meta         *m = NULL;
    int               ok;

    if (!a || strlen(a->text) > 16 || gty_cf_is_time(a->text)) return "";
    if (strncmp(a->text, "level", 5) == 0 || strncmp(a->text, "yyyy", 4) == 0 ||
        strncmp(a->text, "YYYY", 4) == 0) return "";
    gty_meta_unit(&m, 0, a->text);
    ok = gty_meta_unit_of(m, 0) != NULL;
    gty_meta_free(m);
    return ok ? a->text : "";
}

/* One value of a coordinate as somebody would say it: a date, or a number.
   Returns whether it is a date. */
static int put_value(gty_buf *b, const gty_nc_var *v, const meaning *m, double x)
{
    const gty_nc_att *u = gty_nc_find_att(v, "units");
    char              t[48];

    if (u && u->text &&
        gty_cf_time(x, m->as_float ? fabs(x) * 6e-8 : 0.0, u->text,
                    att_text(v, "calendar"), t, sizeof t)) {
        gty_buf_puts(b, t);
        return 1;
    }
    /* Twelve digits, so that a tenth is written as one. */
    if (m->scaled || v->type == GTY_NC_F64) gty_buf_printf(b, "%.12g", x);
    else put_number(b, v->type, x);
    return 0;
}

/* The strings in an array of characters, whose last dimension is their
   length. */
static void put_chars(gty_nc *nc, const gty_nc_var *v, int64_t n, gty_buf *b)
{
    int64_t start[GTY_NC_MAXDIMS] = { 0 }, count[GTY_NC_MAXDIMS], i, k, wide = 1;
    double *x = gty_xmalloc((size_t)n * sizeof *x);
    int     d;

    for (d = 0; d < v->ndims; d++) wide = count[d] = dim_len(nc, v, d);
    if (nc->read(nc, v, start, count, x) == 0)
        for (i = 0; i < n; i += wide) {
            int64_t end = i + wide;

            while (end > i && (x[end - 1] == 0.0 || x[end - 1] == ' ')) end--;
            if (end > i && b->len) gty_buf_puts(b, ", ");
            for (k = i; k < end && x[k] != 0.0; k++) {
                char c = (char)(int)x[k];
                gty_buf_append(b, &c, 1);
            }
        }
    free(x);
}

/* A line for a variable that is not one of the bands: how it is shaped, in
   what units, and -- when there are few enough of them -- its values. */
static void say_var(gty_nc *nc, gty_meta **m, int which, int *asked, int64_t *spent)
{
    const gty_nc_var *v = &nc->var[which];
    const gty_nc_att *u = unit_att(v);
    const char       *key = strlen(v->name) > 90 ? leaf(v->name) : v->name;
    gty_buf           b = { 0, 0, 0 };
    meaning           mean;
    int64_t           n = 1, i;
    int               d, date = 0, coord = 0, all;

    if (u && strcmp(u->text, "1") == 0) u = NULL;
    if (v->said) { say_text(m, key, v->said); return; }
    if (v->type == GTY_NC_NONE && !v->what) return;
    /* Somewhere to hang the attributes of a projection, and its value is
       whatever happened to be written there. */
    if (gty_nc_find_att(v, "grid_mapping_name") || gty_nc_find_att(v, "crs_wkt") ||
        gty_nc_find_att(v, "spatial_ref")) return;

    for (d = 0; d < v->ndims; d++) {
        int64_t len = dim_len(nc, v, d);
        n = len && n > MAX_COORD ? n : n * len;
        coord |= nc->dim[v->dim[d]].coord == which;
    }
    if (v->type == GTY_NC_CHAR && n > 0 && n <= GTY_META_MAXVALUE && !v->why[0] &&
        v->ndims && ++*asked <= MOST_ASKED) {
        put_chars(nc, v, n, &b);
        if (b.len) gty_meta_addn(m, key, b.data, b.len);
        gty_buf_free(&b);
        return;
    }

    read_meaning(nc, v, &mean);
    all = n <= 8;
    if (v->type != GTY_NC_NONE && v->type != GTY_NC_CHAR && !v->why[0] && n > 0 &&
        (all || (coord && v->ndims == 1)) && *asked < MOST_ASKED &&
        *spent + v->lump <= MOST_UNPACKED) {
        int64_t at[GTY_NC_MAXDIMS] = { 0 }, count[GTY_NC_MAXDIMS];
        double  x[8];

        ++*asked;
        *spent += v->lump;
        for (d = 0; d < v->ndims; d++) count[d] = all ? dim_len(nc, v, d) : 1;
        if (nc->read(nc, v, at, count, x) == 0 && !all) {
            *spent += v->lump;
            at[0] = n - 1;
            all = nc->read(nc, v, at, count, x + 1) == 0 ? -1 : 0;
        }
        for (i = 0; all && i < (all < 0 ? 2 : n); i++) {
            if (i) gty_buf_puts(&b, all < 0 ? " to " : ", ");
            date = put_value(&b, v, &mean, meant(&mean, x[i]));
        }
        if (b.len && !date && u) gty_buf_printf(&b, " %s", u->text);
        if (b.len && date && all > 0 && n == 1) {
            gty_buf_puts(&b, " (");
            put_number(&b, v->type, x[0]);
            gty_buf_printf(&b, " %s)", u->text);
        }
        if (all > 0 && b.len && n == 1) goto say;
    }
    {
        gty_buf s = { 0, 0, 0 };

        gty_buf_puts(&s, v->what ? v->what : type_name(v->type));
        for (d = 0; d < v->ndims; d++) {
            const char *dn = leaf(nc->dim[v->dim[d]].name);

            gty_buf_puts(&s, d ? ", " : " [");
            /* dim3 is a name this made up. */
            if (strncmp(dn, "dim", 3) != 0) gty_buf_printf(&s, "%.40s ", dn);
            gty_buf_printf(&s, "%lld", (long long)dim_len(nc, v, d));
        }
        if (v->ndims) gty_buf_puts(&s, "]");
        if (b.len) gty_buf_printf(&s, ", %.*s", (int)b.len, b.data);
        if (u && (!b.len || date)) gty_buf_printf(&s, ", %.200s", u->text);
        if (v->why[0]) gty_buf_printf(&s, "; %s", v->why);
        gty_buf_free(&b);
        b = s;
    }
say:
    gty_meta_addn(m, key, b.data, b.len);
    gty_buf_free(&b);
}

/* Everything the file says, in the file's order: what is said of the whole of
   it, then each variable -- a line for it where it is not a band, and what is
   said of it. */
static void describe(gty_nc *nc, gty_raster *r)
{
    const cf_impl *im = r->impl;
    int           *band = gty_xcalloc((size_t)nc->nvars + 1, sizeof *band);
    int            i, k, asked = 0;
    int64_t        spent = 0;

    for (i = r->nbands - 1; i >= 0; i--) band[im->band[i].var] = i + 1;
    for (i = 0; i < r->nbands; i++) {
        const gty_nc_att *u = unit_att(&nc->var[im->band[i].var]);
        if (u) gty_meta_unit(&r->meta, i, u->text);
    }
    for (k = 0; k < nc->natts; k++)
        if (nc->att[k].name && strcmp(nc->att[k].name, "_nc3_strict") != 0)
            say_att(&r->meta, "", &nc->att[k]);
    for (i = 0; i < nc->nvars; i++) {
        const gty_nc_var *v = &nc->var[i];
        const gty_nc_att *u = unit_att(v);
        meaning           m;

        read_meaning(nc, v, &m);
        if (!band[i]) say_var(nc, &r->meta, i, &asked, &spent);
        /* A unit that is no unit, or too long to stand after a number. */
        else if (u && !gty_raster_unit(r, band[i] - 1)) u = NULL;
        for (k = 0; k < v->natts; k++)
            if (v->att[k].name && &v->att[k] != u && !plumbing(v, &v->att[k], &m))
                say_att(&r->meta, v->name, &v->att[k]);
    }
    free(band);
}

/* --------------------------------------------------- choosing what to show */

/* Whether `list`, the text of an attribute, names this variable. */
static int names_it(const char *list, const char *name)
{
    size_t n = strlen(name);

    while (*list) {
        size_t k = strcspn(list, " \t\n");
        if (k == n && strncmp(list, name, n) == 0) return 1;
        list += k;
        list += strspn(list, " \t\n");
    }
    return 0;
}

/* Marks the variables that describe others: the edges of cells, and
   positions given sample by sample.  Both have two dimensions and neither is
   what the file is for. */
static void mark_helpers(const gty_nc *nc, char *helper)
{
    static const char *const BY[] = { "bounds", "climatology", "coordinates" };
    int i, j, k;

    for (i = 0; i < nc->nvars; i++)
        for (k = 0; k < 3; k++) {
            const char *list = att_text(&nc->var[i], BY[k]);

            if (!*list) continue;
            for (j = 0; j < nc->nvars; j++)
                if (j != i && names_it(list, leaf(nc->var[j].name)))
                    helper[j] = 1;
        }
}

/* The two dimensions a variable would be drawn over.  Returns 0 when it is
   not a picture; otherwise how good the evidence is that it is a map. */
static int picture(const gty_nc *nc, const gty_nc_var *v, int *xd, int *yd)
{
    int d, x = -1, y = -1, last = -1, prev = -1;

    if (v->type == GTY_NC_CHAR || v->type == GTY_NC_NONE) return 0;
    for (d = 0; d < v->ndims; d++) {
        char ax;

        if (dim_len(nc, v, d) == 0) return 0;
        if (dim_len(nc, v, d) < 2) continue;
        ax = axis_of(nc, v->dim[d]);
        if (ax == 'X') x = v->dim[d];
        if (ax == 'Y') y = v->dim[d];
        prev = last;
        last = v->dim[d];
    }
    if (x >= 0 && y >= 0) { *xd = x; *yd = y; return 3; }
    if (prev < 0) return 0;
    *xd = last;
    *yd = prev;
    return 1 + (nc->dim[last].coord >= 0 && nc->dim[prev].coord >= 0);
}

/* How many pictures one variable holds, saturating. */
static int64_t steps_of(const gty_nc *nc, const gty_nc_var *v, int xd, int yd)
{
    int64_t n = 1;
    int     d;

    for (d = 0; d < v->ndims; d++) {
        if (v->dim[d] == xd || v->dim[d] == yd) continue;
        if (dim_len(nc, v, d) > MAX_BANDS) return INT32_MAX;
        n = GTY_MIN(n * dim_len(nc, v, d), INT32_MAX);
    }
    return n;
}

/* Whether a variable is about the others: how far to trust a sample, or where
   it is.  It is a band like the rest and comes after them, so that a file does
   not open on its own footnotes.  JPSS puts QF1_VIIRSMBANDSDR in front of
   Radiance because Q comes before R. */
static int is_aside(const gty_nc_var *v)
{
    static const char *const IN[]  = { "quality", "flag", "precision",
                                       "uncertainty", "error" };
    static const char *const END[] = { "_qc", "_qa", "latitude", "longitude" };
    static const char *const PRE[] = { "qf", "dqf", "qc_", "qa_" };
    const char *std = att_text(v, "standard_name"), *u = att_text(v, "units");
    char        s[128];
    size_t      n;
    int         i;

    if (is_degrees(u, 'E') || is_degrees(u, 'N')) return 1;
    if (strcmp(std, "latitude") == 0 || strcmp(std, "longitude") == 0 ||
        strstr(std, "flag"))
        return 1;
    snprintf(s, sizeof s, "%s", leaf(v->name));
    for (n = 0; s[n]; n++)
        if (s[n] >= 'A' && s[n] <= 'Z') s[n] = (char)(s[n] - 'A' + 'a');
    for (i = 0; i < GTY_COUNT(IN); i++)
        if (strstr(s, IN[i])) return 1;
    for (i = 0; i < GTY_COUNT(PRE); i++)
        if (strncmp(s, PRE[i], strlen(PRE[i])) == 0) return 1;
    for (i = 0; i < GTY_COUNT(END); i++) {
        size_t k = strlen(END[i]);
        if (n >= k && strcmp(s + n - k, END[i]) == 0) return 1;
    }
    return 0;
}

/* What a variable is called in a band's name: all of an HDF5 path when there
   is room for it, and otherwise the end, which is the part that says what it
   is -- unless another ends the same way. */
static const char *called(const gty_nc *nc, int var)
{
    const char *name = nc->var[var].name, *s = leaf(name);
    int         i;

    if (strlen(name) <= 40) return name;
    for (i = 0; i < nc->nvars; i++)
        if (i != var && nc->var[i].type != GTY_NC_NONE &&
            strcmp(leaf(nc->var[i].name), s) == 0) return name;
    return s;
}

/* "t2m 2001-01-01 level=850 hPa": the variable, and the position along each
   leading dimension it has more than one of.  A date needs no telling what it
   is, unless there are two.  A dimension with no positions is given by index,
   in brackets, so that the two cannot be taken for each other. */
static void name_band(gty_nc *nc, const cf_impl *im, cf_band *b, const char *base)
{
    const gty_nc_var *v = &nc->var[b->var];
    int64_t           idx[GTY_NC_MAXDIMS] = { 0 }, rest = b->step;
    gty_buf           s = { 0, 0, 0 };
    size_t            keep;
    int               d, times = 0;

    for (d = v->ndims - 1; !im->flat && d >= 0; d--) {
        const gty_nc_dim *dm = &nc->dim[v->dim[d]];

        if (v->dim[d] == im->xd || v->dim[d] == im->yd) continue;
        if (dm->len > 1 && dm->coord >= 0)
            times += gty_cf_is_time(att_text(&nc->var[dm->coord], "units"));
        idx[d] = rest % dim_len(nc, v, d);
        rest  /= dim_len(nc, v, d);
    }
    for (d = 0; !im->flat && d < v->ndims; d++) {
        const gty_nc_dim *dm = &nc->dim[v->dim[d]];
        const char       *dn = leaf(dm->name);
        int64_t           one = 1;
        double            x;

        if (v->dim[d] == im->xd || v->dim[d] == im->yd || dm->len < 2) continue;
        if (dm->coord >= 0 && !nc->var[dm->coord].why[0] &&
            nc->read(nc, &nc->var[dm->coord], &idx[d], &one, &x) == 0) {
            const gty_nc_var *cv = &nc->var[dm->coord];
            const char       *u = short_unit(cv);
            gty_buf           t = { 0, 0, 0 };
            meaning           m;
            int               date;

            read_meaning(nc, cv, &m);
            date = put_value(&t, cv, &m, meant(&m, x));
            if (date && times == 1) gty_buf_printf(&s, " %s", t.data);
            else gty_buf_printf(&s, " %.24s=%s%s%s", dn, t.data, *u ? " " : "", u);
            gty_buf_free(&t);
        } else {
            gty_buf_printf(&s, " %.24s[%lld]", dn, (long long)idx[d]);
        }
    }
    /* Where it does not all fit, it is the variable that gives way: what
       comes after it is all that tells one band of it from the next. */
    keep = s.len < sizeof b->name - 24 ? sizeof b->name - s.len : 24;
    gty_utf8_copy_str(b->name, keep, base);
    keep = strlen(b->name);
    if (s.len) gty_utf8_copy(b->name + keep, sizeof b->name - keep, s.data, s.len);
    gty_buf_free(&s);
}

static void add_band(gty_raster *r, cf_impl *im, int var, int64_t step,
                     const char *base)
{
    cf_band *b;

    if (r->nbands % 256 == 0)
        im->band = gty_xrealloc(im->band,
                                ((size_t)r->nbands + 256) * sizeof *im->band);
    b = &im->band[r->nbands++];
    b->var  = var;
    b->step = step;
    name_band(im->nc, im, b, base);
}

/* Appends to what :info says of how the file is stored. */
static void note(gty_raster *r, const char *fmt, ...)
{
    size_t  at = strlen(r->detail);
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(r->detail + at, sizeof r->detail - at, fmt, ap);
    va_end(ap);
}

/* A grid GMT wrote before it took up COARDS, and still writes as `=cf`: the
   samples in one dimension, rows from the north, and everything about them
   in five variables of two numbers.  Here node_offset does matter, because
   x_range is the range of the nodes in one registration and of the edges in
   the other. */
static int open_flat(gty_nc *nc, gty_raster *r, cf_impl *im)
{
    static const char *const NAME[] = { "z", "dimension", "x_range", "y_range" };
    int     at[4], i, k;
    double  got[4][2], node = 0.0, dx, dy;
    int64_t zero = 0, two = 2;

    for (k = 0; k < 4; k++) {
        for (i = 0; i < nc->nvars; i++)
            if (strcmp(nc->var[i].name, NAME[k]) == 0) break;
        if (i == nc->nvars || nc->var[i].ndims != 1 || nc->var[i].why[0])
            return 0;
        at[k] = i;
        if (k == 0) continue;
        if (dim_len(nc, &nc->var[i], 0) != 2 ||
            nc->read(nc, &nc->var[i], &zero, &two, got[k]) != 0)
            return 0;
    }
    for (k = 0; k < 2; k++)
        if (!(got[1][k] >= 1.0 && got[1][k] <= INT32_MAX)) return 0;
    r->width  = (int64_t)got[1][0];
    r->height = (int64_t)got[1][1];
    if (r->width * r->height != dim_len(nc, &nc->var[at[0]], 0)) return 0;

    att_num(&nc->var[at[0]], "node_offset", &node);
    dx = (got[2][1] - got[2][0]) / (double)(r->width - (node == 0.0));
    dy = (got[3][1] - got[3][0]) / (double)(r->height - (node == 0.0));
    im->flat = 1;
    if (isfinite(dx) && isfinite(dy) && dx > 0.0 && dy > 0.0) {
        r->gt.a[0] = got[2][0] - (node == 0.0 ? dx / 2.0 : 0.0);
        r->gt.a[1] = dx;
        r->gt.a[3] = got[3][1] + (node == 0.0 ? dy / 2.0 : 0.0);
        r->gt.a[5] = -dy;
    }
    add_band(r, im, at[0], 0, "z");
    note(r, ", GMT's old one-dimensional grid");
    return 1;
}

/* Places the grid, or says in :info why it is not placed. */
static void place(gty_nc *nc, gty_raster *r, cf_impl *im)
{
    const gty_nc_var *v = &nc->var[im->band[0].var];
    double            x = 0.0, y = 0.0, dx = 1.0, dy = 1.0;
    const char       *bad;
    int               which = im->xd;

    bad = fit_axis(nc, im->xd, &x, &dx);
    if (!bad) bad = fit_axis(nc, which = im->yd, &y, &dy);
    if (bad) {
        if (*att_text(v, "coordinates") && nc->dim[which].coord < 0)
            note(r, "; not placed, its positions are arrays (%.40s)",
                 att_text(v, "coordinates"));
        else
            note(r, "; not placed, %.24s %s", leaf(nc->dim[which].name), bad);
        /* Which way up is a question of its own.  Uneven latitudes still say
           which end is north.  With nothing said, a NetCDF variable has its
           first row at the bottom, which is where GDAL and ncview put it, and
           an HDF5 array has it at the top, which is where images start. */
        im->flipy = nc->netcdf;
        if (nc->dim[im->yd].coord >= 0) {
            const gty_nc_var *cy = &nc->var[nc->dim[im->yd].coord];
            int64_t           one = 1, end = r->height - 1, zero = 0;

            if (!cy->why[0] && nc->read(nc, cy, &zero, &one, &y) == 0 &&
                nc->read(nc, cy, &end, &one, &dy) == 0)
                im->flipy = dy > y;
        }
        return;
    }
    im->flipx = dx < 0.0;
    im->flipy = dy > 0.0;
    if (im->flipx) x += dx * (double)(r->width - 1);
    if (im->flipy) y += dy * (double)(r->height - 1);
    r->gt.a[1] = fabs(dx);
    r->gt.a[5] = -fabs(dy);
    r->gt.a[0] = x - fabs(dx) / 2.0;
    r->gt.a[3] = y + fabs(dy) / 2.0;
    read_crs(nc, v, im->xd, im->yd, r);
}

gty_raster *gty_cf_open(gty_nc *nc, const char *path, char *err, int errsz)
{
    gty_raster *r  = gty_xcalloc(1, sizeof *r);
    cf_impl    *im = gty_xcalloc(1, sizeof *im);
    char       *helper = gty_xcalloc((size_t)nc->nvars + 1, 1);
    int         i, best = 0, xd = 0, yd = 0, others = 0, unread = 0, shown = 0;
    int         first_unread = -1, lost = 0, each, last;
    int64_t     cells = 0, total = 0;

    r->impl = im;
    r->ops  = &CF_OPS;
    im->nc  = nc;
    gty_gt_identity(&r->gt);
    snprintf(r->detail, sizeof r->detail, "%s", nc->kind);

    if (open_flat(nc, r, im)) goto opened;

    /* One picture size to a raster, so one pair of dimensions: the ones best
       known to be a map, and of those the largest. */
    mark_helpers(nc, helper);
    for (i = 0; i < nc->nvars; i++) {
        const gty_nc_var *v = &nc->var[i];
        int               x = 0, y = 0;
        int               good = helper[i] ? 0 : picture(nc, v, &x, &y);
        int64_t           n;

        if (!good) continue;
        if (nc->dim[x].len > INT32_MAX || nc->dim[y].len > INT32_MAX) {
            helper[i] = 1;
            continue;
        }
        if (v->why[0]) {
            if (good > lost) { lost = good; first_unread = i; }
            continue;
        }
        n = nc->dim[x].len * nc->dim[y].len;
        if (good > best || (good == best && n > cells)) {
            best = good; cells = n; xd = x; yd = y;
        }
    }
    /* A map that cannot be read is what somebody opened the file for, and a
       table that can be is not an answer to that. */
    if (!best || lost > best) {
        if (first_unread >= 0)
            snprintf(err, (size_t)errsz, "%s: %.60s %s", path,
                     nc->var[first_unread].name, nc->var[first_unread].why);
        else
            snprintf(err, (size_t)errsz,
                     "%s: %s with no grid in it -- %d variable%s, none "
                     "with two dimensions to draw.  If it is a list of points, "
                     "ogr2ogr -f CSV out.csv FILE makes a table geotty reads",
                     path, nc->kind, nc->nvars,
                     nc->nvars == 1 ? "" : "s");
        free(helper);
        cf_close(r);
        return NULL;
    }
    im->xd = xd;
    im->yd = yd;
    r->width  = nc->dim[xd].len;
    r->height = nc->dim[yd].len;

    /* Twice through: how many bands there would be, then the bands.  Past the
       cap every variable is given the same share, so that the first one's
       hours do not hide the second one altogether. */
    for (i = 0; i < nc->nvars; i++) {
        int x, y;

        if (helper[i] || !picture(nc, &nc->var[i], &x, &y)) helper[i] = 1;
        else if (nc->var[i].why[0]) { unread++; helper[i] = 1; }
        else if (x != xd || y != yd) { others++; helper[i] = 1; }
        else { shown++; total += steps_of(nc, &nc->var[i], xd, yd); }
    }
    each = total > MAX_BANDS ? GTY_MAX(MAX_BANDS / shown, 1) : MAX_BANDS;
    for (last = 0; last < 2; last++)
        for (i = 0; i < nc->nvars && r->nbands < MAX_BANDS; i++) {
            int64_t     s, n = helper[i] ? 0 : steps_of(nc, &nc->var[i], xd, yd);
            const char *base;

            if (!n || is_aside(&nc->var[i]) != last) continue;
            base = called(nc, i);
            for (s = 0; s < GTY_MIN(n, each) && r->nbands < MAX_BANDS; s++)
                add_band(r, im, i, s, base);
        }

    note(r, "%s", nc->var[im->band[0].var].stored);
    place(nc, r, im);
    if (total > r->nbands)
        note(r, "; the first %d of each variable's bands", each);
    if (others)
        note(r, "; %d more on other dimensions", others);
    if (unread)
        note(r, "; %d not read: %.24s %s", unread,
             nc->var[first_unread].name, nc->var[first_unread].why);

opened:
    free(helper);
    r->tile_w = r->tile_h = OUT_TILE;
    /* No pyramid: neither format has one. */
    gty_raster_derive_levels(r, 1);
    cf_select_band(r, 0);
    gty_utf8_copy_str(r->name, sizeof r->name, gty_path_basename(path));
    snprintf(r->path, sizeof r->path, "%s", path);
    describe(nc, r);
    return r;
}
