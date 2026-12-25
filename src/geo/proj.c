#include "geo/proj.h"
#include "geo/epsg.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI      3.14159265358979323846
#define DEG2RAD (PI / 180.0)
#define RAD2DEG (180.0 / PI)

/* The two ellipsoids that between them cover essentially all modern survey
   data.  They differ by about a tenth of a millimeter in the semi-minor axis,
   which is why nobody converting between WGS 84 and GDA94 for display
   purposes ever notices; they are kept apart anyway because carrying the
   wrong one is the sort of thing that is hard to find later. */
#define WGS84_A 6378137.0
#define WGS84_F (1.0 / 298.257223563)
#define GRS80_A 6378137.0
#define GRS80_F (1.0 / 298.257222101)

static void set_utm(gty_proj *p, int zone, int south, double a, double f,
                    const char *datum)
{
    p->kind = GTY_PROJ_TM;
    p->a = a;
    p->f = f;
    p->lon0 = -183.0 + 6.0 * zone;
    p->k0 = 0.9996;
    p->x0 = 500000.0;
    p->y0 = south ? 10000000.0 : 0.0;
    snprintf(p->name, sizeof p->name, "%s %d%c", datum, zone,
             south ? 'S' : 'N');
}

/* The conics.  Unlike UTM there is no arithmetic to derive these from, so
   they are a table -- and a short one on purpose: these are the national and
   continental grids that gridded geophysical data actually arrives in.  Every
   row was read out of PROJ rather than remembered.  A file that uses some
   other conic is not lost: if it spells its parameters out in GeoKeys, the
   reader builds the projection from those instead. */
static const struct {
    int          epsg;
    gty_proj_kind kind;
    double       lat0, lon0, lat1, lat2, x0, y0;
    const char  *name;
} CONICS[] = {
    { 2154, GTY_PROJ_LCC, 46.5, 3.0, 49.0, 44.0, 700000.0, 6600000.0,
      "Lambert-93" },
    { 3347, GTY_PROJ_LCC, 63.390675, -91.8666666666667, 49.0, 77.0,
      6200000.0, 3000000.0, "Statistics Canada Lambert" },
    { 3978, GTY_PROJ_LCC, 49.0, -95.0, 49.0, 77.0, 0.0, 0.0,
      "Canada Atlas Lambert" },
    { 5070, GTY_PROJ_AEA, 23.0, -96.0, 29.5, 45.5, 0.0, 0.0,
      "Conus Albers" },
    { 3005, GTY_PROJ_AEA, 45.0, -126.0, 50.0, 58.5, 1000000.0, 0.0,
      "BC Albers" },
    { 3577, GTY_PROJ_AEA, 0.0, 132.0, -18.0, -36.0, 0.0, 0.0,
      "GDA94 Australian Albers" },
    { 9473, GTY_PROJ_AEA, 0.0, 132.0, -18.0, -36.0, 0.0, 0.0,
      "GDA2020 Australian Albers" }
};

int gty_proj_set(gty_proj *p, gty_proj_kind kind, double a, double f,
                double lon0, double lat0, double lat1, double lat2,
                double k0, double x0, double y0, const char *name)
{
    if (!p) return -1;
    /* The oblique Mercators are refused because this call has nowhere to put
       them: they need an azimuth and a rectified grid angle, and the
       parameters here are the two standard parallels every other projected
       kind uses.  Building one through this would leave both angles at zero,
       which is a projection that computes and is not the one the file names.
       They are reached from a PROJ string or from WKT, which set the fields
       directly and have somewhere to put an angle. */
    if (kind == GTY_PROJ_NONE || kind == GTY_PROJ_OMERC ||
        kind == GTY_PROJ_SOMERC)
        return -1;
    if (!(a > 0.0) || f < 0.0 || f >= 1.0) return -1;

    memset(p, 0, sizeof *p);
    p->kind = kind;
    p->a = a;
    p->f = f;
    p->lon0 = lon0;
    p->lat0 = lat0;
    p->lat1 = lat1;
    p->lat2 = lat2;
    p->k0 = k0 > 0.0 ? k0 : 1.0;
    p->x0 = x0;
    p->y0 = y0;
    p->unit = 1.0;
    snprintf(p->name, sizeof p->name, "%s", name && *name ? name : "projected");
    return 0;
}

int gty_proj_from_epsg(gty_proj *p, int epsg)
{
    size_t ci;

    memset(p, 0, sizeof *p);
    p->epsg = epsg;
    p->k0 = 1.0;

    /* Geographic systems.  For display they are interchangeable at the meter
       level, so they differ here only in what the status line calls them. */
    if (epsg == 4326 || epsg == 4979) {
        p->kind = GTY_PROJ_LATLON;
        p->a = WGS84_A; p->f = WGS84_F;
        snprintf(p->name, sizeof p->name, "WGS 84");
        return 0;
    }
    if (epsg == 4283 || epsg == 7844 || epsg == 4258) {
        p->kind = GTY_PROJ_LATLON;
        p->a = GRS80_A; p->f = GRS80_F;
        snprintf(p->name, sizeof p->name, "%s",
                 epsg == 4283 ? "GDA94" : epsg == 7844 ? "GDA2020" : "ETRS89");
        return 0;
    }
    if (epsg == 3857 || epsg == 900913 || epsg == 3785) {
        p->kind = GTY_PROJ_WEBMERC;
        p->a = WGS84_A; p->f = 0.0;      /* spherical, by definition */
        snprintf(p->name, sizeof p->name, "Web Mercator");
        return 0;
    }

    /* UTM on WGS 84: the usual delivery system for anything global. */
    if (epsg >= 32601 && epsg <= 32660) {
        set_utm(p, epsg - 32600, 0, WGS84_A, WGS84_F, "UTM");
        return 0;
    }
    if (epsg >= 32701 && epsg <= 32760) {
        set_utm(p, epsg - 32700, 1, WGS84_A, WGS84_F, "UTM");
        return 0;
    }
    /* MGA: Australian radiometric surveys are delivered in these, and this
       project's first datasets are radiometric. */
    if (epsg >= 28348 && epsg <= 28358) {
        set_utm(p, epsg - 28300, 1, GRS80_A, GRS80_F, "MGA94");
        return 0;
    }
    if (epsg >= 7846 && epsg <= 7859) {
        set_utm(p, epsg - 7800, 1, GRS80_A, GRS80_F, "MGA2020");
        return 0;
    }
    /* ETRS89 and NAD83 UTM, for European and North American data. */
    if (epsg >= 25828 && epsg <= 25838) {
        set_utm(p, epsg - 25800, 0, GRS80_A, GRS80_F, "ETRS89 UTM");
        return 0;
    }
    if (epsg >= 26901 && epsg <= 26923) {
        set_utm(p, epsg - 26900, 0, GRS80_A, GRS80_F, "NAD83 UTM");
        return 0;
    }

    for (ci = 0; ci < sizeof CONICS / sizeof CONICS[0]; ci++) {
        if (CONICS[ci].epsg != epsg) continue;
        gty_proj_set(p, CONICS[ci].kind, GRS80_A, GRS80_F,
                    CONICS[ci].lon0, CONICS[ci].lat0,
                    CONICS[ci].lat1, CONICS[ci].lat2,
                    1.0, CONICS[ci].x0, CONICS[ci].y0, CONICS[ci].name);
        p->epsg = epsg;
        return 0;
    }

    /* And the table, which is the long tail: every national grid, every
       historic zone family, and every polar and oblique system this can
       transform.  Searched after the arithmetic above rather than instead of
       it, so the systems most data arrives in cost no search at all and the
       names the status line has always shown for those do not change.

       Linearly, which costs nothing: it happens once when a dataset is
       opened, not once per pixel.  Each row is PROJ's own description of the
       system, read by the same parser a file that spells its projection out
       goes through -- so a code and a description cannot disagree. */
    {
        int i;

        for (i = 0; i < GTY_EPSG_N; i++) {
            if (GTY_EPSG[i].epsg != epsg) continue;
            if (gty_proj_from_proj4(p, GTY_EPSG[i].p4, GTY_EPSG[i].name) != 0)
                break;
            p->epsg = epsg;
            return 0;
        }
    }

    memset(p, 0, sizeof *p);
    p->epsg = epsg;
    p->kind = GTY_PROJ_NONE;
    return -1;
}

int gty_proj_epsg_from_name(const char *name)
{
    int  zone, i;
    char hemi, tail;

    if (!name || !*name) return 0;
    /* The WGS 84 zones are arithmetic above and so are not rows of the
       table; they are also most of what there is.  The trailing %c is how
       sscanf is made to say the name ended where the pattern did. */
    if (sscanf(name, "WGS 84 / UTM zone %d%c%c", &zone, &hemi, &tail) == 2 &&
        zone >= 1 && zone <= 60 && (hemi == 'N' || hemi == 'S'))
        return (hemi == 'N' ? 32600 : 32700) + zone;
    for (i = 0; i < GTY_EPSG_N; i++)
        if (strcmp(GTY_EPSG[i].name, name) == 0) return GTY_EPSG[i].epsg;
    return 0;
}

/* ------------------------------------------- reading a system's description */

/* A code names a system; a description spells it out.  Both arrive, and the
 * second is what makes the difference between a viewer that knows a few
 * hundred systems and one that knows any system a file can describe.
 *
 * Historic survey data is the reason.  A grid flown in 1968 and reprocessed
 * in 1994 arrives with a projection nobody assigned a code to, or with a
 * code from a register that no longer exists, and a sidecar that spells the
 * parameters out in full.  Refusing those would refuse most of what is
 * worth looking at.
 *
 * Two spellings are read: the PROJ string, which is what GDAL and Geosoft
 * write into sidecars, and WKT, which is what an ESRI .prj and a GeoTIFF's
 * citation carry.  They name the same things differently and are parsed
 * into the same struct.
 */

/* The ellipsoids these files name.  Read out of PROJ's own table rather
   than remembered -- `proj -le` prints it -- because a digit wrong in a
   flattening is a tenth of a millimeter nobody will ever see and a digit
   wrong in an axis is a kilometer everybody will. */
static const struct {
    const char *name;
    double      a, rf;          /* rf 0 means a sphere */
} ELLIPSOIDS[] = {
    { "WGS84",      6378137.0,    298.257223563 },
    { "GRS80",      6378137.0,    298.257222101 },
    { "GRS67",      6378160.0,    298.247167427 },
    { "intl",       6378388.0,    297.0 },
    { "clrk66",     6378206.4,    294.9786982138 },
    { "clrk80",     6378249.145,  293.4663 },
    { "clrk80ign",  6378249.2,    293.4660212936269 },
    { "bessel",     6377397.155,  299.1528128 },
    { "bess_nam",   6377483.865,  299.1528128 },
    { "airy",       6377563.396,  299.3249646 },
    { "mod_airy",   6377340.189,  299.3249646 },
    { "krass",      6378245.0,    298.3 },
    { "aust_SA",    6378160.0,    298.25 },
    { "WGS72",      6378135.0,    298.26 },
    { "WGS66",      6378145.0,    298.25 },
    { "helmert",    6378200.0,    298.3 },
    { "evrst30",    6377276.345,  300.8017 },
    { "evrst48",    6377304.063,  300.8017 },
    { "evrst56",    6377301.243,  300.8017 },
    { "evrst69",    6377295.664,  300.8017 },
    { "evrstSS",    6377298.556,  300.8017 },
    { "fschr60",    6378166.0,    298.3 },
    { "fschr68",    6378150.0,    298.3 },
    { "engelis",    6378136.05,   298.2566 },
    { "SGS85",      6378136.0,    298.257 },
    { "IAU76",      6378140.0,    298.257 },
    { "plessis",    6376523.0,    308.641 },
    { "sphere",     6370997.0,    0.0 }
};

/* A datum names an ellipsoid, and a file is as likely to give one as the
   other.  Only the ellipsoid is taken: the shift between datums is PROJ's
   business and is stated as a limit rather than applied  (:h limits). */
