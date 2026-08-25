#include "geo/proj.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI      3.14159265358979323846
#define DEG2RAD (PI / 180.0)
#define RAD2DEG (180.0 / PI)

/* The two ellipsoids that between them cover essentially all modern survey
   data.  They differ by about a tenth of a millimetre in the semi-minor axis,
   which is why nobody converting between WGS 84 and GDA94 for display
   purposes ever notices; they are kept apart anyway because carrying the
   wrong one is the sort of thing that is hard to find later. */
#define WGS84_A 6378137.0
#define WGS84_F (1.0 / 298.257223563)
#define GRS80_A 6378137.0
#define GRS80_F (1.0 / 298.257222101)

static void set_utm(sc_proj *p, int zone, int south, double a, double f,
                    const char *datum)
{
    p->kind = SC_PROJ_TM;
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
    sc_proj_kind kind;
    double       lat0, lon0, lat1, lat2, x0, y0;
    const char  *name;
} CONICS[] = {
    { 2154, SC_PROJ_LCC, 46.5, 3.0, 49.0, 44.0, 700000.0, 6600000.0,
      "Lambert-93" },
    { 3347, SC_PROJ_LCC, 63.390675, -91.8666666666667, 49.0, 77.0,
      6200000.0, 3000000.0, "Statistics Canada Lambert" },
    { 3978, SC_PROJ_LCC, 49.0, -95.0, 49.0, 77.0, 0.0, 0.0,
      "Canada Atlas Lambert" },
    { 5070, SC_PROJ_AEA, 23.0, -96.0, 29.5, 45.5, 0.0, 0.0,
      "Conus Albers" },
    { 3005, SC_PROJ_AEA, 45.0, -126.0, 50.0, 58.5, 1000000.0, 0.0,
      "BC Albers" },
    { 3577, SC_PROJ_AEA, 0.0, 132.0, -18.0, -36.0, 0.0, 0.0,
      "GDA94 Australian Albers" },
    { 9473, SC_PROJ_AEA, 0.0, 132.0, -18.0, -36.0, 0.0, 0.0,
      "GDA2020 Australian Albers" }
};

int sc_proj_set(sc_proj *p, sc_proj_kind kind, double a, double f,
                double lon0, double lat0, double lat1, double lat2,
                double k0, double x0, double y0, const char *name)
{
    if (!p) return -1;
    if (kind != SC_PROJ_TM && kind != SC_PROJ_LCC && kind != SC_PROJ_AEA &&
        kind != SC_PROJ_WEBMERC && kind != SC_PROJ_LATLON)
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
    snprintf(p->name, sizeof p->name, "%s", name && *name ? name : "projected");
    return 0;
}

int sc_proj_from_epsg(sc_proj *p, int epsg)
{
    size_t ci;

    memset(p, 0, sizeof *p);
    p->epsg = epsg;
    p->k0 = 1.0;

    /* Geographic systems.  For display they are interchangeable at the metre
       level, so they differ here only in what the status line calls them. */
    if (epsg == 4326 || epsg == 4979) {
        p->kind = SC_PROJ_LATLON;
        p->a = WGS84_A; p->f = WGS84_F;
        snprintf(p->name, sizeof p->name, "WGS 84");
        return 0;
    }
    if (epsg == 4283 || epsg == 7844 || epsg == 4258) {
        p->kind = SC_PROJ_LATLON;
        p->a = GRS80_A; p->f = GRS80_F;
        snprintf(p->name, sizeof p->name, "%s",
                 epsg == 4283 ? "GDA94" : epsg == 7844 ? "GDA2020" : "ETRS89");
        return 0;
    }
    if (epsg == 3857 || epsg == 900913 || epsg == 3785) {
        p->kind = SC_PROJ_WEBMERC;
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
        sc_proj_set(p, CONICS[ci].kind, GRS80_A, GRS80_F,
                    CONICS[ci].lon0, CONICS[ci].lat0,
                    CONICS[ci].lat1, CONICS[ci].lat2,
                    1.0, CONICS[ci].x0, CONICS[ci].y0, CONICS[ci].name);
        p->epsg = epsg;
        return 0;
    }

    p->kind = SC_PROJ_NONE;
    return -1;
}

