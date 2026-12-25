# What geotty reads

Grids: geotty's own `.gty` container; TIFF — classic or BigTIFF, plain or
GeoTIFF; NetCDF and HDF5; the ER Mapper `.ers` pair; Geosoft's two, the `.gdb`
databases and the `.grd` grids; and the plain arrays — ENVI, Esri's `.bil`,
`.flt` and ASCII grid, SRTM tiles and Surfer's grids.

Points, lines and polygons: ESRI shapefiles, GeoPackage, GeoJSON, KML and KMZ,
GPX, delimited text with coordinates or with WKT, LAS point clouds and
ASEG-GDF2 survey data. These are drawn where they were taken rather than
interpolated onto a raster first.

Nothing was linked in to do any of them. Every reader is in this repository,
and so are the LZW, Deflate, PackBits, JPEG, ZSTD and LERC decoders they use.

The two Geosoft formats have their own documents, because both were worked out
by reading files rather than from a specification and what matters about them
is which parts are certain: [`docs/GDB.md`](GDB.md) and
[`docs/GRD.md`](GRD.md).

This document is the detailed reference: which bytes are looked at, which
tags are honored, what is refused and what the refusal says. The byte-level
layout of `.gty` itself is a separate document,
[`docs/FORMAT.md`](FORMAT.md), because that one is a specification somebody
might implement against and this one describes a reader.

For the short version, `geotty --help formats` (`:h formats` inside the viewer)
lists them, and each has a page: `geotty --help netcdf`, or its extension,
`geotty --help .nc`.

## Choosing a reader

Formats are told apart by their first bytes, and by the name only where the
bytes have nothing to say. A GeoTIFF may be called `.tif`, `.tiff`, `.gtiff`,
`.ovr` or nothing at all, and a file with the wrong extension should still
open.

| First bytes                            | Reader                      |
|----------------------------------------|-----------------------------|
| `GEOTTYRS`                             | `.gty` (`src/data/native.c`) |
| `II` or `MM`                           | TIFF (`src/data/geotiff.c`) |
| `CDF` and a version byte               | NetCDF classic (`src/data/netcdf.c`) |
| `89 48 44 46 0D 0A 1A 0A`, first or after 512, 1024 or 2048 bytes | HDF5, NetCDF-4 (`src/data/hdf5.c`) |
| `!CBD`                                 | GDB (`src/data/gdb.c`)      |
| a whole header that is possible        | GRD (`src/data/grd.c`)      |
| `DatasetHeader` in the first kilobyte  | ERS (`src/data/ers.c`)      |
| `ENVI`                                 | ENVI (`src/data/envi.c`)    |
| `DSAA`, `DSBB` or `DSRB`               | Surfer (`src/data/surfer.c`)|
| `nrows` and `ncols` lines              | Esri (`src/data/esri.c`)    |
| `00 00 27 0a` and version 1000         | shapefile (`src/data/shp.c`)|
| `LASF`                                 | LAS (`src/data/las.c`)      |
| `DEFN`, or text with a `.dfn` beside it that its records fit | ASEG-GDF2 (`src/data/gdf.c`) |
| nothing: named `.hgt`                  | SRTM (`src/data/hgt.c`)     |
| nothing: an ENVI or Esri `.hdr` beside it | ENVI or Esri             |
| `{` and then `"`                       | GeoJSON (`src/data/geojson.c`) |
| XML whose root is `kml`, or a zip with a `.kml` in it | KML (`src/data/kml.c`) |
| XML whose root is `gpx`                | GPX (`src/data/gpx.c`)      |
| a column named WKT, or a field that begins as a geometry does | WKT in a table (`src/data/wkt.c`) |
| `SQLite format 3`                      | GeoPackage (`src/data/gpkg.c`) |
| printable text with enough digits in it | text (`src/data/xyz.c`)    |

A Geosoft grid is the one that cannot be told by a signature: its first field
is an element size, so a compressed grid of 4-byte samples begins `04 04 00
00`, which is a number. Detection needs 516 bytes: it parses the 76 bytes of
header fields and asks whether every one of them is possible together, and
for a compressed grid it also requires the one real magic word the format has
— at offset 512, where the first block starts. It is tried before ERS because
ERS is recognized by text anywhere in the first kilobyte, which is the looser
test of the two.

ASEG-GDF2 is the one format here that needs a second file to be recognized
from its larger half: the data is bare columns of numbers. `NAME.dat` with
`NAME.dfn` beside it is taken as the pair without further question. Any other
text is offered to a definition only if it is the same-named one or the only
one in the directory, and only if the first thirty-two records fit it, so a
spreadsheet's CSV beside a survey is still a CSV.

A text file whose first section is `~Version` is a well log, which is also
called `.las` and is a different thing: the message says so and says why
there is nothing to draw, instead of offering its curves to the text reader
as a table with no coordinates.

Delimited text is tried last of all, and deliberately: it is recognized by
looking like a table rather than by a signature, so every format that does
announce itself gets first refusal. What it asks is that the first five
hundred bytes are printable ASCII and that at least a fifth of them are
digits — comfortably above English prose and comfortably below any table of
numbers.

A kilobyte is read from offset zero and the file is closed again before any
reader opens it properly. A kilobyte rather than eight bytes because not
every format announces itself in the first word: an ERS header is text, and
the line that identifies it is the first line rather than the first byte. A
file too short to yield eight bytes is refused as `too short to be a raster`
rather than being read as a raster of whatever the uninitialized buffer
held.

## When it is neither

A refusal that says only "unsupported format" tells you nothing you did not
already know, so the first bytes are matched against a table of signatures
and the message says what the file appears to be. Twenty-two signatures,
in `looks_like()` in `src/data/raster.c`:

| Appears to be | Signature | Advice |
|---|---|---|
| a PNG | `89 50 4E 47 0D 0A 1A 0A` | convert |
| a JPEG | `FF D8 FF` | convert |
| a GIF | `GIF8` | convert |
| GRIB | `GRIB` | convert |
| FITS | `SIMPLE` | convert |
| a zip archive, with no `.kml` in it | `PK\x03\x04` | unpack first |
| gzip-compressed | `1F 8B` | unpack first |
| bzip2-compressed | `BZh` | unpack first |
| xz-compressed | `FD 37 7A 58 5A` | unpack first |
| zstd-compressed | `28 B5 2F FD` | unpack first |
| a 7-zip archive | `7z\xBC\xAF` | unpack first |
| a PDF | `%PDF` | none |
| XML that is not KML or GPX | `<?xml` | none |
| HTML — a failed download, perhaps | `<!DOC`, `<html` | none |
| a Windows program | `MZ` | none |
| an ELF binary | `7F ELF` | none |
| a damaged shapefile | `00 00 27 0A` | it arrived damaged |

Anything unrecognized whose first eight bytes are printable ASCII is reported
as `text`, which is most of the way to knowing what to do with it: most
remaining grid formats are somebody's own plain-text layout. Anything else is
reported by its first four bytes in hex, because four bytes somebody can look
up beat a refusal with no evidence in it.

The six kinds of advice produce six messages. Where converting would
help, the command is spelled out with this file's name already in it — a
suggestion you have to assemble is a suggestion you have to think about:

    geotty: survey.png: not a raster this program reads -- it looks like a PNG.
    gdal_translate -of GTiff survey.png out.tif converts most things

    geotty: survey.tif.gz: not a raster this program reads -- it looks like
    gzip-compressed, so unpack it first

    geotty: survey.tif: not a raster this program reads -- it looks like HTML --
    a failed download, perhaps

A file that begins like a shapefile but stops before its header ends is
reported as one that arrived damaged rather than as a format this program
does not read.

Unrecognized binary gets the same treatment with the evidence in hex:
`it starts 01 02 03 04`. The opening clause is deliberately not a fixed
string — it changes as readers are added, so match on the file name and the
`--` if you are parsing these.

HTML under the name of a dataset is worth its own entry because it is what an
expired link, a login page or a rate limit leaves behind, and the file is
exactly as long and as present as a real one.

## `.gty`

The native container. It exists so that the viewer's hard parts — tiling,
caching, pyramids, bounded memory — could be finished before file-format
complexity arrived, and it is deliberately dull: a fixed 256-byte header, a
level table, and fixed-size tiles at every level. It is not an interchange
format.

[`docs/FORMAT.md`](FORMAT.md) has the field-by-field layout. What the reader
does with it:

- **Little-endian throughout**, on every platform. There is no byte-order
  mark to honor and none is wanted.
- **Two sample types**, float32 and float64. A float64 file is converted on
  read; everything above the reader sees float32.
- **The pyramid geometry is derived, not trusted.** Level dimensions follow
  from the header — `lw[L] = max(1, ceil(lw[L-1] / 2))` — and the values in
  the level table are compared against that derivation. A file whose table
  disagrees is refused with `level N dimensions disagree` rather than read
  through a geometry the renderer would address wrongly. Up to 24 levels.
- **Tile offsets come from the table**, so a writer may lay levels out in any
  order, but within a level the tiles are row-major and the offset of one is
  arithmetic rather than a lookup.
- **Edge tiles are stored full size**, padded with the nodata value or with
  NaN where the file declares none. That wastes a little space and buys a
  completely uniform read path.
- **A stored minimum and maximum**, when the header marks them meaningful,
  let the first frame choose a contrast without scanning the file.
- **The CRS is a 64-byte string**, conventionally `EPSG:32755`. It is a name,
  not a definition; `src/geo` decides what it can do with it.

### What it refuses

| Message | Cause |
|---|---|
| `not a geotty raster` | the magic is wrong (the dispatcher above normally catches this first) |
| `unsupported version N` | the version field is not 1 |
| `header is inconsistent` | a non-positive dimension or tile size, an unknown datatype, or a level count outside 1..24 |
| `truncated level table` | the table does not contain the levels the header claims |
| `level N dimensions disagree` | the stored geometry is not the derived geometry |
| `truncated -- ...` | the file is shorter than its own layout requires |

The truncation check is the one worth explaining. The layout fixes where the
tile data ends, so the reader knows the least a file can be:

    geotty: survey.gty: truncated -- 4096x4096 float32 in 5 levels needs 85.3 MB
    and the file has 40.0 MB, so 45.3 MB never arrived (an interrupted copy
    or download looks like this)

Opening it anyway is the worst of the available options. The header and the
level table live at the front of the file and survive being cut, so a
truncated raster looks perfectly well formed; every read past the end then
fails, the cache fills the tile with NaN, and the renderer draws NaN as
nodata. Half a downloaded survey would read as a survey with a hole in it —
a claim about the ground made out of a fact about the file. A file *longer*
than the layout requires is fine; the format says where the tiles end, not
where the file does.

