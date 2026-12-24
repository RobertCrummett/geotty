"""projref.py -- hold every projection in geo/proj.c to PROJ, and write the
references the test suite compares against.

Projection code is the kind that runs, produces numbers, and is wrong by a
hundred meters in a way nobody notices until somebody drives to the spot.
So the only test worth having compares against an implementation that is
already trusted, at points spread across each system's own area of use
rather than at its center -- where a great many wrong implementations agree
with a right one.

Two jobs, one source of truth:

    python tools/projref.py check          every code below, against PROJ
    python tools/projref.py fixtures       rewrite tests/proj_fixtures.h

`check` needs the scratch harness built (it says how if it is missing) and
is what to run while writing a projection.  `fixtures` is what to run once
it is right, and its output is checked in so the suite needs no PROJ.

Requires PROJ on the path -- projinfo and cs2cs.  Neither is a runtime
dependency of geotty and neither is linked into it: they are here for the same
reason a reference thermometer is in a drawer.
"""
import json
import os
import subprocess
import sys

HARNESS = os.environ.get("GEOTTY_PCHECK", "pcheck.exe")

# The systems to hold to PROJ.  Grouped by why each is here, because a bare
# list of codes is unreviewable and this one is meant to be argued with.
CODES = [
    # Geographic, and the two cylindrical systems everything web-derived is in.
    4326, 4269, 4283, 7844, 3857, 3395,
    # UTM, north and south, on the datums surveys are actually delivered on.
    32633, 32756, 26910, 25832, 28355, 7855,
    # Historic UTM and its national cousins: pre-GDA Australia, pre-NAD83
    # North America, pre-ETRS Europe.  This is the data the breadth is for.
    20355, 20255, 26715, 23033, 32233,
    # Gauss-Kruger, which is what half the world's older survey data is on.
    28403, 28468, 2492,
    # National transverse Mercators with their own ellipsoids.
    27700, 29903, 2157, 2193, 31468,
    # The conics, national and continental.
    2154, 3347, 3978, 5070, 3005, 3577, 9473, 24379, 3034,
    # Polar stereographic: Antarctic and Arctic aeromagnetics.
    3031, 3413, 3995, 5041, 5042,
    # Oblique stereographic, which is not the same projection.
    28992, 3844,
    # Lambert azimuthal equal area: the European standard grid and EASE.
    3035, 6931, 6933,
    # Oblique Mercator: Alaska, Malaysia, Michigan, Switzerland.  Borneo
    # three times over, because those are the second variant -- u measured
    # from the projection center -- and because two of them are gridded in
    # chains and in feet, which nothing else here is.
    26931, 26731, 3078, 3168, 3375, 2056, 21781, 29871, 29872, 29873,
    # Cassini-Soldner, and a survey foot grid, and the equidistant pair.
    30200, 3140, 32166, 4087,
]

# How close is close enough.  A centimeter: Snyder's series is good to a few
# millimeters at the edge of a zone and no better, which the header of proj.h
# says, and a centimeter is far below the pixel of any raster and far below
# the accuracy of any survey while still being tight enough that a formula
# wrong in its last term fails rather than passes.
TOL_M = 0.01


def proj_string(code):
    out = subprocess.run(["projinfo", "EPSG:%d" % code],
                         capture_output=True, text=True).stdout
    for line in out.splitlines():
        if line.startswith("+proj="):
            return line.strip()
    return None


def info(code):
    out = subprocess.run(["projinfo", "-o", "PROJJSON", "EPSG:%d" % code],
                         capture_output=True, text=True).stdout
    i = out.find("{")
    if i < 0:
        return None
    try:
        return json.loads(out[i:])
    except ValueError:
        return None


def name_of(d, code):
    if not d:
        return "EPSG:%d" % code
    return d.get("name", "EPSG:%d" % code)