int sc_proj_from_crs(sc_proj *p, const char *crs)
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
    return sc_proj_from_epsg(p, code);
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

static int tm_forward(const sc_proj *p, double lon, double lat,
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
    M = meridian_arc(phi, p->a, e2);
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

static int tm_inverse(const sc_proj *p, double x, double y,
                      double *lon, double *lat)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double ep2 = e2 / (1.0 - e2);
    double e1 = (1.0 - sqrt(1.0 - e2)) / (1.0 + sqrt(1.0 - e2));
    double M, mu, phi1, sp, cp, tp, C1, T1, N1, R1, D, D2;

    M = (y - p->y0) / p->k0;
    mu = M / (p->a * (1.0 - e2 / 4.0 - 3.0 * e2 * e2 / 64.0 -
                      5.0 * e2 * e2 * e2 / 256.0));

    /* Footpoint latitude: the latitude whose meridian arc is M. */
    phi1 = mu +
           (3.0 * e1 / 2.0 - 27.0 * e1 * e1 * e1 / 32.0) * sin(2.0 * mu) +
           (21.0 * e1 * e1 / 16.0 - 55.0 * e1 * e1 * e1 * e1 / 32.0) *
               sin(4.0 * mu) +
           (151.0 * e1 * e1 * e1 / 96.0) * sin(6.0 * mu) +
           (1097.0 * e1 * e1 * e1 * e1 / 512.0) * sin(8.0 * mu);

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
   Caching them in sc_proj was considered and left alone: a projection is
   applied a handful of times per frame, for a readout, not per pixel. */
typedef struct {
    double n, big_f, rho0, c;
} conic;

static int conic_setup(const sc_proj *p, conic *k)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double e = sqrt(e2);
    double phi1 = p->lat1 * DEG2RAD, phi2 = p->lat2 * DEG2RAD;
    double phi0 = p->lat0 * DEG2RAD;
    double m1 = conic_m(phi1, e2), m2 = conic_m(phi2, e2);

    memset(k, 0, sizeof *k);
    if (fabs(p->lat1 + p->lat2) < 1e-12) return -1;   /* mirrored: no cone */

    if (p->kind == SC_PROJ_LCC) {
        double t1 = conic_t(phi1, e), t2 = conic_t(phi2, e);
        double t0 = conic_t(phi0, e);

        if (t1 <= 0.0 || t2 <= 0.0) return -1;
        k->n = fabs(p->lat1 - p->lat2) < 1e-9
                   ? sin(phi1)
                   : log(m1 / m2) / log(t1 / t2);
        if (fabs(k->n) < 1e-12) return -1;
        k->big_f = m1 / (k->n * pow(t1, k->n));
        k->rho0 = p->a * k->big_f * pow(t0, k->n);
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

static int conic_forward(const sc_proj *p, double lon, double lat,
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

    if (p->kind == SC_PROJ_LCC) {
        double t = conic_t(phi, e);
        if (t < 0.0) return -1;
        rho = p->a * k.big_f * pow(t, k.n);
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

static int conic_inverse(const sc_proj *p, double x, double y,
                         double *lon, double *lat)
{
    double e2 = 2.0 * p->f - p->f * p->f;
    double e = sqrt(e2);
    conic  k;
    double dx, dy, rho, theta, sgn;
    int    it;

    if (conic_setup(p, &k) != 0) return -1;
    sgn = k.n < 0.0 ? -1.0 : 1.0;
    dx = x - p->x0;
    dy = k.rho0 - (y - p->y0);
    rho = sgn * sqrt(dx * dx + dy * dy);
    theta = (fabs(dx) < 1e-12 && fabs(dy) < 1e-12)
                ? 0.0 : atan2(sgn * dx, sgn * dy);

    if (p->kind == SC_PROJ_LCC) {
        double t, phi;

        if (fabs(rho) < 1e-12) {             /* the pole the cone meets */
            *lat = k.n > 0.0 ? 90.0 : -90.0;
            *lon = p->lon0;
            return 0;
        }
        t = pow(rho / (p->a * k.big_f), 1.0 / k.n);
        phi = PI / 2.0 - 2.0 * atan(t);
        /* Snyder 3-4, iterated.  It converges geometrically at the rate of
           the eccentricity squared, so a handful of rounds is exact to
           double precision anywhere a raster can be. */
        for (it = 0; it < 12; it++) {
            double s = sin(phi);
            double next = PI / 2.0 -
                          2.0 * atan(t * pow((1.0 - e * s) / (1.0 + e * s),
                                             e / 2.0));
            if (fabs(next - phi) < 1e-13) { phi = next; break; }
            phi = next;
        }
        *lat = phi * RAD2DEG;
    } else {
        double q = (k.c - (rho * k.n / p->a) * (rho * k.n / p->a)) / k.n;
        double phi;

        if (fabs(q) > 2.0 * (1.0 - (1.0 - e2) / (2.0 * (e > 1e-12 ? e : 1.0)) *
                                       log((1.0 - e) / (1.0 + e))) + 1e-9)
            return -1;
        phi = asin(q / 2.0 > 1.0 ? 1.0 : q / 2.0 < -1.0 ? -1.0 : q / 2.0);
        /* Snyder 3-16, iterated: the authalic latitude back to the geodetic
           one.  Newton on the same q, so it converges quadratically. */
        for (it = 0; it < 24; it++) {
            double s = sin(phi), c = cos(phi);
            double d = 1.0 - e2 * s * s;
            double corr;

            if (fabs(c) < 1e-12) break;      /* at a pole, already there */
            corr = (d * d / (2.0 * c)) *
                   (q / (1.0 - e2) - s / d +
                    (e > 1e-12
                         ? (1.0 / (2.0 * e)) * log((1.0 - e * s) / (1.0 + e * s))
                         : 0.0));
            phi += corr;
            if (fabs(corr) < 1e-13) break;
        }
        *lat = phi * RAD2DEG;
    }

    *lon = p->lon0 + theta / k.n * RAD2DEG;
    while (*lon > 180.0) *lon -= 360.0;
    while (*lon < -180.0) *lon += 360.0;
    return 0;
}

/* ---------------------------------------------------------- Web Mercator */

static int wm_forward(const sc_proj *p, double lon, double lat,
                      double *x, double *y)
{
    if (lat > 89.5 || lat < -89.5) return -1;
    *x = p->a * lon * DEG2RAD;
    *y = p->a * log(tan(PI / 4.0 + lat * DEG2RAD / 2.0));
    return 0;
}

static int wm_inverse(const sc_proj *p, double x, double y,
                      double *lon, double *lat)
{
    *lon = x / p->a * RAD2DEG;
    *lat = (2.0 * atan(exp(y / p->a)) - PI / 2.0) * RAD2DEG;
    return 0;
}

/* ------------------------------------------------------------------ api */

int sc_proj_to_lonlat(const sc_proj *p, double x, double y,
                      double *lon, double *lat)
{
    switch (p->kind) {
    case SC_PROJ_LATLON:  *lon = x; *lat = y; return 0;
    case SC_PROJ_TM:      return tm_inverse(p, x, y, lon, lat);
    case SC_PROJ_LCC:
    case SC_PROJ_AEA:     return conic_inverse(p, x, y, lon, lat);
    case SC_PROJ_WEBMERC: return wm_inverse(p, x, y, lon, lat);
    default:              return -1;
    }
}

int sc_proj_from_lonlat(const sc_proj *p, double lon, double lat,
                        double *x, double *y)
{
    switch (p->kind) {
    case SC_PROJ_LATLON:  *x = lon; *y = lat; return 0;
    case SC_PROJ_TM:      return tm_forward(p, lon, lat, x, y);
    case SC_PROJ_LCC:
    case SC_PROJ_AEA:     return conic_forward(p, lon, lat, x, y);
    case SC_PROJ_WEBMERC: return wm_forward(p, lon, lat, x, y);
    default:              return -1;
    }
}

int sc_proj_parse_lonlat(const char *s, double *lon, double *lat)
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

void sc_proj_format_lonlat(char *out, int outsz, double lon, double lat)
{
    /* Five decimal places is about a metre, which is finer than any raster
       this will open and coarse enough to read aloud. */
    snprintf(out, (size_t)outsz, "%.5f%c %.5f%c",
             fabs(lat), lat < 0 ? 'S' : 'N',
             fabs(lon), lon < 0 ? 'W' : 'E');
}
