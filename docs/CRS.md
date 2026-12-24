# Coordinate systems

A reference for somebody who has opened a survey and does not recognize the
numbers in the status line.

geotty is a viewer. It reads a coordinate system in order to tell you
where the cursor is; it never reprojects, never shifts a datum and never
writes a spatial file. So this document has two jobs: to say exactly what
the program computes, and to say enough about the systems themselves that a
reader can decide whether the answer is the one they wanted. Where the
answer is "use another tool", the tool is named.

The short version is in the manual — `geotty --help crs` and
`geotty --help projections`. This is the long version: the history, the
conventions, the traps, and the arithmetic.

## Contents

1. [What the program does with a coordinate system](#1-what-the-program-does-with-a-coordinate-system)
2. [The words, and what they actually mean](#2-the-words-and-what-they-actually-mean)
3. [Finding out what you are looking at](#3-finding-out-what-you-are-looking-at)
4. [Datums, and the size of the disagreement](#4-datums-and-the-size-of-the-disagreement)
5. [The projection methods](#5-the-projection-methods)
6. [Grid families, by where the survey was flown](#6-grid-families-by-where-the-survey-was-flown)
7. [Units, axis order and axis direction](#7-units-axis-order-and-axis-direction)
8. [Reading a PROJ string and a WKT](#8-reading-a-proj-string-and-a-wkt)
9. [Recipes](#9-recipes)
10. [What cannot be placed, and why](#10-what-cannot-be-placed-and-why)
11. [References](#11-references)

---

## 1. What the program does with a coordinate system

Exactly three things.

**It names the system.** `:crs` and `:info` print what the file says it is
in, and the name of the projection if the system is one that can be
computed:

    :crs
    EPSG:32607 -- UTM 7N

**It converts a screen position to degrees.** `:crs latlon` switches the
readout; `p` toggles it. The raster is not touched — only the number in the
status line changes.

**It converts degrees back.** `:goto 63.9S 143.4W` centers on a position
given in degrees, in any of the spellings the readout produces.

That is the whole of it. In particular:

- The raster **stays in the grid it was written in**. Nothing is resampled,
  rotated or warped to make two datasets line up. When two datasets are
  compared — `:diff`, `:swipe`, `:layers`, `:ternary` — each is sampled
  through its own geotransform at the same place on the ground, which is a
  different and much cheaper thing than reprojecting either of them.
- **No datum shift is applied.** A position is computed on the ellipsoid the
  file names and reported there. Section 4 says how large that is.
- A system that is recognized but not computable **says so** rather than
  producing a number. A wrong coordinate looks exactly like a right one, and
  that is the whole argument for refusing.

The mathematics is Snyder, *Map Projections — A Working Manual* (USGS
Professional Paper 1395), with the EPSG *Guidance Note 7-2* formulation
where Snyder gives no ellipsoidal form. Every method is checked against
PROJ at points spread across its useful area; agreement is a few
millimeters inside a zone, which is orders of magnitude below the cell size
of any survey this will open.

## 2. The words, and what they actually mean

Four things get called "the projection" in conversation and they are not the
same thing. Getting them apart is most of what it takes to read an error
message.

**Ellipsoid.** A shape: two numbers, a semi-major axis `a` and a flattening
`f`. Clarke 1866, Bessel 1841, Krassowsky 1940, GRS 1980, WGS 84. ESRI's WKT
calls it a **spheroid** and means the same thing. Choosing a different
ellipsoid moves a computed latitude by hundreds of meters, which is why the
program carries the file's own rather than assuming WGS 84.

**Datum.** An ellipsoid *plus* how it is pinned to the Earth — an origin
point, an orientation, and in modern practice a realization epoch. NAD27 and
NAD83 both describe North America; they use different ellipsoids and are
pinned differently, so the same ground has two sets of coordinates. Moving
between them is a *datum transformation*, and it is the thing this program
deliberately does not do.

**Projection (or map projection, or method).** The formula that turns
latitude and longitude into a plane: transverse Mercator, Lambert conformal
conic, Albers. A method with its parameters filled in — central meridian,
scale factor, false easting — is a *projected coordinate reference system*.

**CRS.** The whole of it: a datum, a method, its parameters, the units, and
the axis order and direction. "EPSG:32607" names one. "UTM zone 7" does
not — it says nothing about the datum, and a UTM zone 7 on NAD27 and one on
WGS 84 put the same ground over two hundred meters apart in Alaska.

Two more that matter when reading survey metadata:

**Grid.** In geophysics this word is overloaded. A *coordinate grid* is a
CRS. A *grid* is also the gridded product itself — a `.grd`, a `.ers`, a
raster of interpolated readings. And a *grid file* in PROJ's sense is a
lookup table of datum corrections (`NTv2`, `NADCON`). Context is the only
thing that separates them, including in this document.

**Zone.** A slice of longitude with its own central meridian, so that a
conformal projection can hold distortion small over a large country by using
many of them. UTM has 60 zones of 6°; Gauss-Krüger has 6° and 3° belts; the
South African Lo system has 2° belts. A survey that crosses a zone boundary
was gridded in one of them and the other half is stretched — worth knowing
before concluding that an anomaly is real.

## 3. Finding out what you are looking at

Start with the file, because metadata lies less often than memory does.

    geotty --print info survey.tif

prints the size, the storage layout, the nodata value, the coordinate
system, the origin, the cell size, and the extent **in both the file's own
units and in degrees**. The second of those is the fastest sanity check
there is: if the degrees are not where the survey was flown, the CRS on the
file is wrong, whatever it says.

Inside the viewer:

    :i              the same panel
    :crs            what the file says it is in
    :crs latlon     read positions in degrees
    :crs file       read them in the file's own units

For anything the program cannot place, the other tools are more articulate:

    gdalsrsinfo -o wkt2 survey.tif        the system, spelled out
    gdalsrsinfo -o proj4 survey.tif       the same as a PROJ string
    gdalsrsinfo -o epsg survey.tif        the code, if it can find one
    listgeo survey.tif                    raw GeoTIFF keys, nothing inferred
    gdalinfo survey.tif                   everything at once
    ogrinfo -al -so flight.shp            the same for vector data
    projinfo EPSG:32607                   what a code actually is
    projinfo -s EPSG:4267 -t EPSG:4326    the transformations available

`listgeo` is worth knowing about: it prints the GeoTIFF keys without GDAL's
interpretation on top, which is what to reach for when GDAL and the file
seem to disagree.

### When the file says nothing

A great deal of geophysical data carries no coordinate system at all —
delimited text, a bare `.grd`, an old `.xyz`. geotty says `no CRS`, draws the
data in its own coordinates, and refuses to show degrees:

    cannot show degrees: the file's CRS is not a system this knows

If you know what it should be, stamp a copy — the original is never
modified:

    gdal_translate -a_srs EPSG:28354 in.tif out.tif

`-a_srs` **assigns** and does not transform. It is the right tool when the
numbers are already in that system and only the label is missing, and the
wrong tool for everything else. `gdalwarp -t_srs` is the one that moves
data.

### Where the answer hides in geophysical formats

- **GeoTIFF** — GeoKeys, or a WKT citation string. `listgeo` shows both.
- **ER Mapper `.ers`** — a plain-text header with `Datum`, `Projection` and
  `CoordinateSpace` fields. `SUTM07` means UTM zone 7 south; `NUTM07`
  north. Readable in any editor, which is a virtue when nothing else works.
- **Geosoft `.grd`** — the coordinate system lives in the `.gi` file beside
  it, and often again in a `.xml`. The `.gi` is what geotty reads.
- **Geosoft `.gdb`** — the projection is carried in the database.
- **ESRI shapefile** — a `.prj` beside it, holding WKT. A shapefile with no
  `.prj` is extremely common and means exactly nothing about the data.
- **Delimited text** — nothing, ever. Column headers named `LONGITUDE` and
  `LATITUDE` are a strong hint and are treated as one; `X`/`Y`/`E`/`N` are
  not.

## 4. Datums, and the size of the disagreement

**geotty does not apply datum shifts.** A position is computed on the ellipsoid
the file names, and reported there. This is a deliberate refusal, not a gap:
doing it properly needs the shift parameters, the correction grids that
refine them, a policy for choosing among several published transformations
for the same pair, and a way of saying which one was used. That is what
PROJ is for.

What matters at the keyboard is the *magnitude*, because it decides whether
the difference is noise or a blunder. These are the ones a geophysicist
meets, with the direction of the offset where it is consistent:

| From | To | Where | Roughly |
|---|---|---|---|
| AGD66 / AGD84 | GDA94 | Australia | **200 m**, to the north-east |
| GDA94 | GDA2020 | Australia | **1.8 m**, to the north-east |
| NAD27 | NAD83 | conterminous US | **10–100 m** |
| NAD27 | NAD83 | Alaska | **over 200 m** |
| NAD27 | NAD83 | Hawaii | **over 400 m** |
| ED50 | WGS 84 | western Europe | ~**100 m** easting, ~**200 m** northing |
| ED50 | WGS 84 | eastern Europe | easting ~0, northing still ~200 m |
| Cape | Hartebeesthoek94 | South Africa | **20–90 m** westing, **292–300 m** southing |
| Pulkovo 1942 | WGS 84 | former USSR | typically **10–20 m** |
| OSGB36 | WGS 84 | Great Britain | up to ~**120 m** |

Two of these deserve a sentence each, because they are the ones that get
misread as data.

**GDA94 to GDA2020 is plate motion, not a survey error.** The Australian
plate moves about seven centimeters a year to the north-east. Over the
twenty-six years between the two realizations that accumulates to about 1.8
meters, and in 2017 the national coordinates were moved to match. A 2015
survey and a 2021 survey of the same ground, both correctly labeled, will
sit 1.8 m apart. At a 40 m cell that is invisible; on a ground-magnetics
grid at 2 m it is most of a line spacing.

**The Australian 200 m is large enough to look like a real feature.** Two
overlapping surveys, one on AGD66 and one on GDA94, differ by five cells on
a 40 m grid. Leveled together without a transformation, the join is a
step — and a step in a magnetic grid reads as a fault.

When the shift matters, transform coordinates with `cs2cs` and data with
`gdalwarp`; section 9 has both.

### Realizations, and why "WGS 84" is not one thing

WGS 84 has been realized several times (G730, G873, G1150, G1674, G1762,
G2139, G2296), each agreeing with the contemporary ITRF at the centimeter
to decimeter level. For viewing gridded geophysics the distinction is
irrelevant and is ignored here. For anything where it is not irrelevant,
this is the wrong program.

## 5. The projection methods

Everything below is computed. The PROJ name is what appears in a `+proj=`
string; the EPSG method name is what appears in WKT.

### Transverse Mercator — `+proj=tmerc`

The workhorse. A Mercator turned on its side so the line of true scale runs
north–south along a central meridian, conformal, with distortion growing
east and west of it — which is why it is used in narrow zones.

UTM is transverse Mercator with the parameters fixed: 6° zones, scale factor
0.9996 on the central meridian, false easting 500 000 m, false northing
0 in the north and 10 000 000 m in the south. Gauss–Krüger is the same
projection with different conventions (section 6). Nearly every national
grid in the world is one of these three.

Almost all airborne geophysics arrives in UTM or a national transverse
Mercator, because a survey block is usually narrower than a zone and the
projection is conformal — angles, and therefore the *shape* of an anomaly,
are preserved.

### Lambert conformal conic — `+proj=lcc`

One or two standard parallels. Conformal, so shapes hold, and the errors are
smallest along a band of latitude rather than a band of longitude — the
mirror image of transverse Mercator. Used for countries wider than they are
tall: France, the US State Plane zones that run east–west, most of Canada's
provincial systems, and the great majority of continental-scale compilations
of gravity and magnetic data.

A one-parallel form (`+lat_1` only, with a scale factor) and a two-parallel
form (`+lat_1`, `+lat_2`) exist; they are the same projection differently
parameterized, and both are read.

### Albers equal area — `+proj=aea`

Two standard parallels, equal area rather than conformal. Shapes are wrong
and areas are right, which is what a continental compilation wants when the
map will be used to compare how much of something is where. Statistics
Canada, the USGS and Geoscience Australia all publish national grids in
Albers.

### Mercator — `+proj=merc`

The original: conformal, cylindrical, true scale on the equator or on a
chosen parallel. Marine geophysics arrives in it, because a rhumb line — a
constant compass bearing — is a straight line on it, which is what a ship
follows.

### Web Mercator — `+proj=webmerc`, EPSG:3857

A special case, and it is worth being blunt about it. Web Mercator takes
WGS 84 *ellipsoidal* latitude and longitude and feeds them to the
*spherical* Mercator formulas, using the semi-major axis as the radius. The
result is not conformal and is not a recognized geodetic system. Against a
true ellipsoidal Mercator the northing is out by

    a . (e/2) . ln((1 - e sin f) / (1 + e sin f))

which is about 30 km at 45 degrees of latitude. That is not a rounding, and
it is why nothing is ever gridded in it.

It exists because it is cheap and tiles well. Google launched it in 2005;
EPSG did not assign it a code until 2008, and before that it circulated as
**EPSG:900913** — "google" in calculator digits — and briefly as the now
deprecated **EPSG:3785**. Treat both as aliases for 3857.

Use it for a basemap. Do not measure on it, and do not grid on it.

### Stereographic — `+proj=stere` and `+proj=sterea`

Azimuthal and conformal. Two distinct implementations, and files do
distinguish them:

- `+proj=stere` — the ordinary polar, oblique and equatorial stereographic.
  The polar form is the standard projection for Arctic and Antarctic
  compilations, and for aeromagnetic data north of about 80°, where UTM
  zones become too narrow to be useful.
- `+proj=sterea` — the *oblique stereographic alternative*, sometimes called
  the double stereographic or the Schreiber double projection. The
  Netherlands (RD, EPSG:28992), New Brunswick and Prince Edward Island use
  it. It is a genuinely different projection from `stere`, not a variant
  spelling, and using one for the other puts a survey tens of meters out.

### Lambert azimuthal equal area — `+proj=laea`

Equal area, azimuthal. ETRS89-LAEA (EPSG:3035) is the standard for
pan-European statistical and environmental rasters, and EASE-Grid 2.0 uses
its polar aspects for global cryosphere products.

### Cassini–Soldner — `+proj=cass`

The oldest method here that is still met in practice: transverse cylindrical
and *equidistant*, not conformal. It was the standard for cadastral and
early topographic survey across the British colonial world, and a
surprising amount of legacy ground geophysics in Malaysia, Trinidad and
parts of East Africa arrives on it. Distortion grows quickly away from the
central meridian, which is why it was always used in narrow belts.

### Equidistant cylindrical — `+proj=eqc`

Plate carrée when the standard parallel is the equator. Scale is true along
the meridians and along one parallel and wrong everywhere else. Not a
projection anybody chooses for survey data, and one that an enormous amount
of global data arrives in anyway, because it is what you get when a
latitude–longitude array is treated as an image.

### Sinusoidal — `+proj=sinu`

Equal area, pseudo-cylindrical. Encountered mostly because MODIS and other
global remote-sensing products are tiled in it.

### Cylindrical equal area — `+proj=cea`

Equal area, cylindrical. The global EASE-Grid uses it.

### Hotine oblique Mercator — `+proj=omerc`

Conformal, with the line of true scale running at an *angle*. This is what
you use when the ground of interest is long, narrow and diagonal, and a
north–south zone would waste most of its accuracy on empty ground.

Two places it matters enormously to geophysics: the **Alaska panhandle**,
where State Plane zone 1 (EPSG:26731 on NAD27, 26901 on NAD83) is an oblique
Mercator along the coast, and the **Malaysian peninsula** (Timbalai / RSO).
Michigan and Switzerland have their own oblique systems.

There are two variants and the difference is a constant offset, not a
rounding:

- **Variant A**, EPSG method 9812, `Hotine_Oblique_Mercator`. The grid
  origin is where the center line crosses the aposphere's equator. PROJ
  spells this `+no_uoff`.
- **Variant B**, EPSG method 9815, `Hotine_Oblique_Mercator_Azimuth_Center`.
  The grid origin is the projection center itself.

geotty carries the distinction rather than guessing it, because it is not
recoverable from the other parameters. A file that says variant A and is
read as variant B lands the survey a long way from where it belongs.

### Swiss oblique Mercator — `+proj=somerc`

The Swiss and Hungarian national grids (CH1903/LV03, CH1903+/LV95, EOV).
An oblique Mercator by way of a sphere, distinct enough in its formulation
to be its own method everywhere.

### Geographic — `+proj=longlat`

Not a projection: the coordinates are the angles themselves. Note that in
this case the "cell size" of a grid is in degrees, so a cell is not square
on the ground and gets narrower with latitude — a fact worth remembering
before reading a distance off a geographic grid, and the reason the shading
converts degrees to meters at the latitude of the view before taking a
gradient.

## 6. Grid families, by where the survey was flown

651 systems are known by code, whole zone families included. The point of
this section is not the list — `projinfo` has the list — but the
conventions and the traps, which is what a code alone will not tell you.

### Australia

`AGD66 / AMG zone 48–58` (EPSG:20248–20258), `AGD84 / AMG` (20348–20358),
`GDA94 / MGA zone 48–58` (28348–28358), `GDA2020 / MGA` (7845–7859).

AMG and MGA are both UTM. The trap is the 200 m AGD-to-GDA shift and the
1.8 m GDA94-to-GDA2020 shift, in that order of severity. A national
compilation assembled over decades contains all four.

### North America

`NAD27 / UTM` (26703–26722), `NAD83 / UTM` (26903–26923), the Canadian MTM
zones, the continental Albers and Lambert compilations (`NAD83 / Conus
Albers`, `NAD83 / Canada Atlas Lambert`, `NAD83 / Statistics Canada
Lambert`), and the State Plane Coordinate System.

State Plane is the trap-rich one. Each state has one or more zones; the
method is transverse Mercator for tall states, Lambert conformal conic for
wide ones, and oblique Mercator for the Alaska panhandle. The ten Alaska
zones are carried by code on both datums — the panhandle one, EPSG:26731 on
NAD27 and 26901 on NAD83, is the oblique Mercator in section 8. Any other
State Plane zone is read from the projection the file spells out rather than
from a code, which is how a GeoTIFF or a `.prj` carries it in practice.

NAD27 zones are **in US survey feet**; NAD83 zones exist in meters *and* in
feet, and both are in daily use. A State Plane grid read with the wrong foot
is out by two parts per million — under a meter over a survey block, and
enough to matter when merging.

### The former Soviet Union, and everywhere that copied it

`Pulkovo 1942 / Gauss-Krüger`, on the Krassowsky 1940 ellipsoid.

This is the single most common way to be wrong by exactly four million
meters. Gauss–Krüger 6° belts have **the zone number prefixed to the false
easting**: zone 4 has a false easting of 4 500 000 m, zone 11 has
11 500 000 m. EPSG publishes both forms of the same projection —

| code | central meridian | false easting |
|---|---|---|
| EPSG:28404 | 21°E | 4 500 000 m |
| EPSG:2494 | 21°E | 500 000 m |

— and they are otherwise identical. If a survey plots several million meters
east of where it should, this pair is why. Chinese Beijing 1954 and Xian
1980 grids follow the same convention, published both as `zone N` and as
`CM nnE`.

### Europe

`ED50 / UTM` (23028–23038), `ETRS89 / UTM` (25828–25838), `ETRS89-LAEA`
(3035) for pan-European rasters, and a national grid for nearly every
country: `OSGB36 / British National Grid` (27700), `RD New` (28992),
`RGF93 / Lambert-93` (2154), `DHDN / Gauss-Krüger` (31466–31469),
`CH1903 / LV03` (21781).

The British National Grid is transverse Mercator on Airy 1830 with a scale
factor of 0.999601 2717 and a false northing of −100 000 m. Its datum,
OSGB36, is not related to WGS 84 by any simple shift that holds across the
country; Ordnance Survey publishes a correction grid (OSTN15) for that, and
a seven-parameter approximation is good only to a few meters.

### Africa and the Middle East

`WGS 84 / UTM` and `Arc 1960 / UTM` for East Africa, `Adindan` for the
Nile, `Ain el Abd` for the Gulf, the `Egypt 1907` colored belts, the
`Merchich` Moroccan and Saharan grids, and the South African Lo belts.

The **Lo belts** deserve their own paragraph, because a Witwatersrand or
Bushveld survey arrives in one and nothing else in the world behaves like
them. They are Gauss conformal in 2° belts on the *odd* meridians — 17°E,
19°E, 21°E, 23°E, 25°E, 27°E, 29°E, 31°E — and the axes run **west and
south**. The coordinates are a westing and a southing, both increasing away
from the origin in the opposite direction to every other grid on this page,
and a southing in South Africa is a positive number several million meters
large. Both datums are carried, `Cape / Lo15` through `Cape / Lo33` and
`Hartebeesthoek94 / Lo15` through `Lo33`; `Hartebeesthoek94 / Lo29` is
EPSG:2053. geotty reads the axis direction from the file and honors it.

### Asia and the Pacific

`Japan Plane Rectangular CS I` to `CS XIX` on JGD2000 and JGD2011,
Malaysian and Bornean RSO (an oblique Mercator, and the Bornean ones in
chains and in feet), `Indian 1975 / UTM`, `Timbalai`, `NZGD2000 / New
Zealand Transverse Mercator` (2193), and the whole UTM family.

Data on an Everest ellipsoid is worth a warning: there are several
*different* Everest figures — 1830, 1937, 1962, 1975, and the Malaysian
and Sabah variants PROJ spells `evrst30` and `evrstSS` — differing by tens
of meters in semi-major axis. A file naming "Everest" without saying which
is ambiguous.

### Polar

`WGS 84 / NSIDC Sea Ice Polar Stereographic` (3413 north, 3976 south),
`WGS 84 / Antarctic Polar Stereographic` (3031), `WGS 84 / Australian
Antarctic Polar Stereographic` (3032), `WGS 84 / Arctic Polar
Stereographic` (3995) and `WGS 84 / IBCAO Polar Stereographic` (3996).

Aeromagnetic compilations of the Arctic and Antarctic are almost always
polar stereographic; the UTM zones converge to uselessness above about 80°.

## 7. Units, axis order and axis direction

Three things that are not the projection and that will move a survey
anyway.

**Units.** The geotransform is in the file's own units, so a grid in feet
read as meters is wrong by a factor of 3.28. geotty reads the unit the file
states. Two feet are in circulation:

- the **international foot**, exactly 0.3048 m;
- the **US survey foot**, exactly 1200/3937 m ≈ 0.304800 6096 m.

They differ by 2 parts per million — about one eighth of an inch per mile.
Over a State Plane false easting of 2 000 000 ft that is roughly 1.2 ft.
NIST and the NGS deprecated the US survey foot on 31 December 2022, but
every NAD27 State Plane grid ever made is in it, and those files are not
going anywhere. Indian and older British colonial data can be in **chains**
(66 ft) or **links**.

**Axis order.** EPSG defines geographic systems as latitude-then-longitude.
Nearly all software, and every PROJ string, writes longitude-then-latitude.
This is the single most common cause of a survey appearing in the wrong
hemisphere, at the mirror-image position. geotty's readout is unambiguous
because it prints a hemisphere letter rather than a sign: `63.96403N
143.39022W` cannot be read backward.

**Axis direction.** Most grids run east and north. The South African Lo
belts run **west and south**; a few others do too. geotty honors what the file
says.

**Grid north is not true north.** The angle between them is the *grid
convergence*: zero on the central meridian, and growing away from it as, to
a first order, the longitude difference times the sine of the latitude. At
60°N, three degrees of longitude out, that is 2.6°. It matters because
survey lines are flown on a true bearing and stored in a grid — a block
flown due north sits a couple of degrees off vertical in its own grid, and
so do its tie lines. That is the data being right, not the picture being
wrong. geotty does not compute the convergence; `:frame` turns a local grid by
an angle you give it, which is how a survey grid with its own bearing is
drawn square (`geotty --help grid`).

## 8. Reading a PROJ string and a WKT

A PROJ string is the most compact honest statement of a coordinate system,
and being able to read one is the fastest way to check a file. Here is a
real one, from a NAD27 Alaska zone 1 grid:

    +proj=omerc +no_uoff +lat_0=57 +lonc=-133.666666666667
    +alpha=323.130102361111 +gamma=323.130102361111 +k=0.9999
    +x_0=5000000.001016 +y_0=-5000000.001016 +ellps=clrk66 +units=us-ft

Term by term:

| term | means |
|---|---|
| `+proj=` | the method (section 5) |
| `+ellps=` / `+a=` `+rf=` | the ellipsoid, by name or by numbers |
| `+datum=` | ellipsoid *and* a shift to WGS 84 — the shift is ignored here |
| `+lon_0=` `+lat_0=` | origin: central meridian and latitude of origin |
| `+lat_1=` `+lat_2=` | standard parallels, for the conics |
| `+k=` / `+k_0=` | scale factor on the central meridian or line |
| `+x_0=` `+y_0=` | false easting and northing, always in meters |
| `+lonc=` `+alpha=` `+gamma=` | oblique Mercator: center, azimuth, rectification |
| `+no_uoff` | oblique Mercator variant A rather than B |
| `+zone=` `+south` | UTM shorthand for `lon_0`, `k`, `x_0` and `y_0` |
| `+units=` `+to_meter=` | the coordinate unit |
| `+axis=wsu` | axes running west, south, up |
| `+towgs84=` `+nadgrids=` | datum shifts — **not applied here** |

`+towgs84` and `+nadgrids` are stripped from the table this program reads,
deliberately: carrying them would read as a promise it does not keep.

WKT says the same things at greater length. What to look for first is the
`PROJECTION[...]` name, then `SPHEROID[...]`, then the `PARAMETER[...]`
rows, then `UNIT[...]`. ESRI WKT writes method names with underscores —
`Hotine_Oblique_Mercator_Azimuth_Center`,
`Lambert_Conformal_Conic_2SP` — where OGC WKT2 writes them with spaces, and
both are read.

If a WKT will not go in anywhere, `projinfo` will normalize it:

    projinfo -o proj4 "$(cat survey.prj)"

## 9. Recipes

None of these is run by geotty. They are the tools geotty points at.

**What is this file in?**

    gdalsrsinfo -o wkt2 survey.tif
    listgeo survey.tif

**Label a file whose numbers are already right.**

    gdal_translate -a_srs EPSG:28354 in.tif out.tif

**Actually reproject a grid.** `-r` matters for geophysics: nearest
preserves values and produces blocks, cubic looks right and invents
readings between them. For a potential-field grid, `bilinear` is the usual
compromise.

    gdalwarp -t_srs EPSG:32755 -r bilinear in.tif out.tif

**Reproject *and* shift the datum**, naming the transformation explicitly
rather than letting the library choose:

    gdalwarp -s_srs EPSG:20255 -t_srs EPSG:28355 \
             -ct "+proj=pipeline +step +inv +proj=utm +zone=55 +south \
                  +ellps=aust_SA ..." in.tif out.tif

**Transform a handful of coordinates.**

    echo 441520 7163440 | cs2cs EPSG:32607 EPSG:4326
    gdaltransform -s_srs EPSG:20255 -t_srs EPSG:4326

Two things about that first line. Since PROJ 6, a CRS given as an authority
code is used with the **axis order the authority defines**, so EPSG:4326
comes out *latitude first*. And the default output is degrees, minutes and
seconds; `-f "%.5f"` gives decimal degrees.

**Check the readout against PROJ.** This is the one worth knowing, because
it answers "is geotty telling me the truth" in two commands:

    $ geotty --print position --cmd "crs file" eagle_residualmag.ers
    441520.00 7163440.00

    $ geotty --print position --cmd "crs latlon" eagle_residualmag.ers
    64.59103N 142.22154W

    $ echo 441520 7163440 | cs2cs -f "%.5f" EPSG:32607 EPSG:4326
    64.59103        -142.22154 0.00000

Agreement to five decimal places is about a meter. Note the two conventions
side by side: PROJ prints latitude first and signed, geotty prints each with its
hemisphere letter — which is why the geotty form can be pasted straight back
into `:goto` and the PROJ form cannot.

**See what transformations exist between two datums, and how accurate each
claims to be.**

    projinfo -s EPSG:4267 -t EPSG:4326 --spatial-test intersects

**Transform a survey held as text**, keeping the other columns:

    ogr2ogr -f CSV -s_srs EPSG:20255 -t_srs EPSG:4326 \
            -oo X_POSSIBLE_NAMES=EASTING -oo Y_POSSIBLE_NAMES=NORTHING \
            -lco GEOMETRY=AS_XY out.csv in.csv

**Add overviews**, which is not a coordinate system question but is the
other thing geotty will ask you for:

    gdaladdo -r average survey.tif 2 4 8 16

## 10. What cannot be placed, and why

A system this cannot compute still **opens and still draws**. The picture,
the colors, the profile, the histogram and the statistics are all
unaffected — they are properties of the array, not of the ground. What is
withheld is the degrees readout, and it is withheld loudly.

Five systems were dropped from the generated table and are named so the gap
is on the record: two Krovak (Czech and Slovak), one polyconic, one New
Zealand Map Grid, and one geocentric. The first four are projections this
does not transform; the last is not a map projection at all.

- **Krovak** (`+proj=krovak`, EPSG:5514) is the Czech and Slovak national
  grid: an oblique conic conformal on an intermediate sphere, with
  south-west-oriented axes. Genuinely unlike anything else here.
- **New Zealand Map Grid** (EPSG:27200) is a sixth-order complex polynomial
  fitted to New Zealand. It was superseded in 2000 by New Zealand Transverse
  Mercator (EPSG:2193), which *is* computed.
- **Polyconic** (`+proj=poly`) is neither conformal nor equal area; it was
  the USGS standard for topographic quadrangles for most of the twentieth
  century, so it is met in scanned map products rather than in survey grids.
- **Geocentric** (`+proj=geocent`) is Cartesian XYZ about the Earth's
  center. Not a map projection; nothing to draw.

A file naming a method with the parameters missing is refused for the same
reason. Guessing a central meridian is guessing where the survey is.

The remedy in every case is to stamp a code the tool does understand, or to
warp to one:

    gdal_translate -a_srs EPSG:2193 nzmg.tif nztm.tif    # if already NZTM
    gdalwarp -s_srs EPSG:27200 -t_srs EPSG:2193 in.tif out.tif

## 11. References

Stable, and worth having open.

**Registries and lookups**

- EPSG Geodetic Parameter Dataset — <https://epsg.org/>
- epsg.io, a fast unofficial front end — <https://epsg.io/>
- PROJ coordinate operations — <https://proj.org/en/stable/operations/projections/index.html>
- GDAL raster tools — <https://gdal.org/en/stable/programs/index.html>
- `projinfo` — <https://proj.org/en/stable/apps/projinfo.html>
- `cs2cs` — <https://proj.org/en/stable/apps/cs2cs.html>

**The mathematics**

- Snyder, *Map Projections — A Working Manual*, USGS Professional Paper
  1395 (1987) — <https://pubs.usgs.gov/pp/1395/report.pdf>
- IOGP, *Geomatics Guidance Note 7-2: Coordinate Conversions and
  Transformations including Formulas* — <https://www.iogp.org/bookstore/product/coordinate-conversions-and-transformation-including-formulas/>

**National authorities, for the systems above**

- Geoscience Australia, GDA2020 — <https://www.ga.gov.au/scientific-topics/positioning-navigation/geodesy/datums-projections/gda2020>
- ICSM, *GDA2020 Technical Manual* — <https://www.icsm.gov.au/gda2020>
- NOAA National Geodetic Survey — <https://geodesy.noaa.gov/>
- NIST, US survey foot FAQ — <https://www.nist.gov/pml/us-surveyfoot/frequently-asked-questions-faqs>
- Ordnance Survey, *A Guide to Coordinate Systems in Great Britain* — <https://www.ordnancesurvey.co.uk/documents/resources/guide-coordinate-systems-great-britain.pdf>
- South Africa, National Geo-spatial Information — <https://ngi.dalrrd.gov.za/>

**Related, in this repository**

- `docs/FORMATS.md` — how each format is recognized and what it carries
- `docs/GRD.md`, `docs/GDB.md` — the Geosoft readers, including the `.gi`
- `geotty --help crs`, `geotty --help projections`, `geotty --help limits`
