"""examplecheck.py -- run every `geotty ...` line the documentation prints.

A command line in a manual is the first thing anybody copies.  One that no
longer works is worse than no example at all: it does not merely fail to help,
it costs the reader the time to work out whether they mistyped it.

So run them.  They come from the two places a reader arrives at: `geotty --help
all`, which is the same text the panels show, and README.md, which is the
front door.  Both are read as output rather than as a list kept beside them.

    python tools/examplecheck.py
    python tools/examplecheck.py --geotty build-gcc/geotty.exe

Three kinds of line need different treatment.  Notation is skipped and
counted: `...` stands for "and the rest", `<CR>` for a keystroke, `[options]`
for the shape of a command line.  A deliberate failure -- the documentation
uses a couple to show what a refusal looks like -- has to fail, and is
recognized by the invalid name in it.  And an example with no `--print` or
`--render` is asking for a session, which cannot be had here: rather than skip
it, it is run and required to get as far as complaining that there is no
terminal, which is what says every option in it parsed and every file opened.
"""
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

geotty = os.path.normpath("build/geotty.exe")
argv = sys.argv[1:]
if argv[:1] == ["--geotty"]:
    geotty = os.path.normpath(argv[1])

if not os.path.exists(geotty):
    sys.exit("%s not built -- run .\\build.ps1 first" % geotty)

