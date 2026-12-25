#include "geo/geo.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

void gty_gt_identity(gty_geotransform *gt)
{
    gt->a[0] = 0.0; gt->a[1] = 1.0; gt->a[2] = 0.0;
    gt->a[3] = 0.0; gt->a[4] = 0.0; gt->a[5] = 1.0;
}

int gty_gt_is_identity(const gty_geotransform *gt)
{
    return gt->a[0] == 0.0 && gt->a[1] == 1.0 && gt->a[2] == 0.0 &&
           gt->a[3] == 0.0 && gt->a[4] == 0.0 && gt->a[5] == 1.0;
}

int gty_gt_is_north_up(const gty_geotransform *gt)
{
    return gt->a[2] == 0.0 && gt->a[4] == 0.0;
}

void gty_gt_apply(const gty_geotransform *gt, double col, double row,
                 double *x, double *y)
{
    *x = gt->a[0] + col * gt->a[1] + row * gt->a[2];
    *y = gt->a[3] + col * gt->a[4] + row * gt->a[5];
}

int gty_gt_invert(const gty_geotransform *gt, gty_geotransform *inv)
{
    double det = gt->a[1] * gt->a[5] - gt->a[2] * gt->a[4];
    double idet;

    if (det == 0.0 || !isfinite(det)) return -1;
    idet = 1.0 / det;

    inv->a[1] =  gt->a[5] * idet;
    inv->a[2] = -gt->a[2] * idet;
    inv->a[4] = -gt->a[4] * idet;
    inv->a[5] =  gt->a[1] * idet;
    inv->a[0] = -(gt->a[0] * inv->a[1] + gt->a[3] * inv->a[2]);
    inv->a[3] = -(gt->a[0] * inv->a[4] + gt->a[3] * inv->a[5]);
    return 0;
}

double gty_gt_pixel_width(const gty_geotransform *gt)
{
    return hypot(gt->a[1], gt->a[4]);
}

double gty_gt_pixel_height(const gty_geotransform *gt)
{
    return hypot(gt->a[2], gt->a[5]);
}

gty_extent gty_gt_extent(const gty_geotransform *gt, double width, double height)
{
    gty_extent e;
    double cx[4] = {0, width, 0, width};
    double cy[4] = {0, 0, height, height};
    int i;

    e.xmin = e.ymin = 1e308;
    e.xmax = e.ymax = -1e308;
    for (i = 0; i < 4; i++) {
        double x, y;
        gty_gt_apply(gt, cx[i], cy[i], &x, &y);
        if (x < e.xmin) e.xmin = x;
        if (x > e.xmax) e.xmax = x;
        if (y < e.ymin) e.ymin = y;
        if (y > e.ymax) e.ymax = y;
    }
    return e;
}

int gty_crs_is_geographic(const char *crs)
{
    if (!crs || !*crs) return 0;
    /* The handful of identifiers we actually understand today.  Expanded when
       the projection code lands; not worth a table before then. */
    if (strcmp(crs, "EPSG:4326") == 0) return 1;
    if (strcmp(crs, "EPSG:4283") == 0) return 1;   /* GDA94  */
    if (strcmp(crs, "EPSG:7844") == 0) return 1;   /* GDA2020 */
    if (strcmp(crs, "WGS84") == 0) return 1;
    /* A reader that was told the units and not the datum: GTY_CRS_DEGREES. */
    if (strcmp(crs, GTY_CRS_DEGREES) == 0) return 1;
    /* A NetCDF file whose axes are in degrees and that names no datum. */
    if (strncmp(crs, "degrees", 7) == 0) return 1;
    return 0;
}

void gty_format_coord(char *out, int outsz, const char *crs, double x, double y)
{
    if (gty_crs_is_geographic(crs))
        snprintf(out, (size_t)outsz, "%.6f %.6f", x, y);
    else
        snprintf(out, (size_t)outsz, "%.2f %.2f", x, y);
}
