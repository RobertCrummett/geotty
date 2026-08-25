#include "render/hillshade.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define DEG (3.14159265358979323846 / 180.0)

/* Where the light is, as a unit vector in (east, north, up).  Azimuth is
   clockwise from north, so east is the sine and north the cosine -- the
   compass convention, not the mathematical one.
 *
 * Split out from the shading itself because it depends only on the light,
 * and computing it per pixel was most of what the shading cost: four
 * trigonometric calls for every one of a million pixels, all of them
 * answering the same question.  Measured -- see the note in the roadmap --
 * hoisting it took a 1200x800 frame from 20.4 ms to 6.3. */
static void light_vector(const sc_light *L, double *lx, double *ly,
                         double *lz)
{
    const double alt = L->altitude * DEG, az = L->azimuth * DEG;

    *lx = sin(az) * cos(alt);
    *ly = cos(az) * cos(alt);
    *lz = sin(alt);
}

/* The surface normal of z = f(east, north) is (-dz/de, -dz/dn, 1), scaled
   vertically by z.  A plane rising to the north faces south, which is why the
   gradient enters negated. */
static double shade_with(double lx, double ly, double lz, double z,
                         double dz_deast, double dz_dnorth)
{
    const double gx = z * dz_deast, gy = z * dz_dnorth;
    const double len = sqrt(1.0 + gx * gx + gy * gy);
    double s = (-gx * lx - gy * ly + lz) / len;

    if (!(s > 0.0)) return 0.0;   /* NaN-safe: unlit, or nothing to light */
    return s > 1.0 ? 1.0 : s;
}

int sc_hillshade_geometry(sc_light *L, const sc_geotransform *gt,
                          const char *crs, const sc_view *v, int level,
                          char *unit, int unitsz)
{
    const double lscale = (double)((int64_t)1 << level);
    const double step_x = v->scale / lscale;
    const double step_y = sc_view_scale_y(v) / lscale;
    double px = sc_gt_pixel_width(gt), py = sc_gt_pixel_height(gt);
    double sx = gt->a[1] < 0 ? -1.0 : 1.0;
    double sy = gt->a[5] < 0 ? -1.0 : 1.0;
    double smallest;
    int    d;

    if (sc_gt_is_identity(gt)) {
        px = py = 1.0;
        sx =  1.0;
        sy = -1.0;                       /* up the screen, for want of north */
        snprintf(unit, (size_t)unitsz, "per sample");
    } else if (sc_crs_is_geographic(crs)) {
        const double M = 111194.92664455873;   /* 6371008.8 m * pi / 180 */
        double wx, wy, c;

        sc_gt_apply(gt, v->cx, v->cy, &wx, &wy);
        if (!(wy > -90.0 && wy < 90.0)) wy = 0.0;
        c = cos(wy * DEG);
        if (c < 0.01) c = 0.01;              /* within a degree of a pole */
        px *= M * c;
        py *= M;
        snprintf(unit, (size_t)unitsz, "per metre (degrees converted at %.4g%c)",
                 fabs(wy), wy < 0 ? 'S' : 'N');
    } else {
        snprintf(unit, (size_t)unitsz, "per metre");
    }

    L->east_per_col  = sx * px * v->scale;
    L->north_per_row = sy * py * sc_view_scale_y(v);

    /* One sample of the level being drawn, measured in framebuffer pixels.
       Zoomed in past 1:1 a framebuffer pixel is smaller than a sample, so
       neighbouring pixels are usually the same number: the gradient would be
       zero inside each block and enormous at its edges -- a waffle iron drawn
       from the resampling rather than from the data. */
    smallest = step_x < step_y ? step_x : step_y;
    d = smallest > 0.0 ? (int)ceil(1.0 / smallest) : 1;
    if (d < 1) d = 1;
    if (d > 64) d = 64;
    return d;
}

double sc_hillshade(const sc_light *L, double dz_deast, double dz_dnorth)
{
    double lx, ly, lz;

    light_vector(L, &lx, &ly, &lz);
    return shade_with(lx, ly, lz, L->z, dz_deast, dz_dnorth);
}

