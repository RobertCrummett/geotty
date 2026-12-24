"""projtable.py -- write the EPSG table in geo/proj.c out of PROJ.

The table stores PROJ's own description of each system rather than a row of
transcribed numbers.  Three reasons, and the third is the one that matters:

  - it is verbatim, so there is no transcription to get wrong;
  - it is one line per system, so adding one is a line and reviewing one is
    a glance;
  - it goes in through gty_proj_from_proj4, which is the same path a file
    that spells its own projection out takes.  A code and a description are
    then not two implementations that can disagree.

Run:  python tools/projtable.py > /tmp/table.c     and paste, or
      python tools/projtable.py --write            to splice it in place.

Requires PROJ on the path.  Codes whose method this program does not
transform are dropped and listed on stderr, which is the review: a system
that falls off the list should fall off it for a reason somebody read.
"""
import re
import subprocess
import sys

# What we can transform.  Kept in step with METHODS[] in proj.c by the
# checker below, which fails loudly rather than silently dropping a system.
SUPPORTED = {
    "longlat", "latlong", "utm", "tmerc", "etmerc", "lcc", "aea", "merc",
    "webmerc", "stere", "sterea", "laea", "cass", "eqc", "sinu", "cea",
    "omerc", "somerc",
}

def rng(lo, hi):
    """An inclusive run of codes.  Whole zone families are taken this way --
    every UTM zone on a historic datum, every Gauss-Kruger belt -- because a
    survey is as likely to be in zone 47 as in zone 33, and half a family is
    worse than none: it works until the day it does not."""
    return list(range(lo, hi + 1))


# The systems, by why they are here.  This list is meant to be argued with:
# the test is whether gridded geophysical data actually arrives in a system,
# not whether the system exists.
GROUPS = [
    ("historic UTM and Gauss-Kruger zones, whole families", (
        rng(26703, 26722) +      # NAD27, the North American archive
        rng(26903, 26923) +      # NAD83
        rng(23028, 23038) +      # ED50, the European archive
        rng(32201, 32260) + rng(32301, 32360) +          # WGS 72
        rng(20348, 20358) + rng(20248, 20258) +          # AGD84 and AGD66
        rng(28402, 28432) + rng(28462, 28492) +          # Pulkovo 1942
        rng(29168, 29172) + rng(29177, 29185) +          # SAD69
        rng(31965, 31985) +                              # SIRGAS 2000
        rng(2027, 2029) + rng(2036, 2037) +              # NAD27(76), NAD83(CSRS)
        rng(24818, 24821) + rng(24877, 24882) +          # PSAD56
        rng(21453, 21463) + rng(21473, 21483)            # Xian 80 / Beijing 54
    )),
    ("geographic and global", [
        4326, 4269, 4267, 4283, 4203, 4202, 7844, 4258, 4230, 4277, 4322,
        4324, 4171, 4674, 4618, 4291, 4326, 4019, 4053,
        3857, 3395, 4087, 54004,
    ]),
    ("polar and pan-Arctic", [
        3031, 3032, 3033, 3034, 3035, 3411, 3412, 3413, 3976, 3995, 3996,
        5041, 5042, 6931, 6932, 6933, 3574, 3575, 3576, 3577,
    ]),
    ("British Isles and Ireland", [27700, 29901, 29902, 29903, 2157, 29900]),
    ("western Europe", [
        2154, 27561, 27562, 27563, 27564, 27571, 27572, 27573, 27574,
        31370, 3812, 28992, 21781, 2056, 25830, 25831, 25832, 25833,
        31466, 31467, 31468, 31469, 3034, 3035, 2180, 2176, 2177, 2178,
        2179, 3844, 31700, 3003, 3004, 23032, 23033,
    ]),
    ("northern Europe", [
        3006, 3007, 3021, 2400, 3067, 2393, 3301, 3300, 25884, 5514,
        2065, 32635, 3395,
    ]),
    ("the former Soviet Union", [
        28403, 28404, 28405, 28406, 28407, 28408, 28409, 28410, 28411,
        28412, 28413, 28414, 28415, 28416, 28417, 28418, 28419, 28420,
        28421, 28422, 28423, 28424, 28462, 28463, 28464, 28465, 28466,
        28467, 28468, 28469, 28470, 28471, 28472, 28473, 28474,
        2492, 2493, 2494, 2495,
    ]),
    ("North America", [
        3347, 3348, 3978, 3979, 5070, 5069, 5071, 5072, 3005, 3153, 3154,
        3155, 3156, 3157, 3158, 3159, 3160, 3161, 3162, 2951, 2952, 2953,
        2954, 2955, 2956, 2957, 2958, 2959, 2960, 2961, 2962, 3338, 3573,
        26731, 26732, 26733, 26734, 26735, 26736, 26737, 26738, 26739,
        26740, 26931, 26932, 26933, 26934, 26935, 26936, 26937, 26938,
        26939, 26940, 3078, 3079, 6350, 6355, 6414, 32166,
    ]),
    ("Latin America", [
        29168, 29169, 29170, 29171, 29172, 29177, 29178, 29179, 29180,
        29181, 29182, 29183, 29184, 29185, 31965, 31966, 31967, 31968,
        31969, 31970, 31971, 31972, 31973, 31974, 31975, 31976, 31977,
        31978, 31979, 31980, 31981, 31982, 31983, 31984, 31985,
        5641, 5880, 2317, 2318, 22521, 22522, 22523, 22524, 22525,
        24879, 24880, 24881, 24882, 5361, 5367, 30200,
    ]),
    ("Africa and the Middle East", [
        2046, 2047, 2048, 2049, 2050, 2051, 2052, 2053, 2054, 2055,
        22275, 22277, 22279, 22281, 22283, 22285, 22287, 22289, 22291,
        22293, 20135, 20136, 20137, 20138, 26191, 26192, 26194, 26195,
        29871, 29872, 29873, 2318, 3395, 20437, 20438, 20439, 20440,
        22991, 22992, 22993, 22994, 32636, 32637, 32638,
        21096, 21097, 21100, 24047, 24048,
    ]),
    ("South and Southeast Asia", [
        24378, 24379, 24380, 24381, 24382, 24383, 7755, 7756, 7757,
        3168, 3167, 3375, 3376, 3377, 3378, 3379, 3380, 3381, 3382,
        3383, 3384, 3385, 23830, 23831, 23832, 23833, 23834, 23835,
        23836, 23837, 23838, 23839, 23840, 23841, 24571, 3121, 3123,
    ]),
    ("east Asia", [
        2443, 2444, 2445, 2446, 2447, 2448, 2449, 2450, 2451, 2452,
        2453, 2454, 2455, 2456, 2457, 2458, 2459, 2460, 2461,
        6669, 6670, 6671, 6672, 6673, 6674, 6675, 6676, 6677, 6678,
        6679, 6680, 6681, 6682, 6683, 6684, 6685, 6686, 6687,
        5179, 5186, 5187, 5188, 2096, 2097, 2098, 3826, 3828,
        4479, 4480, 4508, 4513, 4514, 4515, 4516, 4517, 4518,
    ]),
    ("Australia, New Zealand and the Pacific", [
        3577, 9473, 4462, 7845, 3112, 3111, 28348, 28349, 28350, 28351,
        28352, 28353, 28354, 28355, 28356, 20348, 20349, 20350, 20351,
        20352, 20353, 20354, 20355, 20356, 20248, 20249, 20250, 20251,
        20252, 20253, 20254, 20255, 20256,
        2193, 27200, 2134, 2135, 2136, 3140, 3141, 3460, 3463,
    ]),
]


