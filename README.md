# scintilla

A self-contained, terminal-native viewer for 2D scientific rasters, aimed at
gridded geophysical data. Keyboard-first, no GUI toolkit, no runtime
dependencies beyond the C library and Windows itself.

    build\rv.exe data\survey.rvr      .\tools\mkdata.ps1 makes that one
    build\rv.exe survey.tif
    build\rv.exe k.tif th.tif u.tif   several at once; tab moves between

## Status

The first vertical slice works: a raster far larger than RAM can be opened,
panned, zoomed, recoloured and inspected at interactive rates, with bounded
memory.

Tiles are read on worker threads, so a frame never waits on the disk. A view
of data that is not cached yet appears immediately, drawn from the overview
pyramid, and sharpens as the tiles land.

Windows 11 is the only supported platform, deliberately, until that layer is
finished.

GeoTIFF and BigTIFF open too: tiled or stripped, either byte order,
8/16/32/64-bit integer or floating point, uncompressed or compressed with
Deflate or LZW and either predictor, and the overviews GDAL writes used as the
pyramid. The format is
chosen by what is in the file rather than by what it is called. Nothing was
linked in to do it -- the inflate is ours, about three hundred lines.

A position can be read in degrees as well as in the file's own coordinates:
`p` switches between them for UTM and MGA zones, Lambert conformal conic and
Albers equal area grids, Web Mercator and geographic systems -- and for a file
that spells its projection out in GeoKeys rather than naming an EPSG code. The projections are ours, checked against PROJ, and the raster itself
is never reprojected -- it stays in the grid it was written in.
[`docs/ROADMAP.md`](docs/ROADMAP.md) has the plan and the current defect list.

## Building

Requires Visual Studio 2022 or later with the C++ build tools (for `cl.exe`),
and CMake. `build.ps1` locates the toolchain itself.

    .\build.ps1                 configure and build (Release)
    .\build.ps1 -Test           build, then run the unit tests
    .\build.ps1 -Config Debug   debug build
    .\build.ps1 -Asan -Test     build with the address sanitiser and test
    .\build.ps1 -Gcc            cross-check the build with MinGW gcc
    .\build.ps1 -Clean          start from scratch

`CMakeLists.txt` is the single source of truth for sources and flags, so any
CMake-aware IDE works too.

Binaries land in `build\`:

| Binary        | Purpose                                                |
|---------------|--------------------------------------------------------|
| `rv`          | the viewer                                             |
| `mkraster`    | generate synthetic `.rvr` datasets                     |
| `rvbench`     | headless render benchmark, writes a PPM                |
| `termcheck`   | interactive check of the terminal layer                |
| `passthru`    | measures what the terminal passes through, without eyes |
| `tests`       | the unit, interaction and stress suites                |

## Trying it

No raster is committed -- they are generated, and one of them is 21 GB. One
script makes the standard set, into `data\`:

    .\tools\mkdata.ps1           survey, small and xy (~100 MB, seconds)
    .\tools\mkdata.ps1 -Huge     add huge.rvr (21 GB, minutes)
    .\tools\mkdata.ps1 -List     what exists, and how big

    build\rv.exe data\survey.rvr

| File | What it is for |
|------|----------------|
| `survey.rvr` | the everyday one: float32, nodata holes, a UTM grid |
| `small.rvr`  | small enough to run under the address sanitiser |
| `xy.rvr`     | `x + y*width`, so indexing is checkable by hand |
| `huge.rvr`   | 65536x65536, far larger than RAM |

Values are deterministic functions of position, so a regenerated file is the
same file: a test that passed against one made last month passes against one
made just now. `build\mkraster.exe --help` covers making something else.

For a GeoTIFF that scintilla will not open -- a JPEG or ZSTD one, today -- GDAL
is the companion tool rather than a dependency:

    gdal_translate -co TILED=YES -co COMPRESS=DEFLATE in.tif out.tif
    gdaladdo -r average out.tif 2 4 8 16

The second line is worth running on anything large: without overviews the
viewer has to sample the full-resolution data to draw a zoomed-out view.

## Keys

| Key            | Action                                          |
|----------------|-------------------------------------------------|
| `h j k l`      | pan (arrow keys also work)                      |
| `H J K L`      | pan faster (shift + arrows)                     |
| `5j`, `12l`    | any motion takes a count prefix                 |
| `+` `-`        | zoom in and out                                 |
| `gg`           | fit the whole dataset                           |
| `G`            | 1:1, one raster sample per screen pixel         |
| `c` `C`        | next / previous colormap                        |
| `i`            | invert the colormap                             |
| `a`            | auto contrast, clipping 2% off each end         |
| `A`            | back to the dataset's full range                |
| `[` `]`        | narrow / widen the contrast window              |
| `{` `}`        | shift the contrast window                       |
| `m{key}`       | set a mark (position and zoom)                  |
| `'{key}`       | jump to a mark                                  |
| `tab`          | next dataset (shift-tab for the previous)       |
| `w`            | swipe: two datasets split by a line             |
| `<` `>`        | move the swipe line                             |
| `?`            | every key and command, on one screen            |
| `b`            | colour scale on or off                          |
| `I`            | everything the file says about itself           |
| `p`            | position in degrees, or the file's own coordinates |
| `x`            | put the value readout back on the centre        |
| `Ctrl-L`       | redraw                                          |
| `:`            | command line                                    |
| `q`            | quit                                            |

The mouse works if you want it: wheel zooms about the pointer, drag pans, and
moving the pointer moves the value readout.

