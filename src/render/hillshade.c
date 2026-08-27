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

void sc_hillshade_geometry(sc_light *L, const sc_geotransform *gt,
                           const char *crs, const sc_view *v, int level,
                           char *unit, int unitsz)
{
    double px = sc_gt_pixel_width(gt), py = sc_gt_pixel_height(gt);
    double sx = gt->a[1] < 0 ? -1.0 : 1.0;
    double sy = gt->a[5] < 0 ? -1.0 : 1.0;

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
}

/* The pixel carrying the sample `away` samples along from the one pixel `i`
 * carries, on the lattice (origin, step).
 *
 * The pixels of sample s are those whose level coordinate origin + i*step
 * falls in [s, s+1), so the middle of that run is where s + 0.5 lands.
 * Taking the middle rather than an end is what makes the answer insensitive
 * to a rounding error at a sample boundary, which is the only place the
 * arithmetic is close to a decision.
 *
 * Forward, at least one pixel.  Zoomed out a sample is smaller than a pixel
 * and the sample ahead lands back inside the pixel we started from, which
 * turns the central difference into a backward one -- half a pixel of shift
 * between the shading and the picture, which is this function's whole
 * subject.  There is no matching guard backwards: the sample behind is at
 * i - (f + 0.5)/step for a fractional position f in [0, 1), which is below i
 * for every positive step, so it can never land on i.  Written out because
 * the symmetrical-looking guard was there and never once fired. */
static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static int neighbour_pixel(double origin, double step, int i, int away)
{
    double centre;
    int    n;

    if (!(step > 0.0)) return i + away;
    centre = (double)(sc_render_sample_at(origin, step, i) + away) + 0.5;
    n = (int)floor((centre - origin) / step);
    if (away > 0 && n < i + 1) n = i + 1;
    return n;
}

double sc_hillshade(const sc_light *L, double dz_deast, double dz_dnorth)
{
    double lx, ly, lz;

    light_vector(L, &lx, &ly, &lz);
    return shade_with(lx, ly, lz, L->z, dz_deast, dz_dnorth);
}

int sc_hillshade_grad(const float *v, int w, int h, int x, int y,
                      const sc_lattice *lat, const sc_light *L,
                      double *dz_deast, double *dz_dnorth)
{
    double c, dcol, drow;
    int    lo, hi, n0, n1;
    float  a, b;

    if (x < 0 || y < 0 || x >= w || y >= h) return 0;
    if (!(v[(size_t)y * w + x] == v[(size_t)y * w + x]))
        return 0;                                  /* no value here */

    /* Everything below is asked of the sample's own middle pixel rather than
       of this one, so the answer depends on which sample the pixel is in and
       on nothing else.  Without it the one-sided difference at the edge of
       the frame -- or of a hole -- divides by a distance that shrinks pixel
       by pixel, and the shading fans out inside the last sample instead of
       stopping with it. */
    x = clampi(neighbour_pixel(lat->ox, lat->step_x, x, 0), 0, w - 1);
    y = clampi(neighbour_pixel(lat->oy, lat->step_y, y, 0), 0, h - 1);
    c = v[(size_t)y * w + x];
    if (!(c == c)) return 0;

    /* One axis at a time.  Two neighbours give a central difference, one
       gives a one-sided difference over the distance actually spanned, none
       gives level ground -- a dark rim around every hole would read as a
       scarp that the survey never flew.

       The distance is measured rather than assumed: the two taps are the
       pixels carrying the samples either side, and how many pixels apart
       those are depends on where in its own sample this pixel sits. */
    lo = neighbour_pixel(lat->ox, lat->step_x, x, -1);
    hi = neighbour_pixel(lat->ox, lat->step_x, x, +1);
    a = lo >= 0 ? v[(size_t)y * w + lo] : (float)NAN;
    b = hi < w  ? v[(size_t)y * w + hi] : (float)NAN;
    n0 = a == a; n1 = b == b;
    if (n0 && n1)      dcol = ((double)b - (double)a) / (double)(hi - lo);
    else if (n1)       dcol = ((double)b - c) / (double)(hi - x);
    else if (n0)       dcol = (c - (double)a) / (double)(x - lo);
    else               dcol = 0.0;

    lo = neighbour_pixel(lat->oy, lat->step_y, y, -1);
    hi = neighbour_pixel(lat->oy, lat->step_y, y, +1);
    a = lo >= 0 ? v[(size_t)lo * w + x] : (float)NAN;
    b = hi < h  ? v[(size_t)hi * w + x] : (float)NAN;
    n0 = a == a; n1 = b == b;
    if (n0 && n1)      drow = ((double)b - (double)a) / (double)(hi - lo);
    else if (n1)       drow = ((double)b - c) / (double)(hi - y);
    else if (n0)       drow = (c - (double)a) / (double)(y - lo);
    else               drow = 0.0;

    /* Samples into ground units.  Both spacings are signed, so a raster
       stored bottom-up or mirrored is lit from the compass direction asked
       for rather than from its reflection. */
    *dz_deast  = L->east_per_col  != 0.0 ? dcol / L->east_per_col  : 0.0;
    *dz_dnorth = L->north_per_row != 0.0 ? drow / L->north_per_row : 0.0;
    return 1;
}

void sc_hillshade_buffer(float *out, const float *v, int w, int h,
                         const sc_lattice *lat, const sc_light *L)
{
    double lx, ly, lz;
    int    x, y;

    light_vector(L, &lx, &ly, &lz);
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            double ge, gn;
            size_t i = (size_t)y * w + x;

            if (!sc_hillshade_grad(v, w, h, x, y, lat, L, &ge, &gn))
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

double sc_hillshade_auto_z(const float *v, int w, int h,
                           const sc_lattice *lat, const sc_light *L,
                           double pct)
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

            if (!sc_hillshade_grad(v, w, h, x, y, lat, L, &ge, &gn)) continue;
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
