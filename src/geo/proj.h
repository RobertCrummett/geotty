/* proj.h -- the projections a raster viewer actually needs.
 *
 * Deliberately not PROJ.  The point is not to transform data: the raster
 * stays in the grid it was written in, and nothing here ever writes one.
 * The point is to read a position off the screen in a system somebody else
 * can use, and to say plainly when that cannot be done rather than to
 * invent a coordinate.
 *
 * Breadth is the goal all the same, because a survey flown in 1974 is as
 * worth looking at as one flown last year and arrives in whatever grid its
 * country used then.  So the list below is long, and every method on it
 * earns its place by being one that gridded geophysical data actually
 * arrives in.  What is deliberately absent is everything PROJ is for:
 * datum shifts, grid-based transformations, vertical systems, and any
 * notion that two systems can be converted into one another to survey
 * accuracy.  Positions here are read to the meter through the ellipsoid
 * the file names, and a datum shift of a hundred meters is not applied and
 * not pretended away -- :h limits says so where a user can read it.
 *
 * The mathematics is Snyder (USGS Professional Paper 1395) throughout, with
 * the EPSG Guidance Note 7-2 formulation where Snyder has no ellipsoidal
 * form.  It holds to a few millimeters inside a zone, which is far below
 * the pixel size of any survey and far below the accuracy of the data
 * itself; a viewer that needed better than that would be the wrong place to
 * notice.  Every method is checked against PROJ at points spread across its
 * useful area, because projection code is the kind that runs, produces
 * numbers, and is wrong in a way nobody sees.
 */
#ifndef GTY_PROJ_H
#define GTY_PROJ_H

typedef enum {
    GTY_PROJ_NONE = 0,   /* not recognized: say so rather than guess  */
    GTY_PROJ_LATLON,     /* geographic, degrees                       */
    GTY_PROJ_TM,         /* transverse Mercator; UTM is one setting   */
    GTY_PROJ_WEBMERC,    /* spherical Mercator, as the web uses it    */
    GTY_PROJ_LCC,        /* Lambert conformal conic, one or two SPs   */
    GTY_PROJ_AEA,        /* Albers equal area, two parallels          */
    GTY_PROJ_MERC,       /* Mercator on the ellipsoid, 1SP or 2SP     */
    GTY_PROJ_STEREO,     /* stereographic: polar, oblique, equatorial */
    GTY_PROJ_STEREA,     /* oblique stereographic (Schreiber double)  */
    GTY_PROJ_LAEA,       /* Lambert azimuthal equal area              */
    GTY_PROJ_CASS,       /* Cassini-Soldner                           */
    GTY_PROJ_EQC,        /* equidistant cylindrical; Plate Carree     */
    GTY_PROJ_SINU,       /* sinusoidal                                */
    GTY_PROJ_CEA,        /* cylindrical equal area; EASE-Grid global  */
    GTY_PROJ_OMERC,      /* Hotine oblique Mercator                   */
    GTY_PROJ_SOMERC      /* Swiss oblique Mercator                    */
} gty_proj_kind;

typedef struct {
    gty_proj_kind kind;
    double a, f;        /* ellipsoid: semi-major axis and flattening */
    double lon0;        /* central meridian, degrees                 */
    double lat0;        /* latitude of origin; the conics need it    */
    double lat1, lat2;  /* standard parallels, for the conics        */
    double k0;          /* scale factor on the central meridian      */
    double x0, y0;      /* false easting and northing                */
    double alpha;       /* azimuth of the center line, oblique only  */
    double gamma;       /* angle from which the grid is rectified    */
    /* Meters per coordinate unit.  A good deal of American survey data is
       gridded in US survey feet, and the geotransform is in the file's own
       units, so the readout is wrong by a factor of three without this.
       Zero reads as one, so a caller that does not know may leave it. */
    double unit;
    /* The axes run west and south, which is how the South African Lo belts
       and a few other national grids are defined.  Not a curiosity: it is
       what a Witwatersrand or Bushveld survey arrives in. */
    int    south_orientated;
    /* Which of the two oblique Mercator variants: u measured from the
       projection center rather than from the aposphere's equator.  A
       constant offset, and not guessable from the other parameters, so it
       is carried rather than assumed.  PROJ spells it `+no_uoff`. */
    int    center_offset;
    int    epsg;
    char   name[48];    /* "UTM 56S", "WGS 84", for the status line  */
} gty_proj;

/* Builds a projection from parameters rather than from a code, which is what
   a GeoTIFF that spells its projection out in GeoKeys needs -- a file may
   describe a system that has no EPSG code at all, and refusing those would
   mean refusing a good deal of processed data.  `kind` must be one of the
   projected kinds.  Returns 0 on success. */
int gty_proj_set(gty_proj *p, gty_proj_kind kind, double a, double f,
                double lon0, double lat0, double lat1, double lat2,
                double k0, double x0, double y0, const char *name);