static const struct { const char *name, *ellps; } DATUMS[] = {
    { "WGS84",      "WGS84" },
    { "GGRS87",     "GRS80" },
    { "NAD83",      "GRS80" },
    { "NAD27",      "clrk66" },
    { "potsdam",    "bessel" },
    { "carthage",   "clrk80ign" },
    { "hermannskogel", "bessel" },
    { "ire65",      "mod_airy" },
    { "nzgd49",     "intl" },
    { "OSGB36",     "airy" }
};

static int str_eq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        int ca = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a;
        int cb = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;

        if (ca != cb) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

static int ellipsoid_by_name(const char *name, double *a, double *f)
{
    size_t i;

    for (i = 0; i < sizeof ELLIPSOIDS / sizeof ELLIPSOIDS[0]; i++) {
        if (!str_eq_ci(name, ELLIPSOIDS[i].name)) continue;
        *a = ELLIPSOIDS[i].a;
        *f = ELLIPSOIDS[i].rf > 0.0 ? 1.0 / ELLIPSOIDS[i].rf : 0.0;
        return 0;
    }
    for (i = 0; i < sizeof DATUMS / sizeof DATUMS[0]; i++)
        if (str_eq_ci(name, DATUMS[i].name))
            return ellipsoid_by_name(DATUMS[i].ellps, a, f);
    return -1;
}

/* The methods, by the name PROJ gives them.  A name not on this list is not
   guessed at: the caller is told the system is unknown, which is the whole
   point of having a list at all. */
static const struct { const char *proj; gty_proj_kind kind; } METHODS[] = {
    { "longlat",  GTY_PROJ_LATLON  },
    { "latlong",  GTY_PROJ_LATLON  },
    { "utm",      GTY_PROJ_TM      },
    { "tmerc",    GTY_PROJ_TM      },
    { "etmerc",   GTY_PROJ_TM      },
    { "lcc",      GTY_PROJ_LCC     },
    { "aea",      GTY_PROJ_AEA     },
    { "merc",     GTY_PROJ_MERC    },
    { "webmerc",  GTY_PROJ_WEBMERC },
    { "stere",    GTY_PROJ_STEREO  },
    { "sterea",   GTY_PROJ_STEREA  },
    { "laea",     GTY_PROJ_LAEA    },
    { "cass",     GTY_PROJ_CASS    },
    { "eqc",      GTY_PROJ_EQC     },
    { "sinu",     GTY_PROJ_SINU    },
    { "cea",      GTY_PROJ_CEA     },
    { "omerc",    GTY_PROJ_OMERC   },
    { "somerc",   GTY_PROJ_SOMERC  }
};

/* The value of `+key=`, copied out.  Returns 0 when the key is absent, so a
   caller can tell "not given" from "given as zero" -- which matters:
   +lat_ts=0 is the equator and means something different from no +lat_ts at
   all. */
static int p4_get(const char *s, const char *key, char *out, int outsz)
{
    size_t klen = strlen(key);
    const char *q = s;

    while ((q = strchr(q, '+')) != NULL) {
        q++;
        if (strncmp(q, key, klen) != 0) { continue; }
        if (q[klen] != '=') {
            /* A bare +key, such as +south or +no_uoff. */
            if (q[klen] == 0 || q[klen] == ' ') {
                if (outsz > 0) out[0] = 0;
                return 1;
            }
            continue;
        }
        q += klen + 1;
        {
            int n = 0;
            while (*q && *q != ' ' && n < outsz - 1) out[n++] = *q++;
            out[n] = 0;
        }
        return 1;
    }
    return 0;
}

static int p4_num(const char *s, const char *key, double *v)
{
    char buf[64];

    if (!p4_get(s, key, buf, (int)sizeof buf) || !buf[0]) return 0;
    *v = strtod(buf, NULL);
    return 1;
}

/* Meters per coordinate unit, by the name PROJ gives it. */
static double unit_by_name(const char *u)
{
    if (str_eq_ci(u, "m") || str_eq_ci(u, "metre") || str_eq_ci(u, "meter"))
        return 1.0;
    if (str_eq_ci(u, "us-ft")) return 1200.0 / 3937.0;
    if (str_eq_ci(u, "ft"))    return 0.3048;
    if (str_eq_ci(u, "link"))  return 0.201168;
    if (str_eq_ci(u, "yd"))    return 0.9144;
    if (str_eq_ci(u, "us-yd")) return 3600.0 / 3937.0;
    if (str_eq_ci(u, "km"))    return 1000.0;
    if (str_eq_ci(u, "ind-ft")) return 0.30479841;
    if (str_eq_ci(u, "ind-yd")) return 0.91439523;
    if (str_eq_ci(u, "kmi"))   return 1852.0;
    return 0.0;                              /* not one this knows */
}

int gty_proj_from_proj4(gty_proj *p, const char *s, const char *name)
{
    char   buf[128];
    double a = WGS84_A, f = WGS84_F, v;
    size_t i;
    gty_proj_kind kind = GTY_PROJ_NONE;

    if (!p || !s) return -1;
    memset(p, 0, sizeof *p);

    if (!p4_get(s, "proj", buf, (int)sizeof buf) || !buf[0]) return -1;
    for (i = 0; i < sizeof METHODS / sizeof METHODS[0]; i++)
        if (str_eq_ci(buf, METHODS[i].proj)) { kind = METHODS[i].kind; break; }
    if (kind == GTY_PROJ_NONE) return -1;

    /* The ellipsoid, in the order a file states it: an explicit axis pair
       beats a name, and a name beats the default.  +R is a sphere, which
       several gridded products really are defined on -- the MODIS tiles
       among them -- and a sphere is not the same picture as an ellipsoid. */
    if (p4_get(s, "ellps", buf, (int)sizeof buf) && buf[0])
        (void)ellipsoid_by_name(buf, &a, &f);
    else if (p4_get(s, "datum", buf, (int)sizeof buf) && buf[0])
        (void)ellipsoid_by_name(buf, &a, &f);
    if (p4_num(s, "R", &v) && v > 0.0) { a = v; f = 0.0; }
    if (p4_num(s, "a", &v) && v > 0.0) {
        a = v;
        if (p4_num(s, "rf", &v) && v > 0.0)      f = 1.0 / v;
        else if (p4_num(s, "f", &v))             f = v;
        else if (p4_num(s, "b", &v) && v > 0.0)  f = (a - v) / a;
        else if (p4_get(s, "es", buf, (int)sizeof buf)) {
            double es = strtod(buf, NULL);
            f = 1.0 - sqrt(1.0 - es);
        }
    }
    if (!(a > 0.0) || f < 0.0 || f >= 1.0) return -1;

    p->kind = kind;
    p->a = a;
    p->f = f;
    p->k0 = 1.0;
    p->unit = 1.0;

    if (kind == GTY_PROJ_LATLON) {
        snprintf(p->name, sizeof p->name, "%s", name && *name ? name
                                                              : "geographic");
        return 0;
    }

    /* A UTM zone is the one method stated as a number rather than as a
       central meridian, and is much the commonest thing in these strings. */
    if (p4_get(s, "proj", buf, (int)sizeof buf) && str_eq_ci(buf, "utm")) {
        double zone = 0;

        if (!p4_num(s, "zone", &zone) || zone < 1.0 || zone > 60.0) return -1;
        p->lon0 = -183.0 + 6.0 * zone;
        p->k0 = 0.9996;
        p->x0 = 500000.0;
        p->y0 = p4_get(s, "south", buf, (int)sizeof buf) ? 10000000.0 : 0.0;
    } else {
        if (p4_num(s, "lon_0", &v))  p->lon0 = v;
        if (p4_num(s, "lonc", &v))   p->lon0 = v;   /* the oblique spelling */
        if (p4_num(s, "lat_0", &v))  p->lat0 = v;
        if (p4_num(s, "lat_1", &v))  p->lat1 = v;
        if (p4_num(s, "lat_2", &v))  p->lat2 = v;
        if (p4_num(s, "lat_ts", &v)) p->lat1 = v;   /* where scale is true */
        if (p4_num(s, "alpha", &v))  p->alpha = v;
        if (p4_num(s, "gamma", &v))  p->gamma = v;
        if (p4_num(s, "k_0", &v) && v > 0.0) p->k0 = v;
        else if (p4_num(s, "k", &v) && v > 0.0) p->k0 = v;
        if (p4_num(s, "x_0", &v))    p->x0 = v;
        if (p4_num(s, "y_0", &v))    p->y0 = v;
    }
    if (p->kind == GTY_PROJ_OMERC && p->gamma == 0.0) p->gamma = p->alpha;
    /* +no_uoff and +no_off both say the same thing: measure u from the
       aposphere's equator rather than from the projection center. */
    p->center_offset = !(p4_get(s, "no_uoff", buf, (int)sizeof buf) ||
                         p4_get(s, "no_off", buf, (int)sizeof buf));

    if (p4_get(s, "units", buf, (int)sizeof buf) && buf[0]) {
        double u = unit_by_name(buf);

        if (u <= 0.0) return -1;             /* a unit this cannot honor */
        p->unit = u;
    }
    if (p4_num(s, "to_meter", &v) && v > 0.0) p->unit = v;
    if (p4_get(s, "axis", buf, (int)sizeof buf) && str_eq_ci(buf, "wsu"))
        p->south_orientated = 1;

    snprintf(p->name, sizeof p->name, "%s", name && *name ? name : "projected");
    return 0;
}

/* ------------------------------------------------------------------- WKT */

/* The other spelling of the same thing.  An ESRI .prj is one line of this, a
 * GeoTIFF may carry it as a citation, and an ERS header quotes it -- so a
 * reader that understands PROJ strings and not WKT still turns away a good
 * deal of ordinary data.
 *
 * Parsed by looking for the keywords rather than by building a tree: WKT
 * nests, but nothing wanted here is ambiguous about which nesting it is in,
 * and a parser that walks the structure would be several times the size for
 * no reading it gets right that this one gets wrong.  Where that stops being
 * true -- a compound CRS with two PROJCS in it -- the answer is to refuse,
 * which is what an unrecognized method already does.
 */

/* Just past `KW[`, or NULL. */
static const char *wkt_find(const char *s, const char *kw)
{
    size_t n = strlen(kw);
    const char *q = s;

    while ((q = strstr(q, kw)) != NULL) {
        const char *r = q + n;

        while (*r == ' ') r++;
        if (*r == '[' || *r == '(') return r + 1;
        q += n;
    }
    return NULL;
}

/* The nth comma-separated argument of a bracketed list, quotes stripped.
   Depth is counted so a nested list is one argument rather than several. */
static int wkt_arg(const char *p, int want, char *out, int outsz)
{
    int depth = 0, n = 0, arg = 0, quoted = 0;

    if (!p) return -1;
    out[0] = 0;
    for (; *p; p++) {
        if (*p == '"') { quoted = !quoted; continue; }
        if (!quoted) {
            if (*p == '[' || *p == '(') { depth++; continue; }
            if (*p == ']' || *p == ')') {
                if (depth == 0) break;
                depth--;
                continue;
            }
            if (*p == ',' && depth == 0) {
                if (arg == want) { out[n] = 0; return 0; }
                arg++;
                n = 0;
                continue;
            }
            if (*p == ' ' && n == 0) continue;
        }
        if (arg == want && n < outsz - 1) out[n++] = *p;
    }
    if (arg == want) { out[n] = 0; return 0; }
    return -1;
}

/* Every PARAMETER["name",value] is scanned for one named thus.  ESRI and
   OGC disagree about capitalization and nothing else, so the comparison is
   case-insensitive and the two spellings need no separate table. */
static int wkt_param(const char *s, const char *name, double *v)
{
    const char *q = s;
    char        got[96], val[64];

    while ((q = wkt_find(q, "PARAMETER")) != NULL) {
        if (wkt_arg(q, 0, got, (int)sizeof got) == 0 &&
            str_eq_ci(got, name) &&
            wkt_arg(q, 1, val, (int)sizeof val) == 0 && val[0]) {
            *v = strtod(val, NULL);
            return 1;
        }
    }
    return 0;
}

