# scintilla

A self-contained, terminal-native viewer for 2D scientific rasters, aimed at
gridded geophysical data. Keyboard-first, no GUI toolkit, no runtime
dependencies beyond the C library and Windows itself.

    build\rv.exe survey.rvr

## Status

The first vertical slice works: a raster far larger than RAM can be opened,
panned, zoomed, recoloured and inspected at interactive rates, with bounded
memory.

Tiles are read on worker threads, so a frame never waits on the disk. A view
of data that is not cached yet appears immediately, drawn from the overview
pyramid, and sharpens as the tiles land.

Windows 11 is the only supported platform, deliberately, until that layer is
finished.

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
| `tests`       | the unit, interaction and stress suites                |

## Trying it

    build\mkraster.exe --size 8192x8192 --nodata -9999 survey.rvr
    build\rv.exe survey.rvr

`mkraster` is happy to make something much larger; a 65536x65536 float32
raster is 21 GB on disk and opens instantly.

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
| `a`            | auto contrast from what is on screen            |
| `A`            | back to the dataset's full range                |
| `[` `]`        | narrow / widen the contrast window              |
| `{` `}`        | shift the contrast window                       |
| `m{key}`       | set a mark (position and zoom)                  |
| `'{key}`       | jump to a mark                                  |
| `x`            | put the value readout back on the centre        |
| `Ctrl-L`       | redraw                                          |
| `:`            | command line                                    |
| `q`            | quit                                            |

The mouse works if you want it: wheel zooms about the pointer, drag pans, and
moving the pointer moves the value readout.

## Commands

    :q  :quit                 quit
    :cmap NAME                gray, viridis, magma, turbo, coolwarm
    :range MIN MAX            set the colour range explicitly
    :auto                     auto contrast
    :full                     the dataset's full range
    :fit                      fit the dataset
    :zoom SCALE               raster pixels per screen pixel
    :goto X Y                 centre on world coordinates
    :gfx kitty|sixel|ansi     switch graphics backend
    :help                     key reminder

## Command line

    rv [options] FILE.rvr

    --gfx BACKEND     kitty, sixel or ansi (default: ask the terminal)
    --cmap NAME       initial colormap
    --cache MB        tile cache budget (default 256)
    --workers N       tile reader threads (default 2, 0 = synchronous)
    --goto X,Y        open centred on world coordinates

## Terminals

Developed against WezTerm on Windows, which supports the Kitty graphics
protocol, mouse reporting and ConPTY.

At startup `rv` asks the terminal what it supports and picks a backend: Kitty
graphics, else Sixel, else half-block characters. `--gfx kitty|sixel|ansi`
overrides that decision.

If pixel graphics do not appear where you expected them, run

    build\termcheck.exe

which reports whether the query was answered and shows the terminal's reply to
each image it draws rather than suppressing it.

One Windows-specific trap is worth knowing about, and it is not theoretical:
a console program's output passes through ConPTY before reaching the terminal,
and ConPTY does not forward the APC sequences the Kitty protocol is built
from. WezTerm implements Kitty graphics and still never receives them. This is
why Sixel exists here: it travels as DCS, a class ConPTY does forward for
Windows Terminal's own Sixel support. Whether it survives on any particular
setup is a question for `termcheck` rather than for this file, which is why
the half-block backend is kept as a floor that works in any truecolor
terminal.

Press `g` in `termcheck` to cycle the backends and see which one this terminal
actually draws.

## Documentation

- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — layers and the frame path
- [`docs/FORMAT.md`](docs/FORMAT.md) — the `.rvr` byte layout
- [`docs/TESTING.md`](docs/TESTING.md) — how this is tested, and by hand