/* Not the oblique Mercators: they need an azimuth and a rectified grid angle
   and there is nowhere here to put them, so they are refused rather than
   built with both at zero.  Those two are reached from a PROJ string or from
   WKT, which carry the angles. */

/* Recognizes an EPSG code, or a "EPSG:nnnn" string.  Returns 0 on success and
   -1 when the code is not one of the ones handled, in which case p->kind is
   GTY_PROJ_NONE and the caller should say the system is unknown rather than
   pretend a coordinate means something. */
int gty_proj_from_epsg(gty_proj *p, int epsg);
int gty_proj_from_crs(gty_proj *p, const char *crs);

/* The code for a system a file named in words, or 0.
 *
 * A Geosoft database and a good deal of WKT say "WGS 84 / UTM zone 11N"
 * and never say 32611, and the name is no use as an argument to anything:
 * cs2cs, gdalwarp and ogr2ogr all want the code.  Only an exact match of
 * the registry's own name for a system is taken -- that is a lookup, not a
 * guess -- so a name that is merely like one answers 0 and the caller says
 * the name instead. */
int gty_proj_epsg_from_name(const char *name);

/* Whether two systems are the same ground, compared by what they compute
 * rather than by what they are called.
 *
 * The label is not the system.  data/vector/area1_flight_path.prj says
 * PROJCS["WGS_1984_UTM_Zone_11N", ... AUTHORITY["EPSG",32611]] and the
 * Geosoft grid of the same survey says "WGS 84 / UTM zone 11N"; both parse
 * to UTM 11N on WGS 84 and neither string is a prefix of the other.  A
 * buffer that compared the strings refused to put the flight lines over
 * their own magnetics.
 *
 * Two systems neither of which was recognized cannot be compared this way
 * and are not the caller's to guess about -- the answer is 0, and the
 * caller falls back to the labels, which is the only evidence left.
 *
 * The tolerances are there because these numbers arrive as decimal text
 * from four kinds of file.  A central meridian written -117.0 and one
 * written -116.99999999 are the same meridian; 1e-9 degrees is 0.1 mm of
 * ground and no file means anything by a difference that small. */
int gty_proj_same(const gty_proj *p, const gty_proj *q);

/* Builds a projection from a description rather than a code.  A code names
   a system; a description spells it out, and the second is the difference
   between knowing a few hundred systems and knowing any system a file can
   describe -- which is what historic survey data needs, since a grid flown
   in 1968 arrives with parameters and no code at all.

   `gty_proj_from_proj4` reads the PROJ string GDAL and Geosoft write into
   sidecars; `gty_proj_from_wkt` reads the WKT an ESRI .prj and a GeoTIFF
   citation carry.  `name` is what to call it on the status line, and may be
   NULL -- the WKT reader takes the name out of the text.  Both return 0 on
   success and -1 when the method is not one this transforms, leaving
   p->kind as GTY_PROJ_NONE so the caller says so rather than inventing a
   coordinate. */
int gty_proj_from_proj4(gty_proj *p, const char *s, const char *name);
int gty_proj_from_wkt(gty_proj *p, const char *wkt);

/* The horizontal half of a WKT, taken on its own, as a label and -- where it
   can be computed -- a projection.

   A compound system is PROJCS and VERT_CS side by side, and anything that
   takes the last AUTHORITY or the last UNIT in the text gets the vertical
   one.  So the first projected (or else geographic) system is cut out to
   its matching bracket and read alone.  `crs` receives "EPSG:n" when that
   system carries a code of its own, in either generation of WKT, and its
   name otherwise.  Returns 0 when `p` can be computed with, -1 when only
   the label (or nothing, and then crs is empty) is known. */
int gty_proj_from_wkt_horizontal(gty_proj *p, const char *wkt,
                                char *crs, int crssz);

/* Projected coordinates to geographic degrees, and back.  Return 0 on
   success.  Both are exact inverses of one another to the accuracy of the
   series, which the tests check by round trip as well as against reference
   points computed by PROJ. */
int gty_proj_to_lonlat(const gty_proj *p, double x, double y,
                      double *lon, double *lat);
int gty_proj_from_lonlat(const gty_proj *p, double lon, double lat,
                        double *x, double *y);

/* Formats a longitude and latitude the way a geophysicist writes them:
   degrees with enough places to identify a meter, and a hemisphere letter
   rather than a sign. */
void gty_proj_format_lonlat(char *out, int outsz, double lon, double lat);

/* Reads back what that printed, and the other ways the same thing is written:
   "27.32528S 147.30325E", "147.3E 27.3S", "-27.32528 147.30325S".  Returns 0
   only when both a latitude and a longitude were identified by hemisphere
   letters, so a pair of plain numbers is never mistaken for degrees -- the
   viewer uses that to tell a position in degrees from one in the file's own
   coordinates without needing a separate command for each. */
int gty_proj_parse_lonlat(const char *s, double *lon, double *lat);

#endif /* GTY_PROJ_H */