/* The projection methods as WKT spells them.  Where a name says which
   variant it is -- the two Hotine spellings differ in exactly that -- the
   name is what decides, since the parameters are identical either way. */
static const struct {
    const char  *wkt;
    gty_proj_kind kind;
    int          flags;      /* 1 south-orientated, 2 measured from center,
                                4 polar, true at its latitude_of_origin,
                                8 north pole, 16 south pole */
} WKT_METHODS[] = {
    { "Transverse_Mercator_South_Orientated",       GTY_PROJ_TM,     1 },
    { "Transverse_Mercator",                        GTY_PROJ_TM,     0 },
    { "Gauss_Kruger",                               GTY_PROJ_TM,     0 },
    { "Lambert_Conformal_Conic_2SP",                GTY_PROJ_LCC,    0 },
    { "Lambert_Conformal_Conic_1SP",                GTY_PROJ_LCC,    0 },
    { "Lambert_Conformal_Conic",                    GTY_PROJ_LCC,    0 },
    { "Albers_Conic_Equal_Area",                    GTY_PROJ_AEA,    0 },
    { "Albers",                                     GTY_PROJ_AEA,    0 },
    { "Mercator_1SP",                               GTY_PROJ_MERC,   0 },
    { "Mercator_2SP",                               GTY_PROJ_MERC,   0 },
    { "Mercator_Auxiliary_Sphere",                  GTY_PROJ_WEBMERC,0 },
    { "Mercator",                                   GTY_PROJ_MERC,   0 },
    { "Polar_Stereographic",                        GTY_PROJ_STEREO, 4 },
    { "Oblique_Stereographic",                      GTY_PROJ_STEREA, 0 },
    { "Double_Stereographic",                       GTY_PROJ_STEREA, 0 },
    { "Stereographic_North_Pole",                   GTY_PROJ_STEREO, 8 },
    { "Stereographic_South_Pole",                   GTY_PROJ_STEREO, 16 },
    { "Stereographic",                              GTY_PROJ_STEREO, 0 },
    { "Lambert_Azimuthal_Equal_Area",               GTY_PROJ_LAEA,   0 },
    { "Cassini_Soldner",                            GTY_PROJ_CASS,   0 },
    { "Cassini",                                    GTY_PROJ_CASS,   0 },
    { "Equidistant_Cylindrical",                    GTY_PROJ_EQC,    0 },
    { "Equirectangular",                            GTY_PROJ_EQC,    0 },
    { "Plate_Carree",                               GTY_PROJ_EQC,    0 },
    { "Sinusoidal",                                 GTY_PROJ_SINU,   0 },
    { "Cylindrical_Equal_Area",                     GTY_PROJ_CEA,    0 },
    { "Behrmann",                                   GTY_PROJ_CEA,    0 },
    { "Swiss_Oblique_Cylindrical",                  GTY_PROJ_SOMERC, 0 },
    { "Hotine_Oblique_Mercator_Azimuth_Natural_Origin", GTY_PROJ_OMERC, 0 },
    { "Hotine_Oblique_Mercator_Two_Point_Natural_Origin", GTY_PROJ_NONE, 0 },
    { "Hotine_Oblique_Mercator_Azimuth_Center",     GTY_PROJ_OMERC,  2 },
    { "Rectified_Skew_Orthomorphic_Natural_Origin", GTY_PROJ_OMERC,  0 },
    { "Rectified_Skew_Orthomorphic_Center",         GTY_PROJ_OMERC,  2 },
    { "Hotine_Oblique_Mercator",                    GTY_PROJ_OMERC,  2 },
    { "Oblique_Mercator",                           GTY_PROJ_OMERC,  2 }
};

/* Where a vertical system begins, or the end of the text.  ArcGIS appends
   one after the PROJCS, a compound system holds both, and some lidar
   software puts it inside.  Either way its UNIT and its AUTHORITY come last
   and are about height: a New Mexico survey in feet, whose heights gave
   their foot as 1.0, was placed eleven degrees north of itself. */
static const char *wkt_vertical(const char *s)
{
    static const char *const KW[] = { "VERTCS", "VERT_CS", "VERTCRS" };
    const char *at = s + strlen(s), *q;
    size_t      i;

    for (i = 0; i < sizeof KW / sizeof KW[0]; i++)
        if ((q = wkt_find(s, KW[i])) != NULL && q < at) at = q;
    return at;
}

int gty_proj_from_wkt(gty_proj *p, const char *wkt)
{
    char        buf[128], val[64];
    const char *q, *up;
    double      a = WGS84_A, f = WGS84_F, v, unit = 1.0;
    size_t      i;
    int         flags = 0;
    gty_proj_kind kind = GTY_PROJ_NONE;

    if (!p || !wkt || !*wkt) return -1;
    up = wkt_vertical(wkt);

    /* A code, if the text carries one and it is one we know, is the better
       answer: it names the system as well as describing it, and a file that
       carries both and disagrees with itself is trusting its code -- which
       is the reading every other reader here takes. */
    {
        int last = 0;

        /* The last AUTHORITY, and only the last.  WKT hangs one off nearly
           every part -- the spheroid, the datum, the prime meridian, each
           unit -- and any of those numbers could collide with a projected
           system's code and be believed.  The outermost is the one that
           names the whole thing, and in WKT1 the outermost is the last. */
        q = wkt;
        while ((q = wkt_find(q, "AUTHORITY")) != NULL && q < up) {
            char who[32];

            if (wkt_arg(q, 0, who, (int)sizeof who) == 0 &&
                str_eq_ci(who, "EPSG") &&
                wkt_arg(q, 1, val, (int)sizeof val) == 0 && val[0])
                last = (int)strtol(val, NULL, 10);
        }
        /* Unless the outermost has none, and what is left is the code of the
           degrees a projected system was made from: then the coordinates
           are not degrees, and the parameters say what they are. */
        if (last > 0 && gty_proj_from_epsg(p, last) == 0 &&
            (p->kind != GTY_PROJ_LATLON || !wkt_find(wkt, "PROJCS")))
            return 0;
    }

    memset(p, 0, sizeof *p);

    /* Geographic, with no projection at all, is a system too. */
    if (!wkt_find(wkt, "PROJCS") && wkt_find(wkt, "GEOGCS")) {
        q = wkt_find(wkt, "SPHEROID");
        if (q && wkt_arg(q, 1, val, (int)sizeof val) == 0 && val[0]) {
            a = strtod(val, NULL);
            if (wkt_arg(q, 2, val, (int)sizeof val) == 0 && val[0]) {
                double rf = strtod(val, NULL);
                f = rf > 0.0 ? 1.0 / rf : 0.0;
            }
        }
        p->kind = GTY_PROJ_LATLON;
        p->a = a;
        p->f = f;
        p->k0 = 1.0;
        p->unit = 1.0;
        q = wkt_find(wkt, "GEOGCS");
        if (q && wkt_arg(q, 0, buf, (int)sizeof buf) == 0 && buf[0])
            snprintf(p->name, sizeof p->name, "%s", buf);
        else
            snprintf(p->name, sizeof p->name, "geographic");
        return 0;
    }

    q = wkt_find(wkt, "PROJECTION");
    if (!q || wkt_arg(q, 0, buf, (int)sizeof buf) != 0 || !buf[0]) return -1;

    /* A projected system with no PARAMETER at all is a name and a method
       and nothing to compute with.  ESRI writes .prj files like that and
       leans on the AUTHORITY code for the rest -- flight.prj in this tree
       is one -- and taking the method alone would build a transverse
       Mercator on the Greenwich meridian with no false easting and report
       it as the survey's own system.  Every parameter defaulting to zero
       produces coordinates that are entirely well-formed and are somewhere
       else, which is the one failure this whole layer exists to refuse.
       Where the code above resolved it, we never reach here. */
    if (!wkt_find(wkt, "PARAMETER")) return -1;
    for (i = 0; i < sizeof WKT_METHODS / sizeof WKT_METHODS[0]; i++)
        if (str_eq_ci(buf, WKT_METHODS[i].wkt)) {
            kind = WKT_METHODS[i].kind;
            flags = WKT_METHODS[i].flags;
            break;
        }
    if (kind == GTY_PROJ_NONE) return -1;

    q = wkt_find(wkt, "SPHEROID");
    if (q && wkt_arg(q, 1, val, (int)sizeof val) == 0 && val[0]) {
        a = strtod(val, NULL);
        if (wkt_arg(q, 2, val, (int)sizeof val) == 0 && val[0]) {
            double rf = strtod(val, NULL);
            f = rf > 0.0 ? 1.0 / rf : 0.0;
        }
    }
    if (!(a > 0.0) || f < 0.0 || f >= 1.0) return -1;

    /* The linear unit is the last UNIT before any vertical system: WKT puts
       the angular one inside GEOGCS, which comes first.  Guarded by size rather than by
       position as well, since a degree is 0.0175 of a radian and no linear
       unit any file uses is anywhere near that small. */
    q = wkt;
    while ((q = wkt_find(q, "UNIT")) != NULL && q < up)
        if (wkt_arg(q, 1, val, (int)sizeof val) == 0 && val[0]) {
            double u = strtod(val, NULL);

            if (u > 0.001) unit = u;
        }

    p->kind = kind;
    p->a = a;
    p->f = f;
    p->k0 = 1.0;
    p->unit = unit;
    p->south_orientated = (flags & 1) != 0;
    p->center_offset = (flags & 2) != 0;

    if (wkt_param(wkt, "latitude_of_origin", &v))    p->lat0 = v;
    if (wkt_param(wkt, "latitude_of_center", &v))    p->lat0 = v;
    if (wkt_param(wkt, "Latitude_Of_Center", &v))    p->lat0 = v;
    if (wkt_param(wkt, "central_meridian", &v))      p->lon0 = v;
    if (wkt_param(wkt, "longitude_of_center", &v))   p->lon0 = v;
    if (wkt_param(wkt, "standard_parallel_1", &v))   p->lat1 = v;
    if (wkt_param(wkt, "standard_parallel_2", &v))   p->lat2 = v;
    if (wkt_param(wkt, "scale_factor", &v) && v > 0.0) p->k0 = v;
    if (wkt_param(wkt, "azimuth", &v))               p->alpha = v;
    if (wkt_param(wkt, "rectified_grid_angle", &v))  p->gamma = v;
    if (p->kind == GTY_PROJ_OMERC && p->gamma == 0.0) p->gamma = p->alpha;

    /* Which pole, and where scale is true.  GDAL's method puts the true
       parallel in latitude_of_origin; ESRI's two say the pole in the name of
       the method and nowhere else.  Read as plain centers, EPSG:3031 without
       its code was 3% out from the first and at the wrong pole from the
       second. */
    if ((flags & 4) && p->lat0 != 0.0 && fabs(p->lat0) < 89.9999) {
        p->lat1 = p->lat0;
        p->lat0 = p->lat0 > 0.0 ? 90.0 : -90.0;
    }
    if (flags & 8)  p->lat0 = 90.0;
    if (flags & 16) p->lat0 = -90.0;

    /* False easting and northing are in the file's own linear unit here,
       which is where WKT and a PROJ string differ: +x_0 is always meters.
       A US State Plane zone in feet is out by a factor of three without
       this, and out by exactly the sort of amount that still looks like a
       coordinate. */
    if (wkt_param(wkt, "false_easting", &v))  p->x0 = v * unit;
    if (wkt_param(wkt, "false_northing", &v)) p->y0 = v * unit;

    q = wkt_find(wkt, "PROJCS");
    if (q && wkt_arg(q, 0, buf, (int)sizeof buf) == 0 && buf[0])
        snprintf(p->name, sizeof p->name, "%s", buf);
    else
        snprintf(p->name, sizeof p->name, "projected");
    return 0;
}