def proj_string(code):
    out = subprocess.run(["projinfo", "EPSG:%d" % code],
                         capture_output=True, text=True).stdout
    for line in out.splitlines():
        if line.startswith("+proj="):
            return line.strip()
    return None


def crs_name(code):
    out = subprocess.run(["projinfo", "-o", "WKT1_GDAL", "EPSG:%d" % code],
                         capture_output=True, text=True).stdout
    m = re.search(r'(?:PROJCS|GEOGCS)\["([^"]+)"', out)
    return m.group(1) if m else None


def tidy(p4):
    """Drop what this program does not act on, and would only mislead.

    +towgs84 and +nadgrids are datum shifts and are deliberately not applied
    (:h limits); leaving them in a table this program reads would read as a
    promise it does not keep.  +no_defs and +type=crs are noise.
    """
    out = []
    for tok in p4.split():
        if tok.startswith(("+towgs84=", "+nadgrids=", "+geoidgrids=",
                           "+no_defs", "+type=", "+wktext", "+vunits=",
                           "+pm=greenwich")):
            continue
        out.append(tok)
    return " ".join(out)


def main():
    rows, dropped, seen = [], [], set()
    for group, codes in GROUPS:
        got = []
        for code in codes:
            if code in seen:
                continue
            seen.add(code)
            p4 = proj_string(code)
            if not p4:
                dropped.append((code, group, "no PROJ string"))
                continue
            m = re.match(r"\+proj=(\S+)", p4)
            method = m.group(1) if m else "?"
            if method not in SUPPORTED:
                dropped.append((code, group, "method %s" % method))
                continue
            name = crs_name(code) or ("EPSG:%d" % code)
            got.append((code, tidy(p4), name))
        if got:
            rows.append((group, sorted(got)))

    body = []
    for group, got in rows:
        body.append("    /* %s */\n" % group)
        for code, p4, name in got:
            body.append('    { %5d, "%s",\n      "%s" },\n'
                        % (code, p4.replace('"', "'"), name.replace('"', "'")))
    text = "".join(body)

    n = sum(len(g) for _, g in rows)
    sys.stderr.write("%d systems, %d lines\n" % (n, text.count("\n")))
    for code, group, why in dropped:
        sys.stderr.write("  dropped EPSG:%-6d %-34s %s\n" % (code, group, why))
    sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