def points(d):
    """A handful spread across the area of use, inset from its edges.

    Inset because the corner of a bounding box is routinely outside the
    system's useful range -- a UTM zone's box is square and the zone is not
    -- and a reference that PROJ itself computes badly proves nothing about
    this code.
    """
    b = (d or {}).get("bbox")
    if not b:
        return []
    w, e = b["west_longitude"], b["east_longitude"]
    s, n = b["south_latitude"], b["north_latitude"]
    if e < w:                      # crosses the date line
        e += 360.0
    fs = [(0.5, 0.5), (0.3, 0.35), (0.7, 0.65), (0.35, 0.72), (0.65, 0.3)]
    out = []
    for fx, fy in fs:
        lon = w + (e - w) * fx
        lat = s + (n - s) * fy
        if lon > 180.0:
            lon -= 360.0
        out.append((round(lon, 6), round(lat, 6)))
    return out


def geographic_twin(p4):
    """`+proj=longlat` on the very same ellipsoid.

    The reference has to be the projection alone.  Going from EPSG:4326 to a
    system on another datum makes PROJ apply the datum shift as well, and
    the difference then reads as a projection error -- 172 m for AGD84, 364
    for NAD27 Alaska, 2 km for Trinidad 1903.  None of that is this code
    being wrong; it is this code deliberately not being PROJ.  Datum shifts
    are named as a limit and not applied, so the comparison must not smuggle
    one in.
    """
    keep = ("+ellps=", "+datum=", "+a=", "+b=", "+rf=", "+f=", "+es=", "+R=")
    parts = ["+proj=longlat"]
    for tok in p4.split():
        if tok.startswith(keep):
            parts.append(tok)
    parts.append("+no_defs")
    return " ".join(parts)


def reference(code, pts, p4):
    """What PROJ says those points are, in that system."""
    stdin = "".join("%.9f %.9f\n" % (lon, lat) for lon, lat in pts)
    # The old +args +to +args form: cs2cs takes a quoted CRS description
    # only when it is a code or WKT, and a bare PROJ string has to be given
    # as separate arguments with +to between the two.
    argv = (["cs2cs", "-f", "%.6f"] + geographic_twin(p4).split() +
            ["+to"] + p4.split())
    r = subprocess.run(argv, input=stdin, capture_output=True, text=True)
    out = []
    for line in r.stdout.strip().splitlines():
        f = line.replace("\t", " ").split()
        if len(f) < 2 or "inf" in f[0] or "*" in f[0]:
            out.append(None)
        else:
            out.append((float(f[0]), float(f[1])))
    while len(out) < len(pts):
        out.append(None)
    return out


def ours(p4, lon, lat):
    r = subprocess.run([HARNESS, p4, "%.9f" % lon, "%.9f" % lat],
                       capture_output=True, text=True)
    f = r.stdout.split()
    if len(f) < 4:
        return None, r.stdout.strip() or "no output"
    return (float(f[0]), float(f[1]), float(f[2]), float(f[3])), None


def check_one(code, verbose):
    d = info(code)
    p4 = proj_string(code)
    nm = name_of(d, code)
    if not p4:
        return code, nm, "no PROJ string", 0, 0
    pts = points(d)
    if not pts:
        return code, nm, "no area of use", 0, 0
    refs = reference(code, pts, p4)
    worst = 0.0
    worst_rt = 0.0
    tested = 0
    for (lon, lat), ref in zip(pts, refs):
        if ref is None:
            continue
        got, err = ours(p4, lon, lat)
        if got is None:
            return code, nm, err, tested, 0.0
        dx = abs(got[0] - ref[0])
        dy = abs(got[1] - ref[1])
        # The round trip is checked here as well as the forward: a forward
        # and inverse pair can be each other's exact inverse and both wrong,
        # and a pair that is right forward and wrong back is worse still,
        # because the readout is the inverse and the readout is the point.
        drt = max(abs(got[2] - lon), abs(got[3] - lat)) * 111320.0
        worst = max(worst, dx, dy)
        worst_rt = max(worst_rt, drt)
        tested += 1
        if verbose:
            print("    %10.5f %9.5f  ref %14.3f %14.3f  d %.6f" %
                  (lon, lat, ref[0], ref[1], max(dx, dy)))
    if tested == 0:
        return code, nm, "PROJ would not place any point", 0, 0
    return code, nm, None, tested, max(worst, worst_rt)


