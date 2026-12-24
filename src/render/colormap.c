#include "render/colormap.h"

#include <string.h>

#include "render/cet.h"
#include "util/util.h"

typedef struct {
    double  t;
    uint8_t r, g, b;
} anchor;

/* A map is either a handful of anchors to interpolate between, or a table
   that is already 256 entries long.  Both, and not one or the other, because
   the two kinds of map are made differently on purpose: an ordinary ramp is
   a few colors somebody chose, and a CET map is a measured path through
   CIELAB that must not be resampled.  See cet.c. */
typedef struct {
    const char   *name;
    const anchor *stops;
    int           nstops;
    const uint8_t (*table)[3];
} cmap_def;

/* Anchor points sampled from the reference maps at even intervals.  Linear
   interpolation between them is visually indistinguishable from the originals
   at 256 steps and costs a few lines instead of a few kilobytes. */
static const anchor A_GRAY[] = {
    {0.0, 0, 0, 0}, {1.0, 255, 255, 255},
};
static const anchor A_VIRIDIS[] = {
    {0.000,  68,   1,  84}, {0.125,  72,  40, 120}, {0.250,  62,  74, 137},
    {0.375,  49, 104, 142}, {0.500,  38, 130, 142}, {0.625,  31, 158, 137},
    {0.750,  53, 183, 121}, {0.875, 109, 205,  89}, {1.000, 253, 231,  37},
};
static const anchor A_MAGMA[] = {
    {0.000,   0,   0,   4}, {0.125,  28,  16,  68}, {0.250,  79,  18, 123},
    {0.375, 129,  37, 129}, {0.500, 181,  54, 122}, {0.625, 229,  80, 100},
    {0.750, 251, 135,  97}, {0.875, 254, 194, 135}, {1.000, 252, 253, 191},
};
static const anchor A_TURBO[] = {
    {0.000,  48,  18,  59}, {0.125,  70, 134, 251}, {0.250,  27, 196, 225},
    {0.375,  53, 234, 148}, {0.500, 132, 251,  80}, {0.625, 205, 225,  44},
    {0.750, 253, 165,  44}, {0.875, 236,  80,  17}, {1.000, 122,   4,   3},
};
/* Blue-white-red: the traditional choice for radiometric residual imagery. */
static const anchor A_COOLWARM[] = {
    {0.000,  59,  76, 192}, {0.250, 144, 178, 246}, {0.500, 221, 221, 221},
    {0.750, 246, 163, 133}, {1.000, 180,   4,  38},
};

/* Appended rather than interleaved, so that `c` and `C` still step through
   the maps in the order anybody who has used this program already knows, and
   the new ones follow. */
static const cmap_def DEFS[] = {
    {"gray",     A_GRAY,     GTY_COUNT(A_GRAY),     NULL},
    {"viridis",  A_VIRIDIS,  GTY_COUNT(A_VIRIDIS),  NULL},
    {"magma",    A_MAGMA,    GTY_COUNT(A_MAGMA),    NULL},
    {"turbo",    A_TURBO,    GTY_COUNT(A_TURBO),    NULL},
    {"coolwarm", A_COOLWARM, GTY_COUNT(A_COOLWARM), NULL},
    {"cet-l1",   NULL, 0, GTY_CET_L1},
    {"cet-l4",   NULL, 0, GTY_CET_L4},
    {"cet-r2",   NULL, 0, GTY_CET_R2},
    {"cet-d1a",  NULL, 0, GTY_CET_D1A},
};

/* The ternary basis, kept out of the list above.  See colormap.h. */
static const cmap_def TERNARY[] = {
    {"cet-l13", NULL, 0, GTY_CET_L13},
    {"cet-l14", NULL, 0, GTY_CET_L14},
    {"cet-l15", NULL, 0, GTY_CET_L15},
};

#define NMAPS GTY_COUNT(DEFS)
#define NTERN GTY_COUNT(TERNARY)

static gty_colormap g_maps[NMAPS];
static gty_colormap g_tern[NTERN];
static int         g_built;

static uint8_t lerp8(uint8_t a, uint8_t b, double f)
{
    double v = a + (b - a) * f;
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5);
}

static void build(gty_colormap *out, const cmap_def *def)
{
    int i, seg = 0;

    out->name = def->name;
    if (def->table) {
        memcpy(out->rgb, def->table, sizeof out->rgb);
        return;
    }
    for (i = 0; i < GTY_CMAP_SIZE; i++) {
        double t = (double)i / (GTY_CMAP_SIZE - 1);
        double span, f;
        const anchor *lo, *hi;

        while (seg < def->nstops - 2 && t > def->stops[seg + 1].t) seg++;
        lo = &def->stops[seg];
        hi = &def->stops[seg + 1];
        span = hi->t - lo->t;
        f = span > 0 ? (t - lo->t) / span : 0.0;
        if (f < 0) f = 0;
        if (f > 1) f = 1;
        out->rgb[i][0] = lerp8(lo->r, hi->r, f);
        out->rgb[i][1] = lerp8(lo->g, hi->g, f);
        out->rgb[i][2] = lerp8(lo->b, hi->b, f);
    }
}

static void ensure_built(void)
{
    int i;
    if (g_built) return;
    for (i = 0; i < NMAPS; i++) build(&g_maps[i], &DEFS[i]);
    for (i = 0; i < NTERN; i++) build(&g_tern[i], &TERNARY[i]);
    g_built = 1;
}

int gty_colormap_count(void) { return NMAPS; }

const gty_colormap *gty_colormap_at(int index)
{
    ensure_built();
    index %= NMAPS;
    if (index < 0) index += NMAPS;
    return &g_maps[index];
}

const gty_colormap *gty_colormap_by_name(const char *name)
{
    int i;
    ensure_built();
    if (!name) return NULL;
    for (i = 0; i < NMAPS; i++)
        if (strcmp(g_maps[i].name, name) == 0) return &g_maps[i];
    return NULL;
}

int gty_colormap_index(const gty_colormap *cm)
{
    int i;
    ensure_built();
    for (i = 0; i < NMAPS; i++)
        if (cm == &g_maps[i]) return i;
    return 0;
}

const gty_colormap *gty_colormap_ternary(int channel)
{
    ensure_built();
    if (channel < 0) channel = 0;
    if (channel >= (int)NTERN) channel = (int)NTERN - 1;
    return &g_tern[channel];
}
