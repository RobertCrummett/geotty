/* hgt.c -- SRTM elevation tiles.
 *
 * Written from the SRTM documentation that travels with the data ("SRTM
 * Topography", section 2).  There is no header.  A tile is one degree square,
 * big-endian 16-bit meters, rows from the north, -32768 where the radar saw
 * nothing; N37W122.hgt is the one whose *southwest corner sample* is at 37 N
 * 122 W.  The outer rows and columns are shared with the neighbors, so 1201
 * samples span 1200 steps and the edge of the raster is half a sample outside
 * the degree.
 */
#include "data/flat.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static int64_t side(int64_t size)
{
    return size == 1201 * 1201 * 2 ? 1201 : size == 3601 * 3601 * 2 ? 3601 : 0;
}

/* N37W122.hgt, n37_w122_1arc_v3.hgt, N37W122.SRTMGL1.hgt. */
static int place(const char *path, int *lat, int *lon)
{
    const char *p = gty_path_basename(path);
    int         ns = toupper((unsigned char)*p), ew, n = 0;

    if ((ns != 'N' && ns != 'S') ||
        sscanf(p + 1, "%2d%n", lat, &n) != 1 || n != 2)
        return -1;
    p += 3;
    if (*p == '_') p++;
    ew = toupper((unsigned char)*p);
    if ((ew != 'E' && ew != 'W') ||
        sscanf(p + 1, "%3d%n", lon, &n) != 1 || n != 3)
        return -1;
    if (*lat < 0 || *lat > 90 || *lon < 0 || *lon > 180) return -1;
    if (ns == 'S') *lat = -*lat;
    if (ew == 'W') *lon = -*lon;
    return 0;
}

/* By name, which nothing else here is: the bytes are elevations and look like
   anything.  A size that is right as well settles it. */
int gty_hgt_looks_like(const char *path, int64_t size)
{
    char ext[1024];

    gty_flat_ext(path, ".hgt", ext, sizeof ext);
    if (!gty_flat_is(path, strlen(path), ext)) return 0;
    return side(size) ? 2 : 1;
}

gty_raster *gty_hgt_open(const char *path, char *err, int errsz)
{
    gty_file   *f = gty_file_open_read(path);
    int64_t     size = f ? gty_file_size(f) : 0, n;
    gty_flat    g = { GTY_CELL_I16, 1, 0, 0, 0, 0 };
    gty_raster *r;
    int         lat, lon;

    n = side(size);
    if (!n) {
        snprintf(err, (size_t)errsz, "%s: an SRTM tile is 1201 or 3601 "
                 "samples square, 2884802 or 25934402 bytes, and this is %lld "
                 "-- cut short, or another kind of .hgt", path,
                 (long long)size);
        gty_file_close(f);
        return NULL;
    }
    if (gty_flat_layout(&g, GTY_BSQ, n, n, 1, path, err, errsz) != 0) {
        gty_file_close(f);
        return NULL;
    }
    r = gty_flat_raster(path, path, f, NULL, &g, n, n, 1, err, errsz);
    if (!r) return NULL;
    r->has_nodata = 1;
    r->nodata = -32768;
    if (place(path, &lat, &lon) == 0) {
        double d = 1.0 / (double)(n - 1);

        r->gt.a[0] = lon - d / 2;
        r->gt.a[1] = d;
        r->gt.a[2] = 0;
        r->gt.a[3] = lat + 1 + d / 2;
        r->gt.a[4] = 0;
        r->gt.a[5] = -d;
        snprintf(r->crs, sizeof r->crs, "EPSG:4326");
    }
    gty_meta_unit(&r->meta, 0, "m");
    /* The one thing somebody has to know when the file has been renamed. */
    snprintf(r->detail, sizeof r->detail, "SRTM tile, %d arc-second, %s",
             n == 1201 ? 3 : 1, r->crs[0] ? "placed by its name"
             : "not placed: the name is not like N37W122.hgt");
    return r;
}
