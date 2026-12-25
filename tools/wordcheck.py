"""wordcheck.py -- the short answers of `:h words`, asked for and measured.

An entry is worth having while it is short, true, and found by the word
somebody has.  This asks the program for each and holds it to that:

  * it fits a screen: 24 lines, 78 columns, and something to type in it;
  * each of its names opens it, with a dot and in capitals too, and no name
    belongs to two;
  * every `:command` it tells the reader to type is run as written: a name
    that is right with an argument that is not is still a wrong manual, and
    `:crs 32611` was in here until this ran it;
  * every reader in raster.c has an entry, `:h formats` lists it, and no
    list names a page that is not there;
  * the words people arrive with, below, all get an answer and not a
    `did you mean`.

    python tools/wordcheck.py
"""
import io
import os
import re
import subprocess
import sys

GEOTTY = os.path.join("build", "geotty.exe")

# What a file manager, a data portal or another program calls these things.
# A word added here has to lead somewhere.
ARRIVE = """
shapefile shp dbf shx geopackage gpkg geojson json kml kmz gpx csv xyz txt wkt
tiff tif geotiff cog netcdf nc nc4 hdf5 h5 envi hdr bil bip bsq flt asc hgt srtm
surfer grd gdb ers gdf dfn las laz lidar geosoft esri ermapper oasis
ecw jp2 mrsid grib hdf4 tab gml dxf mbtiles
prj gi epsg srid crs wgs84 utm metadata units unit nodata nan dummy null band
channel field attribute layer overview pyramid ovr tile time date extent bounds
bbox elevation dem lidar hillshade contour histogram statistics legend colorbar
scalebar stdin pipe clipboard copy screenshot png export blink swipe compare
wiggle profile feature polygon point line session mouse zoom pan keys color
colormap palette stretch slow
""".split()


def ask(word):
    r = subprocess.run([GEOTTY, "--help", word], capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    return r.stdout, r.stderr


def run(cmd, own):
    """What geotty objects to in a command, or nothing."""
    if cmd.endswith(".png"):
        return ""                      # would write one; examplecheck does
    r = subprocess.run([GEOTTY, "--cmd", cmd, "--print", "position",
                        own or os.path.join("data", "survey.gty"),
                        own or os.path.join("data", "xy.gty")],
                       capture_output=True, text=True)
    return "" if r.returncode == 0 else r.stderr.strip()


def main():
    ran = 0
    src = io.open("src/app/words.c", encoding="utf-8").read()
    help_c = io.open("src/app/help.c", encoding="utf-8").read()
    raster = io.open("src/data/raster.c", encoding="utf-8").read()
    body = src[src.index("WORDS[] = {"):]
    rows = re.findall(r'\{\{"(\w+)", 2, "([^"]*)",(.*?)"\},\s*"([^"]*)"\},',
                      body, re.S)
    cmds = help_c[help_c.index("CMDS[] = {"):help_c.index("KEYS[] = {")]
    cmds = set(re.findall(r'^\{"(\w+)",', cmds, re.M))
    kinds = set(re.findall(r'\bas\("(\w+)"', raster))
    bad = []
    if len(rows) != len(re.findall(r"^\{\{", body, re.M)) or len(rows) < 30 \
            or len(cmds) < 50 or len(kinds) < 15:
        sys.exit("wordcheck: read %d entries, %d commands, %d readers -- the "
                 "patterns are wrong, not the manual"
                 % (len(rows), len(cmds), len(kinds)))

    topics = re.findall(r'^\{"(\w+)", \d+, "', help_c[help_c.index("TOPICS[]"):],
                        re.M)
    if len(topics) < 25:
        sys.exit("wordcheck: read %d topics -- the pattern is wrong" % len(topics))
    owner = dict((t, "the topic " + t) for t in topics)
    names = 0
    for name, _, _, also in rows:
        text = ask(name)[0]
        lines = text.splitlines()
        if len(lines) > 24:
            bad.append("%s is %d lines; an entry fits a screen" % (name, len(lines)))
        for l in lines:
            if len(l) > 78:
                bad.append("%s: %d columns -- %s" % (name, len(l), l.strip()))
        typed = [l.strip() for l in lines if re.match(r" {6}\S", l)]
        if not typed:
            bad.append("%s has nothing to type in it" % name)
        # The file the entry's own example opens, where there is one here:
        # `:band ele` is then asked of a GPX track.  examplecheck.py makes
        # most of them.
        own = ""
        for f in re.findall(r"^ +geotty.* (\S+)$", text, re.M):
            for d in ("data/ex/", "data/"):
                if not own and f != "survey.gty" and os.path.exists(d + f):
                    own = d + f
        for t in typed:
            m = re.match(r":(\w+)", t)
            if m and not any(c.startswith(m.group(1)) for c in cmds):
                bad.append("%s says to type :%s, which is no command"
                           % (name, m.group(1)))
            elif m and not re.search(r"\b[A-Z]{3,}\b", t):
                r = run(re.split(r"\s{2,}", t)[0][1:], own)
                ran += 1
                # Without a file of that kind here a grid of one band stands
                # in, and having no thorium is its fault.
                if r and (own or not re.search("has one band|is for a survey", r)):
                    bad.append("%s says to type %s -- %s" % (name, t, r))
        for w in [name] + also.split():
            names += 1
            if w in owner:
                bad.append("%s belongs to %s and %s" % (w, owner[w], name))
            owner[w] = name
            for spelled in (w, w.upper(), "." + w):
                if ask(spelled)[0] != text:
                    bad.append("%s does not open %s" % (spelled, name))

    entries = set(r[0] for r in rows)
    formats = ask("formats")[0]
    for k in sorted(kinds):
        if k not in entries:
            bad.append("raster.c opens %s and it has no entry" % k)
        if ":h %s " % k not in formats:
            bad.append(":h formats does not list %s" % k)

    for w in ARRIVE:
        out, err = ask(w)
        if not out.strip():
            bad.append("%s: %s" % (w, err.strip().splitlines()[0]))

    if ran < 8:
        bad.append("only %d commands were run" % ran)
    for b in bad:
        print("   " + b)
    print("%s -- %d entries under %d names, %d readers, %d words people arrive "
          "with, %d commands run; %d wrong" % ("ok" if not bad else "FAILED", len(rows), names,
                              len(kinds), len(ARRIVE), ran, len(bad)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
