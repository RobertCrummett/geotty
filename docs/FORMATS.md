# What geotty reads

Nine kinds of file open today. Seven are grids: geotty's own `.gty`
container; TIFF — classic or BigTIFF, plain or GeoTIFF; the ER Mapper `.ers`
pair; Geosoft's two, the `.gdb` databases and the `.grd` grids; NetCDF; and HDF5. Two are
not grids at all: ESRI shapefiles and delimited text, which hold the readings
a grid was made from — flight lines, gravity stations, soil samples — and are
drawn where they were taken rather than interpolated onto a raster first.

Nothing was linked in to do any of them. Every reader is in this repository,
and so are the LZW, Deflate, PackBits and JPEG decoders three of them use.

The two Geosoft formats have their own documents, because both were worked out
by reading files rather than from a specification and what matters about them
is which parts are certain: [`docs/GDB.md`](GDB.md) and
[`docs/GRD.md`](GRD.md).

This document is the detailed reference: which bytes are looked at, which
tags are honored, what is refused and what the refusal says. The byte-level
layout of `.gty` itself is a separate document,
[`docs/FORMAT.md`](FORMAT.md), because that one is a specification somebody
might implement against and this one describes a reader.

For the two-paragraph version, `geotty --help formats` (or `:h formats` inside
the viewer) says the same thing at the length somebody wants while a file is
refusing to open.

## Choosing a reader

Formats are told apart by their first bytes, never by the name. A GeoTIFF may
be called `.tif`, `.tiff`, `.gtiff`, `.ovr` or nothing at all, and a file with
the wrong extension should still open.

| First bytes                            | Reader                      |
|----------------------------------------|-----------------------------|
| `GEOTTYRS`                             | `.gty` (`src/data/native.c`) |
| `II` or `MM`                           | TIFF (`src/data/geotiff.c`) |
| `CDF` and a version byte               | NetCDF classic (`src/data/netcdf.c`) |
| `89 48 44 46 0D 0A 1A 0A`, first or after 512 bytes | HDF5, NetCDF-4 (`src/data/hdf5.c`) |
| `!CBD`                                 | GDB (`src/data/gdb.c`)      |
| a whole header that is possible        | GRD (`src/data/grd.c`)      |
| `DatasetHeader` in the first kilobyte  | ERS (`src/data/ers.c`)      |
| `00 00 27 0a` and version 1000         | shapefile (`src/data/shp.c`)|
| printable text with enough digits in it | text (`src/data/xyz.c`)    |

A Geosoft grid is the one that cannot be told by a signature: its first field
is an element size, so a compressed grid of 4-byte samples begins `04 04 00
00`, which is a number. Detection needs 516 bytes: it parses the 76 bytes of
header fields and asks whether every one of them is possible together, and
for a compressed grid it also requires the one real magic word the format has
— at offset 512, where the first block starts. It is tried before ERS because
ERS is recognized by text anywhere in the first kilobyte, which is the looser
test of the two.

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
and the message says what the file appears to be. Twenty-four signatures,
in `looks_like()` in `src/data/raster.c`:

| Appears to be | Signature | Advice |
|---|---|---|
| a PNG | `89 50 4E 47 0D 0A 1A 0A` | convert |
| a JPEG | `FF D8 FF` | convert |
| a GIF | `GIF8` | convert |
| GRIB | `GRIB` | convert |
| FITS | `SIMPLE` | convert |
| a Surfer ASCII grid | `DSAA` | convert |
| a Surfer 6 binary grid | `DSBB` | convert |
| a Surfer 7 binary grid | `DSRB` | convert |
| an ESRI ASCII grid | `ncols`, `NCOLS` | convert |
| a zip archive | `PK\x03\x04` | unpack first |
| gzip-compressed | `1F 8B` | unpack first |
| bzip2-compressed | `BZh` | unpack first |
| xz-compressed | `FD 37 7A 58 5A` | unpack first |
| zstd-compressed | `28 B5 2F FD` | unpack first |
| a 7-zip archive | `7z\xBC\xAF` | unpack first |
| a PDF | `%PDF` | none |
| XML | `<?xml` | none |
| HTML — a failed download, perhaps | `<!DOC`, `<html` | none |
| a Windows program | `MZ` | none |
| an ELF binary | `7F ELF` | none |
| a damaged shapefile | `00 00 27 0A` | it arrived damaged |
| a GeoPackage or SQLite database | `SQLite format 3` | convert to a vector format geotty reads |

Anything unrecognized whose first eight bytes are printable ASCII is reported
as `text`, which is most of the way to knowing what to do with it: most
remaining grid formats are somebody's own plain-text layout. Anything else is
reported by its first four bytes in hex, because four bytes somebody can look
up beat a refusal with no evidence in it.

The five kinds of advice produce five messages. Where converting would
help, the command is spelled out with this file's name already in it — a
suggestion you have to assemble is a suggestion you have to think about:

    geotty: survey.png: not a raster this program reads -- it looks like a PNG.
    gdal_translate -of GTiff survey.png out.tif converts most things

    geotty: survey.tif.gz: not a raster this program reads -- it looks like
    gzip-compressed, so unpack it first

    geotty: survey.tif: not a raster this program reads -- it looks like HTML --
    a failed download, perhaps