int gty_proj_from_wkt_horizontal(gty_proj *p, const char *wkt,
                                char *crs, int crssz)
{
    static const char *const KW[] = { "PROJCS", "PROJCRS", "GEOGCS",
                                      "GEOGCRS", "GEODCRS" };
    const char *s = NULL, *q, *own = NULL;
    char       *part, name[64];
    size_t      n;
    int         i, depth = 1, quoted = 0, code = 0, rc = -1;

    memset(p, 0, sizeof *p);
    crs[0] = 0;
    for (i = 0; i < 5 && !s; i++) s = wkt_find(wkt, KW[i]);
    if (!s) return -1;
    i--;

    /* To the matching bracket, noticing on the way the authority that hangs
       off this system rather than off one of its parts. */
    for (q = s; *q && depth > 0; q++) {
        if (*q == '"') quoted = !quoted;
        if (quoted) continue;
        if (*q == '[' || *q == '(') depth++;
        else if (*q == ']' || *q == ')') depth--;
        else if (depth == 1 && (strncmp(q, "AUTHORITY", 9) == 0 ||
                                (strncmp(q, "ID", 2) == 0 && q[-1] == ',')))
            own = q;
    }
    if (depth != 0) return -1;                       /* cut off part way */

    if (own) {
        char who[32], val[32];

        own = strpbrk(own, "[(");
        if (own && wkt_arg(own + 1, 0, who, (int)sizeof who) == 0 &&
            str_eq_ci(who, "EPSG") &&
            wkt_arg(own + 1, 1, val, (int)sizeof val) == 0)
            code = (int)strtol(val, NULL, 10);
    }
    if (code > 0) {
        snprintf(crs, (size_t)crssz, "EPSG:%d", code);
        if (gty_proj_from_epsg(p, code) == 0) return 0;
    } else if (wkt_arg(s, 0, name, (int)sizeof name) == 0) {
        snprintf(crs, (size_t)crssz, "%s", name);
    }

    /* The parameters, in WKT1 only: the second generation spells every one
       of them differently and a file that uses it carries the code. */
    if (i == 0 || i == 2) {
        n = strlen(KW[i]);
        part = malloc((size_t)(q - s) + n + 2);
        if (!part) return -1;
        memcpy(part, KW[i], n);
        part[n] = '[';
        memcpy(part + n + 1, s, (size_t)(q - s));
        part[n + 1 + (size_t)(q - s)] = 0;
        rc = gty_proj_from_wkt(p, part);
        free(part);
    }
    return rc;
}

static int near_enough(double x, double y, double tol)
{
    double d = x - y;

    if (d != d) return 0;                 /* NaN is not near anything */
    return (d < 0 ? -d : d) <= tol;
}

int gty_proj_same(const gty_proj *p, const gty_proj *q)
{
    if (!p || !q) return 0;
    if (p->kind == GTY_PROJ_NONE || q->kind == GTY_PROJ_NONE) return 0;
    if (p->kind != q->kind) return 0;

    /* The ellipsoid, in meters and in a flattening.  A semi-major axis is
       six million meters and files write it to the millimeter at most, so a
       millimeter is the tolerance that matters; the flattening is a ratio
       near 1/298 and 1e-12 is far below what any file states. */
    if (!near_enough(p->a, q->a, 1e-3)) return 0;
    if (!near_enough(p->f, q->f, 1e-12)) return 0;

    /* Angles in degrees, offsets in meters, the scale factor a ratio. */
    if (!near_enough(p->lon0, q->lon0, 1e-9)) return 0;
    if (!near_enough(p->lat0, q->lat0, 1e-9)) return 0;
    if (!near_enough(p->lat1, q->lat1, 1e-9)) return 0;
    if (!near_enough(p->lat2, q->lat2, 1e-9)) return 0;
    if (!near_enough(p->alpha, q->alpha, 1e-9)) return 0;
    if (!near_enough(p->gamma, q->gamma, 1e-9)) return 0;
    if (!near_enough(p->k0, q->k0, 1e-12)) return 0;
    if (!near_enough(p->x0, q->x0, 1e-3)) return 0;
    if (!near_enough(p->y0, q->y0, 1e-3)) return 0;

    /* Units and axis direction are part of the system and not decoration:
       a grid in US survey feet and the same grid in meters put a reading
       in two different places, and a south-orientated Lo belt counts the
       other way.  Zero reads as one meter, which is what a caller that did
       not know leaves behind. */
    if (!near_enough(p->unit > 0.0 ? p->unit : 1.0,
                     q->unit > 0.0 ? q->unit : 1.0, 1e-12)) return 0;
    if (!p->south_orientated != !q->south_orientated) return 0;
    if (!p->center_offset != !q->center_offset) return 0;
    return 1;
}

int gty_proj_from_crs(gty_proj *p, const char *crs)
{
    int code = 0;

    memset(p, 0, sizeof *p);
    if (!crs || !*crs) return -1;
    /* "EPSG:32756", in either case, is what every reader here produces. */
    if ((crs[0] == 'E' || crs[0] == 'e') && (crs[1] == 'P' || crs[1] == 'p') &&
        (crs[2] == 'S' || crs[2] == 's') && (crs[3] == 'G' || crs[3] == 'g') &&
        crs[4] == ':')
        crs += 5;
    while (*crs >= '0' && *crs <= '9') code = code * 10 + (*crs++ - '0');
    if (code == 0 || *crs) return -1;
    return gty_proj_from_epsg(p, code);
}

/* ---------------------------------------------------- transverse Mercator */

/* Meridional arc from the equator to phi.  Snyder 3-21. */
static double meridian_arc(double phi, double a, double e2)
{
    double e4 = e2 * e2, e6 = e4 * e2;

    return a * ((1.0 - e2 / 4.0 - 3.0 * e4 / 64.0 - 5.0 * e6 / 256.0) * phi -
                (3.0 * e2 / 8.0 + 3.0 * e4 / 32.0 + 45.0 * e6 / 1024.0) *
                    sin(2.0 * phi) +
                (15.0 * e4 / 256.0 + 45.0 * e6 / 1024.0) * sin(4.0 * phi) -
                (35.0 * e6 / 3072.0) * sin(6.0 * phi));
}

static int tm_forward(const gty_proj *p, double lon, double lat,
                      double *x, double *y)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double ep2 = e2 / (1.0 - e2);
    double phi = lat * DEG2RAD;
    double dlon = lon - p->lon0;
    double A, N, T, C, M, sp, cp, tp, A2;

    if (lat > 89.9999 || lat < -89.9999) return -1;
    /* Keep the longitude difference in (-180, 180] so a zone near the date
       line behaves like any other. */
    while (dlon > 180.0) dlon -= 360.0;
    while (dlon < -180.0) dlon += 360.0;

    sp = sin(phi);
    cp = cos(phi);
    tp = tan(phi);
    N = p->a / sqrt(1.0 - e2 * sp * sp);
    T = tp * tp;
    C = ep2 * cp * cp;
    A = dlon * DEG2RAD * cp;
    /* Measured from the latitude of origin, not from the equator.  Every
       system in the table this began with has lat0 = 0 -- UTM and its
       national cousins all do -- so the missing term was exactly zero
       everywhere it was ever tested.  The British National Grid has
       lat0 = 49, and was out by the arc to 49 degrees: 5,427,096 m. */
    M = meridian_arc(phi, p->a, e2) - meridian_arc(p->lat0 * DEG2RAD, p->a, e2);
    A2 = A * A;

    *x = p->x0 + p->k0 * N *
                     (A + (1.0 - T + C) * A * A2 / 6.0 +
                      (5.0 - 18.0 * T + T * T + 72.0 * C - 58.0 * ep2) *
                          A * A2 * A2 / 120.0);
    *y = p->y0 + p->k0 *
                     (M + N * tp *
                              (A2 / 2.0 +
                               (5.0 - T + 9.0 * C + 4.0 * C * C) * A2 * A2 / 24.0 +
                               (61.0 - 58.0 * T + T * T + 600.0 * C -
                                330.0 * ep2) * A2 * A2 * A2 / 720.0));
    return 0;
}

/* The latitude whose meridian arc is M -- Snyder 3-26, the series in e1.
   Wanted by every method that measures northing along a meridian: transverse
   Mercator, Cassini-Soldner and the equidistant cylindrical. */
static double footpoint_lat(double M, double a, double e2)
{
    double e1 = (1.0 - sqrt(1.0 - e2)) / (1.0 + sqrt(1.0 - e2));
    double mu = M / (a * (1.0 - e2 / 4.0 - 3.0 * e2 * e2 / 64.0 -
                          5.0 * e2 * e2 * e2 / 256.0));

    return mu +
           (3.0 * e1 / 2.0 - 27.0 * e1 * e1 * e1 / 32.0) * sin(2.0 * mu) +
           (21.0 * e1 * e1 / 16.0 - 55.0 * e1 * e1 * e1 * e1 / 32.0) *
               sin(4.0 * mu) +
           (151.0 * e1 * e1 * e1 / 96.0) * sin(6.0 * mu) +
           (1097.0 * e1 * e1 * e1 * e1 / 512.0) * sin(8.0 * mu);
}

static int tm_inverse(const gty_proj *p, double x, double y,
                      double *lon, double *lat)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double ep2 = e2 / (1.0 - e2);
    double M, phi1, sp, cp, tp, C1, T1, N1, R1, D, D2;

    M = meridian_arc(p->lat0 * DEG2RAD, p->a, e2) + (y - p->y0) / p->k0;
    phi1 = footpoint_lat(M, p->a, e2);

    sp = sin(phi1);
    cp = cos(phi1);
    tp = tan(phi1);
    if (fabs(cp) < 1e-12) {            /* at the pole the longitude is free */
        *lat = phi1 * RAD2DEG;
        *lon = p->lon0;
        return 0;
    }
    C1 = ep2 * cp * cp;
    T1 = tp * tp;
    N1 = p->a / sqrt(1.0 - e2 * sp * sp);
    R1 = p->a * (1.0 - e2) / pow(1.0 - e2 * sp * sp, 1.5);
    D = (x - p->x0) / (N1 * p->k0);
    D2 = D * D;

    *lat = (phi1 -
            (N1 * tp / R1) *
                (D2 / 2.0 -
                 (5.0 + 3.0 * T1 + 10.0 * C1 - 4.0 * C1 * C1 - 9.0 * ep2) *
                     D2 * D2 / 24.0 +
                 (61.0 + 90.0 * T1 + 298.0 * C1 + 45.0 * T1 * T1 -
                  252.0 * ep2 - 3.0 * C1 * C1) * D2 * D2 * D2 / 720.0)) *
           RAD2DEG;
    *lon = p->lon0 +
           ((D - (1.0 + 2.0 * T1 + C1) * D * D2 / 6.0 +
             (5.0 - 2.0 * C1 + 28.0 * T1 - 3.0 * C1 * C1 + 8.0 * ep2 +
              24.0 * T1 * T1) * D * D2 * D2 / 120.0) /
            cp) * RAD2DEG;
    return 0;
}

/* --------------------------------------------------------------- conics */

/* Both conics wrap a cone around the ellipsoid touching it at two parallels,
 * and differ only in what is preserved between them: Lambert keeps angles,
 * Albers keeps area.  The shared shape is a radius rho and an angle theta
 * about a common origin, which is why the two share this much code.
 */
static double conic_m(double phi, double e2)
{
    double s = sin(phi);
    return cos(phi) / sqrt(1.0 - e2 * s * s);
}

/* Snyder 15-9: the isometric-latitude quantity Lambert is built on. */
static double conic_t(double phi, double e)
{
    double s = sin(phi);
    return tan(PI / 4.0 - phi / 2.0) / pow((1.0 - e * s) / (1.0 + e * s),
                                           e / 2.0);
}

/* Snyder 3-12: the authalic quantity Albers is built on -- proportional to
   the area of the zone from the equator to phi. */