int sc_hillshade_grad(const float *v, int w, int h, int x, int y, int step,
                      const sc_light *L, double *dz_deast, double *dz_dnorth)
{
    double c, dcol, drow;
    int    n0, n1;
    float  a, b;

    if (step < 1) step = 1;
    if (x < 0 || y < 0 || x >= w || y >= h) return 0;
    c = v[(size_t)y * w + x];
    if (!(c == c)) return 0;                       /* no value here */

    /* One axis at a time.  Two neighbours give a central difference, one
       gives a one-sided difference over half the distance, none gives level
       ground -- a dark rim around every hole would read as a scarp that the
       survey never flew. */
    a = x - step >= 0 ? v[(size_t)y * w + (x - step)] : (float)NAN;
    b = x + step < w  ? v[(size_t)y * w + (x + step)] : (float)NAN;
    n0 = a == a; n1 = b == b;
    if (n0 && n1)      dcol = ((double)b - (double)a) / (2.0 * step);
    else if (n1)       dcol = ((double)b - c) / step;
    else if (n0)       dcol = (c - (double)a) / step;
    else               dcol = 0.0;

    a = y - step >= 0 ? v[(size_t)(y - step) * w + x] : (float)NAN;
    b = y + step < h  ? v[(size_t)(y + step) * w + x] : (float)NAN;
    n0 = a == a; n1 = b == b;
    if (n0 && n1)      drow = ((double)b - (double)a) / (2.0 * step);
    else if (n1)       drow = ((double)b - c) / step;
    else if (n0)       drow = (c - (double)a) / step;
    else               drow = 0.0;

    /* Samples into ground units.  Both spacings are signed, so a raster
       stored bottom-up or mirrored is lit from the compass direction asked
       for rather than from its reflection. */
    *dz_deast  = L->east_per_col  != 0.0 ? dcol / L->east_per_col  : 0.0;
    *dz_dnorth = L->north_per_row != 0.0 ? drow / L->north_per_row : 0.0;
    return 1;
}

void sc_hillshade_buffer(float *out, const float *v, int w, int h, int step,
                         const sc_light *L)
{
    double lx, ly, lz;
    int    x, y;

    light_vector(L, &lx, &ly, &lz);
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            double ge, gn;
            size_t i = (size_t)y * w + x;

            if (!sc_hillshade_grad(v, w, h, x, y, step, L, &ge, &gn))
                out[i] = (float)NAN;
            else
                out[i] = (float)shade_with(lx, ly, lz, L->z, ge, gn);
        }
    }
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

double sc_hillshade_auto_z(const float *v, int w, int h, int step,
                           const sc_light *L, double pct)
{
    enum { N = 128 };
    static double g[N * N];       /* one thread draws; a frame's worth */
    int    i, j, n = 0, k;

    if (w < 1 || h < 1) return 0.0;
    /* A grid rather than every pixel: this is a percentile, it runs when the
       shading is switched on and when the zoom changes level, and sixteen
       thousand samples settle it as well as a million would. */
    for (j = 0; j < N; j++) {
        int y = (int)((j + 0.5) * h / N);
        for (i = 0; i < N; i++) {
            int x = (int)((i + 0.5) * w / N);
            double ge, gn;

            if (!sc_hillshade_grad(v, w, h, x, y, step, L, &ge, &gn)) continue;
            g[n++] = sqrt(ge * ge + gn * gn);
        }
    }
    if (n < 1) return 0.0;
    qsort(g, (size_t)n, sizeof *g, cmp_double);

    if (pct < 0.0) pct = 0.0;
    if (pct > 100.0) pct = 100.0;
    k = (int)(pct / 100.0 * (n - 1) + 0.5);
    if (k < 0) k = 0;
    if (k > n - 1) k = n - 1;

    /* Flat, or flat everywhere the percentile can see.  No exaggeration will
       make a picture out of that, and returning a huge one would turn the
       last bit of numerical noise into a landscape. */
    if (!(g[k] > 0.0)) return 0.0;
    return 1.0 / g[k];            /* that gradient becomes a 45-degree slope */
}

void sc_hillshade_blend(sc_image *img, const float *shade)
{
    size_t i, n = (size_t)img->w * img->h;

    for (i = 0; i < n; i++) {
        uint8_t *px = img->rgb + i * 3;
        double   s = shade[i];
        int      c;

        if (!(s == s)) continue;              /* no value: leave the colour */
        for (c = 0; c < 3; c++) px[c] = (uint8_t)(px[c] * s + 0.5);
    }
}

void sc_hillshade_grey(sc_image *img, const float *shade)
{
    size_t i, n = (size_t)img->w * img->h;

    for (i = 0; i < n; i++) {
        uint8_t *px = img->rgb + i * 3;
        double   s = shade[i];
        uint8_t  g;

        if (!(s == s)) continue;
        g = (uint8_t)(s * 255.0 + 0.5);
        px[0] = px[1] = px[2] = g;
    }
}