# The examples name files that do not exist here.  What they demonstrate is
# the options, not the container, so any real raster stands in.
DATA = {
    "survey.gty": "data/survey.gty",
    "survey.tif": "data/survey.gty",
    "rtp.tif":    "data/survey.gty",
    "2019.tif":   "data/survey.gty",
    "2024.tif":   "data/small.gty",
    # A ternary example needs three, and three that are not the same file:
    # opening one raster three times would run the command without exercising
    # the thing the example is about.
    "k.gty":      "data/survey.gty",
    "th.gty":     "data/small.gty",
    "u.gty":      "data/xy.gty",
    "k.tif":      "data/survey.gty",
    "th.tif":     "data/small.gty",
    "u.tif":      "data/xy.gty",
    # The ternary topic's "one file, three times" example.  A one-band
    # stand-in runs the command line it shows -- opening one raster three
    # times -- and cannot show the part that follows in prose, which is
    # each copy being turned to its own band.  Said here rather than left
    # to look covered: what this proves is that three of one file open,
    # not that three bands compose.
    "ternary.tif": "data/survey.gty",
    # :h imagery.  Three band files stand in as the ternary three do, and
    # for the same reason.  photo.tif is the one example here that needs a
    # particular kind of file -- three bands in one -- and no stand-in made
    # by mkdata has more than one, so it is written below, by this tool.
    "red.tif":    "data/survey.gty",
    "green.tif":  "data/small.gty",
    "blue.tif":   "data/xy.gty",
    "nir.tif":    "data/survey.gty",
    "photo.tif":  "data/photo3.tif",
    # Vector examples stand in for a real vector file, not for a raster: a
    # shapefile substituted by a grid would run the command line and prove
    # nothing about the reader the example is there to demonstrate.
    "flight.shp": "data/flight.shp",
    "survey.csv": "data/survey.csv",
    # One example to a format, from :h words.  These are written below, each
    # in its own format, so the example goes through its own reader.
    "wells.geojson": "data/ex/wells.geojson",
    "places.kml": "data/ex/places.kml",
    "track.gpx":  "data/ex/track.gpx",
    "dem.asc":    "data/ex/dem.asc",
    "surfer.grd": "data/ex/surfer.grd",
    "scene.hdr":  "data/ex/scene.hdr",
    "dem.flt":    "data/ex/dem.flt",
    "N37W122.hgt": "data/ex/N37W122.hgt",
    "lines.dfn":  "data/ex/lines.dfn",
    "survey.gpkg": "data/ex/survey.gpkg",
    "survey.gpkg:stations": "data/ex/survey.gpkg:stations",
    "cloud.las":  "data/ex/cloud.las",
    "survey.ers": "data/ex/survey.ers",
    # And these are not: writing a NetCDF, an HDF5 or a Geosoft file here
    # would be a second implementation of each.  What runs is the command
    # line, on a grid; the readers have the suite and docs/FORMATS.md.
    "sst.nc":     "data/survey.gty",
    "scene.h5":   "data/survey.gty",
    "survey.gdb": "data/survey.gty",
    "survey.grd": "data/survey.gty",
}
def write_formats(d):
    """A small file of each format an example names."""
    os.makedirs(d, exist_ok=True)

    def text(name, s):
        with io.open(os.path.join(d, name), "w", encoding="utf-8",
                     newline="\n") as f:
            f.write(s)

    def raw(name, b):
        with open(os.path.join(d, name), "wb") as f:
            f.write(b)

    at = [(-122.0 + i * 0.013, 37.0 + (i * 7 % 10) * 0.011, 100 + i * i)
          for i in range(20)]
    text("wells.geojson", '{"type":"FeatureCollection","features":[' + ",".join(
        '{"type":"Feature","properties":{"depth":%d},"geometry":'
        '{"type":"Point","coordinates":[%.4f,%.4f]}}' % (z, x, y)
        for x, y, z in at) + "]}")
    text("places.kml", '<?xml version="1.0"?><kml '
         'xmlns="http://www.opengis.net/kml/2.2"><Document>' + "".join(
             "<Placemark><Point><coordinates>%.4f,%.4f,%d</coordinates>"
             "</Point></Placemark>" % p for p in at) + "</Document></kml>")
    text("track.gpx", '<?xml version="1.0"?><gpx version="1.1"><trk><trkseg>' +
         "".join('<trkpt lon="%.4f" lat="%.4f"><ele>%d</ele><speed>%.1f</speed>'
                 "</trkpt>" % (p + (p[2] / 9,)) for p in at) + "</trkseg></trk></gpx>")
    cells = [[r * 10 + c for c in range(12)] for r in range(8)]
    rows = "\n".join(" ".join(map(str, r)) for r in cells) + "\n"
    head = ("ncols 12\nnrows 8\nxllcorner 500000\nyllcorner 7000000\n"
            "cellsize 50\nNODATA_value -9999\n")
    text("dem.asc", head + rows)
    text("dem.hdr", head + "byteorder LSBFIRST\n")
    flat = [float(v) for r in cells for v in r]
    raw("dem.flt", struct.pack("<96f", *flat))
    text("surfer.grd", "DSAA\n12 8\n0 11\n0 7\n0 81\n" + rows)
    text("scene.hdr", "ENVI\nsamples = 12\nlines = 8\nbands = 40\n"
         "header offset = 0\ndata type = 4\ninterleave = bsq\n"
         "byte order = 0\n")
    raw("scene.img", struct.pack("<96f", *flat) * 40)
    raw("N37W122.hgt", struct.pack(">1201h", *range(1201)) * 1201)
    text("survey.ers", 'DatasetHeader Begin\n\tVersion = "6.0"\n'
         "\tDataSetType = ERStorage\n\tDataType = Raster\n"
         "\tByteOrder = LSBFirst\n\tRasterInfo Begin\n"
         "\t\tCellType = IEEE4ByteReal\n\t\tNrOfLines = 8\n"
         "\t\tNrOfCellsPerLine = 12\n\t\tNrOfBands = 2\n" + "".join(
             '\t\tBandId Begin\n\t\t\tValue = "%s"\n\t\tBandId End\n' % n
             for n in ("Potassium", "Thorium")) +
         "\tRasterInfo End\nDatasetHeader End\n")
    raw("survey", struct.pack("<96f", *flat) * 2)
    text("lines.dfn", "DEFN   ST=RECD,RT=COMM;RT:A4;COMMENTS:A76\n"
         "DEFN 1 ST=RECD,RT=;LINE:I6\nDEFN 2 ST=RECD,RT=;EASTING:F10.1\n"
         "DEFN 3 ST=RECD,RT=;NORTHING:F11.1\n"
         "DEFN 4 ST=RECD,RT=;K:F8.3\nDEFN 5 ST=RECD,RT=;TH:F8.3;END DEFN\n")
    text("lines.dat", "".join("%6d%10.1f%11.1f%8.3f%8.3f\n" %
                              (k + 1, 500000 + i * 10, 7000000 + k * 200, i / 7,
                               9 - i / 7)
                              for k in range(3) for i in range(30)))
    # LAS 1.2, point format 0.
    pts = b"".join(struct.pack("<3iHBBbBH", i * 10, i * 7 % 50, i, i, 9, 2, 0,
                               0, 1) for i in range(20))
    raw("cloud.las", b"LASF" + struct.pack("<HH16xBB", 0, 0, 1, 2) +
        bytes(64) + struct.pack("<HHHIIBHI5I", 1, 2026, 227, 227, 0, 0, 20, 20,
                                20, 0, 0, 0, 0) +
        struct.pack("<12d", .01, .01, .01, 0, 0, 0, 1.9, 0, .49, 0, .19, 0) +
        pts)
    import sqlite3
    db = os.path.join(d, "survey.gpkg")
    if os.path.exists(db):
        os.remove(db)
    q = sqlite3.connect(db)
    q.executescript("""
        PRAGMA application_id = 1196444487;
        CREATE TABLE gpkg_spatial_ref_sys (srs_name TEXT, srs_id INTEGER
          PRIMARY KEY, organization TEXT, organization_coordsys_id INTEGER,
          definition TEXT, description TEXT);
        INSERT INTO gpkg_spatial_ref_sys VALUES
          ('WGS 84', 4326, 'EPSG', 4326, '', '');
        CREATE TABLE gpkg_contents (table_name TEXT PRIMARY KEY, data_type TEXT,
          identifier TEXT, description TEXT, last_change TEXT, min_x DOUBLE,
          min_y DOUBLE, max_x DOUBLE, max_y DOUBLE, srs_id INTEGER);
        CREATE TABLE gpkg_geometry_columns (table_name TEXT, column_name TEXT,
          geometry_type_name TEXT, srs_id INTEGER, z TINYINT, m TINYINT);
        """)
    for name in ("flight", "stations"):
        q.execute("CREATE TABLE %s (fid INTEGER PRIMARY KEY, geom POINT, "
                  "mag DOUBLE)" % name)
        q.execute("INSERT INTO gpkg_contents VALUES (?, 'features', ?, '', '',"
                  " -122, 37, -121, 38, 4326)", (name, name))
        q.execute("INSERT INTO gpkg_geometry_columns VALUES (?, 'geom', "
                  "'POINT', 4326, 0, 0)", (name,))
        for x, y, z in at:
            q.execute("INSERT INTO %s (geom, mag) VALUES (?, ?)" % name,
                      (b"GP\x00\x01" + struct.pack("<iBIdd", 4326, 1, 1, x, y),
                       z))
    q.commit()
    q.close()


