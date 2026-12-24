/* mkraster.c -- synthetic dataset generator.
 *
 * Produces .gty files with known content so the viewer, the tile cache and
 * the pyramid can be exercised without a real survey, including files far
 * larger than RAM.  Values are deterministic functions of (x, y), so any
 * pixel can be verified by hand.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/native.h"
#include "platform/platform.h"
#include "util/util.h"

static const char USAGE[] =
    "usage: mkraster [options] OUT.gty\n"
    "\n"
    "  --size WxH        raster dimensions (default 4096x4096)\n"
    "  --tile N          tile size (default 256)\n"
    "  --type f32|f64    sample type (default f32)\n"
    "  --pattern NAME    survey, relief, radial, gradient, checker, xy,\n"
    "                    stripes, vstripes\n"
    "                    (default survey)\n"
    "  --nodata VALUE    declare a nodata value and punch holes with it\n"
    "  --crs NAME        CRS identifier string (default EPSG:32755)\n"
    "  --origin X,Y      world coordinate of the top-left corner\n"
    "  --pixel SIZE      world units per pixel (default 50)\n"
    "  --levels N        overview levels (default: until it fits one tile)\n";

enum { P_SURVEY, P_RELIEF, P_RADIAL, P_GRADIENT, P_CHECKER, P_XY,
       P_STRIPES, P_VSTRIPES };

/* A cheap deterministic hash, used for the noise term.  Not a good PRNG, but
   it is reproducible and needs no state. */
static double hash01(int64_t x, int64_t y)
{
    uint64_t h = (uint64_t)x * 0x9e3779b97f4a7c15ull ^
                 (uint64_t)y * 0xc2b2ae3d27d4eb4full;
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    return (double)(h >> 11) / (double)(1ull << 53);
}

static double smooth_noise(double x, double y)
{
    int64_t ix = (int64_t)floor(x), iy = (int64_t)floor(y);
    double  fx = x - ix, fy = y - iy;
    double  a = hash01(ix, iy),     b = hash01(ix + 1, iy);
    double  c = hash01(ix, iy + 1), d = hash01(ix + 1, iy + 1);
    double  ux = fx * fx * (3 - 2 * fx), uy = fy * fy * (3 - 2 * fy);
    return (a * (1 - ux) + b * ux) * (1 - uy) + (c * (1 - ux) + d * ux) * uy;
}

/* Gradient noise, for anything that will be judged by its slope.
 *
 * `smooth_noise` above is *value* noise: a random height at each lattice
 * point, interpolated with smoothstep.  Smoothstep exists to make the
 * interpolation meet its neighbor smoothly, and it does that by having zero
 * derivative at both ends -- so the surface is flat along every lattice line,
 * in both directions, everywhere in the raster.  Color that and it looks
 * fine; light it from the side and the flat lines light differently from
 * their surroundings, and the generator's grid appears across the picture as
 * a set of creases about forty-five pixels apart.  It is not a rendering
 * fault, and it took a photograph to be sure of that.
 *
 * Gradient noise puts a random *slope* at each lattice point instead of a
 * random height, so nothing is forced flat anywhere.  Quintic smoothing on
 * top, which is the usual pairing: it has zero first *and* second derivative
 * at the ends, so the second derivative of the surface is continuous too and
 * a slope renderer finds no edges that the data does not have. */
static double grad_noise(double x, double y)
{
    int64_t ix = (int64_t)floor(x), iy = (int64_t)floor(y);
    double  fx = x - ix, fy = y - iy;
    /* Quintic: 6t^5 - 15t^4 + 10t^3. */
    double  ux = fx * fx * fx * (fx * (fx * 6 - 15) + 10);
    double  uy = fy * fy * fy * (fy * (fy * 6 - 15) + 10);
    double  d[4];
    int     k;

    for (k = 0; k < 4; k++) {
        int64_t cx = ix + (k & 1), cy = iy + (k >> 1);
        /* A unit vector from the hash, and the offset from that corner. */
        double  ang = hash01(cx, cy) * 6.283185307179586;
        double  dx = fx - (k & 1), dy = fy - (k >> 1);

        d[k] = cos(ang) * dx + sin(ang) * dy;
    }
    /* Bilinear over the four dot products, then into 0..1 to match the
       value-noise range so the amplitudes below mean the same thing. */
    return ((d[0] * (1 - ux) + d[1] * ux) * (1 - uy) +
            (d[2] * (1 - ux) + d[3] * ux) * uy) * 0.7071 + 0.5;
}

