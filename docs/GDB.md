# Geosoft .gdb, as far as it is understood

Oasis montaj's database format is undocumented and none of what follows came
from Geosoft. It was worked out by comparing files whose contents were known
against the bytes on disk — the reverse-engineering in
[pygdb](https://github.com/jcapriot/pygdb), an unaffiliated project that generated controlled fixtures through Geosoft's own
Python API and diffed them. `src/data/gdb.c` is a reimplementation of the read
half of that work in C.

This file records two things: what the reader relies on, and how sure each
part is. The second half matters more than the first. A reader built on
inference should say which of its beliefs are inference, so that when a file
fails there is a list of suspects rather than a shrug.

## What a database is

Not a raster. A table:

- **lines** — survey or flight lines, one per traverse
- **channels** — the columns: position, the measurements, altitude, time
- **blocks** — one channel of one line, which is the unit stored and the unit
  read

Nothing in it is on a grid, which is the whole reason gridding is part of
opening one. See "Gridding" below.

## Layout

### Header

| offset | field | relied on |
|---|---|---|
| 0 | `!CBD` | yes, as the magic |
| 88 | int32 line capacity | no |
| 92 | int32 channel capacity | **yes** — the stride below |
| 100 | int32 page size | no; pages are found by magic instead |
| 120 | int32 compression: 0 none, 1 Speed, 2 Size | shown, not acted on |

The channel capacity is the one field the reader cannot do without, and it
refuses the file by name when it is missing rather than guessing.

### Pages

The file is a heap of pages, each starting `cc cc 00 ff`. Pages are located by
scanning for that rather than by walking an index: the allocation structures
are not decoded, and a scan finds every block whether or not it is reachable
from an index we would have had to guess at.

A page holding channel data carries, from its start:

| offset | field |
|---|---|
| +12 | int32 symbol id |
| +24 | int32 uncompressed size |
| +28 | int32 compressed size |

and then, depending on whether the block is compressed:

- **uncompressed** — the double `1.0` somewhere in the next forty bytes, then
  int32 row count, int32 type code, then the elements.
- **compressed** — `1.0` at exactly +40, int32 row count and type code, then
  an eight-byte sentinel `0f 0e ff fe 12 34 56 78`, an int32, an int32 that is
  1 for zlib and otherwise Speed, and then the payload at +72.

The sentinel is what makes this safe: a nonzero compressed size is only a hint
(an uncompressed block spanning several pages records its byte size there
too), so the compressed shape is tried first and rejected cleanly when the
sentinel is not there.

### Which line and which channel

The symbol id at +12 packs both:

    symbol_id = line_index * channel_capacity + channel_index

**This is the load-bearing fact of the whole reader.** It is read out of the
file rather than inferred from the order blocks appear in, which in real files
is not the order anybody would guess. A reader that assigned blocks by
ordering would produce a picture — of the wrong channel.

### Descriptors

Channels and lines are declared in 128-byte records that share a layout:

| offset | field |
|---|---|
| +0 | name, NUL-padded to 64 bytes (Geosoft's `DB_SYMB_NAME_SIZE`) |
| +76 | int16 category |
| +100 | the double `1.0` — channels only |
| +110 | int16 values per row |

A channel's category is its type code; a line's is 100 or 200. Channel records
are found by scanning for the `1.0` and stepping back 100 bytes, then
validating: the name must be an identifier, the rest of the 64-byte field must
be NUL, and the type must be legal. That validation is what rejects the false
positives — raw float data does contain the bytes of 1.0 — and across the
fixture corpus it rejects all of them.

Line records lack the `1.0`, so they cannot be anchored the same way. They are
found by their shape and then filtered to the 128-byte alignment the channel
table turned out to use. That filter was described here as the check that
separates a real line record from the same shape occurring by chance, and the
measurement retracts it: on the only real survey to hand — 635 MB of GeoDAWN —
it rejected none of the 280 candidates. It is kept because the format permits
the shape it defends against and one line record invented out of ordinary
text would be a whole survey line that does not exist — not because it has
been seen to work. `docs/TESTING.md` has the numbers.

### Types

Ten scalar codes, 0–9: int8, uint16, int16, int32, float32, float64, uint8,
uint32, int64, uint64. A **negative** code is a fixed-width NUL-terminated
string channel whose width in bytes is the magnitude of the code.

Each type has a no-data value, and these are part of the format rather than a
convention — Geosoft's own reader surfaces them as no-data:

| type | dummy |
|---|---|
| int8 | −127 |
| uint8 | 255 |
| int16 | −32767 |
| uint16 | 65535 |
| int32 | −2147483647 |
| uint32 | 4294967295 |
| int64 | INT64_MIN |
| uint64 | UINT64_MAX |
| float32, float64 | −1e32 |

So an unsigned byte channel really does lose the value 255. The floating dummy
is tested with a tolerance rather than for equality: a float32 −1e32 widened to
double is −1.00000002e32, not the same number, and no real measurement is
anywhere near either.

The first row of a channel usually holds the dummy. It is a row like any other
— the row count includes it — and it needs no special case: it is no-data, and
no-data is already handled.

Codes 10–13 (`GS_FLOAT2D/3D`, `GS_DOUBLE2D/3D`) exist in Geosoft's type system
but are not valid channel categories, and no file examined uses one.
Multi-component data is stored as an array-per-cell channel instead.

## Compression

### Size

Plain zlib, starting at the payload offset. One wrinkle, and it cost a bug:
the compressed size in the page header counts more than the stream, so the
stream does **not** end where the block does and its Adler-32 is not the last
four bytes of what the reader is handed. `gty_inflate_zlib` allows for that:
it finds where the stream ended and reads the checksum there, rather than
skipping the check. A silently unverified channel is how wrong numbers
end up on screen looking exactly like right ones.

### Speed

A variant of LZRW1 (Ross Williams, 1991). The payload is a chain of chunks,
each capped at 16368 bytes of output and laid end to end:

    [int32 uncompressed size][int32 chunk size, including this 12-byte header]
    [4-byte magic][stream]

`c7 d6 e5 f4` means the stream is compressed; `c3 d2 e1 f0` means the chunk is
held verbatim, which the writer does when compressing would not pay. The two
differ by exactly 0x04040404.

A compressed stream is a sequence of groups. Each group is a 16-bit control
word followed by up to 16 items; bit *i*, counting from the least significant,
says what item *i* is:

- **set** — a copy, two bytes `c1 c2`, with
  `offset = c2 | ((c1 & 0xf0) << 4)` (12 bits, 1–4095) and
  `length = (c1 & 0x0f) + 1` (1–16).
- **clear** — one literal byte.

The copy reads output already produced and **may overlap the end of it**. That
is how a run of one repeated value is stored, and it is the case a decoder
gets wrong by reaching for `memmove`: the bytes being read do not all exist
when the copy begins. `tests/test_gdb.c` checks it with a length-16 copy at
offset 1, which is the shape every constant channel in a real database is
stored as.

Decoding stops the moment the expected number of bytes exists. The last group
of a real stream is usually only partly consumed and what follows is padding,
so running out of input is an error only while the output is still short.

### Coordinate systems

The parameter registry is a set of 256-byte records holding `KEY\0VALUE\0`. A
raw scan for that shape also matches ordinary strings, so candidates are kept
only at the dominant 256-byte alignment.

A coordinate system is a run of `_PJ_*` entries, one run per coordinate channel
pair — typically a geographic one and a projected one:

    _PJ_NAME        "WGS 84 / UTM zone 11N"
    _PJ_ELLIPSOID   "WGS 84",6378137,0.0818191908426215,0
    _PJ_PROJECTION  "Transverse Mercator",0,-117,0.9996,500000,0
    _PJ_UNITS       m,1
    _PJ_X / _PJ_Y   which channels carry position

The projected run wins, because that is what Geosoft itself reports for a file
with both. The second number of the ellipsoid is the **first eccentricity**,
not the flattening, so the reader converts. The projection's five numbers are
latitude of origin, central meridian, scale factor, false easting, false
northing — in that order, which the test pins down by round-tripping a known
point rather than by assertion.

`_PJ_X` and `_PJ_Y` are the authority on which columns hold position.
`DB_CHAN_X` and `DB_CHAN_Y`, the pair the database was last displayed by, come
next, and guessing from channel names last.

A system whose `_PJ_UNITS` factor is not 1 keeps its name and is not used to
place anything. Which unit its false origin is in has not been seen, and
taking feet for meters puts a survey somewhere else with nothing to show it.

### What a channel says about itself

Each channel can have a registry of its own: `UNITS`, `LABEL`, `CLASS`,
`FORMULA`. The unit goes with the band; the rest is listed by `:info` as
`mag/LABEL`. Finding whose a registry is takes two tables:

- Symbols are numbered blobs first, then lines, then channels, with the number
  of the first channel at offset 76 of the header. Their descriptors are one
  table in the same order.
- A registry's page has `REG ` at 96, `VV  ` at 112, minus the record size at
  120, the number of records at 124 and the records from 128. The symbol
  number at 12 is past all the line-and-channel ones, by the number of a blob.
- That blob's descriptor is named `__14152`, and 14152 is the channel. The
  database's own is `__dbreg`.

Anything that does not resolve to a channel is dropped.

A channel's descriptor has its display format at 84: 2 is a time, 3 a date, 4
an angle. A line's has the date at 84, in years with the day of the year as
the fraction; the kind at 96, 2 being a tie; and the flight at 100. `:info`
gives the range of each. These were read out of one survey and checked against
its own `date` and `flight` channels. It was flown within one ordinary year,
so dividing by 366 in a leap year is an assumption.

## Gridding

A database has to become a raster to be drawn, and this is the part that is a
choice rather than a fact about the format.

1. **Cell size** is the median distance between consecutive readings along a
   line — a measured property of the survey, not a number picked to make the
   picture look right. It is sampled rather than exhaustive; the median of ten
   thousand gaps is the median. If that would make a grid wider than 2048
   cells, the cell grows until it fits.
2. **Binning**: each reading goes in the cell it falls in, and cells holding
   several are averaged. Averaging rather than last-wins because where two
   lines cross, both readings are measurements of the same place and neither
   is more true than the other.
3. **Filling**: survey lines are dense along their length and far apart across
   it, so a binned survey with no fill is a comb of stripes. Empty cells take
   the mean of the filled cells touching them, one ring at a time out to four
   cells, so later rings smooth what earlier rings produced. Past four cells
   they stay empty.

Step 3 is the one to be suspicious of. It is a neighborhood-mean fill with a
search radius, which is standard practice for a quick look and is *not* a
gridding anybody should contour: no minimum curvature, no anisotropy along
flight lines, no de-corrugation. The viewer says the cell size it chose in
`I`, and the help says plainly what the fill is, because a picture that
implies more processing than happened is worse than a coarse one.

Everything else about the reader is bounded: the file is scanned once in 1 MiB
windows, and channels are read one line at a time, so a survey larger than
memory costs a scan and one channel's worth of buffer. The grid itself is
capped at 2048 on a side and held in memory, which is the one place the
bounded-memory rule is traded away — for a quick look at a survey, on purpose,
and only up to a size that is 16 MB.

## What is not read

- Writing anything at all.
- Array-per-cell channels. They decode, but there is no single value in a
  256-window spectrum to grid, and picking one silently would be a decision
  the file does not support. They are left out of the band list, and `:info`
  says which they are; the same goes for channels of text.
- The page allocation and index structures, which are what creating a file
  from scratch would need.

## How it is tested

`tests/test_gdb.c` builds databases byte by byte rather than using
pygdb's fixtures. That clone is somebody else's work that happens
to be on this machine; a suite that only passes where it has been cloned is a
suite that does not run.

Building them here is the stronger test anyway. Only the fields the reader
reads are written, so a reader that quietly came to depend on some other field
fails and says which. And the same numbers are written three ways —
uncompressed, zlib, Speed — and must arrive identical, which is the property
that catches a decompressor that is subtly wrong rather than obviously broken.

Each check was run against a deliberately broken reader first:

| broken | what failed |
|---|---|
| overlapping copies done backward | the run in the Speed test, sixteen times |
| the floating dummy not mapped to no-data | the grid origin became −1e32 |
| a zlib decode that assumes the stream ends where the buffer does | the Size database would not decode at all |

The first of those found a real weakness in the test rather than in the code:
the worked example from the format notes uses offset 8 and length 8, so the
bytes read end exactly where the bytes written begin and nothing overlaps. It
passed against a backward copy. The test now uses offset 1 and length 16,
which does overlap, and fails as it should.
