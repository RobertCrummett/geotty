# geotty

A viewer for geospatial data that runs in a terminal. Rasters, imagery, map
layers, flight lines and stations, with the keyboard, at full resolution, with
real coordinates under the cursor.

> **This project was developed with AI.** The code, tests and documentation
> were written with Claude, Anthropic's model, working in Claude Code under a
> person's direction. Do not assume that a human has reviewed every line. The
> checks are extensive, and [`docs/TESTING.md`](docs/TESTING.md) describes them
> and what they do not cover. Judge it by those, and check a number that
> matters against another program.

![A shaded magnetic survey open in geotty, in WezTerm](docs/img/magnetics.png)

*Reduced-to-pole magnetics from a USGS airborne survey, opened from the Geosoft
grid it was published as.*

- **Interactive.** Pan, zoom, restretch, read values, draw profiles; swipe,
  blink or subtract two surveys; stack layers. The keys are Vim's where Vim has
  one.
- **Made for surveys.** Flight lines drawn as stacked traces, ternary
  radiometrics, and a curve through every band, time step or depth under the
  cursor.
- **Any size.** Tiles are read as they are needed on worker threads. A 48 GB
  raster has been panned at 1:1 in 82 MB of memory.
- **One executable, no libraries.** Plain C and the Windows API. No GDAL, no
  Python, no GUI toolkit; the TIFF, HDF5, SQLite, ZSTD, JPEG and projection
  code is here to be read.
- **It only looks.** geotty never writes, converts or repairs a dataset. What it
  can write is a PNG, a log, a session file, and text on the clipboard.
- **Follows what other programs do.** Rewrite a file, or edit the session in
  your editor, and the picture changes within a second.

**Windows only for now.** WezTerm, Windows Terminal, mintty and Alacritty are
the terminals it has been photographed working in. The code that touches the
system is one file, `src/platform/windows/plat_win.c`.

## Try it

You need Visual Studio 2022 or later with the C++ build tools, and CMake.

    .\build.ps1                       build into build\
    .\tools\mkdata.ps1                make some synthetic surveys, ~100 MB

    build\geotty.exe data\survey.gty  open one
    build\geotty.exe survey.tif       or one of yours

`hjkl` pan, `=` and `-` zoom, `c` changes the colors, `a` stretches the
contrast to what is on screen, `s` lights it from the side, `I` says what the
file is, `:q` leaves. `:h tutor` is a ten-minute lesson and `:h` is the whole
manual, which also prints without a terminal: `geotty --help all`.

    .\build.ps1 -Standalone           one geotty.exe in dist\, to put on a PATH

## What it opens

| | |
|---|---|
| Rasters | GeoTIFF, BigTIFF and COG, NetCDF, HDF5, ENVI, Esri `.bil` `.flt` and ASCII grid, SRTM `.hgt`, Surfer |
| Vectors | GeoPackage, shapefile, GeoJSON, KML, KMZ, GPX, CSV with coordinates or WKT |
| Point clouds | LAS |
| Geophysics | Geosoft `.gdb` databases and `.grd` grids, ER Mapper `.ers`, ASEG-GDF2 |
| Compression | Deflate, LZW, PackBits, JPEG, ZSTD, LERC, Geosoft's three |

A file is recognized by what is in it, not by its name. Anything else is one
converter and a pipe away, with no temporary file:

    gdal_translate -q -of GTiff scene.jp2 /vsistdout/ | geotty -

Each has a page in the manual, found by its name or its extension:
`geotty --help shapefile`, or `:h .nc` inside. `:h words` lists them, and
[`docs/FORMATS.md`](docs/FORMATS.md) says what is refused, and why.

## Beside an editor

![A session file edited in another window, and the layers changing](docs/img/live.png)

*Left, a session with one grid. Right, the same geotty a second after another
program added three lines to that file.*

A session is a text file of geotty's own commands:

    # geotty session
    open magnetics.grd
    cmap cet-r2
    open flight_lines.shp
    layers on

Open it with `geotty day.geotty` in one tab and with your editor in another.
Each time you save, geotty replays it, and stays where you are looking unless
the file says to go somewhere else. A line that will not run is named and the
picture is kept. Datasets are followed the same way, so a script that rewrites
a grid is a script whose result you are watching. `:h live` has the details.

