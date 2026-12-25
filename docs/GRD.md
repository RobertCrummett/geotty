# Geosoft .grd, as far as it is understood

A different format from the `.gdb` databases in [GDB.md](GDB.md) and a far
simpler one. `src/data/grd.c` reads it.

The layout below was read out of one file: NRCan's *Abitibi, QC-ON — 50 m —
MAG — Residual Total Field*, Open File 6563, published 2021-12-14. Every field
named as **checked** was confirmed against it; every field named as
**inferred** was not, and the reader refuses the forms that depend on those
rather than guessing. That refusal is the point of writing this down.

## Header

512 bytes, little-endian, no magic number. The first field is an element
size, so a compressed grid of 4-byte samples begins `04 04 00 00` — 1028,
which is 4 with the compression bit at 1024 set. It is a number, not a
signature, which is why detection parses the 76 bytes of header fields and
asks whether every one of them is possible together.

| offset | type | field | value seen | relied on |
|---|---|---|---|---|
| 0 | int32 | `ES` element size, +1024 when compressed | 1028 | **checked** |
| 4 | int32 | `SF` what the elements are | 2 | **checked** for 2 = IEEE only |
| 8 | int32 | `NE` elements per vector (columns) | 774 | **checked** |
| 12 | int32 | `NV` vectors (rows) | 645 | **checked** |
| 16 | int32 | `KX` 1 when vectors run along +x | 1 | **checked** for 1 |
| 20 | double | `DE` spacing along a vector | 800 | **checked** |
| 28 | double | `DV` spacing between vectors | 800 | **checked** |
| 36 | double | `X0` center of the first sample of the first vector | 962746.875 | **checked** |
| 44 | double | `Y0` | 926296.875 | **checked** |
| 52 | double | `ROT` degrees | 0 | inferred |
| 60 | double | `ZBASE` | 0 | inferred |
| 68 | double | `ZMULT` | 1 | inferred |

| 76 | char[48] | label | empty | shown |
| 124 | char[16] | map number | empty | shown |
| 140 | int32 ×4 | codes: projection, units of x, y and z | 0 | shown as numbers |
| 156 | int32 | `NVPTS` cells with a value | 971769 | shown |
| 160 | float ×4 | minimum, maximum, median, mean | 1.2959 … | shown |
| 176 | double | variance | 0.0897 | shown |

From 76 on is what the grid says rather than where it is, and `:info` lists
what is filled in. The statistics were checked against the `.gi` beside the
same grids. A writer that did not work them out leaves four copies of the
dummy. No file seen has a label or a code, so those rows are Geosoft's
description and not a measurement.

## The `.gi`

An OLE compound document. Its name for the coordinate system is found by a
tag, and its registry by another: `REG `, sixteen bytes on `VV  `, and sixteen
after that the first of a run of 256-byte records, `KEY\0VALUE\0`. Streams are
cut into 64-byte sectors with other streams between them, so records are
looked for every 64 bytes. `:info` lists them, less the `LOC_` ones, which are
the geometry over again; the header's statistics are then left out, being the
same to fewer digits.

A grid without its `.xml` is placed from the name alone when the name is a UTM
zone or a datum EPSG has a number for.

The metadata object in the same document is compressed and holds a schema and
statistics in the files seen; there was no title or unit in it, and it is not
read.

`SF` is read as a type code with 2 meaning IEEE. Only `ES 4, SF 2` has been
seen, so only that is read; anything else is refused by name. Integer grids
almost certainly work by the obvious reading of `ES` and `SF`, and "almost
certainly" is not a thing to draw a survey from.

`ROT`, `ZBASE` and `ZMULT` are refused when they are not the identity. The
meaning of the scaling is presumably `ZBASE + ZMULT × sample`, and if the
inverse were meant instead the picture would be wrong in a way nobody would
notice — every value plausible, every anomaly in the wrong place.

## The samples

The first vector is the **southernmost**, so the rows arrive bottom-up and the
reader walks them backward. `X0`/`Y0` name the center of a sample, so the
geotransform origin is half a cell out and the height of the grid up:

```
    origin = (X0 − DE/2,  Y0 + (NV − ½) · DV)
    pixel  = (DE, −DV)
```

**Checked**: the extent that produces agrees with the lon/lat bounding box in
the `.xml` beside the file, and the picture is the Abitibi belt the right way
up.

The dummy is `−1e32` for 4-byte reals — bytes `ae c5 9d f4`, which is exactly
what `-1.0e32f` encodes to. It is reported as the raster's nodata rather than
turned into NaN by the reader, so `:info` says what the file says.

## Compression

When `ES` has the 1024 bit, the data at 512 is a block index and a run of
compressed blocks:

```
    512   int32  0xf8e7d8c7        the one real signature in the format
    516   int32  version           2
    520   int32  nblocks           31
    524   int32  rows per block    21
    528   int64  offset[nblocks]   absolute, into the file
```

Each block is the 8-byte Geosoft sentinel `0f 0e ff fe 12 34 56 78`, two
int32s (`2` and `1` in every block of the file seen, and not needed), then a
**zlib stream** — the same deflate `util/inflate.c` already reads for TIFF.
It inflates to exactly `rows × NE × ES` bytes, the last block holding the
remainder. All 31 blocks of the file seen inflate to 65,016 bytes, or 46,440
for the last, and the concatenation is 1,996,920 bytes = 774 × 645 × 4.

This is **not** the LZRW1 "Speed" compression that `.gdb` uses. The two
formats share the sentinel and the family of `c? d? e? f?` magic words and
nothing else. `SPEED_MAGIC` does not appear anywhere in the grid.

## What was checked, end to end

The C reader and an independent decode written in Python — different code,
different inflate, different path into the viewer — render the same file to
**byte-identical PNGs**. That is the strongest statement available here: it
says the layout above is right, not merely that it is self-consistent.

The Python decode is `tools/grd2ers.py`; it converts a grid to the flat float
and header pair that `gty_ers_open` reads, which is how the file was looked at
before the reader existed.

## Cost

A block is whole rows, and a tile is 256 columns wide, so a tile inflates the
full width of the grid to keep 256 columns of it. For the 774 × 645 file that
is twelve tiles inflating 132 blocks — 8.4 MB to keep 2 — and drawing the
whole raster costs 47 ms more than reading the same samples flat: 106 ms
against 59 for an ERS copy of it, ten whole runs of each.

The trade goes the wrong way for a grid tens of thousands of columns wide. The
fix is a tile as wide as the grid and as tall as a block, which makes the two
units the same thing; it waits for a file that shows the problem, because it
also makes a tile megabytes and that costs something in the cache.

## What is missing

- integer and 8-byte grids (`ES` 1, 2, 8; `SF` other than 2)
- `ZBASE`/`ZMULT` scaling
- rotated grids
- column-oriented grids (`KX` −1)
- the projection, when a file turns out to carry one in the header tail

Every one of them is refused by name, with the file's own numbers in the
message, so a file that needs one arrives as a request rather than as a
mystery.