def write_photo(path, w=64, h=48):
    """A three-band byte TIFF: uncompressed, one strip, a gradient."""
    px = bytearray()
    for y in range(h):
        for x in range(w):
            px += bytes((x * 255 // (w - 1), y * 255 // (h - 1), 90))
    tags = [(256, 4, 1, w), (257, 4, 1, h), (258, 3, 3, None),
            (259, 3, 1, 1), (262, 3, 1, 2), (273, 4, 1, None),
            (277, 3, 1, 3), (278, 4, 1, h), (279, 4, 1, len(px)),
            (284, 3, 1, 1)]
    bits_at = 8 + 2 + 12 * len(tags) + 4
    strip_at = bits_at + 6
    out = bytearray(b"II*\x00" + struct.pack("<I", 8))
    out += struct.pack("<H", len(tags))
    for tag, typ, count, value in tags:
        if tag == 258:
            value = bits_at
        if tag == 273:
            value = strip_at
        out += struct.pack("<HHII", tag, typ, count, value)
    out += struct.pack("<I", 0) + struct.pack("<HHH", 8, 8, 8) + px
    with open(path, "wb") as f:
        f.write(out)


for want in ("data/survey.gty", "data/small.gty", "data/xy.gty",
             "data/flight.shp", "data/survey.csv"):
    if not os.path.exists(want):
        sys.exit("%s not found -- run tools\\mkdata.ps1 first" % want)
# After the check, not before it: in a fresh clone there is no data\ to write
# into, and the traceback hid the sentence above that says what to run.
write_photo("data/photo3.tif")
write_formats("data/ex")

manual = subprocess.run([geotty, "--help", "all"], capture_output=True, text=True)
if manual.returncode != 0:
    sys.exit("geotty --help all exited %d" % manual.returncode)

sources = [("the manual", manual.stdout.splitlines())]
for page in ("README.md", "docs/GUIDE.md"):
    with io.open(page, encoding="utf-8") as f:
        # A shell prompt is how README spells a command; strip it.
        # The indent is kept: it is what tells an example from a sentence
        # that begins with the program's name.  See check().
        # It was not kept.  The replacement here was meant to be the first
        # group and was a single byte 0x01: some shell ate the backslash
        # on the way into this file, and what was left is invisible in
        # every editor and every diff.  So the prompt and its indent were
        # replaced by a control character, the line began at column 0,
        # and every README example written `$ geotty ...` was passed over as
        # prose -- five of them, each with its answer printed underneath,
        # that this tool had never run.  Spelled with a named group now, so
        # there is no digit for a shell to turn into a byte.
        sources.append((page, [re.sub(r"^(?P<indent>\s*)\$ ",
                                      lambda m: m.group("indent"), ln)
                               for ln in f.read().splitlines()]))


def without_settings(args):
    """The same command line with its --cmd and --keys removed.

    An example that sets something up and draws it should not draw what it
    would have drawn anyway.  If it does, either the example is wrong about
    what it demonstrates or the feature it demonstrates does nothing -- and
    the second has happened twice: `:contour auto` set the interval and left
    the lines off, answering with a number, and `:grid labels` reported
    itself on with no grid to label.  Both looked like working commands from
    every angle except the picture.
    """
    out, skip = [], False
    for a in args:
        if skip:
            skip = False
            continue
        if a in ("--cmd", "--keys"):
            skip = True
            continue
        out.append(a)
    return out


def check(lines, tmp, seen):
    """Runs the examples in `lines`.  Returns (ran, skipped, failed)."""
    ran = skipped = bad = compared = answered = 0

    # An example is indented; a sentence is not.
    #
    # This used to be "a line that starts with geotty", which was safe for as
    # long as no sentence did, and then three sentences in the manual did
    # -- "geotty shows one 2D scientific raster at a time", "geotty is a viewer",
    # and the banner "geotty -- a terminal raster viewer" -- so this tool tried
    # to run them and reported "cannot open shows: no such file" as a broken
    # example.
    #
    # Measured rather than assumed: in `geotty --help all` every example sits at
    # column 6 and every line of prose at column 2, and in README every
    # example sits at column 4 and no prose is indented at all.  Four is the
    # cut, and the eight lines it now skips are the shell banner and its
    # `geotty --help TOPIC` notation, none of which is an example.
    #
    # This is the trade readmecheck.py refuses to make in the other
    # direction, and it comes out the other way here for a reason worth
    # writing down: there the rule that would have caught one defect
    # reported six correct lines as wrong, and here the rule keeps every
    # example it had and drops only prose.
    INDENT = 4

    # A pipeline is an example too, and geotty's half of it is run.
    #
    # `ogr2ogr ... | geotty --print info -` and `cs2cs $(geotty --print crs f) ...`
    # are what the shell topic is made of, and under the rule above -- a
    # line that starts with geotty -- the first was never looked at and the
    # second was handed `|` and `cs2cs` as datasets.  So a line is taken
    # apart the way a shell would: every $(geotty ...) is a command, and so is
    # every stage of the pipe that begins with geotty.
    #
    # Only geotty's half.  The other programs are GDAL's and PROJ's, which are
    # companions this project does not require, and a check that needed
    # them installed would be skipped on exactly the machines where nobody
    # has looked.  A stage that reads `-` is fed a stand-in of the kind its
    # upstream writes, so the option parsing, the reader and the answer are
    # all exercised; what the far side of the bar does with the answer is
    # the far side's business.  tools\exitcheck.ps1 holds the shapes.
    def stages(s):
        """(command, stdin stand-in or None, piped) for each geotty in a line."""
        out = []
        subs = re.findall(r"\$\((geotty [^)]*)\)", s)
        flat = re.sub(r"\$\([^)]*\)", "SUBST", s)
        toks = re.findall(r'"[^"]*"|\S+', flat)
        if "|" not in toks and not subs:
            return [(s, None, False)] if (s.startswith("geotty ") or s == "geotty") \
                else []
        for c in subs:
            out.append((c, None, True))
        segs, cur = [], []
        for t in toks:
            if t == "|":
                segs.append(cur)
                cur = []
            else:
                cur.append(t)
        segs.append(cur)
        for k, seg in enumerate(segs):
            if not seg or seg[0] != "geotty":
                continue
            feed = None
            if "-" in seg and k > 0:
                up = " ".join(segs[k - 1])
                feed = "data/small.gty" if "gdal_translate" in up \
                    else "data/survey.csv"
            out.append((" ".join(seg), feed, True))
        return out

    work = []
    for idx, line in enumerate(lines):
        if len(line) - len(line.lstrip()) < INDENT:
            continue
        # Both sources set a trailing comment two or more spaces away.
        s = re.split(r"\s{2,}", line.strip())[0].strip()
        for cmd, feed, piped in stages(s):
            work.append((idx, line, cmd, feed, piped))

    for idx, line, s, feed, piped in work:
        if "..." in s or "<CR>" in s or "[options]" in s:
            skipped += 1
            continue
        # What the text prints under the line, if anything.  Read before
        # anything else because three things want it: whether this example
        # has been run already, whether what the program prints is what is
        # printed here, and whether it is a demonstration that the picture
        # came out missing something.
        ind = len(line) - len(line.lstrip())
        want = []
        # Nothing is read under a pipeline: what is printed there is the
        # last program's answer, and the last program is usually not geotty.
        for nxt in ([] if piped else lines[idx + 1:]):
            if not nxt.strip():                             break
            if len(nxt) - len(nxt.lstrip()) != ind:         break
            if nxt.strip().startswith("geotty "):               break
            want.append(nxt.strip())
        wants_less = "has no " in " ".join(want)

        # The same example with the same answer appears in both, and is run
        # once.  With a different answer it is a different claim.
        #
        # This was keyed on the command line alone, and the manual is read
        # first -- so the README's copy of `geotty --print value ...` was
        # skipped as already seen, and the 47.4344 printed under it went on
        # saying 47.4344 for as long as the manual said 47.5837326 and the
        # program agreed with the manual.  A README answer was compared
        # with nothing, by the tool whose summary line says every answer is
        # the documented one.
        key = (s, " ".join(want))
        if key in seen:
            continue
        seen.add(key)

        # A shell-ish split that keeps a quoted argument whole.
        args = [a.strip('"') for a in re.findall(r'"[^"]*"|\S+', s)][1:]
        args = [DATA.get(a, a) for a in args]
        # Anything written goes where it can be thrown away.
        args = [os.path.join(tmp, a) if a.endswith(".png") else a
                for a in args]

        needs_terminal = not any(
            a in ("--print", "--render", "--help", "--version") for a in args)
        # A typo behind --keys is not a failure -- the complaint goes to the
        # message ring, which is the behavior such an example demonstrates.
        # The old rule expected any line with `nosuch` in it to exit nonzero,
        # and the --keys example only satisfied it by accident: unquoted, its
        # `nosuch` was read as a dataset that could not be opened.
        want_fail = any("nosuch" in a and (k == 0 or args[k - 1] != "--keys")
                        for k, a in enumerate(args))

        shown = " ".join(('"%s"' % a) if " " in a else a for a in args)
        if feed:
            with io.open(feed, "rb") as fin:
                r = subprocess.run([geotty] + args, capture_output=True,
                                   text=True, stdin=fin)
            shown += "   < " + feed
        else:
            r = subprocess.run([geotty] + args, capture_output=True, text=True)
        said = (r.stderr or r.stdout).strip()
        ran += 1

        if want_fail:
            # Refused before anything else, including before wanting a
            # terminal, so this case has to be asked about first.
            ok = r.returncode != 0
            note = "  (refused, as the text says it is)"
        elif needs_terminal:
            # The diagnosis and the remedy, rather than one phrase of the
            # diagnosis.  This matched "is not a terminal" until the message
            # learned to say which stream it meant and what that stream is
            # instead -- "standard output is a file rather than a terminal"
            # -- and eight examples went red for an improvement.  What has to
            # hold is that the run stopped for want of a terminal and said
            # what to do about it, so that is what is asked.
            ok = (r.returncode != 0 and "terminal" in said
                  and "--render" in said and "--print" in said)
            note = "  (wanted a terminal, as far as it gets here)"
        else:
            ok = r.returncode == 0
            note = ""

        # An example that draws and configures must differ from the same
        # example that only draws.  Only examples that render: there is
        # nothing to compare for one that asks a question or wants a
        # terminal.
        # An example whose answer says the picture came out missing
        # something is the one case where changing nothing is the point:
        # "geotty: fig.png has no contours" is what it is there to show, and
        # the same line without its --cmd draws the same picture because
        # the --cmd drew nothing.  Exempt by what the manual says the
        # answer is, not by the arguments, so the exemption cannot quietly
        # cover an example that meant to draw and does not -- and the
        # answer comparison below still holds this one to its message.
        if ok and "--render" in args and not wants_less:
            bare = without_settings(args)
            if len(bare) != len(args):
                compared += 1
                png = args[args.index("--render") + 1]
                try:
                    with io.open(png, "rb") as f:
                        after = f.read()
                except OSError:
                    after = None
                b_png = os.path.join(tmp, "bare.png")
                bare[bare.index("--render") + 1] = b_png
                subprocess.run([geotty] + bare, capture_output=True, text=True)
                try:
                    with io.open(b_png, "rb") as f:
                        before = f.read()
                except OSError:
                    before = None
                if after is not None and before is not None and after == before:
                    ok = False
                    said = ("what it sets up changes nothing: the same line "
                            "without its --cmd/--keys draws the same picture")

        # The answer the manual prints under the line is the answer the
        # program prints.
        #
        # Nothing ever compared them, and three had gone stale: `--print
        # value` was documented as 47.4344 where the program said 47.5837,
        # and the worked `--print status` quoted a region's min, mean and
        # max that no longer matched any of the three.  This is the agent
        # topic -- the text somebody writes a parser against -- so a number
        # in it that the program does not produce is worse than no number.
        #
        # An answer containing "..." is an elision rather than a
        # transcript, which is the same rule the command lines above use.
        # Whitespace is normalized on both sides: the manual wraps a long
        # answer to fit eighty columns and the program does not wrap at
        # all, and where the line breaks is not what is being checked.
        if ok and ("--print" in args or wants_less):
            # An answer that trails off in "..." is held to everything
            # before the dots.  It used to be exempt whole, as an elision
            # rather than a transcript -- and what an exemption like that
            # covers is exactly the long answers, which are the ones with
            # the most numbers in them to go stale.
            joined = " ".join(want)
            elided = joined.endswith("...") and joined.count("...") == 1
            if want and (elided or "..." not in joined):
                answered += 1
                # An answer about what is missing from a picture is a
                # complaint and goes to standard error; every other answer
                # here is a reply and goes to standard output.
                got = " ".join((r.stderr if wants_less else r.stdout).split())
                exp = " ".join(" ".join(want).split())
                # A file name written here is a temporary directory and in
                # the manual is fig.png, so neither side keeps it.  The
                # sentence around it is what is being checked.
                if "--render" in args:
                    got = " ".join(w for w in got.split()
                                   if not w.endswith(".png"))
                    exp = " ".join(w for w in exp.split()
                                   if not w.endswith(".png"))
                if elided:
                    exp = exp[:-3].rstrip()
                    got = got[:len(exp)]
                if got != exp:
                    ok = False
                    said = ("the manual says %r and it prints %r"
                            % (exp[:70], got[:70]))

        if ok:
            print("  ok    geotty %s%s" % (shown, note))
        else:
            bad += 1
            print("  FAIL  geotty %s" % shown)
            print("        exit %d: %s" % (r.returncode, said[:160]))
    return ran, skipped, bad, compared, answered


def command_examples():
    """The per-command examples out of help.c's CMDS table.

    Every command documents one `:example`, and until this ran them nobody
    did: the `:syntax` entry carried `:mo magnetic` -- its example from
    before the command was renamed -- which resolves to `:mode` and is
    refused.  The geotty-line runner above never sees them, because they are
    commands rather than command lines.

    Read out of the C rather than out of `geotty --help commands`, because in
    that output an example line and a command line are the same shape and
    a parse that guesses which is which would go quietly blind.  The slice
    is the same one check.ps1 uses for the dispatch comparison.
    """
    with io.open(os.path.join("src", "app", "help.c"), encoding="utf-8") as f:
        text = f.read()
    start = text.index("static const gty_cmd_doc CMDS[] = {")
    table = text[start:text.index("\n};", start)]
    table = re.sub(r"/\*.*?\*/", "", table, flags=re.S)
    out = []
    for entry in re.findall(r"\{(.*?)\}\s*,", table, flags=re.S):
        lits = [l.encode().decode("unicode_escape")
                for l in re.findall(r'"((?:[^"\\]|\\.)*)"', entry)]
        if len(lits) >= 2:
            out.append((lits[0], lits[-1]))
    return out


# What an example may assume.  A command that needs two datasets, a mark, or
# something to undo is not wrong for saying so; each example passes if any
# one of these arrangements accepts it.  The order is weakest first, so the
# report names the least machinery the example actually needs.
#
# The change behind :undo is made with --keys, not --cmd, and that is a
# fact about geotty and not about this harness: a --cmd is setup, run outside
# the event loop, and takes no undo step -- only what is done by key events
# can be undone.  Discovered here, when a --cmd preamble left :undo with
# nothing to undo in every context.
def command_contexts():
    survey = os.path.abspath("data/survey.gty")
    return [
        ("one dataset",     [survey], []),
        ("three datasets",  [survey, os.path.abspath("data/small.gty"),
                             os.path.abspath("data/xy.gty")], []),
        ("a mark set",      [survey], ["--cmd", "mark a"]),
        ("a change made",   [survey], ["--keys", ":cmap magma\\r"]),
        ("a change undone", [survey],
                            ["--keys", ":cmap magma\\r", "--keys", "u"]),
        ("two bands",       [os.path.abspath("data/flight.shp")], []),
        ("two buffers",     [survey],
                            ["--cmd", "e " + os.path.abspath("data/small.gty")]),
    ]


def check_commands(tmp):
    """Runs each :example.  Returns (ran, failed)."""
    ran = bad = 0
    contexts = command_contexts()

    # `:open`'s example names a file; give it one.  The reader dispatches on
    # content, so an .gty behind a .tif name still demonstrates the command.
    shutil.copyfile(os.path.abspath("data/survey.gty"),
                    os.path.join(tmp, "survey2.tif"))

    for name, example in command_examples():
        if not example.startswith(":"):
            print("  FAIL  %-12s example %r is not a :command"
                  % (name, example))
            bad += 1
            continue
        ran += 1
        passed = None
        last = ""
        for where, files, pre in contexts:
            args = [geotty] + pre
            args += ["--cmd", example[1:], "--print", "status"] + files
            r = subprocess.run(args, capture_output=True, text=True, cwd=tmp)
            last = (r.stderr or r.stdout).strip()
            if r.returncode == 0:
                passed = where
                break
        if passed:
            note = "" if passed == "one dataset" else "  (%s)" % passed
            print("  ok    %-12s %s%s" % (name, example, note))
        else:
            bad += 1
            print("  FAIL  %-12s %s" % (name, example))
            print("        %s" % last[:160])
    return ran, bad


tmp = tempfile.mkdtemp(prefix="rvexample")
total = skipped = bad = compared = answered = 0
seen = set()

# The session examples need sessions, and they are made the way a user
# makes one -- by geotty writing them -- so they exercise the loader against
# the writer rather than against fixtures that could drift.  Two extra for
# the buffers topic's `geotty a.geotty b.geotty`.
for _name, _from in (("day2.geotty", "data/survey.gty"),
                     ("a.geotty", "data/survey.gty"),
                     ("b.geotty", "data/small.gty")):
    _sess = os.path.join(tmp, _name)
    subprocess.run([geotty, "--cmd", "wq " + _sess, "--print", "status",
                    os.path.abspath(_from)],
                   capture_output=True, text=True)
    DATA[_name] = _sess

try:
    for where, lines in sources:
        print("  -- %s" % where)
        a, b, c, d, e = check(lines, tmp, seen)
        # Nothing found is not everything passing.  The examples are pulled
        # out of `geotty --help all` and out of markdown by pattern, and either
        # pattern could stop matching -- at which point this printed "ok --
        # all 0 examples in the manual and README run" and exited 0.  Both
        # sources certainly contain examples, so zero from one of them is
        # this tool having gone blind rather than the project having lost
        # its documentation.
        if a + b == 0:
            sys.exit("found no examples at all in %s -- the extraction is "
                     "broken, not the examples" % where)
        total += a
        skipped += b
        bad += c
        compared += d
        answered += e
    print("  -- the command table")
    a, c = check_commands(tmp)
    if a == 0:
        sys.exit("found no :examples in the command table -- the extraction "
                 "is broken, not the examples")
    total += a
    bad += c
finally:
    shutil.rmtree(tmp, ignore_errors=True)

print("")
if bad:
    sys.exit("%d of %d examples do not work (%d skipped as notation)"
             % (bad, total, skipped))
# The comparison count is printed rather than kept quiet, because a check
# that silently ran zero times passes exactly like one that ran and found
# nothing.  If this ever reads 0, the extraction has stopped finding examples
# that both configure something and draw it, not the features stopped
# working.
if compared == 0:
    sys.exit("no example both configures and draws, so nothing was compared "
             "-- the extraction is broken, not the examples")
if answered == 0:
    sys.exit("no example prints an answer the manual also prints, so no "
             "answer was checked -- the extraction is broken, not the manual")
print("ok -- all %d examples in the manual, README and command table run "
      "(%d skipped); the %d that set something up all changed the picture, "
      "and the %d that print an answer all print the documented one"
      % (total, skipped, compared, answered))