### Making one

    build\mkraster.exe --size 4096x4096 --nodata -9999 data\survey.gty
    build\mkraster.exe --size 65536x65536 --pixel 25 data\huge.gty
    build\mkraster.exe --pattern xy --type f64 --tile 64 data\exact.gty
    build\mkraster.exe --pattern stripes --size 256x256 data\stripes.gty
    build\mkraster.exe --pattern vstripes --size 256x256 datastripes.gty

`.\tools\mkdata.ps1` writes the standard set the rest of the documentation
assumes. The `xy` pattern stores `x + y*width`, so every sample can be
checked by hand, and the tests do exactly that.

## TIFF, BigTIFF and GeoTIFF

One reader covers all three, because they are one format with two container
sizes and an optional set of tags. `src/data/tiff.c` is the container — the
header, the chain of image file directories, and the answers to questions
about tags — and knows nothing about rasters, pixels, color or geography.
`src/data/geotiff.c` builds a raster on top of it.

Nothing is read eagerly except the directories. A tag's value is fetched when
it is asked for: a directory is a few hundred bytes and the pixels are
gigabytes, and the pixels belong to the tile cache.

### The container

- **Both byte orders**: `II` little-endian and `MM` big-endian. Values are
  swapped on read where they differ from the host.
- **Both container sizes**: classic TIFF, whose offsets are 32-bit, and
  BigTIFF, whose offsets are 64-bit. Survey data crosses the 4 GB line
  routinely, so BigTIFF is not an extra.
- **All fifteen field types** parse, including the BigTIFF-only `LONG8`,
  `SLONG8` and `IFD8`. Tags the program has no use for parse and are ignored
  rather than rejected.
- **The full directory chain** is walked. `SubIFD` (330) is named in the tag
  table and nothing reads or follows it: overviews arrive through the
  next-directory chain, which is where every writer seen here puts them.

### Tags that are read

| Tag | Number | Used for |
|---|---:|---|
| `ImageWidth` | 256 | level width |
| `ImageLength` | 257 | level height |
| `BitsPerSample` | 258 | sample width |
| `Compression` | 259 | how blocks are stored |
| `FillOrder` | 266 | refused where it would matter: reversed bits under samples that are not whole bytes |
| `StripOffsets` | 273 | block locations |
| `SamplesPerPixel` | 277 | band count |
| `RowsPerStrip` | 278 | strip geometry |
| `StripByteCounts` | 279 | compressed block lengths |
| `PlanarConfiguration` | 284 | interleaved or separate planes |
| `Predictor` | 317 | differencing before compression |
| `TileWidth` | 322 | block geometry |
| `TileLength` | 323 | block geometry |
| `TileOffsets` | 324 | block locations, and how tiled is told from stripped |
| `TileByteCounts` | 325 | compressed block lengths |
| `NewSubfileType` | 254 | is this directory an overview |
| `SampleFormat` | 339 | unsigned, signed or floating point |
| `ModelPixelScale` | 33550 | georeferencing |
| `ModelTiepoint` | 33922 | georeferencing |
| `ModelTransformation` | 34264 | georeferencing |
| `GeoKeyDirectory` | 34735 | CRS |
| `GeoDoubleParams` | 34736 | CRS |
| `GeoAsciiParams` | 34737 | CRS |
| `GDAL_METADATA` | 42112 | a band's scale, offset, unit and name; the rest is shown |
| `GDAL_NODATA` | 42113 | nodata value |
| `LercParameters` | 50674 | which LERC, and what it was compressed with again |

`PhotometricInterpretation` (262) moves no sample outside a JPEG. It names
bands: red, green and blue; the four inks; with `ExtraSamples` (338), alpha. A
name written in tag 42112 is preferred. A palette is reported and not used.

### In its own words

What describes a file rather than its samples is listed by `:info` and
`geotty --print meta`:

- `DocumentName`, `ImageDescription`, `Make`, `Model`, `PageName`, `Software`,
  `DateTime`, `Artist`, `HostComputer`, `Copyright`, under those names. One
  that holds XML is taken apart, and so are XMP (700) and `GEO_METADATA`
  (50909).
- An orientation other than upright, with the note that the raster is drawn as
  stored; the resolution, unless it is the one-per-nothing writers put when
  they have none; the sample limits (280, 281, 340, 341).
- `AREA_OR_POINT`, the four citation GeoKeys, and the vertical system, datum
  and unit.
- Every item of tag 42112. One about a band is filed under its name:
  `Red/STATISTICS_MEAN`, or `band 2/STATISTICS_MEAN` where it has none. GDAL
  writes its values escaped twice, and they are decoded twice.
- Ground control points and an RPC camera model, neither of which is applied.

The unit of the heights is *not* taken for the unit of the samples. GDAL does
take it, and so reports a class raster and the bands of an orthophoto in
meters when their system happens to be a compound one.

EXIF and ICC profiles are not looked at.

### Sample model

- **Widths**: 8, 16, 32 and 64 bits, and for unsigned samples every width
  from 1 to 31 — masks, class codes, and the ten and twelve bits a sensor
  counts in. Those are packed from the high end of each byte, whichever way
  round the file is, and each row starts on a byte. A signed sample at an odd
  width, or one under a predictor, is refused as `N bits per sample`: no
  file with either has been seen.
- **Twenty-four bits** is three whole bytes, and the specification does not
  say in what order. GDAL writes the high byte first in a little-endian
  file and the low byte first in a big-endian one, and they are read as GDAL
  writes them. A file from a writer that did the obvious thing instead would
  open and be wrong; none has been seen.
- **Formats**: `SampleFormat` 1 (unsigned), 2 (signed) and 3 (floating
  point). A file with no `SampleFormat` is treated as unsigned, which is what
  the specification says. Floating point is accepted at 16, 32 and
  64 bits.
- **Bands**: 1 to 64 samples per pixel. All bands must have the same width —
  a raster of mixed sample types is not something the data model can
  describe, and `samples of differing width` says so rather than reading the
  first band and hoping.
- **Interleave**: `PlanarConfiguration` 1 (chunky) and 2 (separate planes)
  are both read.
- Every sample is presented as float32 whatever it was stored as, and the
  file's real type is carried alongside, so the status line and `:info` can
  say `uint16` rather than pretending. A float64 file keeps float64 as its
  declared type. NaN always means "no value".

### Blocks

Tiled and stripped files are both read. Which one a file is depends on
whether it has `TileOffsets`, not on what it is called.

- A stripped file with no `RowsPerStrip` is one strip, which is the
  specification's default, and a `RowsPerStrip` larger than the image is
  clamped to it.
- Whatever the file uses internally, the raster model presents 256x256 tiles.
  A strip as wide as the image and a 512x512 internal tile are both gathered
  into that, so the cache, the pyramid and the renderer see one geometry.
- A block claiming more than 2 GB is refused as
  `directory N has an implausible WxH block`. The point is that a corrupt
  file fails rather than allocates.
- An offset of zero is GDAL's marker for a block that was never written — a
  sparse file. The truncation check below skips those, so a sparse file is
  not reported as a short one, and such a block is drawn as missing. GDAL
  itself reads one as zero where the file declares no nodata value; geotty
  shows that there is nothing there.

### Compression

| `Compression` | Meaning |
|---:|---|
| 1 | none |
| 5 | LZW |
| 7 | JPEG: baseline, eight bits a sample, one to four components. What an aerial photograph is delivered in |
| 8 | Deflate, as the TIFF supplement defines it |
| 32946 | Deflate, under the older private tag; files in the wild use both |
| 34887 | LERC, alone or compressed again with Deflate or ZSTD |
| 50000 | ZSTD |
| 32773 | PackBits, which software that treats a grid as a picture writes — every GeoTIFF of the USGS GeoDAWN survey is one |

Anything else is refused, and the message carries the command that would fix
it rather than making you look it up:

    WebP compression (50001) is not supported -- gdal_translate -co
    COMPRESS=DEFLATE will make a readable copy

WebP, JPEG 2000, JPEG XL, LZMA and the fax compressions fall here.

Predictors 1 (none), 2 (horizontal differencing) and 3 (floating-point
predictor) are all undone. The floating-point predictor is the awkward one:
the bytes arrive as planes holding every sample's most significant byte, then
every sample's next byte, and so on, so a sample is reassembled big-endian
first and then reordered. That is so in a big-endian file too. libtiff before
December 2024 wrote big-endian files with predictor 3 the wrong way round and
read its own back; those files are read here by the specification, and so
wrongly.

### Overviews

Later directories are used as pyramid levels — the reason `gdaladdo` is worth
running on anything large. A directory is taken as an overview when it says so
through `NewSubfileType`, or, for the writers that do not set the flag, when
it is within one pixel of half the size of the level before it.

The chain stops rather than bends at the first directory that is not a
halving, or whose sample width, format or band count differs from level
zero's. Anything else in the file — a thumbnail, a second unrelated image —
is left alone.

A transparency mask is stepped over rather than stopped at. GDAL writes one
directly after the image it belongs to, so a photograph with a mask runs
image, mask, overview, overview, mask, mask; stopping at the mask left every
such file with one level, and OpenAerialMap's all have one. It is known by
bit 4 of `NewSubfileType`. The mask itself is not read: where a photograph is
transparent geotty draws what the JPEG holds there, which is black.

The derived level dimensions are what the renderer uses to address levels, so
after the chain is built it is checked against them once more and truncated
where it stops matching. A pyramid that disagrees with the derivation would be
sampled at the wrong place, which draws a plausible picture of the wrong data.

Matching is to within one sample, short. geotty derives an odd dimension's half
rounding up; GDAL's COG driver writes it rounding down, and a 2024 NAIP
photograph written that way kept two of its six levels under an exact match
and took 24 seconds to draw whole instead of half of one. The column such a
level lacks reads as missing. A level one sample *longer* than derived is
still refused. `docs/IMAGERY.md` has the measurement.

### Overviews in a file beside it

`gdaladdo -ro` puts the pyramid in a second TIFF, `FILE.tif.ovr`, and some
software names it `FILE.ovr`; both are looked for, in that order. Its
directories are held to the same rule as the ones inside: each has to be half
the level before it, and of the same type and band count. Compression and
tiling may differ, and usually do.

- Overviews inside the file win. The one beside it is then not opened.
- One that does not fit, or is not a TIFF, is ignored, and `I` says so:
  `.ovr ignored: does not fit`.
- One that fits but was written before the image is used, and called `older`.
  Copying two files in the wrong order looks the same as editing one of them,
  and nothing in either file tells the two apart.
- Both names are watched, so a pyramid made while the file is open is picked
  up.
- A dataset on standard input has nothing beside it.

### ZSTD

Compression 50000. `src/util/zstd.c` is written from RFC 8878: raw, RLE and
compressed blocks, Huffman and FSE, repeat offsets, skippable frames, several
frames end to end, and the checksum where a frame has one. A frame that wants
a dictionary is refused, since a TIFF has nowhere to keep one.

