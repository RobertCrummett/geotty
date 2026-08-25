/* proj_fixtures.h -- reference coordinates computed by PROJ.
 *
 * Generated once with cs2cs and checked in.  Projection code is the kind that
 * runs, produces numbers, and is wrong by a hundred metres in a way nobody
 * notices until somebody drives to the spot -- so the only test worth having
 * compares against an implementation that is already trusted, at points
 * spread across each zone rather than at its centre.
 *
 * A round-trip test is also in the suite, and is not a substitute: a forward
 * and inverse pair can be each other's exact inverse and both be wrong.
 */
#ifndef SC_PROJ_FIXTURES_H
#define SC_PROJ_FIXTURES_H

typedef struct {
    int         epsg;
    const char *name;
    double      lon, lat;   /* degrees */
    double      x, y;       /* what PROJ says those are in that system */
} sc_proj_ref;

static const sc_proj_ref PROJ_REFS[] = {
    { 32756, "UTM 56S", 151.2093000000, -33.8688000000, 334368.633648, 6250948.345385 },
    { 32756, "UTM 56S", 153.0000000000, -30.0000000000, 500000.000000, 6681214.647419 },
    { 32756, "UTM 56S", 148.2000000000, -40.5000000000, 93202.423983, 5505664.661731 },
    { 32756, "UTM 56S", 150.9000000000, -12.4000000000, 271691.786541, 8628315.767989 },
    { 32633, "UTM 33N", 13.4050000000, 52.5200000000, 391779.259253, 5820072.159211 },
    { 32633, "UTM 33N", 15.0000000000, 60.0000000000, 500000.000000, 6651411.190363 },
    { 32633, "UTM 33N", 12.0000000000, 35.1000000000, 226535.833929, 3888251.617580 },
    { 32633, "UTM 33N", 14.9000000000, 48.8500000000, 492663.809026, 5410786.031677 },
    { 28355, "MGA94 55", 147.0000000000, -33.8688000000, 500000.000000, 6252391.063046 },
    { 28355, "MGA94 55", 145.5000000000, -25.0000000000, 348624.241363, 7234214.704853 },
    { 28355, "MGA94 55", 144.9600000000, -38.2000000000, 321372.002980, 5770027.179341 },
    { 7855, "MGA2020 55", 147.0000000000, -33.8688000000, 500000.000000, 6252391.063046 },
    { 7855, "MGA2020 55", 145.5000000000, -25.0000000000, 348624.241363, 7234214.704853 },
    { 26910, "NAD83 UTM 10N", -122.4194000000, 37.7749000000, 551130.768482, 4180998.881389 },
    { 26910, "NAD83 UTM 10N", -123.0000000000, 45.0000000000, 500000.000000, 4982950.400107 },
    { 3857, "Web Mercator", 0.0000000000, 0.0000000000, 0.000000, 0.000000 },
    { 3857, "Web Mercator", -0.1278000000, 51.5074000000, -14226.630923, 6711542.475588 },
    { 3857, "Web Mercator", 151.2093000000, -33.8688000000, 16832542.279207, -4011198.647308 },
    { 3857, "Web Mercator", -45.0000000000, 60.0000000000, -5009377.085697, 8399737.889818 },
    { 25832, "ETRS89 UTM 32N", 11.5756000000, 48.1372000000, 691611.215535, 5334758.052721 },
    { 25832, "ETRS89 UTM 32N", 9.0000000000, 52.0000000000, 500000.000000, 5761038.212467 },
};

#define PROJ_NREFS ((int)(sizeof PROJ_REFS / sizeof PROJ_REFS[0]))

#endif /* SC_PROJ_FIXTURES_H */
