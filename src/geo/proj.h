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
    SC_PROJ_WEBMERC,    /* spherical Mercator, as the web uses it   */
    SC_PROJ_LCC,        /* Lambert conformal conic, two parallels   */
    SC_PROJ_AEA         /* Albers equal area, two parallels         */
} sc_proj_kind;

typedef struct {
    sc_proj_kind kind;
    double a, f;        /* ellipsoid: semi-major axis and flattening */
    double lon0;        /* central meridian, degrees                 */
    double lat0;        /* latitude of origin; the conics need it    */
    double lat1, lat2;  /* standard parallels, for the conics        */
    double k0;          /* scale factor on the central meridian      */
    double x0, y0;      /* false easting and northing                */
    int    epsg;
    char   name[40];    /* "UTM 56S", "WGS 84", for the status line  */
} sc_proj;

/* Builds a projection from parameters rather than from a code, which is what
   a GeoTIFF that spells its projection out in GeoKeys needs -- a file may
   describe a system that has no EPSG code at all, and refusing those would
   mean refusing a good deal of processed data.  `kind` must be one of the
   projected kinds.  Returns 0 on success. */
int sc_proj_set(sc_proj *p, sc_proj_kind kind, double a, double f,
                double lon0, double lat0, double lat1, double lat2,
                double k0, double x0, double y0, const char *name);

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

/* Reads back what that printed, and the other ways the same thing is written:
   "27.32528S 147.30325E", "147.3E 27.3S", "-27.32528 147.30325S".  Returns 0
   only when both a latitude and a longitude were identified by hemisphere
   letters, so a pair of plain numbers is never mistaken for degrees -- the
   viewer uses that to tell a position in degrees from one in the file's own
   coordinates without needing a separate command for each. */
int sc_proj_parse_lonlat(const char *s, double *lon, double *lat);

#endif /* SC_PROJ_H */