The two vector rows carry their own advice. A file that begins like a
shapefile but stops before its header ends is reported as one that arrived
damaged rather than as a format this program does not read, and a GeoPackage
or SQLite database gets the `ogr2ogr` command that would convert it, with
this file's name already in it.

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
| `GDAL_METADATA` | 42112 | a band's scale and offset, and nothing else in it |
| `GDAL_NODATA` | 42113 | nodata value |

`PhotometricInterpretation` (262) is recognized by the container and never
consulted by the raster builder. This is a scalar viewer: what a band *means*
is the colormap's business and the user's, not the file's.

### Sample model

- **Widths**: 8, 16, 32 and 64 bits. Anything else is refused as
  `N bits per sample`. Sub-byte and 24-bit samples are not read.
- **Formats**: `SampleFormat` 1 (unsigned), 2 (signed) and 3 (floating
  point). A file with no `SampleFormat` is treated as unsigned, which is what
  the specification says. Floating point is accepted at 32 and 64 bits only.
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
  not reported as a short one. Nothing further is done with them: a sparse
  *compressed* block has a byte count of zero, the read fails, and the tile
  becomes nodata, which is the right picture by an accident of the failure
  path; a sparse *uncompressed* block would be read from offset zero, which
  is the TIFF header. No such file has been put in front of it. Worth
  knowing before one is.

### Compression

| `Compression` | Meaning |
|---:|---|
| 1 | none |
| 5 | LZW |
| 7 | JPEG: baseline, eight bits a sample, one to four components. What an aerial photograph is delivered in |
| 8 | Deflate, as the TIFF supplement defines it |
| 32946 | Deflate, under the older private tag; files in the wild use both |
| 32773 | PackBits, which software that treats a grid as a picture writes — every GeoTIFF of the USGS GeoDAWN survey is one |

Anything else is refused, and the message carries the command that would fix
it rather than making you look it up:

    compression 7 is not supported -- gdal_translate -co COMPRESS=DEFLATE
    will make a readable copy

JPEG (7), ZSTD (50000), LERC and the rest fall here today.

Predictors 1 (none), 2 (horizontal differencing) and 3 (floating-point
predictor) are all undone. The floating-point predictor is the awkward one:
the bytes arrive as planes holding every sample's most significant byte, then
every sample's next byte, and so on, so a sample is reassembled big-endian
first and then reordered.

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

and geotty applies it, band by band, so the readout, the range and the color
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
| `N bits per sample` | not 8, 16, 32 or 64 |
| `N-bit floating point` | floating point at a width other than 32 or 64 |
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

Bounded rather than trusted: 512 entries, keys of 96 bytes, values of 160,
eight levels of nesting, and a megabyte of header in total. A `.ers` larger
than that is not a header, and the refusal says so.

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

Rotation is not applied. `CoordinateSpace.Rotation` lands in the header table
like every other key and nothing reads it, so a rotated ERS is drawn north-up.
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

Two of the seven readers produce no samples on a grid at all, and the model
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

**Fields are bands.** A survey's columns are exactly what `nbands` already
means to the rest of the program, so `:band` selects a channel here too and
`:info` names it. None of that had to be written twice, and that
correspondence is the reason the raster face works at all.

What does not carry over: there are no tiles, so the hillshade, the contours
and the histogram have nothing to work from, and `a` goes through
`gty_render_vector_percentiles` — the readings inside the window rather than a
resampled view. Before that existed the key was silently a no-op, which is the
worst way for a key to be broken.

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

Z and M values are not read. They sit after the XY array, so the layout up to
the XY array is all that matters, which is why the Z and M variants share
their plain counterparts' code.

Parts are separate features rather than one: joining the last point of one to
the first of the next would draw a line across the survey that is not in the
file.

Attributes are per shape, and each numeric (`N` or `F`) field of the `.dbf`
becomes a band, copied down onto every point of its shape. That is what makes
a line-number field color a whole line. A `.prj` is read for the last
`AUTHORITY["EPSG","nnnn"]` in it; failing that, the first quoted name, so the
readout can at least say which system the numbers are in.

Shapes are counted rather than trusted: a shapefile with a gap in its record
numbering would otherwise read the wrong row of the table.

### Delimited text

Comma, tab, semicolon, bar or whitespace; header or no header. The delimiter
is chosen by consistency rather than frequency — a file of decimal-comma
numbers separated by semicolons has more commas than semicolons on every line,
and only the semicolon count is the same on all of them.

**Which columns are the coordinates is worked out from the numbers, not from
their names and not from their order.** Neither can be relied on: the same
survey arrives as `X,Y` or `EASTING,NORTHING` or `E,N` or nothing at all, in
any order, and a reader that needs to be told needs a flag per file.

The rule, and why it works:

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

