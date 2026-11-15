/* geo.h -- the small geospatial core.
 *
 * Deliberately minimal: an affine raster<->world mapping, an extent, and a
 * CRS identifier string.  Projection mathematics arrives later (M9); nothing
 * here should need to change when it does.
 */
#ifndef RV_GEO_H
#define RV_GEO_H

/* Affine transform in GDAL order:
 *     x = a[0] + col*a[1] + row*a[2]
 *     y = a[3] + col*a[4] + row*a[5]
 * `col`/`row` are continuous pixel coordinates whose origin is the top-left
 * corner of the top-left pixel (so a pixel center is at col+0.5, row+0.5). */
typedef struct {
    double a[6];
} rv_geotransform;

typedef struct {
    double xmin, ymin, xmax, ymax;
} rv_extent;

void rv_gt_identity(rv_geotransform *gt);

/* True when the transform is axis-aligned (no rotation/shear). */
int rv_gt_is_north_up(const rv_geotransform *gt);

/* True when the transform is the identity -- which is what a file that said
   nothing about where it is ends up with.  Worth asking before treating a
   pixel coordinate as a position on the ground. */
int rv_gt_is_identity(const rv_geotransform *gt);

void rv_gt_apply(const rv_geotransform *gt, double col, double row,
                 double *x, double *y);

/* Fills `inv` with the inverse transform.  Returns 0 on success, -1 if the
   transform is singular. */
int rv_gt_invert(const rv_geotransform *gt, rv_geotransform *inv);

/* Pixel size along each raster axis (always positive). */
double rv_gt_pixel_width(const rv_geotransform *gt);
double rv_gt_pixel_height(const rv_geotransform *gt);

/* World-space bounding box of a width x height raster. */
rv_extent rv_gt_extent(const rv_geotransform *gt, double width, double height);

/* Formats a coordinate pair for the status line.  `crs` may be NULL/empty.
   Degrees are printed with more precision than meters. */
void rv_format_coord(char *out, int outsz, const char *crs, double x, double y);

/* Heuristic: does this CRS identifier denote geographic (degree) units? */
int rv_crs_is_geographic(const char *crs);

#endif /* RV_GEO_H */