static double sample(int pattern, int64_t x, int64_t y, int64_t w, int64_t h)
{
    double nx = (double)x / (double)w;
    double ny = (double)y / (double)h;

    switch (pattern) {
    case P_RADIAL: {
        double dx = nx - 0.5, dy = ny - 0.5;
        return sqrt(dx * dx + dy * dy) * 2.0;
    }
    case P_GRADIENT:
        return nx;
    case P_CHECKER:
        return (((x / 64) + (y / 64)) & 1) ? 1.0 : 0.0;
    case P_STRIPES:
        /* One raster row on, one off.  Drawn at one sample per screen
           subpixel it makes every band of a character cell a different
           color from its neighbors, which is what turns a photograph of a
           terminal into a measurement of where that terminal puts the band
           boundaries.  Nothing else here alternates fast enough: the
           checker's period is sixty-four rows. */
        return (y & 1) ? 1.0 : 0.0;
    case P_VSTRIPES:
        /* The same, turned ninety degrees, for the other axis.  A cell nine
           pixels wide splits 5/4 for a sextant -- a fifth, larger than any
           of the errors down the screen -- and nothing had ever measured
           that in a picture rather than in a row of glyphs. */
        return (x & 1) ? 1.0 : 0.0;
    case P_XY:
        /* Exactly recoverable: used by the tests to check indexing. */
        return (double)(x + y * w);
    case P_RELIEF: {
        /* The same shape of survey, built from gradient noise so that it can
           be lit.  Kept as a separate pattern rather than replacing the one
           below: every payload size, color count and compression ratio
           recorded in docs/ was measured on `survey`, and quietly changing
           what that word generates would leave a shelf of figures that no
           longer describe anything. */
        double v = 0.0;
        v += 60.0 * grad_noise(nx * 6.0, ny * 6.0);
        v += 25.0 * grad_noise(nx * 23.0, ny * 23.0);
        v +=  8.0 * grad_noise(nx * 91.0, ny * 91.0);
        v += 15.0 * exp(-40.0 * fabs(ny - 0.35 - 0.15 * sin(nx * 6.28318)));
        v += 10.0 * sin(nx * 12.0) * cos(ny * 9.0);
        return v;
    }
    case P_SURVEY:
    default: {
        /* Something that looks like a gridded radiometric channel: broad
           geological trends, a lineament, and fine-scale texture.
         *
         * Value noise, which is flat along every lattice line -- see
         * grad_noise above.  Fine for everything this fixture is used for
         * except being lit from the side; `relief` is the one to reach for
         * there. */
        double v = 0.0;
        v += 60.0 * smooth_noise(nx * 6.0, ny * 6.0);
        v += 25.0 * smooth_noise(nx * 23.0, ny * 23.0);
        v +=  8.0 * smooth_noise(nx * 91.0, ny * 91.0);
        v += 15.0 * exp(-40.0 * fabs(ny - 0.35 - 0.15 * sin(nx * 6.28318)));
        v += 10.0 * sin(nx * 12.0) * cos(ny * 9.0);
        return v;
    }
    }
}

static int parse_size(const char *s, int64_t *w, int64_t *h)
{
    char *end;
    *w = strtoll(s, &end, 10);
    if (end == s || (*end != 'x' && *end != 'X')) return -1;
    s = end + 1;
    *h = strtoll(s, &end, 10);
    return (end == s || *w <= 0 || *h <= 0) ? -1 : 0;
}

static int parse_pair(const char *s, double *x, double *y)
{
    char *end;
    *x = strtod(s, &end);
    if (end == s || *end != ',') return -1;
    s = end + 1;
    *y = strtod(s, &end);
    return end == s ? -1 : 0;
}