static double conic_q(double phi, double e)
{
    double s = sin(phi);
    double e2 = e * e;

    if (e < 1e-12) return 2.0 * s;
    return (1.0 - e2) * (s / (1.0 - e2 * s * s) -
                         (1.0 / (2.0 * e)) *
                             log((1.0 - e * s) / (1.0 + e * s)));
}

/* The cone constant and the two derived constants, computed once per call.
   Caching them in gty_proj was considered and left alone: a projection is
   applied a handful of times per frame, for a readout, not per pixel. */
typedef struct {
    double n, big_f, rho0, c;
} conic;

static int conic_setup(const gty_proj *p, conic *k)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double e = sqrt(e2);
    double phi1 = p->lat1 * DEG2RAD, phi2 = p->lat2 * DEG2RAD;
    double phi0 = p->lat0 * DEG2RAD;
    double m1 = conic_m(phi1, e2), m2 = conic_m(phi2, e2);

    memset(k, 0, sizeof *k);
    /* Two parallels mirrored about the equator give a cylinder, not a cone,
       and n comes out zero.  A 1SP with lat2 absent is not that case, so it
       is asked about lat1 alone. */
    if (p->lat2 == 0.0 ? fabs(p->lat1) < 1e-12
                       : fabs(p->lat1 + p->lat2) < 1e-12)
        return -1;

    if (p->kind == GTY_PROJ_LCC) {
        double t1 = conic_t(phi1, e);
        double t0 = conic_t(phi0, e);

        if (t1 <= 0.0) return -1;
        /* One standard parallel or two.  The 1SP form -- a single parallel
           and a scale factor on it -- is not a curiosity: the Indian zones
           and a number of other national grids are stated that way, and
           reading lat2 as a second parallel when the file gives none put
           the cone through the equator. */
        if (p->lat2 == 0.0 || fabs(p->lat1 - p->lat2) < 1e-9) {
            k->n = sin(phi1);
        } else {
            double t2 = conic_t(phi2, e);

            if (t2 <= 0.0) return -1;
            k->n = log(m1 / m2) / log(t1 / t2);
        }
        if (fabs(k->n) < 1e-12) return -1;
        k->big_f = m1 / (k->n * pow(t1, k->n));
        k->rho0 = p->a * p->k0 * k->big_f * pow(t0, k->n);
    } else {
        double q1 = conic_q(phi1, e), q2 = conic_q(phi2, e);
        double q0 = conic_q(phi0, e);

        k->n = fabs(p->lat1 - p->lat2) < 1e-9
                   ? sin(phi1)
                   : (m1 * m1 - m2 * m2) / (q2 - q1);
        if (fabs(k->n) < 1e-12) return -1;
        k->c = m1 * m1 + k->n * q1;
        if (k->c - k->n * q0 < 0.0) return -1;
        k->rho0 = p->a * sqrt(k->c - k->n * q0) / k->n;
    }
    return 0;
}

/* Snyder 3-4, iterated: the geodetic latitude whose conic_t is t.  It
   converges geometrically at the rate of the eccentricity squared, so a
   handful of rounds is exact to double precision anywhere a raster can be.
   Shared by the Lambert conic, Mercator and the polar stereographic, which
   are the three conformal methods built on the same quantity. */
static double phi_from_t(double t, double e)
{
    double phi = PI / 2.0 - 2.0 * atan(t);
    int    it;

    for (it = 0; it < 12; it++) {
        double s = sin(phi);
        double next = PI / 2.0 -
                      2.0 * atan(t * pow((1.0 - e * s) / (1.0 + e * s),
                                         e / 2.0));
        if (fabs(next - phi) < 1e-13) return next;
        phi = next;
    }
    return phi;
}

/* Snyder 3-16, iterated by Newton: the geodetic latitude whose conic_q is q.
   Shared by Albers and the Lambert azimuthal, the two equal-area methods. */
static double phi_from_q(double q, double e)
{
    double e2 = e * e;
    double phi = asin(q / 2.0 > 1.0 ? 1.0 : q / 2.0 < -1.0 ? -1.0 : q / 2.0);
    int    it;

    for (it = 0; it < 24; it++) {
        double s = sin(phi), c = cos(phi);
        double d = 1.0 - e2 * s * s;
        double corr;

        if (fabs(c) < 1e-12) break;          /* at a pole, already there */
        corr = (d * d / (2.0 * c)) *
               (q / (1.0 - e2) - s / d +
                (e > 1e-12
                     ? (1.0 / (2.0 * e)) * log((1.0 - e * s) / (1.0 + e * s))
                     : 0.0));
        phi += corr;
        if (fabs(corr) < 1e-13) break;
    }
    return phi;
}

static int conic_forward(const gty_proj *p, double lon, double lat,
                         double *x, double *y)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double e = sqrt(e2);
    double phi = lat * DEG2RAD, dlon = lon - p->lon0;
    conic  k;
    double rho, theta;

    if (lat > 90.0 || lat < -90.0) return -1;
    if (conic_setup(p, &k) != 0) return -1;
    while (dlon > 180.0) dlon -= 360.0;
    while (dlon < -180.0) dlon += 360.0;

    if (p->kind == GTY_PROJ_LCC) {
        double t = conic_t(phi, e);
        if (t < 0.0) return -1;
        rho = p->a * p->k0 * k.big_f * pow(t, k.n);
    } else {
        double q = conic_q(phi, e);
        double under = k.c - k.n * q;
        if (under < 0.0) return -1;          /* beyond the cone's reach */
        rho = p->a * sqrt(under) / k.n;
    }
    theta = k.n * dlon * DEG2RAD;

    *x = p->x0 + rho * sin(theta);
    *y = p->y0 + k.rho0 - rho * cos(theta);
    return 0;
}

static int conic_inverse(const gty_proj *p, double x, double y,
                         double *lon, double *lat)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double e = sqrt(e2);
    conic  k;
    double dx, dy, rho, theta, sgn;

    if (conic_setup(p, &k) != 0) return -1;
    sgn = k.n < 0.0 ? -1.0 : 1.0;
    dx = x - p->x0;
    dy = k.rho0 - (y - p->y0);
    rho = sgn * sqrt(dx * dx + dy * dy);
    theta = (fabs(dx) < 1e-12 && fabs(dy) < 1e-12)
                ? 0.0 : atan2(sgn * dx, sgn * dy);

    if (p->kind == GTY_PROJ_LCC) {
        double t;

        if (fabs(rho) < 1e-12) {             /* the pole the cone meets */
            *lat = k.n > 0.0 ? 90.0 : -90.0;
            *lon = p->lon0;
            return 0;
        }
        t = pow(rho / (p->a * p->k0 * k.big_f), 1.0 / k.n);
        *lat = phi_from_t(t, e) * RAD2DEG;
    } else {
        double q = (k.c - (rho * k.n / p->a) * (rho * k.n / p->a)) / k.n;

        if (fabs(q) > 2.0 * (1.0 - (1.0 - e2) / (2.0 * (e > 1e-12 ? e : 1.0)) *
                                       log((1.0 - e) / (1.0 + e))) + 1e-9)
            return -1;
        *lat = phi_from_q(q, e) * RAD2DEG;
    }

    *lon = p->lon0 + theta / k.n * RAD2DEG;
    while (*lon > 180.0) *lon -= 360.0;
    while (*lon < -180.0) *lon += 360.0;
    return 0;
}

/* ------------------------------------------------------------- Mercator */

/* The scale on the equator.  A Mercator is given either as 1SP with a scale
   factor or as 2SP with the parallel where the scale is true; carrying both
   and resolving here means a caller sets whichever its file states. */
static double merc_k(const gty_proj *p)
{
    double e2 = 2.0 * p->f - p->f * p->f;

    return p->lat1 != 0.0 ? conic_m(p->lat1 * DEG2RAD, e2) : p->k0;
}

static int merc_forward(const gty_proj *p, double lon, double lat,
                        double *x, double *y)
{
    double e = sqrt(2.0 * p->f - p->f * p->f);
    double k = merc_k(p), dlon = lon - p->lon0;
    double t;

    if (lat > 89.9999 || lat < -89.9999) return -1;
    while (dlon > 180.0) dlon -= 360.0;
    while (dlon < -180.0) dlon += 360.0;
    /* conic_t is the same quantity Lambert is built on, and the Mercator
       northing is minus its logarithm: the cylinder is the cone opened
       flat, so the two share the one function rather than two spellings of
       the same series. */
    t = conic_t(lat * DEG2RAD, e);
    if (t <= 0.0) return -1;
    *x = p->x0 + p->a * k * dlon * DEG2RAD;
    *y = p->y0 - p->a * k * log(t);
    return 0;
}

static int merc_inverse(const gty_proj *p, double x, double y,
                        double *lon, double *lat)
{
    double e = sqrt(2.0 * p->f - p->f * p->f);
    double k = merc_k(p);

    *lat = phi_from_t(exp(-(y - p->y0) / (p->a * k)), e) * RAD2DEG;
    *lon = p->lon0 + (x - p->x0) / (p->a * k) * RAD2DEG;
    return 0;
}

/* -------------------------------------------- ellipsoidal stereographic */

/* Snyder pp. 160-161, the aspects that are not polar, which is what PROJ
 * calls `stere` with a center between the poles.  Until 24 December 2026 any
 * center was taken for the nearer pole: 45 north came out 99 degrees of
 * longitude away.  The sphere is the conformal one, so conic_t gives its
 * latitude directly. */
static int stereo_is_polar(const gty_proj *p)
{
    return fabs(p->lat0) > 89.9999;
}

static double stereo_obl_k(const gty_proj *p, double e2, double *chi1)
{
    double phi1 = p->lat0 * DEG2RAD, e = sqrt(e2);

    *chi1 = PI / 2.0 - 2.0 * atan(conic_t(phi1, e));
    return 2.0 * p->a * p->k0 * conic_m(phi1, e2) / cos(*chi1);
}

static int stereo_obl_forward(const gty_proj *p, double lon, double lat,
                              double *x, double *y)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double chi1, k = stereo_obl_k(p, e2, &chi1);
    double chi = PI / 2.0 - 2.0 * atan(conic_t(lat * DEG2RAD, sqrt(e2)));
    double dlon = (lon - p->lon0) * DEG2RAD;
    double b = 1.0 + sin(chi1) * sin(chi) + cos(chi1) * cos(chi) * cos(dlon);

    if (b < 1e-10) return -1;                 /* the far side of the earth */
    *x = p->x0 + k * cos(chi) * sin(dlon) / b;
    *y = p->y0 + k * (cos(chi1) * sin(chi) -
                      sin(chi1) * cos(chi) * cos(dlon)) / b;
    return 0;
}

static int stereo_obl_inverse(const gty_proj *p, double x, double y,
                              double *lon, double *lat)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double chi1, k = stereo_obl_k(p, e2, &chi1);
    double dx = x - p->x0, dy = y - p->y0, rho = sqrt(dx * dx + dy * dy);
    double c = 2.0 * atan(rho / k), chi, s;

    if (rho < 1e-9) {
        *lon = p->lon0;
        *lat = p->lat0;
        return 0;
    }
    s = cos(c) * sin(chi1) + dy * sin(c) * cos(chi1) / rho;
    chi = asin(s > 1.0 ? 1.0 : s < -1.0 ? -1.0 : s);
    *lat = phi_from_t(tan(PI / 4.0 - chi / 2.0), sqrt(e2)) * RAD2DEG;
    *lon = p->lon0 + atan2(dx * sin(c), rho * cos(chi1) * cos(c) -
                                        dy * sin(chi1) * sin(c)) * RAD2DEG;
    while (*lon > 180.0) *lon -= 360.0;
    while (*lon < -180.0) *lon += 360.0;
    return 0;
}


/* Snyder pp. 160-161.  The south polar aspect is the north one with the
 * signs of x, y, phi, lon and lon0 all reversed -- which is how Snyder
 * states it, and is a great deal less error-prone than a second set of
 * formulas differing from the first in five places.  `s` is that reversal.
 *
 * Antarctic and Arctic aeromagnetic surveys are why this is here: EPSG:3031
 * and EPSG:3413 are what that data is delivered in, and neither is
 * expressible as any conic at all.
 */