- **Which of the pair is x** is a separate question. Latitude is the one that
  fits inside ninety when only one does; a UTM easting is the one inside
  100,000–900,000 when only one is. Where both fit inside ninety — the
  ordinary case for a survey less than ninety degrees wide — a header
  decides: a column named for northing or easting takes that axis. Only
  then does the file's order stand — a tie-break, not a rule — which is why
  a headerless survey whose two coordinate columns both fit inside ninety
  can arrive transposed.

- **Lines are found the same way.** A column holding one value for a long run
  of readings and then another is the line number, and runs of it become
  features. The threshold is a sixteenth: a survey with more line changes than
  that is not lines, it is a counter. Without one, the readings are loose
  points.

The line number is not offered as a band — it would put a step function in
the color ramp and spend a channel on it — and the first band shown is the
first that is not a counter, because coloring a survey by its row index is a
picture of nothing.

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

### Limits

- A text file is read whole, and refused past 512 MB. A table that large
  wants to be a grid.
- The whole geometry is held in memory. There is no pyramid and no tile
  cache, so an enormous shapefile is bounded by RAM in a way no raster here
  is.
- Every point is transformed every frame. A per-feature bounding box would
  let most of them be skipped when zoomed in; whether that is worth having
  has not been measured.
- Z and M values are not read, and neither is any string field of a `.dbf`.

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
is a further one, named by the position along that dimension: `t2m time=6`,
`t level=500`. The number is the one the file holds, so a time counts whatever
its `units` count. A dimension with no positions is given by index from zero,
in brackets: `flux band[2]`. The limit is 9,999 bands; past it every variable
gets the same share and `:info` says `the first 4999 of each variable's bands`.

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
cylindrical equal area, Mercator, stereographic about a pole and
sinusoidal. A stereographic centered anywhere else, any other method, or one
that gives no ellipsoid, is named and not placed. Coordinates in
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
by the suite. Rotated-pole and geostationary grids open and are named, and no
real one has been tried. One point in each of the projections above agrees with
`cs2cs` to 1e-7 of a degree; a stereographic about 45 north did not, which is
why it is only named.

There is no pyramid in the format, so a zoomed-out view of a large grid reads
all of it.

## HDF5

Read from the HDF5 File Format Specification 3.0, as much of it as a NetCDF-4
file uses and some way past. All variables go through the same rules as
NetCDF's, above; a group's name comes before a variable's, `Grid/precip`.

| Part | Read |
|---|---|
| superblock | versions 0 to 3, at the start or behind 512 bytes |
| groups | symbol tables, compact links, links in a heap; hard links only |
| object headers | versions 1 and 2, continued or not |
| layout | compact, contiguous and chunked, message versions 3 and 4 |
| chunk indexes | version 1 B-tree, single chunk, implicit, fixed array, extensible array, version 2 B-tree |
| filters | deflate, shuffle, fletcher32, the last verified |
| types | integers of 1 to 8 bytes, IEEE 32- and 64-bit floats, either byte order; enumerations as their integers |
| attributes | numbers and strings, fixed and variable length, in the header or in a heap |
| dimensions | dimension scales, as NetCDF-4 and `h5py` attach them |

A chunk that was never written is the fill value. Unpacked chunks are kept,
up to 128 MB of them, because a file stored as one chunk to a picture would
otherwise be inflated whole for every tile.

A plain HDF5 file, with nothing in it to say which way is east, opens
ungeoreferenced with its first row at the top. Its dimensions have no names, so
arrays of one shape are taken to lie over the same ones and become bands of one
picture. HDF-EOS keeps its grid's corners in a block of text that is not
interpreted, so those open the same way.

**Refused by name**: szip, n-bit, scale-offset, bzip2, LZF, LZ4, Blosc,
Zstandard and any other filter (`h5repack -f GZIP=4 IN OUT` rewrites the file);
chunks over 256 MB; layout versions 1 and 2, from before HDF5 1.6.3; floats that are
not IEEE single or double, bit fields and integers narrower than their bytes;
virtual datasets and samples in external files; more than 8 dimensions; a file
shorter than its superblock says. Soft and external links, and attributes
over 4 kB kept in a heap of their own, are passed over in silence.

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

No satellite product has been opened: only what the libraries and GMT write.

## What is not read

Not a list of everything in the world — a list of what is deliberately absent
and what to do instead.

| Not read | Instead |
|---|---|
| JPEG, ZSTD, LERC, CCITT compression | `gdal_translate -co COMPRESS=DEFLATE` |
| sub-byte and 24-bit samples | `gdal_translate -ot Float32` |
| palette and YCbCr color | this is a scalar viewer; convert or pick a band |
| GeoPackage, GeoJSON, KML, MapInfo TAB | `ogr2ogr -f "ESRI Shapefile" out.shp in.gpkg` |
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

`gty_raster` is the whole interface: dimensions, bands, datatype, nodata,
geotransform, CRS, and a windowed read. A reader adapts its source format to
that and registers a magic-byte signature in `gty_raster_open`. Nothing above
`src/data` knows which reader answered — which is the point, and is what
keeps a format from deciding the architecture.
