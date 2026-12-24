# rv

A viewer for spatial data that runs in a terminal. Grids, imagery, flight
lines and stations, with the keyboard, at full resolution, with real
coordinates under the cursor.

![A shaded magnetic survey open in rv, in WezTerm](docs/img/magnetics.png)

*Reduced-to-pole magnetics from a USGS airborne survey, opened from the Geosoft
grid it was published as.*

- **Interactive.** Pan, zoom, restretch, read values, draw profiles, swipe or
  subtract two surveys, stack layers. The keys are Vim's where Vim has one.
- **Any size.** Tiles are read as they are needed on worker threads. A 48 GB
  raster has been panned at 1:1 in 82 MB of memory.
- **One executable, no libraries.** Plain C and the Windows API. No GDAL, no
  Python, no GUI toolkit; the TIFF, inflate, LZW, JPEG and projection code is
  here and short enough to read.
- **It only looks.** rv never writes, converts or repairs a dataset. What it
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

    build\rv.exe data\survey.rvr      open one
    build\rv.exe survey.tif           or one of yours

`hjkl` pan, `=` and `-` zoom, `c` changes the colors, `a` stretches the
contrast to what is on screen, `s` lights it from the side, `I` says what the
file is, `:q` leaves. `:h tutor` is a ten-minute lesson and `:h` is the whole
manual, which also prints without a terminal: `rv --help all`.

    .\build.ps1 -Standalone           one rv.exe in dist\, to put on a PATH

PowerShell already has an alias called `rv`, for `Remove-Variable`. Type
`rv.exe`, or see [the guide](docs/GUIDE.md#putting-it-on-a-path).

## What it opens

| | |
|---|---|
| Grids | GeoTIFF and BigTIFF, ER Mapper `.ers`, Geosoft `.grd`, its own `.rvr` |
| Surveys | Geosoft `.gdb` databases, delimited text, ESRI shapefiles |
| Compression | Deflate, LZW, PackBits, JPEG, Geosoft's three |

A file is recognized by what is in it, not by its name. Anything else is one
converter and a pipe away, with no temporary file:

    gdal_translate -q -of GTiff model.nc /vsistdout/ | rv -

[`docs/FORMATS.md`](docs/FORMATS.md) says what is refused, and why.

## Beside an editor

![A session file edited in another window, and the layers changing](docs/img/live.png)

*Left, a session with one grid. Right, the same rv a second after another
program added three lines to that file.*

A session is a text file of rv's own commands:

    # rv session
    open magnetics.grd
    cmap cet-r2
    open flight_lines.shp
    layers on

Open it with `rv day.rv` in one tab and with your editor in another. Each time
you save, rv replays it, and stays where you are looking unless the file says
to go somewhere else. A line that will not run is named and the picture is
kept. Datasets are followed the same way, so a script that rewrites a grid is
a script whose result you are watching. `:h live` has the details.

## From a script

    rv --render fig.png --cmd "auto 2 98 | hillshade on" survey.tif
    gdalwarp -te $(rv --print region day2.rv) survey.tif crop.tif
    rv --print value --zoom 1 --goto 602400,6897600 survey.tif

Answers come one to a line and the exit status means something: 0 done, 1 it
failed, 2 the command line was wrong. `rv --help agent` is written for
programs.

## What else there is

If one of these fits better, use it.

| | what it is | how rv differs |
|---|---|---|
| [viewinline](https://github.com/nkeikon/viewinline) | prints a raster, vector or table inline; Python | one picture per command, no pan or zoom |
| [gis-view](https://github.com/ominiverdi/gis-viewer-cli) | anything GDAL reads, as a still; Rust | needs GDAL; no pan or zoom |
| [tv](https://github.com/daleroberts/tv) | satellite imagery as Unicode blocks; Python | needs GDAL; one picture per command |
| [viewtif](https://github.com/nkeikon/tifviewer) | interactive, started from a shell; Python | opens a Qt window, so it needs a display |
| [MapSCII](https://github.com/rastapasta/mapscii) | street maps in braille | a base map, not your data |
| [QGIS](https://qgis.org) | everything | everything |

They read far more formats than rv and run on more systems. What rv has is
panning and measuring a large raster without leaving the terminal, and
Geosoft files without Geosoft.

## If you came to read the code

Drawing pictures in a terminal is badly documented, and much of what is here
was found by measuring. These may save you some time:

- [`docs/TERMINALS.md`](docs/TERMINALS.md): which image protocol reaches which
  terminal, how to ask, and what each one really answered. On Windows the
  answer is decided by ConPTY and not by the terminal.
- [`docs/GDB.md`](docs/GDB.md) and [`docs/GRD.md`](docs/GRD.md): the Geosoft
  formats, with how sure each part is.
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md): the layers, and the path from
  file to screen.
- [`docs/CRS.md`](docs/CRS.md): the projections, and what they were checked
  against.
- [`docs/TESTING.md`](docs/TESTING.md): how a terminal program is tested, ideas
  that did not work included.
- [`docs/GUIDE.md`](docs/GUIDE.md): every key, command and option at length.
- [`docs/IMAGERY.md`](docs/IMAGERY.md): where to download satellite and aerial
  products, and what each opened as.

Also there: [`FORMATS`](docs/FORMATS.md), [`FORMAT`](docs/FORMAT.md) (the
`.rvr` layout), [`SPLITS`](docs/SPLITS.md), and three that are records of what
was thought at the time: [`ROADMAP`](docs/ROADMAP.md),
[`REVIEW`](docs/REVIEW.md) and [`HISTORY`](docs/HISTORY.md).

## Working on it

    .\build.ps1 -Test                 build and run the unit tests
    .\tools\check.ps1                 every other check; needs mkdata, Python

`CLAUDE.md` holds the project's rules, and most of the code was written with
Claude Code under them. Bug reports are welcome, most of all for a file that
opens wrongly or a terminal that draws wrongly: `:log rv.log` records what a
report needs. A new feature has to argue its way in.

## Credits

[`THIRD_PARTY.md`](THIRD_PARTY.md) lists what this rests on: Joseph
Capriotti's [pygdb](https://github.com/jcapriot/pygdb), without which the
Geosoft database reader would not exist, Peter Kovesi's color maps, and the
coordinate systems PROJ describes. rv is not affiliated with Geosoft or
Seequent.