static int stereo_scale(const gty_proj *p, double s, double e, double e2,
                        double *num, double *den)
{
    if (p->lat1 != 0.0 && fabs(p->lat1) < 89.9999) {   /* true at a parallel */
        double phic = s * p->lat1 * DEG2RAD;
        double tc = conic_t(phic, e);

        if (tc <= 0.0) return -1;
        *num = p->a * conic_m(phic, e2);
        *den = tc;
    } else {                                 /* scale given at the pole */
        *num = 2.0 * p->a * p->k0;
        *den = sqrt(pow(1.0 + e, 1.0 + e) * pow(1.0 - e, 1.0 - e));
    }
    return 0;
}

static int stereo_forward(const gty_proj *p, double lon, double lat,
                          double *x, double *y)
{
    double e2 = 2.0 * p->f - p->f * p->f, e = sqrt(e2);
    double s = p->lat0 >= 0.0 ? 1.0 : -1.0;
    double dlon = s * (lon - p->lon0);
    double num, den, rho;

    if (!stereo_is_polar(p)) return stereo_obl_forward(p, lon, lat, x, y);
    while (dlon > 180.0) dlon -= 360.0;
    while (dlon < -180.0) dlon += 360.0;
    if (s * lat < -89.9999) return -1;        /* the pole it cannot reach */
    if (stereo_scale(p, s, e, e2, &num, &den) != 0) return -1;
    rho = num * conic_t(s * lat * DEG2RAD, e) / den;

    *x = p->x0 + s * rho * sin(dlon * DEG2RAD);
    *y = p->y0 - s * rho * cos(dlon * DEG2RAD);
    return 0;
}

static int stereo_inverse(const gty_proj *p, double x, double y,
                          double *lon, double *lat)
{
    double e2 = 2.0 * p->f - p->f * p->f, e = sqrt(e2);
    double s = p->lat0 >= 0.0 ? 1.0 : -1.0;
    double dx = s * (x - p->x0), dy = s * (y - p->y0);
    double rho = sqrt(dx * dx + dy * dy);
    double num, den;

    if (!stereo_is_polar(p)) return stereo_obl_inverse(p, x, y, lon, lat);
    if (stereo_scale(p, s, e, e2, &num, &den) != 0) return -1;
    if (rho < 1e-9) {                         /* the pole: longitude is free */
        *lat = s * 90.0;
        *lon = p->lon0;
        return 0;
    }
    *lat = s * phi_from_t(rho * den / num, e) * RAD2DEG;
    *lon = p->lon0 + s * atan2(dx, -dy) * RAD2DEG;
    while (*lon > 180.0) *lon -= 360.0;
    while (*lon < -180.0) *lon += 360.0;
    return 0;
}

/* ------------------------------------------ Lambert azimuthal equal area */

/* Snyder pp. 187-190: the oblique ellipsoidal case, with the polar aspect
 * split out because its formulas degenerate rather than simplify.  Built on
 * the same authalic quantity as Albers, which is why conic_q and phi_from_q
 * are shared with it.
 *
 * Not an exotic method: EPSG:3035 is the standard grid for European
 * continental data and 6931 and 6933 are the EASE-Grids, so a good deal of
 * continent-sized gridded data arrives in it.
 */
static double clamp1(double v)
{
    return v > 1.0 ? 1.0 : v < -1.0 ? -1.0 : v;
}

static int laea_forward(const gty_proj *p, double lon, double lat,
                        double *x, double *y)
{
    double e2 = 2.0 * p->f - p->f * p->f, e = sqrt(e2);
    double qp = conic_q(PI / 2.0, e);
    double rq = p->a * sqrt(qp / 2.0);
    double phi1 = p->lat0 * DEG2RAD;
    double dlon = lon - p->lon0;
    double q = conic_q(lat * DEG2RAD, e);

    while (dlon > 180.0) dlon -= 360.0;
    while (dlon < -180.0) dlon += 360.0;
    dlon *= DEG2RAD;

    if (fabs(fabs(p->lat0) - 90.0) < 1e-9) {
        double north = p->lat0 > 0.0 ? 1.0 : -1.0;
        double under = qp - north * q;
        double rho;

        if (under < 0.0) under = 0.0;
        rho = p->a * sqrt(under);
        *x = p->x0 + rho * sin(dlon);
        *y = p->y0 - north * rho * cos(dlon);
        return 0;
    }
    {
        double beta  = asin(clamp1(q / qp));
        double beta1 = asin(clamp1(conic_q(phi1, e) / qp));
        double sb1 = sin(beta1), cb1 = cos(beta1);
        double dd, bb, denom;

        if (fabs(cb1) < 1e-12) return -1;
        dd = p->a * conic_m(phi1, e2) / (rq * cb1);
        denom = 1.0 + sb1 * sin(beta) + cb1 * cos(beta) * cos(dlon);
        if (denom < 1e-12) return -1;         /* the antipode has no image */
        bb = rq * sqrt(2.0 / denom);
        *x = p->x0 + bb * dd * cos(beta) * sin(dlon);
        *y = p->y0 + (bb / dd) *
                         (cb1 * sin(beta) - sb1 * cos(beta) * cos(dlon));
    }
    return 0;
}

static int laea_inverse(const gty_proj *p, double x, double y,
                        double *lon, double *lat)
{
    double e2 = 2.0 * p->f - p->f * p->f, e = sqrt(e2);
    double qp = conic_q(PI / 2.0, e);
    double rq = p->a * sqrt(qp / 2.0);
    double phi1 = p->lat0 * DEG2RAD;
    double X = x - p->x0, Y = y - p->y0;

    if (fabs(fabs(p->lat0) - 90.0) < 1e-9) {
        double north = p->lat0 > 0.0 ? 1.0 : -1.0;
        double rho = sqrt(X * X + Y * Y);
        double q;

        if (rho < 1e-9) { *lat = p->lat0; *lon = p->lon0; return 0; }
        q = north * (qp - (rho / p->a) * (rho / p->a));
        *lat = phi_from_q(q, e) * RAD2DEG;
        *lon = p->lon0 + atan2(X, -north * Y) * RAD2DEG;
    } else {
        double beta1 = asin(clamp1(conic_q(phi1, e) / qp));
        double sb1 = sin(beta1), cb1 = cos(beta1);
        double dd, rho, ce, q;

        if (fabs(cb1) < 1e-12) return -1;
        dd = p->a * conic_m(phi1, e2) / (rq * cb1);
        rho = sqrt((X / dd) * (X / dd) + (dd * Y) * (dd * Y));
        if (rho < 1e-12) { *lat = p->lat0; *lon = p->lon0; return 0; }
        ce = 2.0 * asin(clamp1(rho / (2.0 * rq)));
        q = qp * (cos(ce) * sb1 + (dd * Y * sin(ce) * cb1) / rho);
        *lat = phi_from_q(q, e) * RAD2DEG;
        *lon = p->lon0 +
               atan2(X * sin(ce),
                     dd * rho * cb1 * cos(ce) - dd * dd * Y * sb1 * sin(ce)) *
                   RAD2DEG;
    }
    while (*lon > 180.0) *lon -= 360.0;
    while (*lon < -180.0) *lon += 360.0;
    return 0;
}

/* ------------------------------------------------------ Cassini-Soldner */

/* Snyder pp. 94-95.  A transverse cylinder touching a meridian with
 * distances true along it -- the grid a great many colonial and pre-war
 * national surveys were computed on, which is exactly the historic data
 * this breadth is for.  Accurate within a few degrees of the central
 * meridian and no further, which is what it was always used within.
 */
static int cass_forward(const gty_proj *p, double lon, double lat,
                        double *x, double *y)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double ep2 = e2 / (1.0 - e2);
    double phi = lat * DEG2RAD, dlon = lon - p->lon0;
    double sp, cp, tp, N, T, C, A, A2, M0;

    if (lat > 89.9999 || lat < -89.9999) return -1;
    while (dlon > 180.0) dlon -= 360.0;
    while (dlon < -180.0) dlon += 360.0;

    sp = sin(phi); cp = cos(phi); tp = tan(phi);
    N = p->a / sqrt(1.0 - e2 * sp * sp);
    T = tp * tp;
    C = ep2 * cp * cp;
    A = dlon * DEG2RAD * cp;
    A2 = A * A;
    M0 = meridian_arc(p->lat0 * DEG2RAD, p->a, e2);

    *x = p->x0 + N * (A - T * A * A2 / 6.0 -
                      (8.0 - T + 8.0 * C) * T * A * A2 * A2 / 120.0);
    *y = p->y0 + meridian_arc(phi, p->a, e2) - M0 +
         N * tp * (A2 / 2.0 + (5.0 - T + 6.0 * C) * A2 * A2 / 24.0);
    return 0;
}

static int cass_inverse(const gty_proj *p, double x, double y,
                        double *lon, double *lat)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double ep2 = e2 / (1.0 - e2);
    double M0 = meridian_arc(p->lat0 * DEG2RAD, p->a, e2);
    double phi1 = footpoint_lat(M0 + (y - p->y0), p->a, e2);
    double sp = sin(phi1), cp = cos(phi1), tp = tan(phi1);
    double T1, N1, R1, D, D2;

    (void)ep2;
    if (fabs(cp) < 1e-12) {                  /* at the pole, on the meridian */
        *lat = phi1 * RAD2DEG;
        *lon = p->lon0;
        return 0;
    }
    T1 = tp * tp;
    N1 = p->a / sqrt(1.0 - e2 * sp * sp);
    R1 = p->a * (1.0 - e2) / pow(1.0 - e2 * sp * sp, 1.5);
    D = (x - p->x0) / N1;
    D2 = D * D;

    *lat = (phi1 - (N1 * tp / R1) *
                       (D2 / 2.0 - (1.0 + 3.0 * T1) * D2 * D2 / 24.0)) *
           RAD2DEG;
    *lon = p->lon0 +
           ((D - T1 * D * D2 / 3.0 +
             (1.0 + 3.0 * T1) * T1 * D * D2 * D2 / 15.0) / cp) * RAD2DEG;
    return 0;
}

/* ------------------------------------------- equidistant cylindrical */

/* Plate Carree and its scaled relatives.  PROJ treats this one as spherical
   even when an ellipsoid is named, using the semi-major axis as the radius,
   and the checked references follow PROJ -- so this does too.  Saying which
   convention is in force matters more than which one is chosen: a viewer
   that disagreed with the tool everybody reproject with would be wrong in
   the only way that counts. */
static int eqc_forward(const gty_proj *p, double lon, double lat,
                       double *x, double *y)
{
    double dlon = lon - p->lon0;

    while (dlon > 180.0) dlon -= 360.0;
    while (dlon < -180.0) dlon += 360.0;
    *x = p->x0 + p->a * dlon * DEG2RAD * cos(p->lat1 * DEG2RAD);
    *y = p->y0 + p->a * lat * DEG2RAD;
    return 0;
}

static int eqc_inverse(const gty_proj *p, double x, double y,
                       double *lon, double *lat)
{
    double c = cos(p->lat1 * DEG2RAD);

    if (fabs(c) < 1e-12) return -1;
    *lon = p->lon0 + (x - p->x0) / (p->a * c) * RAD2DEG;
    *lat = (y - p->y0) / p->a * RAD2DEG;
    return 0;
}

/* ----------------------------------------------------------- sinusoidal */

/* Equal area, and the grid the MODIS land products are tiled on -- which is
   how a good deal of satellite-derived data arrives beside a survey. */
static int sinu_forward(const gty_proj *p, double lon, double lat,
                        double *x, double *y)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double phi = lat * DEG2RAD, dlon = lon - p->lon0;

    while (dlon > 180.0) dlon -= 360.0;
    while (dlon < -180.0) dlon += 360.0;
    *x = p->x0 + p->a * dlon * DEG2RAD * conic_m(phi, e2);
    *y = p->y0 + meridian_arc(phi, p->a, e2);
    return 0;
}