## Commands

    :q  :quit                 quit
    :band N                   band of a multi-band dataset, from 1
    :write FILE.png           save what is on screen
    :bar on | off             the colour scale
    :next  :prev  :ds N       move between open datasets
    :swipe [on|off|0..1]      compare two of them across a line
    :info                     everything the file says about itself
    :crs                      what coordinate system the file is in
    :crs latlon | file        which system the position readout uses
    :cmap NAME                gray, viridis, magma, turbo, coolwarm
    :range MIN MAX            set the colour range explicitly
    :auto [LOW HIGH]          auto contrast by percentile (default 2 98)
    :full                     the dataset's full range
    :fit                      fit the dataset
    :zoom SCALE               raster pixels per screen pixel
    :goto X Y                 centre on the file's own coordinates
    :goto 27.3S 147.3E        centre on a position in degrees
    :gfx kitty|sixel|iterm|sextant|ansi
                              switch graphics backend
    :help                     every key and command

## Command line

    rv [options] FILE...        several open together; tab moves between

    --band N          band of a multi-band dataset, counting from 1
    --swipe           start with two datasets split by a line
    --render FILE.png write one frame and exit; no terminal needed
    --size WxH        pixels for --render (default 1200x800)
    --gfx BACKEND     kitty, sixel, iterm, sextant or ansi
    --cmap NAME       initial colormap
    --cache MB        tile cache budget (default 256)
    --workers N       tile reader threads (default 2, 0 = synchronous)
    --goto X,Y        open centred there; 27.3S,147.3E works too

## Comparing two surveys

    rv 2019.tif 2024.tif

opens both and puts `tab` between them. The view is shared and translated
through each file's geotransform on the way, so the second arrives showing the
same ground at the same size -- which is what makes flipping between them a
comparison rather than two pictures. Contrast, colormap and the rest stay with
their own dataset.

`w` puts them side by side instead, split by a line that `<` and `>` move.
The readout answers for whichever side the cursor is on, so moving across the
line reads one file and then the other at the same place on the ground.

    rv --render compare.png --swipe 2019.tif 2024.tif

writes that out without a terminal.

## From a script

`rv` does not need a terminal to draw:

    rv --render survey.png --size 1600x1000 --cmap magma survey.tif
    rv --render detail.png --goto 27.5S,147.5E --zoom 1 survey.tif

which makes a figure for a report, or a thousand of them for a directory of
surveys. `:write FILE.png` saves what is on screen from inside the viewer.

The PNGs are compressed by our own deflate -- about a quarter of a megabyte
for a 1200x800 view, against nearly three uncompressed.

## Terminals

Developed against WezTerm on Windows, which supports the Kitty graphics
protocol, mouse reporting and ConPTY.

At startup `rv` asks the terminal what it supports and picks a backend. An
advertised capability wins: a terminal that lists Sixel in its device
attributes gets Sixel, which is how Windows Terminal is driven. Failing that,
a terminal that names itself WezTerm or iTerm2 gets the iTerm2 inline image
protocol, since ConPTY drops the sequences Kitty graphics is built from before
the terminal ever sees them. Failing that, half-block characters.
`--gfx kitty|sixel|iterm|sextant|ansi` overrides the decision and is never
second-guessed.

Both of those terminals are checked by photograph, and they need different
backends -- neither has to be told which.

One rule is worth knowing if you are writing anything similar: **an inline
image is only drawn if the cursor is visible when the sequence arrives.** The
identical bytes are discarded with the cursor hidden, which is the state every
full-screen program is in. Each backend here shows the cursor around the image
and hides it again afterwards.

If text output is all that gets through, try `sextant`. It packs 2x3 pixels
into a character cell instead of 1x2, so it draws three times as many pixels
for the same cost -- 316x129 rather than 158x86 on a 158x43 grid. The price is
that the six pixels in a cell share two colours, which for a colormapped
raster is barely visible. It is not the default only because nothing can ask
a terminal whether it has the glyphs; press `g` in `termcheck` to find out.

If pixel graphics do not appear where you expected them, run

    build\termcheck.exe

which reports whether the query was answered and shows the terminal's reply to
each image it draws rather than suppressing it.

One Windows trap is worth knowing about, and it is not theoretical. A console
program's output does not go to the terminal directly; it passes through
ConPTY, which understands the stream and re-emits it, dropping sequence
classes it does not handle. On the development machine that removes both
Kitty (APC) and Sixel (DCS), even though WezTerm implements both. The
terminal supports the protocol and never receives it.

ConPTY is not uniform about this, and the asymmetry is useful: it forwards
unrecognised **OSC** sequences to the terminal while dropping unrecognised
**DCS** (microsoft/terminal#17313). Kitty graphics is APC and Sixel is DCS;
the iTerm2 inline image protocol is OSC 1337. So `--gfx iterm` is the one
image protocol with a documented route through ConPTY, and it is worth trying
before giving up on pixels.

Two things to check on WezTerm specifically:

- `enable_kitty_graphics = true` is **not** the default. If Kitty graphics
  matter to you, set it in `wezterm.lua` before concluding it is blocked.
- WezTerm ships its own `conpty.dll` and prefers it over the system one; the
  20240203 release bundles one from February 2024, before the ConPTY work on
  Sixel passthrough. The version that decides this is whichever `conpty.dll`
  the terminal loaded, not Windows' own.

If no image protocol survives, text output is not a consolation prize -- it is
the whole product, which is why `sextant` exists.

## Documentation

- [`docs/ROADMAP.md`](docs/ROADMAP.md) — the goal, the plan, and what is broken
- [`docs/REVIEW.md`](docs/REVIEW.md) — the architecture, evaluated at the first objective
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — layers and the frame path
- [`docs/FORMAT.md`](docs/FORMAT.md) — the `.rvr` byte layout
- [`docs/TESTING.md`](docs/TESTING.md) — how this is tested, and by hand