def cmd_check(argv):
    if not os.path.exists(HARNESS) and not shutil_which(HARNESS):
        sys.exit("harness %s not found -- build it with:\n"
                 "  cl /nologo /I src /Fe:pcheck.exe tools/pcheck.c "
                 "src/geo/proj.c\n"
                 "or point GTY_PCHECK at it" % HARNESS)
    only = [int(a) for a in argv if a.isdigit()]
    verbose = "-v" in argv
    codes = only or CODES
    bad = unsupported = 0
    for code in codes:
        c, nm, err, n, worst = check_one(code, verbose)
        if err:
            print("  ??  EPSG:%-6d %-42s %s" % (c, nm[:42], err))
            unsupported += 1
        elif worst > TOL_M:
            print("  FAIL EPSG:%-6d %-42s worst %.4f m over %d points" %
                  (c, nm[:42], worst, n))
            bad += 1
        else:
            print("  ok   EPSG:%-6d %-42s %d points, worst %.2g m" %
                  (c, nm[:42], n, worst))
    print("")
    print("%d of %d agree with PROJ; %d not supported" %
          (len(codes) - bad - unsupported, len(codes), unsupported))
    return 1 if bad else 0


def shutil_which(name):
    import shutil
    return shutil.which(name)


def cmd_fixtures(argv):
    """Rewrite tests/proj_fixtures.h from PROJ."""
    rows = []
    for code in CODES:
        d = info(code)
        p4 = proj_string(code)
        nm = name_of(d, code)
        if not p4:
            continue
        pts = points(d)
        refs = reference(code, pts, p4)
        for (lon, lat), ref in zip(pts, refs):
            if ref is None:
                continue
            rows.append((code, nm, p4, lon, lat, ref[0], ref[1]))

    out = [HEADER]
    for code, nm, p4, lon, lat, x, y in rows:
        out.append('    { %d, "%s",\n      "%s",\n'
                   '      %.10f, %.10f, %.6f, %.6f },\n'
                   % (code, nm.replace('"', "'"), p4.replace('"', "'"),
                      lon, lat, x, y))
    out.append(FOOTER)
    with open("tests/proj_fixtures.h", "w", newline="\n") as fh:
        fh.write("".join(out))
    print("wrote tests/proj_fixtures.h -- %d points over %d systems"
          % (len(rows), len(set(r[0] for r in rows))))
    return 0


HEADER = '''/* proj_fixtures.h -- reference coordinates computed by PROJ.
 *
 * Generated by tools/projref.py and checked in, so the suite needs no PROJ
 * to run.  Projection code is the kind that runs, produces numbers, and is
 * wrong by a hundred meters in a way nobody notices until somebody drives
 * to the spot -- so the only test worth having compares against an
 * implementation that is already trusted, at points spread across each
 * system's own area of use rather than at its center, where a great many
 * wrong implementations agree with a right one.
 *
 * Each row carries the PROJ string as well as the code.  Both paths into
 * the projection are then held to the same numbers: the code, which is a
 * lookup, and the description, which is a parse -- and a file in the wild
 * is as likely to carry one as the other.
 *
 * A round-trip test is also in the suite, and is not a substitute: a
 * forward and inverse pair can be each other's exact inverse and both be
 * wrong.
 *
 * Do not edit by hand.  Re-run:  python tools/projref.py fixtures
 */
#ifndef GTY_PROJ_FIXTURES_H
#define GTY_PROJ_FIXTURES_H

typedef struct {
    int         epsg;
    const char *name;
    const char *proj4;      /* the same system, spelled out */
    double      lon, lat;   /* degrees */
    double      x, y;       /* what PROJ says those are in that system */
} gty_proj_ref;

static const gty_proj_ref PROJ_REFS[] = {
'''

FOOTER = '''};

#define PROJ_NREFS ((int)(sizeof PROJ_REFS / sizeof PROJ_REFS[0]))

#endif /* GTY_PROJ_FIXTURES_H */
'''


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ("check", "fixtures"):
        sys.exit(__doc__.strip())
    if sys.argv[1] == "check":
        return cmd_check(sys.argv[2:])
    return cmd_fixtures(sys.argv[2:])


if __name__ == "__main__":
    sys.exit(main())