static int sinu_inverse(const gty_proj *p, double x, double y,
                        double *lon, double *lat)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double phi = footpoint_lat(y - p->y0, p->a, e2);
    double m = conic_m(phi, e2);

    if (fabs(m) < 1e-12) {                   /* a pole: one point, no width */
        *lat = phi * RAD2DEG;
        *lon = p->lon0;
        return 0;
    }
    *lat = phi * RAD2DEG;
    *lon = p->lon0 + (x - p->x0) / (p->a * m) * RAD2DEG;
    return 0;
}

/* ------------------------------------------- oblique stereographic (double) */

/* EPSG Guidance Note 7-2, method 9809: the ellipsoid is carried to a
 * conformal sphere first and the sphere is then projected -- Schreiber's
 * double projection, which is not the same thing as the ellipsoidal
 * stereographic above and gives different coordinates for the same place.
 * PROJ spells the two apart as `sterea` and `stere`, and so does this.
 *
 * Dutch RD (EPSG:28992) is the reason: a national grid a great deal of
 * European data is delivered in, and one that is silently a hundred meters
 * out if the wrong stereographic is used.
 */
typedef struct { double r, n, c, chi0, sinchi0, coschi0; } sterea_c;

static void sterea_setup(const gty_proj *p, sterea_c *k)
{
    double e2 = 2.0 * p->f - p->f * p->f, e = sqrt(e2);
    double phi0 = p->lat0 * DEG2RAD, s0 = sin(phi0);
    double d = 1.0 - e2 * s0 * s0;
    double rho0 = p->a * (1.0 - e2) / (d * sqrt(d));
    double nu0 = p->a / sqrt(d);
    double s1, s2, w1, sinchi0, w2;

    k->r = sqrt(rho0 * nu0);
    k->n = sqrt(1.0 + (e2 * pow(cos(phi0), 4.0)) / (1.0 - e2));
    s1 = (1.0 + s0) / (1.0 - s0);
    s2 = (1.0 - e * s0) / (1.0 + e * s0);
    w1 = pow(s1 * pow(s2, e), k->n);
    sinchi0 = (w1 - 1.0) / (w1 + 1.0);
    k->c = (k->n + s0) * (1.0 - sinchi0) / ((k->n - s0) * (1.0 + sinchi0));
    w2 = k->c * w1;
    k->chi0 = asin(clamp1((w2 - 1.0) / (w2 + 1.0)));
    k->sinchi0 = sin(k->chi0);
    k->coschi0 = cos(k->chi0);
}

static int sterea_forward(const gty_proj *p, double lon, double lat,
                          double *x, double *y)
{
    double e = sqrt(2.0 * p->f - p->f * p->f);
    double phi = lat * DEG2RAD, sp = sin(phi);
    sterea_c k;
    double sa, sb, w, chi, dlam, b;

    if (lat > 89.9999 || lat < -89.9999) return -1;
    sterea_setup(p, &k);
    sa = (1.0 + sp) / (1.0 - sp);
    sb = (1.0 - e * sp) / (1.0 + e * sp);
    w = k.c * pow(sa * pow(sb, e), k.n);
    chi = asin(clamp1((w - 1.0) / (w + 1.0)));
    dlam = lon - p->lon0;
    while (dlam > 180.0) dlam -= 360.0;
    while (dlam < -180.0) dlam += 360.0;
    dlam = k.n * dlam * DEG2RAD;

    b = 1.0 + sin(chi) * k.sinchi0 + cos(chi) * k.coschi0 * cos(dlam);
    if (fabs(b) < 1e-12) return -1;
    *x = p->x0 + 2.0 * k.r * p->k0 * cos(chi) * sin(dlam) / b;
    *y = p->y0 + 2.0 * k.r * p->k0 *
                     (sin(chi) * k.coschi0 - cos(chi) * k.sinchi0 * cos(dlam)) /
                     b;
    return 0;
}

static int sterea_inverse(const gty_proj *p, double x, double y,
                          double *lon, double *lat)
{
    double e = sqrt(2.0 * p->f - p->f * p->f);
    sterea_c k;
    double g, h, X, Y, i, j, chi, lam, psi, phi;
    int    it;

    sterea_setup(p, &k);
    X = x - p->x0;
    Y = y - p->y0;
    g = 2.0 * k.r * p->k0 * tan(PI / 4.0 - k.chi0 / 2.0);
    h = 4.0 * k.r * p->k0 * tan(k.chi0) + g;
    i = atan2(X, h + Y);
    j = atan2(X, g - Y) - i;
    chi = k.chi0 + 2.0 * atan((Y - X * tan(j / 2.0)) / (2.0 * k.r * p->k0));
    lam = j + 2.0 * i;

    /* The isometric latitude on the conformal sphere, carried back to the
       ellipsoid by the same iteration every conformal method here uses. */
    psi = 0.5 * log((1.0 + sin(chi)) / (k.c * (1.0 - sin(chi)))) / k.n;
    phi = 2.0 * atan(exp(psi)) - PI / 2.0;
    for (it = 0; it < 12; it++) {
        double sp = sin(phi);
        double next = 2.0 * atan(exp(psi) *
                                 pow((1.0 + e * sp) / (1.0 - e * sp), e / 2.0)) -
                      PI / 2.0;
        if (fabs(next - phi) < 1e-13) { phi = next; break; }
        phi = next;
    }
    *lat = phi * RAD2DEG;
    *lon = p->lon0 + lam / k.n * RAD2DEG;
    while (*lon > 180.0) *lon -= 360.0;
    while (*lon < -180.0) *lon += 360.0;
    return 0;
}

/* --------------------------------------------- Hotine oblique Mercator */

/* Snyder pp. 72-74, the azimuth form.  A Mercator whose cylinder touches
 * along a great circle at an angle rather than along the equator or a
 * meridian -- which is the right shape for a country, a province or a
 * survey laid out on a diagonal.
 *
 * The reason this is here and not deferred: Alaska zone 1 is one of these
 * (EPSG:26731 and 26931), and so are the Malaysian RSO grids and Michigan.
 * A survey flown over southeast Alaska has nowhere else to be.
 *
 * Two variants differ only in where u is measured from -- the equator of
 * the aposphere, or the projection center -- which is a constant offset,
 * and which of the two a file means is not guessable from the parameters.
 * PROJ spells it `+no_uoff`; it is carried rather than assumed.
 */
typedef struct {
    double b, aa, e_big, g, gamma0, lam0, uc;
} hotine;

static int hotine_setup(const gty_proj *p, hotine *k)
{
    double e2 = 2.0 * p->f - p->f * p->f, e = sqrt(e2);
    double phic = p->lat0 * DEG2RAD;
    double sc = sin(phic), cc = cos(phic);
    double d, d2, f_big, t0, sgn;

    if (fabs(cc) < 1e-12) return -1;         /* a pole has no initial line */
    k->b = sqrt(1.0 + (e2 * pow(cc, 4.0)) / (1.0 - e2));
    k->aa = p->a * k->b * p->k0 * sqrt(1.0 - e2) / (1.0 - e2 * sc * sc);
    t0 = conic_t(phic, e);
    if (t0 <= 0.0) return -1;
    d = k->b * sqrt(1.0 - e2) / (cc * sqrt(1.0 - e2 * sc * sc));
    d2 = d * d < 1.0 ? 1.0 : d * d;          /* Snyder: D squared is >= 1 */
    sgn = phic < 0.0 ? -1.0 : 1.0;
    f_big = d + sqrt(d2 - 1.0) * sgn;
    k->e_big = f_big * pow(t0, k->b);
    k->g = (f_big - 1.0 / f_big) / 2.0;
    k->gamma0 = asin(clamp1(sin(p->alpha * DEG2RAD) / d));
    k->lam0 = p->lon0 * DEG2RAD -
              asin(clamp1(k->g * tan(k->gamma0))) / k->b;
    /* Where the projection center falls along the initial line, which is
       the offset the second variant measures u from. */
    if (fabs(cos(p->alpha * DEG2RAD)) < 1e-12)
        k->uc = k->aa * (p->lon0 * DEG2RAD - k->lam0);
    else
        k->uc = (k->aa / k->b) *
                atan(sqrt(d2 - 1.0) / cos(p->alpha * DEG2RAD)) * sgn;
    return 0;
}

static int omerc_forward(const gty_proj *p, double lon, double lat,
                         double *x, double *y)
{
    double e = sqrt(2.0 * p->f - p->f * p->f);
    hotine k;
    double t, q, s, tt, v, u, uu, dlam, gam = p->gamma * DEG2RAD;

    if (hotine_setup(p, &k) != 0) return -1;
    /* The poles are a single point on the initial line and no raster has
       one; refused rather than given the limiting form nobody would read. */
    if (fabs(fabs(lat) - 90.0) < 1e-9) return -1;
    t = conic_t(lat * DEG2RAD, e);
    if (t <= 0.0) return -1;
    q = k.e_big / pow(t, k.b);
    s = (q - 1.0 / q) / 2.0;
    tt = (q + 1.0 / q) / 2.0;
    dlam = lon * DEG2RAD - k.lam0;
    while (dlam > PI) dlam -= 2.0 * PI;
    while (dlam < -PI) dlam += 2.0 * PI;
    v = sin(k.b * dlam);
    uu = (-v * cos(k.gamma0) + s * sin(k.gamma0)) / tt;
    if (fabs(fabs(uu) - 1.0) < 1e-12) return -1;
    {
        double vv = k.aa * log((1.0 - uu) / (1.0 + uu)) / (2.0 * k.b);
        double num = s * cos(k.gamma0) + v * sin(k.gamma0);
        double den = cos(k.b * dlam);

        /* Variant A measures u from the aposphere's equator; variant B
           from the projection center, which is that constant further on. */
        u = (k.aa / k.b) * atan2(num, den);
        if (p->center_offset) u -= (p->lat0 < 0.0 ? -k.uc : k.uc);
        *x = p->x0 + vv * cos(gam) + u * sin(gam);
        *y = p->y0 + u * cos(gam) - vv * sin(gam);
    }
    return 0;
}

static int omerc_inverse(const gty_proj *p, double x, double y,
                         double *lon, double *lat)
{
    double e = sqrt(2.0 * p->f - p->f * p->f);
    hotine k;
    double gam = p->gamma * DEG2RAD;
    double X, Y, v, u, q, s, t_big, vv, uu, t;

    if (hotine_setup(p, &k) != 0) return -1;
    X = x - p->x0;
    Y = y - p->y0;
    v = X * cos(gam) - Y * sin(gam);
    u = Y * cos(gam) + X * sin(gam);
    if (p->center_offset) u += (p->lat0 < 0.0 ? -k.uc : k.uc);

    q = exp(-k.b * v / k.aa);
    s = (q - 1.0 / q) / 2.0;
    t_big = (q + 1.0 / q) / 2.0;
    vv = sin(k.b * u / k.aa);
    uu = (vv * cos(k.gamma0) + s * sin(k.gamma0)) / t_big;
    if (fabs(fabs(uu) - 1.0) < 1e-12) return -1;
    t = pow(k.e_big / sqrt((1.0 + uu) / (1.0 - uu)), 1.0 / k.b);
    *lat = phi_from_t(t, e) * RAD2DEG;
    *lon = (k.lam0 -
            atan2(s * cos(k.gamma0) - vv * sin(k.gamma0),
                  cos(k.b * u / k.aa)) / k.b) * RAD2DEG;
    while (*lon > 180.0) *lon -= 360.0;
    while (*lon < -180.0) *lon += 360.0;
    return 0;
}

/* ------------------------------------------------ Swiss oblique Mercator */