int main(int argc, char **argv)
{
    gty_native_spec spec;
    gty_native_writer *w;
    const char *out = NULL;
    const char *crs = "EPSG:32755";
    int pattern = P_SURVEY;
    int64_t width = 4096, height = 4096;
    double ox = 500000.0, oy = 7000000.0, pixel = 50.0;
    double *row;
    char err[256] = {0};
    int64_t y;

    argv = gty_argv_utf8(argc, argv, &argc);

    memset(&spec, 0, sizeof spec);
    spec.dt = GTY_DT_F32;
    spec.tile_w = spec.tile_h = 256;

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--help") == 0) { fputs(USAGE, stdout); return 0; }
        else if (strcmp(arg, "--size") == 0 && i + 1 < argc) {
            if (parse_size(argv[++i], &width, &height) != 0) {
                fprintf(stderr, "mkraster: --size wants WxH\n");
                return 2;
            }
        } else if (strcmp(arg, "--tile") == 0 && i + 1 < argc) {
            spec.tile_w = spec.tile_h = atoi(argv[++i]);
        } else if (strcmp(arg, "--type") == 0 && i + 1 < argc) {
            const char *t = argv[++i];
            if (strcmp(t, "f32") == 0) spec.dt = GTY_DT_F32;
            else if (strcmp(t, "f64") == 0) spec.dt = GTY_DT_F64;
            else { fprintf(stderr, "mkraster: --type wants f32 or f64\n"); return 2; }
        } else if (strcmp(arg, "--pattern") == 0 && i + 1 < argc) {
            const char *p = argv[++i];
            if (strcmp(p, "survey") == 0) pattern = P_SURVEY;
            else if (strcmp(p, "relief") == 0) pattern = P_RELIEF;
            else if (strcmp(p, "radial") == 0) pattern = P_RADIAL;
            else if (strcmp(p, "gradient") == 0) pattern = P_GRADIENT;
            else if (strcmp(p, "checker") == 0) pattern = P_CHECKER;
            else if (strcmp(p, "xy") == 0) pattern = P_XY;
            else if (strcmp(p, "stripes") == 0) pattern = P_STRIPES;
            else if (strcmp(p, "vstripes") == 0) pattern = P_VSTRIPES;
            else {
                fprintf(stderr, "mkraster: unknown pattern %s -- try survey, "
                                "relief, radial, gradient, checker, xy, "
                                "stripes or vstripes\n", p);
                return 2;
            }
        } else if (strcmp(arg, "--nodata") == 0 && i + 1 < argc) {
            spec.has_nodata = 1;
            spec.nodata = atof(argv[++i]);
        } else if (strcmp(arg, "--crs") == 0 && i + 1 < argc) {
            crs = argv[++i];
        } else if (strcmp(arg, "--origin") == 0 && i + 1 < argc) {
            if (parse_pair(argv[++i], &ox, &oy) != 0) {
                fprintf(stderr, "mkraster: --origin wants X,Y\n");
                return 2;
            }
        } else if (strcmp(arg, "--pixel") == 0 && i + 1 < argc) {
            pixel = atof(argv[++i]);
        } else if (strcmp(arg, "--levels") == 0 && i + 1 < argc) {
            spec.nlevels = atoi(argv[++i]);
        } else if (arg[0] == '-' && arg[1]) {
            fprintf(stderr, "mkraster: unknown option %s\n", arg);
            return 2;
        } else if (!out) {
            out = arg;
        } else {
            fprintf(stderr, "mkraster: one output file please\n");
            return 2;
        }
    }

    if (!out) { fputs(USAGE, stderr); return 2; }

    spec.width = width;
    spec.height = height;
    spec.crs = crs;
    /* North-up: y decreases as the row index grows. */
    spec.gt.a[0] = ox;    spec.gt.a[1] = pixel; spec.gt.a[2] = 0.0;
    spec.gt.a[3] = oy;    spec.gt.a[4] = 0.0;   spec.gt.a[5] = -pixel;

    w = gty_native_create(out, &spec, err, sizeof err);
    if (!w) {
        fprintf(stderr, "mkraster: %s\n", err);
        return 1;
    }

    row = gty_xmalloc((size_t)width * sizeof *row);
    for (y = 0; y < height; y++) {
        for (int64_t x = 0; x < width; x++) {
            double v = sample(pattern, x, y, width, height);
            /* Punch a couple of holes so nodata handling gets exercised. */
            if (spec.has_nodata) {
                double nx = (double)x / width, ny = (double)y / height;
                double dx = nx - 0.72, dy = ny - 0.30;
                if (dx * dx + dy * dy < 0.0025) v = spec.nodata;
                if (x < 3 || y < 3) v = spec.nodata;
            }
            row[x] = v;
        }
        if (gty_native_write_row(w, row) != 0) {
            fprintf(stderr, "mkraster: write failed at row %lld\n", (long long)y);
            free(row);
            gty_native_finish(w, err, sizeof err);
            return 1;
        }
        if (height >= 4096 && (y % 4096) == 0)
            fprintf(stderr, "\rmkraster: row %lld/%lld", (long long)y,
                    (long long)height);
    }
    free(row);

    if (gty_native_finish(w, err, sizeof err) != 0) {
        fprintf(stderr, "\nmkraster: %s\n", err);
        return 1;
    }
    if (height >= 4096) fputc('\n', stderr);
    fprintf(stderr, "mkraster: wrote %s (%lldx%lld %s)\n", out,
            (long long)width, (long long)height,
            spec.dt == GTY_DT_F32 ? "float32" : "float64");
    return 0;
}