Tested against the reference library on 3,006 streams, at every level from
-50 to 22 and from nothing to three megabytes; all came out
identical. It decodes at about 150 MB/s on the machine this was written on.

### LERC

Compression 34887, Esri's *limited error raster compression*: each block of
samples is stored to within an error the writer chose, so a grid written with
`MAX_Z_ERROR=0.01` is within 0.01 of what it was. `src/util/lerc.c` is written
from Esri's published format and reads codec versions 3, 4 and 5; libtiff
writes 4. Versions 2 and 6 and the older Lerc1 are refused, because no TIFF
holding one was found. The missing samples LERC keeps in a mask are NaN in
floating point; in an integer raster they read as zero, which is what GDAL
gives, unless the file has an alpha band to say otherwise.

Tested against Esri's own library on 36,288 blobs -- every sample type, one
to five samples a pixel, four kinds of mask -- with every one identical, and
against GDAL on files of it. A LERC file whose bands are missing in different places could not be made with GDAL 3.9 and
was tested as a stream only.

### JPEG

Compression 7. Each tile or strip is a small JPEG of its own with the
quantization and Huffman tables left out; one copy of those is in the
`JPEGTables` tag (347) and is applied first. `src/util/jpeg.c` reads what
libjpeg writes into a TIFF and nothing else: sequential, Huffman-coded,
eight bits a sample, one interleaved scan, restart markers, chroma
subsampled by whole factors. Progressive, arithmetic, lossless and twelve-bit
JPEG are refused -- as a block that will not decode, which draws as nodata.

What the three components *are* is the TIFF's to say: photometric 6 is luma
and two color differences and is converted, anything else is taken as
stored.

Measured against libjpeg on its own streams: luma and unsubsampled chroma
agree to within one count. Subsampled chroma is replicated here and smoothed
there, so across a 600 x 600 window of a real orthophoto the two decoders
differ by 0.3 to 0.7 counts on average and by ten at worst, at a handful of
sharp color edges.

The inverse transform is the plain form, a thousand multiplications a block.
A faster one was not written because nothing measured asked for it: the whole
of a 10901 x 11158 photograph draws in 0.19 s from its overviews and 0.22 s at
full resolution, and that second figure is the program starting, opening the
file three times for `--rgb` and decoding a dozen 512-square tiles. A tile was
not timed alone.

Old-style JPEG (compression 6) is a different and badly specified thing and
is refused by name.

### Scale and offset

A stored number is not always the value: satellite bands keep reflectance as
a sixteen-bit count, and anything `gdal_translate` makes from packed netCDF or
HDF is the same. GDAL records what a count means in tag 42112, as

    <Item name="SCALE" sample="0" role="scale">0.0001</Item>
    <Item name="OFFSET" sample="0" role="offset">-0.1</Item>

and geotty applies it, band by band (up to the sixty-four a file may have), so the readout, the range and the color
scale are in the file's own units. `I` says that it has. The `role` is what
is matched; a scale of zero, or one that is not a number, is ignored.

Nodata is compared with the *stored* number, before scaling, because that is
what it is written in.

Sentinel-2 and Landsat do not carry the pair in the file -- it is in the
catalog entry -- so their bands read as counts until `gdal_translate
-a_scale -a_offset` writes it in.

Without overviews a zoomed-out view has to read full-resolution data. That is
measurable rather than theoretical: 149 ms against 3.8 ms on one survey.

    gdaladdo -r average out.tif 2 4 8 16

### Georeferencing

Two ways of writing it, in the order they are preferred:

1. `ModelTransformation` (34264), sixteen doubles — used whole, taking the
   six that a GDAL-order geotransform needs.
2. `ModelPixelScale` (33550) with `ModelTiepoint` (33922). The tie point maps
   a raster coordinate to a world coordinate, and y decreases down the image,
   which is what the negative scale in the derived transform records.

Either way, a file whose `GTRasterTypeGeoKey` (1025) is 2 has given the center
of a sample rather than its outer corner, and is moved half a sample to
match. The Copernicus elevation model is published like that.

A file with neither gets the identity transform and is shown in pixel
coordinates, which is honest: `:info` reports what it found.

### Coordinate systems

The GeoKey directory (34735) is a list of shorts, each naming a key, where
its value lives — the short itself, `GeoDoubleParams` or `GeoAsciiParams` —
and its count. Reading a projection out of a file therefore means reading
three tags rather than one.

An EPSG code is preferred, since it names the system as well as describing
it: key 3072 (`ProjectedCSTypeGeoKey`) first, then key 2048
(`GeographicTypeGeoKey`). Codes 0 and 32767 are the specification's "unset"
and "user-defined" and are ignored.

Where there is no code, or the code is one this program cannot look up, the
projection parameters are read instead — key 3075 (`ProjCoordTransGeoKey`)
plus the natural-origin, false-origin and center families, whichever the
writer used. Three transforms are understood, being the three `src/geo` can
compute:

| `ProjCoordTrans` | Projection |
|---:|---|
| 1 | transverse Mercator (so UTM and the MGA zones) |
| 8 | Lambert conformal conic, 2SP |
| 11 | Albers equal area |

A file carrying both a code and parameters that disagree is read by its code,
which is the reading everything else takes.

### Nodata

`GDAL_NODATA` (42113) is an ASCII string, and is parsed with `strtod`. A tag
that does not parse as a number leaves the raster with no nodata value rather
than with a wrong one. NaN samples are nodata regardless.

### What it refuses

Every message names the directory it came from, and the path is prefixed once
on the way out — which matters with four datasets on one command line.

| Message | Cause |
|---|---|
| `directory N has no image width` / `no image length` | a required tag is missing |
| `directory N is WxH` | a non-positive dimension |
| `compression C is not supported -- ...` | see the table above |
| `predictor P` | a predictor other than 1, 2 or 3 |
| `N samples per pixel` | fewer than 1 or more than 64 |
| `directory N has no bits per sample` | a required tag is missing |
| `samples of differing width` | bands of mixed sample width |
| `N bits per sample` | wider than 32 and not 64, or an odd width that is signed or under a predictor |
| `N-bit floating point` | floating point at a width other than 16, 32 or 64 |
| `... (FillOrder 2)` | samples of an odd width with the bits of each byte reversed |
| `LERC of a kind this does not read` | a codec version or a second compression not listed above |
| `sample format N` | not unsigned, signed or floating point |
| `tiled directory N has no tile width` / `no tile length` | `TileOffsets` without the geometry |
| `directory N has a WxH block` | a non-positive block size |
| `directory N has an implausible WxH block` | a block over 2 GB |
| `directory N lists B blocks, needs M` | the offset array is shorter than the block grid |
| `directory N has unreadable block offsets` | the offset array does not read back |
| truncation | a block that runs off the end of the file |

The truncation check is the same argument as for `.gty`, and matters more
here: a TIFF's header and directory live at the front and survive being cut,
so a half-downloaded GeoTIFF opens perfectly and then reads as a survey with
a hole in it. The check walks the block table, uses the byte count where
there is one and the uncompressed block size where there is not, skips the
zero offsets that mean "sparse", and refuses when a block ends past the end
of the file.

## ERS

ER Mapper's format is a text header beside a headerless binary file:
`survey.ers` describes `survey`. It is the simplest container here — no
compression, no tiling, no overview mechanism — and it is how a great deal of
airborne radiometric data is delivered, which is why it is read directly
rather than converted. The reader is `src/data/ers.c`.

Note that `.ers` is ER Mapper's, not Geosoft's; the two turn up together in
the same archives, which is where the confusion comes from.

### The header

A tree of named blocks, in a syntax of its own:

    DatasetHeader Begin
        ByteOrder       = LSBFirst
        RasterInfo Begin
            CellType    = IEEE4ByteReal
            CellInfo Begin
                Xdimension  = 80
            CellInfo End
        RasterInfo End
    DatasetHeader End

It is flattened into dotted keys — `RasterInfo.CellInfo.Xdimension` — because
every question the reader asks of it is a question about one value, and a tree
would be a structure kept alive for no other reason. The outermost block is
dropped from the key, being `DatasetHeader` in every file.

Values are quoted when they contain spaces and bare when they do not, and the
same key is written both ways by different writers, so quotes are stripped
either way. Tabs and spaces are interchangeable, both line endings work, and
a line without an `=` is a `Begin`/`End` or nothing — which is what lets the
vertex lists inside a `RegionInfo` block be bare numbers without the parser
having to know that `RegionInfo` exists.

A quoted value may run over several lines, as a description does, and so may a
list in braces. The closing mark has to end its line; otherwise a quote that
was never closed would take the next key's opening one for its own and swallow
the keys between.

Bounded rather than trusted: 512 entries, keys of 96 bytes, eight levels of
nesting, and a megabyte of header in total. A `.ers` larger than that is not a
header, and the refusal says so.

### Fields that are read

| Key | Used for |
|---|---|
| `DataFile` | where the samples are; the default is this file without its extension |
| `ByteOrder` | `LSBFirst` (default) or `MSBFirst` |
| `RasterInfo.CellType` | the sample type; see below |
| `RasterInfo.NrOfCellsPerLine` | width |
| `RasterInfo.NrOfLines` | height |
| `RasterInfo.NrOfBands` | band count, default 1 |
| `RasterInfo.HeaderOffset` | where the samples start, default 0 |
| `RasterInfo.NullCellValue` | nodata |
| `RasterInfo.CellInfo.Xdimension`, `.Ydimension` | pixel size |
| `RasterInfo.RegistrationCoord.*` | the origin; see below |
| `RasterInfo.RegistrationCellX`, `...Y` | which cell that origin is on |
| `RasterInfo.BandId.Value` | the name of each band, in order |
| `CoordinateSpace.Projection`, `.Datum`, `.CoordinateType` | the coordinate system |

Every other key is listed by `:info` as the header has it. A band's are filed
under its name, `Thorium/Width`, except its `Units`, which become the unit of
the readout. The one thing left out is a region's outline, which is a list of
cells.

### Cell types

All eight the format defines. Samples reach the renderer as float32 whatever
they were stored as, and the file's own name for the type is carried
alongside so `:info` says `uint16` rather than pretending.

| `CellType` | Reported as |
|---|---|
| `Unsigned8BitInteger` | `uint8` |
| `Signed8BitInteger` | `int8` |
| `Unsigned16BitInteger` | `uint16` |
| `Signed16BitInteger` | `int16` |
| `Unsigned32BitInteger` | `uint32` |
| `Signed32BitInteger` | `int32` |
| `IEEE4ByteReal` | `float32` |
| `IEEE8ByteReal` | `float64` |

`MSBFirst` files are byte-reversed on the way in. That path is worth having
rather than refusing: ER Mapper wrote a great deal of data on big-endian
workstations, and a survey read with the bytes the wrong way round does not
look broken — it looks like a survey of somewhere else.