/* Rosenmund's double projection, which is not Hotine's: the ellipsoid goes
 * to a conformal sphere and the sphere is rotated so the oblique equator
 * passes through the origin.  EPSG method 9814.  Switzerland (EPSG:21781
 * and 2056) and a few neighbors are defined this way, and PROJ spells it
 * `somerc` rather than `omerc` for exactly that reason.
 */
typedef struct { double r, alpha, b0, kk; } somerc_c;

static void somerc_setup(const gty_proj *p, somerc_c *k)
{
    double e2 = 2.0 * p->f - p->f * p->f, e = sqrt(e2);
    double phi0 = p->lat0 * DEG2RAD, s0 = sin(phi0);
    double d = 1.0 - e2 * s0 * s0;

    k->r = p->a * sqrt(1.0 - e2) / d;
    k->alpha = sqrt(1.0 + (e2 * pow(cos(phi0), 4.0)) / (1.0 - e2));
    k->b0 = asin(clamp1(s0 / k->alpha));
    k->kk = log(tan(PI / 4.0 + k->b0 / 2.0)) -
            k->alpha * log(tan(PI / 4.0 + phi0 / 2.0)) +
            k->alpha * e / 2.0 * log((1.0 + e * s0) / (1.0 - e * s0));
}

static int somerc_forward(const gty_proj *p, double lon, double lat,
                          double *x, double *y)
{
    double e = sqrt(2.0 * p->f - p->f * p->f);
    somerc_c k;
    double phi = lat * DEG2RAD, sp = sin(phi);
    double ss, b, l, sb, cb, lb, bb, dlon;

    if (lat > 89.9999 || lat < -89.9999) return -1;
    somerc_setup(p, &k);
    ss = k.alpha * log(tan(PI / 4.0 + phi / 2.0)) -
         k.alpha * e / 2.0 * log((1.0 + e * sp) / (1.0 - e * sp)) + k.kk;
    b = 2.0 * (atan(exp(ss)) - PI / 4.0);
    dlon = lon - p->lon0;
    while (dlon > 180.0) dlon -= 360.0;
    while (dlon < -180.0) dlon += 360.0;
    l = k.alpha * dlon * DEG2RAD;

    sb = sin(b);
    cb = cos(b);
    bb = asin(clamp1(cos(k.b0) * sb - sin(k.b0) * cb * cos(l)));
    lb = atan2(sin(l) * cb, cos(k.b0) * cb * cos(l) + sin(k.b0) * sb);

    *x = p->x0 + k.r * lb;
    *y = p->y0 + k.r * 0.5 * log((1.0 + sin(bb)) / (1.0 - sin(bb)));
    return 0;
}

static int somerc_inverse(const gty_proj *p, double x, double y,
                          double *lon, double *lat)
{
    double e = sqrt(2.0 * p->f - p->f * p->f);
    somerc_c k;
    double lb, bb, sb2, b, l, ss, phi;
    int    it;

    somerc_setup(p, &k);
    lb = (x - p->x0) / k.r;
    bb = 2.0 * (atan(exp((y - p->y0) / k.r)) - PI / 4.0);

    sb2 = sin(bb);
    b = asin(clamp1(cos(k.b0) * sb2 + sin(k.b0) * cos(bb) * cos(lb)));
    l = atan2(sin(lb) * cos(bb),
              cos(k.b0) * cos(bb) * cos(lb) - sin(k.b0) * sb2);

    ss = log(tan(PI / 4.0 + b / 2.0));
    phi = 2.0 * atan(exp((ss - k.kk) / k.alpha)) - PI / 2.0;
    for (it = 0; it < 12; it++) {
        double sp = sin(phi);
        double next = 2.0 * atan(exp((ss - k.kk) / k.alpha +
                                     e * log(tan(PI / 4.0 + asin(e * sp) / 2.0)))) -
                      PI / 2.0;
        if (fabs(next - phi) < 1e-13) { phi = next; break; }
        phi = next;
    }
    *lat = phi * RAD2DEG;
    *lon = p->lon0 + l / k.alpha * RAD2DEG;
    while (*lon > 180.0) *lon -= 360.0;
    while (*lon < -180.0) *lon += 360.0;
    return 0;
}

/* --------------------------------------------- cylindrical equal area */

/* Snyder pp. 76-85.  Lambert's cylindrical equal area with a standard
   parallel, which is what the global EASE-Grid (EPSG:6933) is on -- the
   grid a great deal of gridded global geophysical and cryospheric data is
   published on.  The same authalic quantity as Albers and the Lambert
   azimuthal, so it costs two short functions and no new mathematics. */
static int cea_forward(const gty_proj *p, double lon, double lat,
                       double *x, double *y)
{
    double e2 = 2.0 * p->f - p->f * p->f, e = sqrt(e2);
    double k = conic_m(p->lat1 * DEG2RAD, e2);
    double dlon = lon - p->lon0;

    if (fabs(k) < 1e-12) return -1;
    while (dlon > 180.0) dlon -= 360.0;
    while (dlon < -180.0) dlon += 360.0;
    *x = p->x0 + p->a * k * dlon * DEG2RAD;
    *y = p->y0 + p->a * conic_q(lat * DEG2RAD, e) / (2.0 * k);
    return 0;
}

static int cea_inverse(const gty_proj *p, double x, double y,
                       double *lon, double *lat)
{
    double e2 = 2.0 * p->f - p->f * p->f, e = sqrt(e2);
    double k = conic_m(p->lat1 * DEG2RAD, e2);

    if (fabs(k) < 1e-12) return -1;
    *lat = phi_from_q(2.0 * (y - p->y0) * k / p->a, e) * RAD2DEG;
    *lon = p->lon0 + (x - p->x0) / (p->a * k) * RAD2DEG;
    return 0;
}

/* ---------------------------------------------------------- Web Mercator */

static int wm_forward(const gty_proj *p, double lon, double lat,
                      double *x, double *y)
{
    if (lat > 89.5 || lat < -89.5) return -1;
    *x = p->a * lon * DEG2RAD;
    *y = p->a * log(tan(PI / 4.0 + lat * DEG2RAD / 2.0));
    return 0;
}

static int wm_inverse(const gty_proj *p, double x, double y,
                      double *lon, double *lat)
{
    *lon = x / p->a * RAD2DEG;
    *lat = (2.0 * atan(exp(y / p->a)) - PI / 2.0) * RAD2DEG;
    return 0;
}

/* ------------------------------------------------------------------ api */

/* The file's own coordinates to meters on the projection plane.
 *
   Two things stand between them and are easy to forget because most data
   needs neither.  A good deal of American survey data is gridded in US
   survey feet, and the geotransform is in the file's units, so a readout
   without the scale is out by a factor of three.  And the South African Lo
   belts and a few other national grids run their axes west and south, so a
   reading without the reversal is in the right place mirrored twice. */
static void to_plane(const gty_proj *p, double *x, double *y)
{
    double u = p->unit > 0.0 ? p->unit : 1.0;

    *x *= u;
    *y *= u;
    if (p->south_orientated) { *x = -*x; *y = -*y; }
}

static void from_plane(const gty_proj *p, double *x, double *y)
{
    double u = p->unit > 0.0 ? p->unit : 1.0;

    if (p->south_orientated) { *x = -*x; *y = -*y; }
    *x /= u;
    *y /= u;
}

int gty_proj_to_lonlat(const gty_proj *p, double x, double y,
                      double *lon, double *lat)
{
    if (p->kind == GTY_PROJ_LATLON) { *lon = x; *lat = y; return 0; }
    to_plane(p, &x, &y);
    switch (p->kind) {
    case GTY_PROJ_TM:      return tm_inverse(p, x, y, lon, lat);
    case GTY_PROJ_LCC:
    case GTY_PROJ_AEA:     return conic_inverse(p, x, y, lon, lat);
    case GTY_PROJ_WEBMERC: return wm_inverse(p, x, y, lon, lat);
    case GTY_PROJ_MERC:    return merc_inverse(p, x, y, lon, lat);
    case GTY_PROJ_STEREO:  return stereo_inverse(p, x, y, lon, lat);
    case GTY_PROJ_STEREA:  return sterea_inverse(p, x, y, lon, lat);
    case GTY_PROJ_LAEA:    return laea_inverse(p, x, y, lon, lat);
    case GTY_PROJ_CASS:    return cass_inverse(p, x, y, lon, lat);
    case GTY_PROJ_EQC:     return eqc_inverse(p, x, y, lon, lat);
    case GTY_PROJ_SINU:    return sinu_inverse(p, x, y, lon, lat);
    case GTY_PROJ_CEA:     return cea_inverse(p, x, y, lon, lat);
    case GTY_PROJ_OMERC:   return omerc_inverse(p, x, y, lon, lat);
    case GTY_PROJ_SOMERC:  return somerc_inverse(p, x, y, lon, lat);
    default:              return -1;
    }
}

int gty_proj_from_lonlat(const gty_proj *p, double lon, double lat,
                        double *x, double *y)
{
    int rc;

    if (p->kind == GTY_PROJ_LATLON) { *x = lon; *y = lat; return 0; }
    switch (p->kind) {
    case GTY_PROJ_TM:      rc = tm_forward(p, lon, lat, x, y); break;
    case GTY_PROJ_LCC:
    case GTY_PROJ_AEA:     rc = conic_forward(p, lon, lat, x, y); break;
    case GTY_PROJ_WEBMERC: rc = wm_forward(p, lon, lat, x, y); break;
    case GTY_PROJ_MERC:    rc = merc_forward(p, lon, lat, x, y); break;
    case GTY_PROJ_STEREO:  rc = stereo_forward(p, lon, lat, x, y); break;
    case GTY_PROJ_STEREA:  rc = sterea_forward(p, lon, lat, x, y); break;
    case GTY_PROJ_LAEA:    rc = laea_forward(p, lon, lat, x, y); break;
    case GTY_PROJ_CASS:    rc = cass_forward(p, lon, lat, x, y); break;
    case GTY_PROJ_EQC:     rc = eqc_forward(p, lon, lat, x, y); break;
    case GTY_PROJ_SINU:    rc = sinu_forward(p, lon, lat, x, y); break;
    case GTY_PROJ_CEA:     rc = cea_forward(p, lon, lat, x, y); break;
    case GTY_PROJ_OMERC:   rc = omerc_forward(p, lon, lat, x, y); break;
    case GTY_PROJ_SOMERC:  rc = somerc_forward(p, lon, lat, x, y); break;
    default:              return -1;
    }
    if (rc == 0) from_plane(p, x, y);
    return rc;
}

int gty_proj_parse_lonlat(const char *s, double *lon, double *lat)
{
    int got_lat = 0, got_lon = 0;

    if (!s) return -1;
    while (*s) {
        char  *end;
        double v;
        char   h;

        while (*s == ' ' || *s == ',' || *s == '	') s++;
        if (!*s) break;
        v = strtod(s, &end);
        if (end == s) return -1;               /* not a number at all */
        s = end;
        while (*s == ' ') s++;
        h = *s;
        if (h == 'N' || h == 'n')      { *lat =  fabs(v); got_lat = 1; s++; }
        else if (h == 'S' || h == 's') { *lat = -fabs(v); got_lat = 1; s++; }
        else if (h == 'E' || h == 'e') { *lon =  fabs(v); got_lon = 1; s++; }
        else if (h == 'W' || h == 'w') { *lon = -fabs(v); got_lon = 1; s++; }
        else return -1;                        /* a bare number: not degrees */
    }
    if (!got_lat || !got_lon) return -1;
    if (*lat < -90.0 || *lat > 90.0 || *lon < -360.0 || *lon > 360.0)
        return -1;
    return 0;
}

void gty_proj_format_lonlat(char *out, int outsz, double lon, double lat)
{
    /* Five decimal places is about a meter, which is finer than any raster
       this will open and coarse enough to read aloud. */
    snprintf(out, (size_t)outsz, "%.5f%c %.5f%c",
             fabs(lat), lat < 0 ? 'S' : 'N',
             fabs(lon), lon < 0 ? 'W' : 'E');
}
