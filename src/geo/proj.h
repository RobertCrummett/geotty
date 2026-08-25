/* proj.h -- the projections a raster viewer actually needs.
 *
 * Deliberately not PROJ.  This covers the coordinate systems gridded
 * geophysical data is delivered in -- geographic degrees, a transverse
 * Mercator zone, and Web Mercator -- and says plainly when it does not
 * recognise one.  The point is not to transform data; the raster stays in the
 * grid it was written in.  The point is to be able to read a position off the
 * screen in a system somebody else can use.
 *
 * The mathematics is Snyder's series, which holds to a few millimetres inside
 * a UTM zone.  That is far below the pixel size of any survey and far below
 * the accuracy of the data itself; a viewer that needed better than that would
 * be the wrong place to notice.
 */
#ifndef SC_PROJ_H
#define SC_PROJ_H

typedef enum {
    SC_PROJ_NONE = 0,   /* not recognised: say so rather than guess */
    SC_PROJ_LATLON,     /* geographic, degrees                      */
    SC_PROJ_TM,         /* transverse Mercator; UTM is one setting  */
    SC_PROJ_WEBMERC     /* spherical Mercator, as the web uses it   */
} sc_proj_kind;

typedef struct {
    sc_proj_kind kind;
    double a, f;        /* ellipsoid: semi-major axis and flattening */
    double lon0;        /* central meridian, degrees                 */
    double k0;          /* scale factor on the central meridian      */
    double x0, y0;      /* false easting and northing                */
    int    epsg;
    char   name[32];    /* "UTM 56S", "WGS 84", for the status line  */
} sc_proj;

/* Recognises an EPSG code, or a "EPSG:nnnn" string.  Returns 0 on success and
   -1 when the code is not one of the ones handled, in which case p->kind is
   SC_PROJ_NONE and the caller should say the system is unknown rather than
   pretend a coordinate means something. */
int sc_proj_from_epsg(sc_proj *p, int epsg);
int sc_proj_from_crs(sc_proj *p, const char *crs);

/* Projected coordinates to geographic degrees, and back.  Return 0 on
   success.  Both are exact inverses of one another to the accuracy of the
   series, which the tests check by round trip as well as against reference
   points computed by PROJ. */
int sc_proj_to_lonlat(const sc_proj *p, double x, double y,
                      double *lon, double *lat);
int sc_proj_from_lonlat(const sc_proj *p, double lon, double lat,
                        double *x, double *y);

/* Formats a longitude and latitude the way a geophysicist writes them:
   degrees with enough places to identify a metre, and a hemisphere letter
   rather than a sign. */
void sc_proj_format_lonlat(char *out, int outsz, double lon, double lat);

#endif /* SC_PROJ_H */