### Layout

Band interleaved by line. One row of every band, then the next row, so the
sample at band *b*, column *x*, row *y* is at

    HeaderOffset + itemsize * ((y * nbands + b) * width + x)

A band's row is contiguous and consecutive rows of one band are not, so a
tile costs one read per row however small it is. That is the storage layout's
price rather than something a reader can avoid; the tile cache is what stops
it being paid twice.

### Overviews

There are none, and there is nowhere in the format to put any. An ERS raster
therefore reports one pyramid level and a zoomed-out view is drawn from full
resolution, exactly as it is for a GeoTIFF without overviews.

Building a pyramid on the fly was the alternative and is worse than it looks:
the coarsest level would be a single tile covering the whole raster, and the
range estimate taken at open would then read the entire file before the first
frame appeared. Converting is the answer for anything large, and the advice
above applies unchanged.

### Georeferencing

ER Mapper writes the mapping as a cell size and the coordinate of one
nominated cell rather than as the corner of the raster, so the origin is
walked back from that cell:

    a[0] = x0 - RegistrationCellX * Xdimension
    a[3] = y0 + RegistrationCellY * Ydimension

`RegistrationCellX`/`Y` default to zero, which is the top-left corner and is
what almost every file uses. The origin itself is read from `Eastings` and
`Northings`, or `MetersX` and `MetersY`, or `Longitude` and `Latitude` —
the last of which may be written as degrees, minutes and seconds joined by
colons, `147:30:15.2`, with one sign on the front for the whole angle.

A file with no registration coordinate at all gets no geotransform. A cell
size is not a position, and putting the raster at the origin of a projected
system would draw an Australian survey in the Gulf of Guinea and print
coordinates for it.

Rotation is not applied. A `CoordinateSpace.Rotation` that is not zero is
reported by `:info` with those words, and the ERS is drawn north-up.
Applying it would mean picking a sign convention with no reference file to
check it against, and a wrong one tilts a survey silently — worse than not
turning it at all. This is the one thing here that is known to be missing
rather than deliberately absent.

### Coordinate systems

This format names its system rather than coding it — a projection name beside
a datum name — and it is the pair that identifies an EPSG code:

| Projection | Datum | Code |
|---|---|---|
| `GEODETIC` | `WGS84`, `GDA94`, `GDA2020`, `ETRS89`, `NAD83`, `AGD66`, `AGD84` | 4326, 4283, 7844, 4258, 4269, 4202, 4203 |
| `NUTM`*n* | `WGS84`, `NAD83`, `ETRS89` | 32600+*n*, 26900+*n*, 25800+*n* |
| `SUTM`*n* | `WGS84` | 32700+*n* |
| `MGA`*n* | `GDA94`, `GDA2020` | 28300+*n*, 7800+*n* |
| `AMG`*n* | `AGD66`, `AGD84` | 20200+*n*, 20300+*n* |

A pair that is not in that table comes through as the two names — `AMG54 /
WGS84` — and `:info` prints them as the file wrote them. Inventing a code
from half a match would be worse than saying nothing: a wrong code is a wrong
position, arrived at silently. `CoordinateType = RAW` means the file says
outright that its numbers are not coordinates, and nothing is claimed for
them.

Some of the codes above name systems the projection code cannot transform
— `AMG` is one — and that is not a problem. The code is still correct, the
file's own coordinates are still shown, and `p` says plainly that it does not
know the system rather than translating it wrongly.

### What it refuses

Nothing here is a corrupt file in the usual sense. Every one of these is a
well-formed thing that is not the thing that was wanted, which is why the
message has to say which.

| Condition | What it says |
|---|---|
| the data file is missing | ``this is only the header -- the samples live in a separate file, and survey: no such file.  Copy survey alongside it, or point DataFile in the header at where it went`` |
| the data file is short | ``truncated -- 64x48 float32 in 4 bands needs 48.0 kB and short has 19.5 kB, so 28.5 kB never arrived`` |
| the data half was opened by name | ``this is the data half of an ER Mapper pair -- open survey.ers instead, which is the header that says what these bytes are`` |
| it is an ER Mapper algorithm | ``an ER Mapper algorithm rather than a raster -- .ers names both.  The dataset it processes is a different file`` |
| an unknown `CellType` | ``CellType IEEE4ByteFloat is not one of: Unsigned8BitInteger, ...`` — all eight named, because a wrong one is nearly always a misspelling of a right one |
| no `CellType` | ``nothing here says how wide a sample is, so nothing can be read`` |
| no size | ``the header gives no usable size -- NrOfCellsPerLine 0 by NrOfLines 0`` |
| `NrOfBands` outside 1..4096 | ``NrOfBands 0 is outside 1..4096`` |
| `DataFile` names the header itself | ``the header names itself as its own data file`` |
| a `.ers` bigger than a megabyte | ``an ERS header of 4.2 MB is not a header -- the samples belong in the data file beside it`` |

The truncation check matters more here than anywhere else, because the two
halves are separate files and only one of them has a name anybody recognizes.
The header survives a cut-off copy perfectly, so a truncated ERS looks
entirely well formed; every read past the end then fails, and a failed read
is drawn as nodata. Half a survey would show as a survey with a hole in it —
a claim about the ground made out of a fact about the file.

Sizes are printed in a unit somebody would use. The same sentence in fixed
megabytes read `needs 0.0 MB and has 0.0 MB, so 0.0 MB never arrived`, which
is three numbers that between them say nothing.

## Points and lines

Eight of the readers produce no samples on a grid at all, and the model
Three of the eight readers produce no samples on a grid at all, and the model
they share is in [`src/data/vector.h`](../src/data/vector.h): one array of
points, one array of values per field, and a list of features that each name a
run of consecutive points. A gravity survey is N features of one point; a
flight-line survey is N features of a few thousand. Drawing does not have to
know which — a one-point feature draws a mark, a many-point one draws a mark
per point and joins them.

### Why they are not gridded on the way in

Because gridding is interpolation, and interpolation is the step somebody
opening the raw readings is trying to see past. A grid has to answer "what is
here" for every square of ground; a survey does not know. Between two flight
lines there is no reading, and any grid invents one. Drawing the readings
themselves shows where the aircraft went as well as what it measured, and the
gaps stay gaps.

### The raster face

A vector dataset still wears an `gty_raster`. It genuinely has everything that
struct carries except samples on a grid — an extent, a coordinate system, a
name, and a channel per column — and its `read_tile` answers NaN everywhere,
which is how the renderer already spells "no sample here". The picture comes
entirely from `gty_render_vector`.

That is not a conversion to a raster: nothing is resampled and no value is
invented. It is the frame of reference that the view, the readout, the marks,
the screenshot and the status line already know how to talk about, and reusing
it is what let this be a reader and a renderer rather than a second program.
One raster pixel is one reading apart on the ground — the median gap between
consecutive readings along a feature — so a fitted view frames the survey and
1:1 puts one reading in one screen pixel.

A file with one place in it — a pin saved out of Google Earth, a single
waypoint — has no extent to frame. It opens in a window of 101 cells with the
place in the middle, a cell being one unit, or 0.00001 of a degree.

**Fields are bands.** A survey's columns are exactly what `nbands` already
means to the rest of the program, so `:band` selects a channel here too and
`:info` names it. None of that had to be written twice, and that
correspondence is the reason the raster face works at all.

What does not carry over: there are no tiles, so the hillshade, the contours
and the histogram have nothing to work from, and `a` goes through
`gty_render_vector_percentiles` — the readings inside the window rather than a
resampled view. Before that existed the key was silently a no-op, which is the
worst way for a key to be broken.

### What the file says in words

A feature's words and dates are kept as text beside it: up to 400 bytes for a
feature, 160 characters for a value, 32 MB for a file. Its name goes first,
since what does not fit is what comes last. Every reader of points and lines
fills it in the same way, and lists the names under `text fields` in the
metadata. A number that found no room among the 48 channels is kept with the
words, and so is a code with a nought in front, such as `0021`, which is a
channel as well. Markup in a description is taken out. The unit of a channel is
taken from brackets at the end of its name where what is in them is a unit:
`Tmi (nT)` is one, and `(K)` alone is left, being potassium as often as not.

### Shapefiles

The `.shp` is required; the `.dbf` and `.prj` beside it are not. Geometry is
big-endian in the file header and little-endian in the records, which is in
the specification and not a mistake in the reader.

| Shape type | Read as |
|---|---|
| Point, PointZ, PointM (1, 11, 21) | one feature of one point |
| MultiPoint and its Z/M forms (8, 18, 28) | one feature of N points |
| PolyLine, Polygon and their Z/M forms (3, 5, 13, 15, 23, 25) | one feature per part |
| Null (0) | skipped |

Z and M values are not drawn. They sit after the XY array, so the layout up to
the XY array is all that matters, which is why the Z and M variants share
their plain counterparts' code. The metadata gives their ranges, from the
header.

Parts are separate features rather than one: joining the last point of one to
the first of the next would draw a line across the survey that is not in the
file.

Attributes are per shape, and each numeric (`N` or `F`) field of the `.dbf`
becomes a band, copied down onto every point of its shape. That is what makes
a line-number field color a whole line. A `.prj` is read for the
`AUTHORITY["EPSG","nnnn"]` of the system itself; failing that, its name, so the
readout can at least say which system the numbers are in. A vertical system
in the same text (`VERTCS`, `VERT_CS`) is about heights, and neither its code
nor its unit is taken for the grid's; that holds for every format that
carries WKT.

The other columns are said of the shape: text, dates as `2019-07-04`, and
logicals. A memo's text is in a `.dbt` and is not read; the metadata names such
a field. What the letters above ASCII are is decided by the `.cpg` if there is
one, then by the code page byte of the `.dbf` header. UTF-8, Latin-1 and
Windows-1252 are read, and in any other the ASCII is right and the rest is
shown as `?`. Where neither says, each value is UTF-8 if it is well formed and
Windows-1252 if it is not. `text encoding` in the metadata says which it was.

Shapes are counted rather than trusted: a shapefile with a gap in its record
numbering would otherwise read the wrong row of the table.

### Delimited text

Comma, tab, semicolon, bar or whitespace; header or no header. The delimiter
is chosen by consistency rather than frequency — a file of decimal-comma
numbers separated by semicolons has more commas than semicolons on every line,
and only the semicolon count is the same on all of them.

**Two columns named for the axes are the coordinates; without them, it is
worked out from the numbers and never from the order.** Names cannot be relied
on to be there: the same survey arrives as `X,Y` or `EASTING,NORTHING` or `E,N`
or nothing at all, in any order, and a reader that needs to be told needs a
flag per file.