## From a script

    geotty --render fig.png --cmd "auto 2 98 | hillshade on" survey.tif
    gdalwarp -te $(geotty --print region day2.geotty) survey.tif crop.tif
    geotty --print value --zoom 1 --goto 602400,6897600 survey.tif

Answers come one to a line and the exit status means something: 0 done, 1 it
failed, 2 the command line was wrong. `geotty --help agent` is written for
programs.

## What else there is

If one of these fits better, use it.

| | what it is | how geotty differs |
|---|---|---|
| [viewinline](https://github.com/nkeikon/viewinline) | prints a raster, vector or table inline; Python | one picture per command, no pan or zoom |
| [gis-view](https://github.com/ominiverdi/gis-viewer-cli) | anything GDAL reads, as a still; Rust | needs GDAL; no pan or zoom |
| [tv](https://github.com/daleroberts/tv) | satellite imagery as Unicode blocks; Python | needs GDAL; one picture per command |
| [viewtif](https://github.com/nkeikon/tifviewer) | interactive, started from a shell; Python | opens a Qt window, so it needs a display |
| [MapSCII](https://github.com/rastapasta/mapscii) | street maps in braille | a base map, not your data |
| [QGIS](https://qgis.org) | everything | everything |

Most of them read more formats than geotty and run on more systems. What geotty
has is panning and measuring a large raster without leaving the terminal, and
Geosoft files without Geosoft.

## If you came to read the code

Drawing pictures in a terminal is badly documented, and much of what is here
was found by measuring. These may save you some time:

- [`docs/TERMINALS.md`](docs/TERMINALS.md): which image protocol reaches which
  terminal, how to ask, and what each one really answered. On Windows the
  answer is decided by ConPTY and not by the terminal.
- [`docs/GDB.md`](docs/GDB.md) and [`docs/GRD.md`](docs/GRD.md): the Geosoft
  formats, with how sure each part is.
- [`docs/FORMATS.md`](docs/FORMATS.md): every format, what is refused and what it
  was checked against. The readers in `src/data/` and the decoders in `src/util/`
  are plain C with no libraries, one format to a file, and can be read or lifted
  out by themselves: HDF5 and NetCDF, GeoPackage with the SQLite underneath it,
  GeoTIFF, LAS, shapefile, GeoJSON, KML, ZSTD (RFC 8878), LERC, JPEG, inflate.
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md): the layers, and the path from
  file to screen.
- [`docs/CRS.md`](docs/CRS.md): the projections, and what they were checked
  against.
- [`docs/TESTING.md`](docs/TESTING.md): how a terminal program is tested, ideas
  that did not work included.
- [`docs/GUIDE.md`](docs/GUIDE.md): every key, command and option at length.
- [`docs/IDEAS.md`](docs/IDEAS.md): what astronomy, radiology and well logging
  do with a grid of numbers that this does not yet.
- [`docs/IMAGERY.md`](docs/IMAGERY.md): where to download satellite and aerial
  products, and what each opened as.

Also there: [`FORMAT`](docs/FORMAT.md) (the
`.gty` layout), [`SPLITS`](docs/SPLITS.md), and three that are records of what
was thought at the time: [`ROADMAP`](docs/ROADMAP.md),
[`REVIEW`](docs/REVIEW.md) and [`HISTORY`](docs/HISTORY.md).

## Working on it

    .\build.ps1 -Test                 build and run the unit tests
    git config core.hooksPath .githooks   do that before every commit
    .\tools\check.ps1                 every other check; needs mkdata, Python

`AGENTS.md` holds the project's rules, for people and for coding agents alike.
Bug reports are welcome, most of all for a file that
opens wrongly or a terminal that draws wrongly: `:log geotty.log` records what a
report needs. A new feature has to argue its way in.

## License

[MIT](LICENSE). The color maps carry their own Creative Commons BY license;
see [`THIRD_PARTY.md`](THIRD_PARTY.md).

## Credits

[`THIRD_PARTY.md`](THIRD_PARTY.md) lists what this rests on: Joseph
Capriotti's [pygdb](https://github.com/jcapriot/pygdb), without which the
Geosoft database reader would not exist, Peter Kovesi's color maps, and the
coordinate systems PROJ describes. geotty is not affiliated with Geosoft or
Seequent.
