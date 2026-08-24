#include "render/colormap.h"

#include <string.h>

#include "util/util.h"

typedef struct {
    double  t;
    uint8_t r, g, b;
} anchor;

typedef struct {
    const char   *name;
    const anchor *stops;
    int           nstops;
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

static const cmap_def DEFS[] = {
    {"gray",     A_GRAY,     SC_COUNT(A_GRAY)},
    {"viridis",  A_VIRIDIS,  SC_COUNT(A_VIRIDIS)},
    {"magma",    A_MAGMA,    SC_COUNT(A_MAGMA)},
    {"turbo",    A_TURBO,    SC_COUNT(A_TURBO)},
    {"coolwarm", A_COOLWARM, SC_COUNT(A_COOLWARM)},
};

#define NMAPS SC_COUNT(DEFS)

static sc_colormap g_maps[NMAPS];
static int         g_built;

static uint8_t lerp8(uint8_t a, uint8_t b, double f)
{
    double v = a + (b - a) * f;
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5);
}

static void build(sc_colormap *out, const cmap_def *def)
{
    int i, seg = 0;

    out->name = def->name;
    for (i = 0; i < SC_CMAP_SIZE; i++) {
        double t = (double)i / (SC_CMAP_SIZE - 1);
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
    g_built = 1;
}

int sc_colormap_count(void) { return NMAPS; }

const sc_colormap *sc_colormap_at(int index)
{
    ensure_built();
    index %= NMAPS;
    if (index < 0) index += NMAPS;
    return &g_maps[index];
}

const sc_colormap *sc_colormap_by_name(const char *name)
{
    int i;
    ensure_built();
    if (!name) return NULL;
    for (i = 0; i < NMAPS; i++)
        if (strcmp(g_maps[i].name, name) == 0) return &g_maps[i];
    return NULL;
}

int sc_colormap_index(const sc_colormap *cm)
{
    int i;
    ensure_built();
    for (i = 0; i < NMAPS; i++)
        if (cm == &g_maps[i]) return i;
    return 0;
}