A word (`lon`, `easting`) goes before a letter (`x`, `e`), because a file with
a longitude means something else by its X. A column whose whole name is an axis
may step evenly or have three values in all, as the northing of three straight
lines has. One that only begins like an axis, as `north_ref` does, has to
behave like a coordinate too. Between two such pairs, and when there is none,
the rule is this:

- **Occupancy.** Plot two channels of a survey against each other and you get
  a curve — both are smooth functions of where the aircraft was, so the pair
  leaves most of the plane empty. Plot the coordinates against each other and
  you get the survey, which reaches nearly everywhere. So the pair is the one
  that fills its own bounding box, measured on a 32×32 grid over a sample of
  up to 8192 rows. Measured on the fixtures: easting against northing fills
  100 per cent, total count against radar altitude 13, line number against
  easting 3.

- **Squareness, as the tie-break.** Two pairs can fill the grid equally: on a
  north–south survey the easting is as constant along a line as the line
  number is, and both fill perfectly against the northing. They describe
  different shapes, though — 7,800 m of easting against 8,000 m of northing,
  where the line numbers span 390 of nothing. So the pair whose two ranges are
  closest in magnitude wins, which is a statement about units and needs no
  names. A twentieth of the occupancy scale per decade: decisive between two
  pairs that fill equally, far too small to promote a pair that does not.

- **Counters are excluded.** A column climbing by the same step every row is a
  fiducial or a record number. It correlates perfectly with position along a
  line, which is what makes it dangerous rather than merely useless.

- **Which of the pair is x** is a separate question. Past 360 the numbers are
  not degrees, and a header that names an axis decides. Otherwise latitude is
  the one that fits inside ninety when only one does; a UTM easting is the one
  inside 100,000–900,000 when only one is. Where both fit inside ninety — the
  ordinary case for a survey less than ninety degrees wide — a header decides
  again. Only then does the file's order stand — a tie-break, not a rule —
  which is why a headerless survey whose two coordinate columns both fit inside
  ninety can arrive transposed.

- **Lines are found the same way.** A column holding one value for a long run
  of readings and then another is the line number, and runs of it become
  features. The threshold is a sixteenth: a survey with more line changes than
  that is not lines, it is a counter. Without one, the readings are loose
  points.

The line number is not offered as a band — it would put a step function in
the color ramp and spend a channel on it — and the first band shown is the
first that is not a counter, because coloring a survey by its row index is a
picture of nothing.

What is not a number is kept. Comments become `comment` in the metadata and
title lines above the table `heading`. A header may stand behind a `#`, as GMT
and numpy write one, if it names both axes. A row of units under the header, or
a unit in brackets after a name, is the channel's unit. A column of words is
said of each reading, or of the line where the whole line has the same one; in
a column of numbers, the entries that are not (`<0.01`, `n/a`) are drawn as no
data and counted, with the first of them, as `not numbers in NAME`. A field in
quotes may have the separator in it.

EPSG:4326 is claimed only on a strict test: both bounds hold, the values carry
fractions, and each axis spans less than ninety degrees. Getting that wrong is
worse than not answering, since it puts a plausible latitude and longitude on
the status line for a place the survey has never been.

What it decided is in `:info`, and is worth a glance the first time a file is
opened:

    stored as text, 16000 readings on 40 lines, x=X y=Y (projected)

The word in brackets is how it knew: `degrees`, `projected`, or `spread` where
it fell back on which pair covers the most ground.

### The readout

There is no grid to sample, so the readout answers from the nearest reading
within three screen pixels of the cursor and says `--` beyond that. Between
two flight lines that is the honest answer, and it is what a
nearest-neighbor search with no limit would never give: it would report a
station half the window away, confidently.

### Colors that hide a reading

The background between readings means there is no reading, so a reading drawn
in the color of the background cannot be seen. `gray` starts at black and
`magma` within four of it: under either, the coldest line of a survey
disappears and looks like a gap. `viridis`, `turbo` and `coolwarm` start well
clear, and so does `gray` inverted. The color is the value and is not nudged.

### Limits

- A text file is read whole, and refused past 512 MB. A table that large
  wants to be a grid.
- The whole geometry is held in memory. There is no pyramid and no tile
  cache, so an enormous shapefile is bounded by RAM in a way no raster here
  is.
- Every point is transformed every frame. A per-feature bounding box would
  let most of them be skipped when zoomed in; whether that is worth having
  has not been measured.
- Z and M values are not drawn.

## LAS point clouds

Versions 1.0 to 1.4 and point formats 0 to 10, written from the ASPRS
specification. A cloud lands in the points model above as one feature holding
every point, never joined up, with these channels:

| Channel | In formats | |
|---|---|---|
| elevation | all | what is shown first |
| intensity | all | as stored, 0 to 65535 |
| classification | all | five bits before format 6, a whole byte from it on; the flags stored beside it are dropped |
| return number | all | |
| point source | all | the flight line, in most deliveries; user data in 1.0 |
| gps time - N | 1, 3 to 10 | seconds after N, the whole second of the first record |
| red, green, blue | 2, 3, 5, 7, 8, 10 | |
| near infrared | 8, 10 | |

GPS time is given from a base because channels are 32-bit floats: an adjusted
GPS time needs ten figures before the point and a float has seven, so stored
whole the times along a flight line would come out in steps of sixteen
seconds or more.
The base is in the channel's name, so the original is one addition away.

**A cloud past 2,000,000 points is thinned as it opens**, by taking every Nth
record, and `:info` says so on its `stored as` line:

    stored as LAS 1.2 format 1, every 20th of 40000000 points

The bound is what can be panned: a frame walks every point, at about 10 ms a
million. The stride is regular, so the same file always gives the same
points, and it is not fair to returns — the returns of one pulse are
consecutive records and a stride keeps whichever it lands on. A range, a
minimum or a maximum of a thinned cloud is of the points kept. The 40
million-point file above, 1.1 GB, opened in 0.6 s from the system's cache.

The coordinate system comes from the GeoTIFF keys or the WKT in the variable
length records, including the one 1.4 allows after the points; the header's
flag decides when both are there. From a compound system the horizontal half
is taken: the last `AUTHORITY` and the last `UNIT` in such a text belong to
the heights, and a cloud in meters with heights in feet would otherwise be
placed by the feet. Elevations are shown in whatever unit the file uses. That
is given as the channel's unit where the file states one for heights, by key
4099 or in the vertical half of the WKT, and not guessed from the ground's
where it does not.

The metadata has the header under the specification's names — the source, GUID,
system identifier, software and date, scale, offset, bounds and points by
return — then the variable length records, with up to 40 listed by user, number
and description. Those that are text are given: the area description, the class
names, the GeoTIFF citations, and any program's own if all of it is printable.
Extra bytes on each point are named with their type and are not drawn. 256 kB
of records are read at the most.

Points flagged as withheld are drawn. So are points classed as noise, which
can stretch the elevation range; `a` takes the range of what is in view.

Refused, each by name: LAZ, told by the top bit of the point format or by the
compressor's own record; a version, point format, record length or header
that the specification does not allow; a scale of zero, or one that puts
points past 10^12. A file cut off part way opens with the points that
arrived, and `:info` gives both counts.

What was tested: every point format, from fixtures written out of the
specification's tables; and one public file, PDAL's `1.2-with-color.las`,
1,065 points of format 3, against numpy reading the same bytes — nine channel
ranges and 99 single values, all equal. Since then eighteen public files of
versions 1.0 to 1.4, formats 0, 1, 3, 6 and 7, from NOAA's VDatum and PDAL's
collection. The ranges of elevation, intensity and class agree in all with the
points unpacked by a separate script, and the corner is GDAL's to within a
cell in the twelve whose system both can compute. One, a New Mexico tile whose
WKT gives its heights a foot of 1.0, was first placed eleven degrees north.
Waveform packets (formats 4, 5, 9 and 10) are skipped over and not read.

## ASEG-GDF2

The Australian standard for located survey data: a `.dfn` that names each
column and gives its Fortran format, and a `.dat` of fixed-width records with
no header. Naming either one opens the pair. The halves are matched by name,
and failing that by being the only `.dfn` or the only `.dat` in the
directory, since deliveries rename one without the other.

Every numeric format is read — `I`, `F`, `E`, `D`, `G`, repeated or not — with
`X` gaps stepped over. `A` and `L` columns are words, up to 16 of them: said of
the line where all of it has the same one, or of each reading in a file without
a line column. A repeated field is an array and becomes one channel an element,
`COND[1]` onward. `NULL=` is honored for every column, coordinates included: a
reading with no position is kept and not drawn. A field full of asterisks is no
value. `COMM` and any other record type are told from the readings by the name
they start with; the readings are the type with no name, or the one that has
coordinates in it, whether or not its records carry their type's name.

What the definition says after each format is in the metadata under the
column's name, as it was written, and `UNIT=`, `UNITS =` or `UNIT:` in it is
the channel's unit. `COMM` records, a `PROJ` record and any other kind that is
not a reading are there under their own names, the first 200 of them.

**The coordinate columns are chosen by name**, not worked out from the
numbers as they are for plain text: `EASTING`, `EAST`, `E`, `X` and their
partners first, then longitude and latitude, looking at the field name and
then at `NAME=`, with datum and grid (`EASTMGA56`, `GDA94LONG`) set aside.
A field called a latitude or a longitude stays one whatever its `NAME=` says.
Failing all of those, the first two names that begin alike and end in
`easting` and `northing`, or `longitude` and `latitude`: `heli_easting` and
`heli_northing`, where the helicopter and the loop below it have a position
each.
Where a file has both pairs the projected one is used and the other stays on
as channels. A file with neither is refused with the names it does have.

**Readings are split into lines** wherever the `LINE` column changes, so a
line flown twice is two. They are joined up only if the groups are thin, by
the same test the text reader uses: gravity stations delivered under one line
number are stations.

**When the definition is wrong about the widths** — it happens; the USGS file
this was tested on defines a column three wide and writes it eight — the
records are measured first. Records of exactly the defined length are cut by
width, the only way to read values that touch. Failing that, records with as
many blank-separated words as there are columns are read as words, and
`:info` says `.dfn widths wrong`. Failing that, short records are taken to
lack their last columns. Anything else is refused with both lengths.

The coordinate system is taken from the first of these that states one:

1. a `.prj` with the name of either half, or the only one there if its name
   begins theirs;
2. a `PROJ` record in the definition or the data, by the name of the system;
3. the coordinate columns' own words: `MGA` or `AMG` and a zone with a datum,
   or, for longitude, `GDA94`, `GDA2020` or `WGS84`.

An MGA zone with no datum anywhere in the definition is left unknown, since
GDA94 and GDA2020 are nearly two meters apart. Longitudes with no datum are
`degrees, datum not given`.

Limits: 48 channels, like every survey here. When there are more, columns
that stand alone are kept before arrays, so a 256-channel spectrum does not
crowd out potassium, and `:info` says `48 of 188 channels`. The text is read
through rather than held, so what is bounded is the readings, at 1 GB. A
500 MB file of 197,080 readings opened in 4 s.

What was tested: a 25 MB USGS airborne electromagnetic delivery, 9,854
readings on 3 lines, against numpy splitting the same text — the extent, 15
channel ranges and 136 single values, all equal. The attribute spellings in
the tests are modelled on published definitions.

Then twelve published pairs, eight of them airborne electromagnetics, most
from Geoscience Australia's `ga-aem`, and four the ASEG's own examples.
Up to twelve values in each were compared with the text split by a
separate script. They agree wherever the viewer lands on the reading asked
for, which `--goto` did not always do at the end of a line until later that day. Three more are
refused: a file of waveforms with no positions, and two examples whose
records do not follow their definitions. A `PROJ` record's projection
parameters are not used, only its name.

## ENVI, Esri, SRTM and Surfer: the plain arrays

Five families with one thing in common: once the header is understood, the
samples are one uncompressed array, and the sample at a band, column and row
is at an offset plus three strides. So there is one reader of samples,
`src/data/flat.c`, and each format is only the parser that finds those four
numbers — ERS above goes through it too. The strides are signed, which is all
that a file whose first row is the southernmost needs.

None of them has anywhere to keep an overview, so a zoomed-out view is drawn
from full resolution, as for an ERS grid.

### Two files, either of them

ENVI and the Esri `.bil` and `.flt` are a header beside a file of bare
numbers. Either half opens the dataset. From the header, the samples are
looked for under its own name with the extension replaced; from the samples,
the header is `survey.hdr` or `survey.img.hdr`, and has to read as one of the
two kinds. Nothing in the numbers says what they are, and they can begin like
anything — a flat gray of 50 is a row of digits — so a file called `.bil`,
`.bip`, `.bsq`, `.flt`, `.img`, `.dem`, `.dat`, `.raw`, `.bin` or `.envi` goes
by its header whatever it resembles, and any other name only when it resembles
nothing. A header with no samples to be found says which names were tried.

### ENVI

`src/data/envi.c`. Read: `samples`, `lines`, `bands`, `header offset`,
`data type`, `interleave` (all three), `byte order`, `data ignore value`,
`band names`, `data gain values` and `data offset values` (applied, band by
band, after the nodata test), `coordinate system string` and `map info`. Every
real type is read: 1, 2, 3, 4, 5, 12, 13, 14 and 15.

`map info` counts pixels from one, and 1.0 is the *outer corner* of the first,
so 1.5 is its center. A `rotation` is kept in the geotransform, so positions
are right; the picture is drawn in the file's own rows and columns. Its sense
was taken from GDAL, which agrees for square pixels. For pixels that are not
square GDAL 3.10 scales the two off-diagonal terms by each other's size and
ignores the rotation when moving the tie point, and this does neither. No
rotated file from ENVI itself has been put in front of either.

Where there is a coordinate system string it is believed over `map info`.
Without one, UTM and degrees on WGS 84, NAD83 and NAD27 become a code and
anything else is shown by name.

Refused: complex types 6 and 9, `file compression = 1`, frame offsets that are
not zero, and a header whose `file type` is TIFF.

Every other key is shown by `:info` as it stands: `description`, `sensor type`,
`acquisition time`, `wavelength`, `fwhm`, `geo points` and whatever else the
header has, and `map info` when no system was made of it. `reflectance scale
factor` and `x start` are shown and not applied. `bbl` is shortened to the bands
it marks bad. `data units` is the unit of every band. Bands with no `band names`
are called by their wavelength, `wavelength 865.21 nm`.

### Esri `.bil`, `.bip`, `.bsq` and `.flt`

`src/data/esri.c`. Read: `NROWS`, `NCOLS`, `NBANDS`, `NBITS`, `PIXELTYPE`,
`BYTEORDER`, `LAYOUT`, `SKIPBYTES`, `BANDROWBYTES`, `TOTALROWBYTES`,
`BANDGAPBYTES`, `NODATA`, `ULXMAP` with `ULYMAP`, `XDIM` and `YDIM`, and the
ASCII grid's keywords, which are what a `.flt` header uses. `NUMBERTYPE`,
which NOAA's ETOPO grids have in its place (`2_BYTE_INTEGER`, `4_BYTE_FLOAT`),
gives the size and the kind at once, and its integers are signed. `ULXMAP` is
the center of the upper left pixel; `XLLCORNER` is the outer corner of the lower
left one.

- **Integers are unsigned** unless `PIXELTYPE` says otherwise, or unless
  nodata is negative, which says it just as well. GTOPO30 is the case.
- **A `.flt` is float32.** Its header does not say so; the name or an origin
  written the ASCII grid's way does, unless there is a `NUMBERTYPE`.
- **Row padding is honored.** GDAL 3.10 ignores `BANDROWBYTES` and
  `TOTALROWBYTES`, so a padded file reads differently there.
- **Nodata is -9999 for a `.flt` that gives none**, as its description says,
  and for an ASCII grid. A `.bil` that gives none has none.

Any other keyword is shown by `:info`, in an ASCII grid's header too. Three of
them do something: `Units` is the unit of the bands, and `Projection GEOGRAPHIC`
with a `Datum` geotty knows is the system when there is no `.prj`, as in
WorldClim's headers. A `.stx` beside the samples is shown as a line of
statistics to a band; it does not set the stretch.

Refused: `NBITS` below 8, VAX floating point, and a row length shorter than
the samples in it.

### Esri ASCII grid

A keyword and a value to a line, then the numbers, north row first. Either
form of origin on either axis, `cellsize` or `dx` and `dy`, keywords in any
order and case, decimal commas, and `nan` or `-1.#IND` as no value. Rows may
be wrapped anywhere: the numbers are counted, not the lines.

It is text, so it is parsed whole when it is opened, into four bytes a cell:
25 million cells in 217 MB take 1.4 seconds. Past 512 MB it is refused with
the `gdal_translate` that makes something better. A header cannot ask for more
memory than twice the file's size, because a number takes two bytes to write.

### SRTM tiles

`src/data/hgt.c`. `N37W122.hgt` is big-endian 16-bit elevations and nothing
else, so this is the one reader chosen by name. The size then has to be 1201
or 3601 samples square. The position is the name's: the southwest corner
*sample* is on the whole degree, so the raster reaches half a sample past the
degree on every side. `N37W122.SRTMGL1.hgt` and `n37_w122_1arc_v3.hgt` are
understood. A renamed tile opens unplaced, and `:info` says why. -32768 is
nodata and the unit is meters.

### Surfer grids

`src/data/surfer.c`: `DSAA` (text), `DSBB` (version 6) and `DSRB` (version 7).
All three store the southernmost row first, and give the limits of the outer
*nodes*, which are pixel centers. A node is blank at or above 1.70141e38 — at
or above, not equal — except that version 2 of the `DSRB` layout made it an
equality with the value it records. `DSAA` is text and has the ASCII grid's
bounds. `:info` gives the limits of z the file states and, for version 7, a
rotation and a count of fault traces, neither of which is drawn.

### The `.prj`

Read beside the Esri and Surfer files. WKT, or the older ARC/INFO form of a
keyword to a line that GTOPO30 and the CGIAR copy of SRTM come with, of which
geographic and UTM become a code. Esri's WKT carries no codes; its
`WGS_1984_UTM_Zone_11N` family, the MGA zones and plain degrees are given
theirs, and only when the parameters beside the name compute the same ground.

### What was checked

Against GDAL 3.10.3, every sample, position and nodata value in 51
comparisons: ENVI in nine types and three interleaves, seven coordinate
systems, a big-endian file with an offset and a centered tie point, gains,
rotations, `.bil` in six types, the three layouts, a GTOPO30-style file,
`.flt` in both orders and both registrations, ASCII grids, both sizes of SRTM
tile, and the three Surfer forms. Forty-seven agree in every sample and to
1e-14 in position; the other four are the padded file and the three oblong
rotations described above. An ASCII grid and a Surfer 6 grid written by GMT
6.5 agree with the function they were made from.

Damage: 40,000 mutants of each of eight seeds under AddressSanitizer, with no
fault. All of that was written by GDAL, by GMT or by the tests from
the specifications.

Then real ones, at six cells each against GDAL 3.10, every value and position
equal: SRTM tiles from NASA's archive, viewfinderpanoramas, ArduPilot and
the AWS terrain set; Surfer 6, 7 and text grids, one written by Surfer 10; a
WorldClim `.bil`; ASCII grids from the USGS and the German weather service.
NOAA's ETOPO2 agrees with its own bytes at four places. An AVIRIS-NG scene, ENVI and
rotated, has GDAL's position; only its first 80 MB were fetched. Still not
seen: a `.flt` written by ArcGIS.

## GeoJSON, KML, GPX and WKT

Four ways of writing points, lines and polygons down as text. They fill the
same model as a shapefile — see [Points and lines](#points-and-lines) — and
four things are true of all of them:

- **A polygon is drawn as its rings**, holes included, each a line of its own.
  Nothing is filled. The points of a multipoint are never joined.
- **Numbers are fields; words are said of the feature**, as described in [What
  the file says in words](#what-the-file-says-in-words). A feature's numbers
  are given to every point in it. A point where a field has no value is drawn
  in the no-data color, not as nought. Forty-eight fields are kept and `:info`
  says `more not read` when there were others.
- **Heights are a field** where they are given and are not all nought: `z`,
  `altitude` in KML, `ele` in GPX. The measures of WKT are not read.
- **The first field shown is the first that says something**: not one that
  counts by the same step, as a record number does, and not one that never
  changes. `:band` chooses another.

A file is read whole and refused past 512 MB. One that stops short, or is
damaged part way, is read as far as it goes and `:info` says where that was:
`cut short at byte 81234`. A position the end of the file cut through is
dropped rather than believed.

### GeoJSON

RFC 7946, all seven geometry types: a `FeatureCollection`, a `Feature`, a bare
geometry, or any number of those one after another — newline-delimited, or an
RFC 8142 sequence, where a damaged record costs that record and not the rest.
Members may come in any order. Only numeric properties of the feature itself
are fields; text, truths, lists and nested objects are words, as is the
feature's `id`. Members of the collection that the RFC does not define, such
as `name` and `metadata`, are in the metadata, an object as `metadata/title`.

The system is WGS 84, which is what RFC 7946 says, with two exceptions. The
`crs` member of the 2008 specification is honored in each spelling met —
`EPSG:26911`, `urn:ogc:def:crs:EPSG::26911`, a URL — and a name with no code
in it is shown and not transformed. And a file that names no system and whose
coordinates cannot be degrees is left unknown: calling them WGS 84 would be
following the letter of the RFC to a wrong answer.

TopoJSON and the JSON an ArcGIS server answers with are recognized as JSON and
refused, with the `ogr2ogr` command that converts them.

### WKT in a table

Delimited text with a column of geometry, which is how a line or a polygon
comes down a pipe:

    ogr2ogr -f CSV -lco GEOMETRY=AS_WKT /vsistdout/ in.gpkg | geotty -

Comma, semicolon, tab or bar; quoted or not, since a geometry's own commas are
told apart by its brackets; with a header or without. The column is found by
what is in it. `SRID=26911;` in front, as PostGIS writes it, names the
system, and a file with two different ones is refused. Without it a CSV has
no way to say, so `EPSG:4326` is claimed on the same strict test the
delimited-text reader uses and nothing is claimed otherwise.

Curves — `CIRCULARSTRING` and what is built from it — are left out and
counted, because joining the control points of an arc draws a shape that is
not in the file. `ogr2ogr -nlt CONVERT_TO_LINEAR` makes lines of them. The
hexadecimal WKB that PostGIS prints when it is not asked for text is not read.

Lines above the table that begin with `#` are `comment` in the metadata.

### KML and KMZ

Points, lines, rings and `gx:Track`, wherever in the document they stand, with
the numbers in `Data` and `SimpleData` as fields. A KMZ is opened at the first
`.kml` in it, stored or deflated; an encrypted one is refused. Its checksum is
not verified. Styles, models and the per-point arrays of a track are passed
over. A network link is not followed, and `:info` counts them, because a file
that is nothing but links otherwise looks empty.

A placemark's name, description, snippet, address and times are its words, with
the text in its data; a track has the first and the last of its times. The
names and descriptions of the document, its folders, overlays and links are in
the metadata, in the file's order. Which folder a placemark is in is not kept.

### GPX

Waypoints are points, a route is a line, and a track is a line for each of its
segments, so the gap where a receiver lost the sky stays a gap. Every number
inside a point is a field — `ele`, `speed`, `hdop`, and whatever an extension
adds, `depth` or `hr`, by its own name — and so is a number that belongs to
the route or track. Names and comments are words even when they are digits.
A waypoint says its own words and time. A line says its own, the first and last
time along it, and the names of its points; the time of each point is not kept.
The creator and what is in `<metadata>` are in the metadata.

### What was checked

Files written by ogr2ogr (GDAL 3.9.0dev), read here and by Python's own
`json`, `csv` and `ElementTree`, and compared: a flight-line and a station shapefile, a survey boundary, and 300
generated features of every multi- and single geometry, each written as
GeoJSON, a sequence, CSV, KML and GPX as far as each format can hold them.
Every position equal to the last bit, every part and record number equal, and
no value different. `flight.geojson` renders to the same pixels as
`flight.shp`. A 93 MB GeoJSON of 6,979,331 points opens in 2.0 seconds.
31,187 randomly damaged copies of twelve of those files, under
AddressSanitizer: no fault, and the slowest took half a second.

Then real ones against OGR: Google's `KML_Samples.kml`, KML from the Census
Bureau, KMZ from an ArcGIS server and the National Hurricane Center, a dozen
GPX tracks including a Garmin's, and GeoJSON from the USGS, an ArcGIS server
and CARTO, which is PostGIS. The number of points agrees in all but two. OGR
counts five more in `KML_Samples.kml`, the outline of a ground overlay, which
is a picture and is not drawn here; and one fewer in a small test file.

## GeoPackage

An SQLite database in which three tables say which of the others are layers,
which column holds the shape, and what system it is in. `src/data/sqlite.c`
walks the database and `src/data/gpkg.c` reads what is in it. Nothing is
linked in: there is no SQL here, only the b-tree a table is kept in, its
overflow pages, and enough of `CREATE TABLE` to name the columns. Both are
written from the published descriptions, SQLite's "Database File Format" and
OGC 12-128r18.

What arrives is the model under [Points and lines](#points-and-lines): a
mark per point, a feature per line or ring, and a field per numeric column.
A row's values are given to every point of its shape.

### Several layers in one file

A dataset is one layer. The file's name alone is the first layer, in the
order `gpkg_contents` lists them, that has anything to draw; a colon and a
name is that one, wherever a dataset can be named:

    geotty survey.gpkg
    geotty survey.gpkg:flight survey.gpkg:stations
    :open survey.gpkg:flight

Case does not matter, and a name may hold spaces or colons of its own. A path
that opens as it stands is never taken apart. Where there is a choice the
status line names the layer shown, `:info` lists as many of the others as its
line holds, and asking for one that is not there lists them all:

    geotty: survey.gpkg:x: no layer called "x" -- it has flight, stations

So `geotty survey.gpkg:` is how to ask what is in a file.

### What is read

- Every geometry type of OGC 06-103 and the curves: points, lines, polygons,
  their collections nested up to 32 deep, compound curves, triangles and
  surfaces. Both byte orders. Heights and measures are stepped over, in the
  ISO spelling and in the older one PostGIS uses.
- **Arcs are drawn as chords** through the vertices the file has, and `:info`
  says how many.
- Columns declared as one of the standard's number types, or `BIGINT`,
  `NUMERIC` or `DECIMAL`. A NULL is a missing reading. Dates and text are words
  said of the shape. The row's key is not a field; when a layer has no numbers
  at all the key is offered, since it at least answers which feature is under
  the cursor. The first 48 are taken and `:info` says when there were more.
- The system: the EPSG code, and the definition when it is one geotty can
  compute with. Systems 0 and -1 are the standard's "undefined" and stay
  unknown.
- Rows with no shape, or an empty one, are skipped and counted.

What the file says of the layer is in the metadata: its identifier,
description and last change, the kind of shape, the names and descriptions in
`gpkg_data_columns`, and the documents of `gpkg_metadata` that are about this
layer or the whole file, up to 256 kB. So are the names and kinds of the other
layers. A unit in brackets in a column's name or title is the channel's.

### While something else is writing it

A program holding a GeoPackage open often leaves its changes in `FILE-wal`,
beside the database rather than in it, and the file alone is then the survey
as it was. The log is read too, up to its last finished transaction, and
`:info` says how many pages came from it. Both that file and `FILE-journal`
are watched, so a save is noticed wherever it lands. A rollback journal that
is still live means a write has not ended; that is said as `mid-write` and
not undone, because undoing it is writing.

A GeoPackage on standard input has neither beside it, and is what the
database holds.

### Damage

A page that cannot be used is passed over, the rest is drawn, and `:info`
counts what was lost. A file cut short opens if its first pages say what it
holds, which is how `ogr2ogr` writes one, and says `truncated`.

### What is refused

| | Told |
|---|---|
| raster tiles | `gdal_translate -of GTiff GPKG:FILE:TABLE out.tif` |
| MBTiles | `gdal_translate -of GTiff FILE out.tif` |
| SpatiaLite and other databases with shapes | `ogr2ogr -f GPKG out.gpkg FILE` |
| any other SQLite database | that it is not a GeoPackage |
| a layer that is a view, or a table without rowids | `ogr2ogr out.gpkg FILE LAYER` |
| text in UTF-16 | `ogr2ogr -f GPKG out.gpkg FILE` |
| a layer needing more than 4 GB in memory | `ogr2ogr -select` or `-spat` |

### What was checked

Against two shapefiles of real flight lines converted by `ogr2ogr` (GDAL
3.9): 2.9 and 7.0 million points, every coordinate and value the same as the
shapefile reader's, in 0.4 and 0.7 seconds. Against `ogr2ogr -f CSV` on
47,059 random points at page sizes of 512, 1024, 4096 and 65536, after rows had been
deleted: 188,236 numbers each and none different. Twenty-one geometry types
written by `ogr2ogr`, every vertex as written. A database SQLite had open in
write-ahead mode, with two transactions committed and a third not: 28,236
rows, the same as SQLite gave a second reader. 1,406 damaged copies under the
address sanitizer, with nothing found.

Nine GeoPackages of shapes from the QGIS project's own test data: in five the
number of points is OGR's, and the four refused have no shapes in OGR either.
Not checked: one written by ArcGIS; the 4 GB refusal, which no file was made
big enough to reach.

## NetCDF

This section is about both kinds of NetCDF file. A NetCDF-4 one is HDF5
underneath, and what is particular to that is under [HDF5](#hdf5).

NetCDF classic is read from its published specification in all three
versions: CDF-1, the 64-bit offsets of CDF-2 and the 64-bit counts of CDF-5.
What the arrays in it mean is decided by the CF conventions, by COARDS before
them, and by GMT's own rules for the grids it writes (`src/data/cf.c`).

**Which variables are shown.** Every numeric variable with two dimensions or
more, except those that describe others: anything named by a `bounds`,
`climatology` or `coordinates` attribute. One raster has one size, so the
variables shown are the ones that share a pair of dimensions — the pair best
known to be a map, and the largest of those. `:info` counts what is left over
(`; 2 more on other dimensions`); `gdal_translate NETCDF:"in.nc":name out.tif`
is the way to one of them.

**Bands.** Each variable is a band, and each index of its remaining dimensions
is a further one, named by the position along that dimension with its unit:
`t level=500 hPa`. A dimension with no positions is given by index from zero,
in brackets: `flux band[2]`. The limit is 9,999 bands; past it every variable
gets the same share and `:info` says `the first 4999 of each variable's bands`.
Positions (`nav_lat`), quality flags, precisions and uncertainties are listed
after everything else, so that a satellite's file opens on what it measured.
They are known by `standard_name`, by a unit of `degrees_north`, or by a name
such as `QF1`, `qa_value` or `sst_qc`, which is a guess.

**Times** are dates: `air 2013-01-01T06:00`, and the time of day only where
there is one. The calendars are CF's: standard (Julian to 4 October 1582),
proleptic Gregorian, Julian, 365, 366 and 360 days. A zone in the reference is
taken off, so dates are UTC. Months and years are the calendar's own, counted
whole from the reference; UDUNITS would make a month 30.44 days, which puts
monthly means on dates nobody meant. Half a month, a month without that day,
a date before the year 1, or a unit or calendar geotty does not know leaves the
number the file holds: `t2m time=6.5`.

**What `:info` shows.** The file's own attributes, then each variable's as
`air/long_name`, in the file's words and order. `units` is the unit of each of
a variable's bands. Fill values, scales and the attributes of a projection that
was understood are left out, being applied. A variable that is not drawn has a
line: type, shape, unit, and its values when there are eight or fewer, or the
first and last of a coordinate. That costs a read each, so it stops after 512
of them or 8 MB of chunks, and gives shapes alone from there. An attribute of
numbers is kept to 256 of them. An `actual_range` too small to be one is
ignored: NOAA's Colorado elevations have integers there labeled as doubles.

**Where it is.** The dimensions are matched to x and y by `axis`, `units`,
`standard_name` or name, and failing all four are taken to be the last two. They may
be in any order. A coordinate variable gives the centers of the cells, in both
of GMT's registrations; the picture's edge is half a cell further out, as GDAL
has it. Rows are turned so that north is up whichever way the latitudes run.
Positions have to be evenly spaced to within a twentieth of a cell, which
admits a Gaussian grid and refuses a stretched one. Uneven positions, and
positions given sample by sample in two-dimensional arrays, leave the grid
drawn but not placed, and the `stored as` line says why. With no
positions at all the first row is at the bottom, which is where GDAL and
ncview put it.

**The coordinate system.** Degrees are believed only when the units say
`degrees_east` and `degrees_north`, or say `degrees` of a `standard_name` that is a
longitude and a latitude. With no `grid_mapping` such a file is reported as
`degrees, datum not stated`. A `grid_mapping` variable is read for its
`crs_wkt`, `spatial_ref` or `epsg_code`, and otherwise for the CF parameters
of transverse Mercator, Lambert conformal, Albers, Lambert azimuthal and
cylindrical equal area, Mercator, stereographic and sinusoidal. Any other
method, or one that gives no ellipsoid, is named and not placed. Coordinates in
kilometers or feet are honored.

**What a number means.** `_FillValue` and `missing_value` are compared with
the stored number, then `scale_factor` and `add_offset` applied, in that order.
`_Unsigned` is honored. A file that declares no fill value has the library's
default one, except for bytes. `valid_range` is not applied.

**GMT's old grids**, one dimension called `xysize` and a handful of two-number
variables, are recognized and read, `node_offset` included: it decides there
whether `x_range` runs between nodes or edges. `gmt grdconvert` still writes
them as `=cf`.

**Refused**: a file with no variable of two dimensions — `ogr2ogr -f CSV`
turns a list of points into a table geotty reads — and one whose best variable
is cut short.

**Checked** against files written by the NetCDF library 4.8.1 and by GMT 6 and
read back by GDAL 3.10: a 517 by 300 grid at three times, a packed variable
and a three-band projected one agreed on every sample, on which were missing,
and on the geotransform to 5e-14. Four GMT grids, two of them one-dimensional
and one packed, agreed with `gmt grd2xyz` exactly in value and position. CDF-5
was compared with the same data in CDF-1, since that GDAL does not open it.
Every prefix of a file, and a file with each byte in turn spoiled, is run
by the suite. One point in each of the projections above agrees with
`cs2cs` to 1e-7 of a degree; a stereographic about 45 north did not, which is
why it is only named.

**And against real products**, up to six cells of a band and compared with
GDAL: NOAA's daily sea surface temperature, NCEP and ECMWF reanalyses, GPCP,
Coral Reef Watch, output of WRF, ROMS, CESM, NEMO and the Met Office, rotated
pole grids of CORDEX. Position and value agree, but for three differences
of convention: GDAL applies `valid_range` and this does not; a geostationary
grid is reported in the file's radians, where GDAL multiplies by the height of
the satellite; and a grid in kilometers is reported in kilometers.

What the files say was compared with `gdalmdiminfo` 3.10.3: in 98 of them, HDF5
included, every attribute is there with the same value. Dates were compared
with a script that counts days off one at a time, 20,000 of them in each of six
calendars.

There is no pyramid in the format, so a zoomed-out view of a large grid reads
all of it.

## HDF5

Read from the HDF5 File Format Specification 3.0, as much of it as a NetCDF-4
file uses and some way past. All variables go through the same rules as
NetCDF's, above; a group's name comes before a variable's, `Grid/precip`.

| Part | Read |
|---|---|
| superblock | versions 0 to 3, at the start or behind 512, 1024 or 2048 bytes |
| groups | symbol tables, compact links, links in a heap; hard links only |
| object headers | versions 1 and 2, continued or not |
| layout | compact, contiguous and chunked, message versions 1 to 4 |
| chunk indexes | version 1 B-tree, single chunk, implicit, fixed array, extensible array, version 2 B-tree |
| filters | deflate, shuffle, fletcher32, the last verified |
| types | integers of 1 to 8 bytes, IEEE 32- and 64-bit floats, either byte order; enumerations as their integers |
| attributes | numbers and strings, one or many, fixed and variable length, in the header, in a heap, or past 4 kB; of groups too |
| dimensions | dimension scales, as NetCDF-4 and `h5py` attach them |

A chunk that was never written is the fill value. Unpacked chunks are kept,
up to 128 MB of them, because a file stored as one chunk to a picture would
otherwise be inflated whole for every tile.

A plain HDF5 file, with nothing in it to say which way is east, opens
ungeoreferenced with its first row at the top. Its dimensions have no names, so
arrays of one shape are taken to lie over the same ones and become bands of one
picture. HDF-EOS keeps its grid's corners in a block of text that is shown and
not interpreted, so those open the same way.

A group's attributes are shown under its path, `what/source`, which is where
ODIM's radar volumes keep everything. Their `gain`, `offset` and `nodata` are
there too and are not applied. HDF-EOS's `StructMetadata` is shown a group to a
line. Attributes come in the order they were made, or by name where a heap holds
them and does not record it. Tables, references and opaque values are named
and not shown; a text cut into chunks is shown to the end of the first.

**Refused by name**: szip, n-bit, scale-offset, bzip2, LZF, LZ4, Blosc,
Zstandard and any other filter (`h5repack -f GZIP=4 IN OUT` rewrites the file);
chunks over 256 MB; floats that are
not IEEE single or double, bit fields and integers narrower than their bytes;
virtual datasets and samples in external files; more than 8 dimensions; a file
shorter than its superblock says. Soft and external links are passed over in
silence.

**Checked** against files the HDF5 library 1.12.2 wrote, value by value: 73
of them, covering every type above in both byte orders, every index above with
filters and without, partly written and grown afterward, 4-byte offsets, and
groups of 900 datasets. All agree. NetCDF-4 files from the
NetCDF library 4.8.1, plain, deflated, checksummed and big-endian, agree with
GDAL 3.10 on samples, missing samples and geotransform. One thing in them is not
in the specification: how the bitmap of an extensible array's pages is laid
out, which was found by a comparison that failed.

Damage was tried in memory under the address sanitizer. The first run found one
read outside an array, in the choice of variable; since that was fixed, 75,604
mutants of nineteen files have not crashed it, and every one ended, the slowest
in 1.4 seconds. The suite repeats a small part of it. Metadata checksums are not
verified.

Then real products, by value against GDAL: GPM's radar and IMERG, a VIIRS
channel from NOAA-20 behind its 1,024 bytes of XML, Sentinel-5P, GOES-16, and
weather radar volumes from KNMI and the Bureau of Meteorology. KNMI's and
Aura MLS's are in the layout of HDF5 before 1.6.3. No ICESat-2, SMAP or
MODIS file: those need an account.

## What is not read

Not a list of everything in the world — a list of what is deliberately absent
and what to do instead.

| Not read | Instead |
|---|---|
| WebP, JPEG 2000, JPEG XL, LZMA, CCITT compression | `gdal_translate -co COMPRESS=DEFLATE` |
| signed samples of an odd width | `gdal_translate -ot Float32` |
| palette and YCbCr color | this is a scalar viewer; convert or pick a band |
| LAZ point clouds | `laszip -i in.laz -o out.las`, or `pdal translate in.laz out.las` |
| well logs (`~Version` text, also `.las`) | nothing: a log has a depth and no place on a map |
| GeoPackage raster tiles, MBTiles | `gdal_translate -of GTiff in.mbtiles out.tif` |
| MapInfo TAB, TopoJSON, Esri JSON, GML, Esri geodatabase | `ogr2ogr -f GPKG out.gpkg in.tab` |
| ECW, MrSID, JPEG 2000, GRIB, HDF4 | `gdal_translate -of GTiff in.jp2 out.tif` |
| everything in the refusal table above | the message names the fix where there is one |

GDAL and PROJ are companion programs here, not dependencies. Nothing needs
them to launch or to display a raster; they are what converts the file this
cannot open into the one it can.

    gdal_translate -co TILED=YES -co COMPRESS=DEFLATE in.tif out.tif
    gdaladdo -r average out.tif 2 4 8 16

The second line is worth running on anything large.

## Bands

A TIFF with more than one sample per pixel opens as a multi-band raster and
one band is shown at a time — this is a scalar viewer, and three bands are
three surveys rather than a color. `:band N` picks one, the status line
carries `b2/4` while there is a choice to make, and `:info` lists the count.
`.gty` stores one band and always has.

ERS is multi-band by design — a radiometric survey is potassium, uranium,
thorium and total count in one array — and it names them. `:info` gives the
name beside the index, because "showing 3 of 4" is an index and the question
somebody has is whether it is thorium:

    4 bands, showing 3, Thorium

The names come from the `BandId` blocks in the order the bands are stored. A
format with no names for its bands answers none, rather than answering
"band 3" — which would be the index dressed up as a name.

A name picks a band too, and part of one is enough when it names only one:
exact first, then anywhere in the name, because what tells two channels apart
is usually in the middle -- `raw_mag` against `comp_mag`. `:band mag` on a
database with six such channels says there are six rather than choosing.

## Reporting

`:info` (or `geotty --print info`) says what the reader found. The `stored as`
line names the container and how the pixels are packed inside it; the line
under it names the geometry the viewer gathered them into. Measured, not
supposed — these are the real outputs for four files written by
`gdal_translate`:

    stored as geotty raster v1, tiles 256x256
    stored as TIFF, tiles 256x256, deflate, float predictor
    stored as TIFF, strips 64x64, LZW, differenced
    stored as BigTIFF, tiles 256x256, uncompressed

    read in 256x256 tiles, 3 pyramid levels
    read in 256x256 tiles, 1 pyramid level (no overviews)

A file written with `-co BLOCKXSIZE=16 -co BLOCKYSIZE=16` and given
overviews by `gdaladdo -r average gtc.tif 2 4` reports
`stored as TIFF, tiles 16x16, uncompressed` over
`read in 256x256 tiles, 3 pyramid levels` — the two lines disagreeing is the
gathering working, not a fault.

Both lines are assembled from what was actually parsed rather than from the
file's name, so they are worth reading first when a file behaves
unexpectedly.

## Adding a format

A reader is not finished until it has its page: an entry in `src/app/words.c`
and a row in `:h formats`. `tools/wordcheck.py` fails until both are there.

`gty_raster` is the whole interface: dimensions, bands, datatype, nodata,
geotransform, CRS, and a windowed read. A reader adapts its source format to
that and registers a magic-byte signature in `gty_raster_open`. Nothing above
`src/data` knows which reader answered — which is the point, and is what
keeps a format from deciding the architecture.
