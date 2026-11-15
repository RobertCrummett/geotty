# rv

A self-contained viewer for spatial data in a terminal: grids, and the points
and lines of a survey before anybody gridded it, aimed first at geophysical
data. Keyboard-first, no GUI toolkit, no runtime dependencies beyond the C
library and Windows itself.

It does one thing and is built to sit beside the programs that do the others:
it reads standard input, answers on standard output one fact to a line, and
never writes spatial data. GDAL, PROJ and Vim are companions on the command
line, not libraries inside it.

    build\rv.exe data\survey.rvr      .\tools\mkdata.ps1 makes that one
    build\rv.exe survey.tif
    build\rv.exe k.tif th.tif u.tif   several at once; tab moves between

## Status

The first vertical slice works: a raster far larger than RAM can be opened,
panned, zoomed, recolored and inspected at interactive rates, with bounded
memory.

Tiles are read on worker threads, so a frame never waits on the disk. A view
of data that is not cached yet appears immediately, drawn from the overview
pyramid, and sharpens as the tiles land.

Windows 11 is the only supported platform, deliberately, until that layer is
finished.

GeoTIFF and BigTIFF open too: tiled or stripped, either byte order,
8/16/32/64-bit integer or floating point, uncompressed or compressed with
Deflate, LZW, PackBits or JPEG and either predictor, and the overviews GDAL
writes used as the pyramid. The format is
chosen by what is in the file rather than by what it is called. Nothing was
linked in to do it -- the inflate is ours, about three hundred lines, and
so is the JPEG decoder, under five hundred.

ERS opens too -- the ER Mapper pair a great deal of radiometric data is
delivered as, a text header beside a headerless binary file. All eight cell
types, either byte order, any number of bands interleaved by line, and the
channel names, so `I` says the third band is thorium rather than that it is
the third. The header is the half to open; open the other and the message
says which name to use instead.

Geosoft `.gdb` databases open as well, which is a survey before anybody gridded
it: flight lines and channels rather than a picture. All three of its
compression settings are read, including Speed -- an LZRW1 variant whose
encoding is written down in `docs/GDB.md` along with everything else the format
turned out to be. Opening one grids it, at the survey's own along-line sample
spacing, averaging where lines cross and filling between them out to four
cells. That is a quick look and a way to read values off the lines; it is not a
gridding to contour, and `I` says what cell size it chose so nobody has to
guess.

Geosoft `.grd` grids are the same survey after somebody gridded it, and are
what the national compilations are published as. A fixed header, then the
samples row by row from the south, either flat or in deflate blocks of whole
rows -- read with the same inflate the TIFF reader uses. The format has no
magic number to recognize, so it is told by whether every field of its header
is possible at once; `docs/GRD.md` says what was checked against a real grid
and what was not, and the forms that were not are refused by name rather than
guessed at.

Not every survey is a grid, and the grid is not the measurement. Flight lines,
gravity stations and soil samples open as themselves: a mark per reading, at
the position the file gives, through the same color ramp the grids use.
Nothing is interpolated -- between two flight lines there is no reading, and
the gap stays a gap.

ESRI shapefiles open by their `.shp`. The `.dbf` beside it supplies the
attributes and the `.prj` the coordinate system; both are optional. Each
numeric column of the table is a band, so `:band` picks the channel and `I`
names it, exactly as for a multi-band grid.

Delimited text opens too -- comma, tab, semicolon, bar or whitespace, header
or none -- and which columns hold the coordinates is worked out from the
numbers rather than from their names or their order, because in practice
neither can be relied on. The same survey arrives as `X,Y` or
`EASTING,NORTHING` or `E,N` or nothing at all, in any order.

    $ rv survey.csv
    survey.csv  b1/2  185x150 float32  L0 1:1.63  502312.50 6501850.00 =
    52303.4  [5.2e+04,5.23e+04] viridis

The rule is that coordinates do not look like measurements. Plot two channels
of a survey against each other and you get a curve -- both are smooth
functions of where the aircraft was, so the pair leaves most of the plane
empty. Plot the coordinates against each other and you get the survey, which
reaches nearly everywhere. Where two pairs fill the plane equally -- and they
do, since the easting is as constant along a north-south line as the line
number is -- the pair whose two ranges are closest in magnitude wins, which is
a statement about units. A column that climbs by the same step every row is a
fiducial, never a coordinate, however well it correlates with one; and a
column that holds one value for a long run of readings is the line number, and
is what groups the file into flight lines.

What it decided is in `I`, because a guess that announces itself is a
different thing from a guess that does not:

    stored as text, 16000 readings on 40 lines, x=EAST y=NORTH (projected)

One question the numbers cannot answer is which of the pair is east and which
is north, when both fit inside ninety degrees and no header says. Past ninety
settles itself -- nothing that large is a latitude -- and a name settles it
where there is one; with neither, the file's own order stands, and that is a
guess rather than a reading. `:swapxy` is the answer, and it has to be: no
rule read off the file can settle it, so the person looking at the picture is
the only thing that can.

    rv survey.csv                 the columns as the file has them
    rv --cmd swapxy survey.csv    the other way round

It exchanges the columns of the survey already open and re-frames it; typing
it again puts the file back the way it has them. Nothing is written -- these
are the readings already in memory, read the other way round -- and a session
records it, so a survey put right stays right.

The case it is for, measured: a published set of fourteen thousand gravity
stations over southern Africa ships twice, once with a header and once
without. The one with a header draws the country. The one without draws it on
its side, in the Atlantic off Morocco, and looks exactly as confident. After
`:swapxy` the two agree on their origin to every digit either prints.

`a` stretches the color range to the readings on screen the way it does to
the samples on screen for a grid, and the readout answers from the nearest
reading within three screen pixels and says `--` beyond that. `docs/FORMATS.md`
has the rest, including what is not read.

A position can be read in degrees as well as in the file's own coordinates:
`p` switches between them for UTM and MGA zones, Lambert conformal conic and
Albers equal area grids, Web Mercator and geographic systems -- and for a file
that spells its projection out in GeoKeys rather than naming an EPSG code. The
projections are ours, checked against PROJ, and the raster itself is never
reprojected -- it stays in the grid it was written in.
[`docs/ROADMAP.md`](docs/ROADMAP.md) has the plan and the current defect list.

## Building

Requires Visual Studio 2022 or later with the C++ build tools (for `cl.exe`),
and CMake. `build.ps1` locates the toolchain itself.

`-Standalone` links the C runtime into the image, so the result asks the
system for three DLLs and nothing else: `KERNEL32.dll`, `SHELL32.dll` and
`USER32.dll` -- the last for four calls, `OpenClipboard`, `EmptyClipboard`,
`SetClipboardData` and `CloseClipboard`, which is `y`. All three ship with
Windows, so it runs on a machine with no Visual C++ redistributable on it.
The ordinary build links the runtime as a DLL, which is right while working,
and is the build the checks measure.

    .\build.ps1                 configure and build (Release)
    .\build.ps1 -Test           build, then run the unit tests
    .\build.ps1 -Config Debug   debug build
    .\build.ps1 -Asan -Test     build with the address sanitizer and test
    .\build.ps1 -Gcc            cross-check the build with MinGW gcc
    .\build.ps1 -Standalone     no runtime DLLs; copies the viewer to dist\
    tools\check.ps1            build, test and every other checker
    tools\check.ps1 -Visual    and photograph every backend in both terminals
    .\build.ps1 -Clean          start from scratch
    .\tools\gdalcheck.ps1       read GeoTIFFs that GDAL wrote (needs GDAL)
    .\tools\matrix.ps1          photograph every backend in a real terminal

## Putting it on a PATH

`build-standalone\` holds seven executables and six of them have no business
being global -- `passthru`, `interrupt` and `termcheck` are names a shell
would hand to whoever typed them. So the standalone build copies the viewer,
alone, into `dist\`, and that is the directory to add:

    .\build.ps1 -Standalone

    # this shell only
    $env:PATH = "$PWD\dist;$env:PATH"

    # for good, for this account -- no administrator, takes effect in the
    # next shell
    [Environment]::SetEnvironmentVariable(
        "PATH",
        "$PWD\dist;" + [Environment]::GetEnvironmentVariable("PATH", "User"),
        "User")

Then `rv survey.tif` from anywhere -- in `cmd`, in Git Bash, and in
PowerShell once one thing is out of the way.

**PowerShell has `rv` already.** It is a read-only built-in alias for
`Remove-Variable`, and an alias is resolved before PATH is looked at, so
`rv survey.tif` in a fresh PowerShell reports that there is no variable
called `survey.tif`. Nothing is wrong with the install; the name is taken.
Three ways out, in the order they are worth trying:

    rv.exe survey.tif                   the extension is not aliased

    Remove-Item Alias:rv -Force         this session; -Force because the
                                        alias is read-only

    # every session: append to $PROFILE, which `notepad $PROFILE` opens
    Remove-Item Alias:rv -Force -ErrorAction SilentlyContinue

`-ErrorAction SilentlyContinue` because a profile that throws on a shell
where the alias has already gone is worse than the alias.

`cmd` and Git Bash have no such alias and need none of this.

`rv --version` says which build answered, which is the question worth asking
after moving one -- and the one to ask if a second copy is on the PATH from
an earlier install. `where rv` in `cmd`, or `Get-Command rv -All` in
PowerShell, lists every copy it can see, nearest first.

Rebuild with `-Standalone` and `dist\rv.exe` is replaced; a copy that is
running keeps going, and the next `rv` is the new one. Nothing else is ever
put in that directory, which is the whole reason it exists.

`CMakeLists.txt` is the single source of truth for sources and flags, so any
CMake-aware IDE works too.

Binaries land in `build\`:

| Binary        | Purpose                                                |
|---------------|--------------------------------------------------------|
| `rv`          | the viewer                                             |
| `mkraster`    | generate synthetic `.rvr` datasets                     |
| `rvbench`     | headless render benchmark, writes a PPM or a frame PNG |
| `termcheck`   | interactive check of the terminal layer                |
| `passthru`    | measures what the terminal passes through, without eyes |
| `interrupt`   | raises a console control event in another process      |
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
| `small.rvr`  | small enough to run under the address sanitizer |
| `xy.rvr`     | `x + y*width`, so indexing is checkable by hand |
| `huge.rvr`   | 65536x65536, far larger than RAM |

Values are deterministic functions of position, so a regenerated file is the
same file: a test that passed against one made last month passes against one
made just now. `build\mkraster.exe --help` covers making something else.

For a GeoTIFF that rv will not open -- a ZSTD or LERC one, today -- GDAL
is the companion tool rather than a dependency:

    gdal_translate -co TILED=YES -co COMPRESS=DEFLATE in.tif out.tif
    gdaladdo -r average out.tif 2 4 8 16

The second line is worth running on anything large: without overviews the
viewer has to sample the full-resolution data to draw a zoomed-out view.

## Keys

| Key            | Action                                          |
|----------------|-------------------------------------------------|
| `h j k l`      | pan one step (arrow keys also work)             |
| `5j`, `12l`    | any motion takes a count prefix                 |
| `.`            | repeat the last action                          |
| `u` `Ctrl-R`   | undo, redo                                      |
| `Ctrl-F` `Ctrl-B` | one page down / up (PgDn, PgUp, shift-arrow) |
| `=` `-`        | zoom in and out                                 |
| `gg`           | fit the whole dataset                           |
| `G`            | 1:1, one raster sample per screen pixel         |
| `c` `C`        | next / previous colormap                        |
| `i`            | invert the colormap                             |
| `a`            | auto contrast, clipping 2% off each end         |
| `A`            | back to the dataset's full range                |
| `[` `]`        | narrow / widen the contrast window              |
| `{` `}`        | shift the contrast window                       |
| `m{key}`       | set a mark (position and zoom)                  |
| `''`           | back to where you were before the last jump     |
| `Ctrl-N` `Ctrl-P` | next / previous band of a multi-band dataset |
| `'{key}`       | jump to a mark                                  |
| `tab`          | next dataset (shift-tab for the previous)       |
| `r`            | reorder: `j` and `k` carry the layer through the stack |
| `B`            | the alternate buffer; `2B` is buffer 2          |
| `w`            | swipe: two datasets split by a line             |
| `<` `>`        | move the swipe line                             |
| `s`            | hillshade: off, into the colors, alone in gray |
| `S`            | turn the light 45 degrees (`2S` turns it 90)    |
| `b`            | color scale on or off                          |
| `d`            | the distribution of the values on screen        |
| `I`            | everything the file says about itself           |
| `p`            | position in degrees, or the file's own coordinates |
| `x`            | put the value readout back on the center        |
| `v` `V`        | select a box, or a line with a profile along it  |
| `L`            | look mode: `hjkl` work the color range         |
| `Ctrl-L`       | redraw                                          |
| `?`            | says where the manual is; `:h` opens it         |
| `:`            | command line                                    |
| `q`            | close what is open; `:q` quits                  |

**Shift changes what a key does; it never means the same thing with a bigger
number in it.** There is no `H J K L`: distance is a count -- `10j` -- and `.`
repeats. Where shift is bound it does something else, and a page is a unit of
its own rather than a multiple of a step.

The mouse works if you want it: wheel zooms about the pointer, drag pans, and
moving the pointer moves the value readout.

## Seeing the contrast

`d` draws the distribution of the values on screen, in the top-right corner.
Each bar is in the color the picture is giving that value, and **bars outside
the display range are gray** -- so it shows at a glance how much data is being
flattened onto the ends of the ramp.

That is the question `a`, `[`, `]`, `{` and `}` are being pressed to answer,
and until this existed they were being pressed blind. With a region up it
shows the distribution inside the region instead.

The bars are square-rooted rather than linear. A radiometric channel is mostly
background: on a linear axis it draws one spike and sixty empty bins, and the
tail -- the part being looked at -- is invisible.

## Syntax: what kind of survey this is

Not a mode. A mode is a state your fingers are in; this is a property of the
file. Vim would call it a filetype, and it does the same job: it says what the
numbers mean so the program can stop guessing.

    :syntax magnetic     a signed residual field
    :syntax gravity      a signed anomaly
    :syntax radiometric  counts: potassium, thorium, uranium
    :syntax generic      no assumptions -- the default

    rv --syntax magnetic rtp.tif

Today it decides how values become colors, which is worth having on its own.
**A magnetic residual and a gravity anomaly are signed, read against zero** --
they want a diverging ramp with zero in the middle. Shown through a sequential
ramp stretched to percentiles, which is right for counts, the sign stops being
visible at all, and the sign is the thing being looked for.

The defaults are applied on the way in rather than held as a rule: once a
syntax is set, the colormap and range are yours again. It belongs to its
dataset, so two files open together can be two different kinds of survey.

**Nothing guesses.** A filename with `mag` in it means nothing reliable, and a
wrong assumption about what a number means is worse than no assumption -- the
same reason an unrecognized coordinate system is reported rather than guessed
at.

This is also where per-kind keys will attach when there is a reason for them.
Nothing does that yet.

It was `:mode` until it was pointed out that it is not one -- and the manual
page said so itself, in its first line, for as long as it was called that.
`:mode` now means what it means in vim; see below.

## Modes: what the keys mean

A mode changes what the keys do, and `hjkl` is the reason for all of them.
They are the best keys on the board, and what you want them for depends on
what you are doing.

    move      hjkl pan, = and - zoom              the plain one
    look      hjkl work the range, D spreads it   L enters
    region    hjkl size a box                     v enters
    line      hjkl move the far end of a line     V enters

    :mode              which one you are in
    :mode look         enter one by name

Escape leaves any of them, and so does the key that entered it.

**Look mode is the one to try.** Tuning a picture used to mean reaching for
`[ ] { }`, four keys nobody has under their fingers:

    L         into look mode
    h  l      narrow, widen the range
    j  k      shift it down, up
    D         cycle linear, equal-area, logarithmic
    L         back to moving

Only those five keys are taken. `c`, `C`, `i`, `a`, `A`, `s`, `d` and `:` fall
through and do what they always do -- a mode that captures keys it has no
meaning for is a mode you have to leave in order to work. `d` in particular:
the histogram is exactly what you want beside you while the colors move.

## Spreading the range over the colors

`a` decides where the colors end. `:spread` decides how they are spread
between those ends. Neither touches the file.

    :spread linear    equal steps of value take equal steps of color
    :spread equal     equal *amounts of ground* take equal steps of color
    :spread log       the low end of the range gets most of the colors

**Equal-area is the one to reach for when a picture looks flat.** Survey
values crowd into part of their range -- most of a magnetic grid sits near the
background field, and the anomaly is the part you cannot see:

    rv --cmd "auto 1 99 | spread equal" survey.rvr

It is built from what is on screen when you ask for it, once, and then stays
-- exactly as `a` stretches to what is visible and stays put. A table rebuilt
every frame would make the colors change as you pan, which is the one thing a
legend must not do. The color bar goes through the same table, so under
`:spread equal` it shows the middle color where it really falls, which is not
at the middle value.

## Going back

`u` puts back whatever the last key or command changed; `Ctrl-R` does it
again. `:undo` and `:redo` are the same and take a count.

    :cmap magma
    :auto 5 95
    u              the contrast is back
    :undo          and so is the colormap
    :redo 2        forward again, both of them

Thirty-two steps. A drag with the mouse is one of them rather than one per
report, and anything that changed nothing -- a refused command, a key that
does not apply here -- takes no step at all, so `u` always reaches the last
thing that did. It covers the view and the way it is drawn. It does not cover
`:open`, `:close` or `:band`, which are structural, and nothing undoes `:q`.

## The command line remembers

Up and Down walk what you have typed at `:`, newest first, and they walk only
the lines that start with what is on the line already:

    :cmap magma          run it
    :bar on              and this
    :cmap<Up>            gives :cmap magma, not :bar on
    :<Up>                with nothing typed, gives :bar on

Editing the recalled line starts the search again from what is now on it. The
history is this run's only: it is not one of the four things rv writes.

## Selecting: a box and a line

`v` draws a box; `V` draws a line. `hjkl` size either, and what you press next
acts on the selection rather than on the whole screen. Vim spells its two
visual modes the same way round.

    a       stretch the contrast to what is selected
    A       to the selection's full range
    z       zoom to it
    o       swap ends, to adjust the one you started from
    v / V   switch between a box and a line, keeping the ends
    Esc q   clear it

**A line draws its profile across the top of the frame** -- the values along
it, in the colors the map is giving them, so a feature on the profile and the
same feature on the map can be found by eye. The profile has its own vertical
scale, labeled at both ends: a transect is read for the *shape* of the
variation along it, and squeezing that into whatever the picture happens to be
stretched to would flatten the shape.

    rv --keys "xV18l10j" --render transect.png survey.tif

The status line reports the selection while it is up -- a box's size or a
line's length, on the ground as well as in samples, and the count, minimum,
mean and maximum.

`a` is the reason the mode exists. A key pressed on its own can only ever mean
*stretch to what is on screen*; only a selection can mean *stretch to this
anomaly and leave the rest of the survey out of it*. Once a region exists,
zooming to it and measuring it come for free -- which is Vim's actual idea:
select, then operate.

A selection can also be said, which is what lets a session carry one --
`:region X0 Y0 X1 Y1`, or two positions in degrees, the same two spellings
`:goto` takes. A corner may run past the edge of the data, because boxing a
feature at the edge does; more than a survey's width past it is refused with
the extent, which is what a coordinate pasted from a different survey gets.

## The manual

`:h` opens it; `:h TOPIC` opens a topic. It covers every key, command and
command-line option, with examples, and it scrolls with the same keys the
viewer uses.

    :h            the index -- j to a row, Enter opens it, Ctrl-O comes back
    :h tutor      a first lesson, to do rather than read
    :h motion     one topic -- abbreviations work here too
    :h commands   every command
    :h options    every command-line option

It is colored by what things are, not by where they sit: **amber for the
heading, green for keys, blue for commands and options, magenta for the
placeholders** you fill in, and the terminal's own foreground for the prose.
Four hues rather than four shades, because the point is to find the key you
half remember without reading the sentence it is in.

Paragraphs are filled to the window rather than to the width they were written
at, so the manual reads the same in an eighty-column terminal and a wide one.
Tables and examples are left exactly as laid out.

### Taking the text away

Every panel is a pager with a cursor -- the manual, `I`, `:ls`, `:layers`,
`:marks`, `:messages`, `:stats` -- because what is on one is usually wanted
somewhere else: an extent to paste into `:goto`, a projection to put in a
report, a command about to be typed into a shell.

    h j k l         move; w b by word, 0 ^ $ along the line
    g G  H M L      the ends of the text, and of the window
    Ctrl-F Ctrl-B   a page; Ctrl-D Ctrl-U half of one
    /WORD           find a word in this text; n the next, N the one before
    Enter           go to the :h TOPIC the cursor is on; Ctrl-O comes back
    v               start selecting; V selects whole lines
    y               copy the selection, or this line if there is none
    Y               copy this whole line whatever the column
    q               clear the selection, then close the panel

`y` puts the text on the Windows clipboard and says how much went. The lines
copied are the lines on the screen, so text that wrapped is copied wrapped --
a copy of what you read should be what you read.

The panels are read-only. Nothing there edits, and none of those keys reaches
the dataset behind the panel: **what is copied is what is drawn.** That is the
whole of the rule, and it is why a clipboard is in a program that does not
write data. `:h inspect` has it in full.

The same text prints to standard output, so it is available to a script -- or
to an agent -- with no terminal involved:

    rv --help            the index
    rv --help motion     one topic
    rv --help all        the whole manual, end to end

Colored when standard output is a terminal, plain when it is a pipe -- a
script reading this should not have to strip escapes.

## Keys and commands are one thing

Everything has two spellings: a key for the hands, and a command that says
what it does. They are not two implementations -- **every long form is written
as "press this key"**, so they cannot disagree about what happens.

| key | command |
|---|---|
| `h j k l` | `:pan left\|down\|up\|right [N]` |
| `=` `-` | `:zoom in\|out [N]` (`:zoom SCALE` still sets one) |
| `c` `C` | `:cmap next\|prev` (`:cmap NAME` still names one) |
| `i` | `:invert [on\|off]` |
| `[` `]` `{` `}` | `:contrast narrow\|widen\|down\|up [N]` |
| `m{key}` `'{key}` | `:mark KEY` `:jump KEY` `:marks` |
| `v` `V` | `:region [on\|off]` `:line [on\|off]` |
| `x` | `:probe center` or `:probe COL ROW` |

The join between them is `:normal`, which presses keys:

    :normal 10j        ten steps down
    :nor v8l6ja        select a box and stretch the contrast to it

so a command can reach anything a key can, and a key can reach anything a
command can by typing it. Like vim, `:normal` finishes what it starts -- a
sequence that leaves a half-typed command line has it abandoned rather than
handed to whoever ran it.

## Commands

Commands abbreviate the way vim's do: each declares how few characters may
stand for it, so `:w` is always `write`. A prefix that is too short lists what
it could have meant rather than guessing.

Tab completes the command before the first space and the argument after it,
wherever the argument's words are a list rv can name -- the colormaps, the
help topics, the spreads, the backends, the modes, the survey kinds, the open
datasets, buffers and bands, and a path for the five verbs that take a file.
Both extend as far as the candidates agree and then list what you might have
meant. Where Tab has nothing to offer it says so rather than going quiet.

    :ban<Tab>          gives :band
    :c cet-r<Tab>      gives :cmap cet-r2, through the abbreviation
    :h mot<Tab>        gives :h motion
    :zoom 2<Tab>       Tab has no names for :zoom

A number may abut its command, as in vim: `:ds2`, `:bu3`, `:band2`. `#` is
the one before this one -- `:ds#` flips between two datasets, `:bu#` between
two buffers, and `B` is the key for the second of those.

Pasting works: a terminal sends pasted text as though it were typed, so
whichever key it pastes with -- shift-insert in most -- reaches the prompt.
The line holds 511 characters and says so when it is full.

Several commands go on one line, separated by `|`, as in vim. A failure stops
the line rather than running the rest:

    :cmap magma | auto 5 95 | hist on
    rv --cmd "cmap magma | auto 5 95 | hist on" --render fig.png survey.tif

`:normal` is the exception and takes the rest of the line whatever is in it --
its argument is keys, and a bar could be one. A literal bar elsewhere is `\|`.

The whole list, grouped by what it is for. `:h commands` is the same list
with an example on every row, and it is the authoritative one -- it prints
from the table the viewer resolves against, so the brackets there cannot be
wrong. `tools\readmecheck.py` holds this list to that one.

    :h[elp] [TOPIC]           the manual, or what mentions a word
    :q[uit] [!]               leave; ! discards an unwritten session
    :w[rite] [FILE]           the session; FILE.png, the picture
    :wq [FILE]                write the session and leave

    :n[ext]  :p[rev]          move between the datasets in this buffer
    :d[s] N|NAME|#            dataset N, the one called NAME, or the last
    :o[pen] FILE              open another dataset and show it
    :cl[ose]                  close the one being shown
    :la[yers] [SETTING]       every dataset listed -- and drawn stacked
    :i[nfo]                   everything the file says about itself

    :e[dit] FILE              a new buffer from a file -- vim's :e
    :bu[ffer] N|NAME|next|prev|#   switch buffer; B flips to the last
    :ls                       the buffer list
    :bd[elete] [!]            close this buffer

    :pa[n] DIR [N]            left, down, up or right -- h j k l
    :z[oom] [SCALE|N:1]       raster samples per screen pixel
    :f[it]                    frame the whole dataset
    :g[oto] X Y               center there; 27.3S 147.3E works too
    :m[ark] K  :j[ump] K      set a mark, go to one; :marks lists them
    :u[ndo] [N]  :red[o] [N]  back and forward through what changed
    :no[rmal] KEYS            press keys, as though typed

    :c[map] [NAME]            gray, viridis, magma, turbo, coolwarm,
                              cet-l1, cet-l4, cet-r2, cet-d1a
    :inv[ert] [on|off]        invert the colormap
    :r[ange] [MIN MAX]        set the color range by value
    :a[uto] [LOW HIGH]        stretch to percentiles (default 2 98)
    :fu[ll]                   the dataset's own range
    :con[trast] WHAT [N]      narrow, widen, down or up
    :sp[read] [NAME]          linear, equal or log
    :col[ors] [true|256|16]   how many colors to ask the terminal for

    :s[wipe] [on|off|F]       compare two datasets across a line
    :di[ff] [on|off]          one dataset minus the next
    :t[ernary] [on|off]       three datasets as one radiometric image
    :rgb [on|off]             three bands as red, green and blue
    :hil[lshade] [on|off|gray]  light the surface from a low sun
    :hil az D  :hil alt D     where the light is; :hil z N|auto

    :b[ar] [on|off]           the color scale down the side
    :hi[st] [on|off]          the distribution of what is on screen
    :bo[rder] [on|off]        the white line round the data and its holes
    :conto[ur] [on|off|N]     contour lines N apart
    :gr[id] [on|off|N]        a coordinate grid, N apart
    :fr[ame] [SETTING]        a local grid, turned and shifted

    :re[gion] [on|off|X0 Y0 X1 Y1]   the selection box -- v
    :li[ne] [on|off|X0 Y0 X1 Y1]     the selection line -- V
    :pro[be] center|COL ROW   where the value readout points
    :cr[s] [latlon|file]      the file's system, or the readout's
    :ban[d] N|NAME|next|prev  band of a multi-band file

    :mo[de] [NAME]            what the keys mean
    :sy[ntax] [KIND]          radiometric, magnetic, gravity or generic
    :gf[x] [BACKEND]          sixel, iterm, sextant, quadrant or ansi
    :ce[ll] [WxH]             pixels per cell, when the terminal is wrong
    :l[og] [FILE]             where diagnostics go
    :me[ssages]               every status message so far, scrollable
    :st[ats]                  what the cache and the terminal are doing

## Command line

    rv [options] FILE...        several open together; tab moves between

    --band N          band of a multi-band dataset, counting from 1
    --swipe           start with two datasets split by a line
    --diff            start showing the first dataset minus the second
    --ternary         compose the first three as one radiometric image
    --rgb             three bands as red, green and blue: one file with
                      three, or the first three files
    --hillshade       light the surface from a low sun
    --render FILE.png write one frame and exit; no terminal needed
    --size WxH        pixels for --render (default 1200x800)
    --gfx BACKEND     sixel, iterm, sextant, quadrant or ansi
    --cell WxH        pixels per cell, when the terminal reports it wrongly
    --zoom SCALE      raster pixels per screen pixel (default: fit)
    --cmap NAME       initial colormap
    --colors DEPTH    true, 256 or 16 (read from COLORTERM/TERM otherwise)
    --syntax KIND     generic, radiometric, magnetic or gravity
    --cache MB        tile cache budget (default 256)
    --workers N       tile reader threads (default 2, 0 = synchronous)
    --goto X,Y        open centered there; 27.3S,147.3E works too
    --cmd COMMAND     run a : command before the first frame; repeatable
    --keys KEYS       press keys before the first frame; repeatable
    --print WHAT      value, position, level, evenzoom, status, info,
                      crs, extent, region, stats, buffers, layers or
                      messages; repeatable
    --help [TOPIC]    print the manual, or one topic of it
    --version         the version, and nothing else

`rv --help options` is the authoritative list -- it is printed from the same
table the viewer resolves commands through, so it cannot drift from what the
program accepts.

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

`:diff` shows one **minus** the other instead of either. Both are resampled
through the same view and translated into each file's own pixels on the way, so
a pixel of the result is one place on the ground in both surveys whatever grids
they were flown on. Where either side has no value the difference has none --
a difference against nothing is not zero.

It switches to a diverging colormap and a range symmetric about zero, so the
middle color is *no change* and the two ends are the two signs; `a`
re-stretches it, still symmetric. The readout gives both values and the
difference between them.

    rv --render change.png --diff 2019.tif 2024.tif

## Ternary radiometrics

A radiometric survey is three counts of the same ground -- potassium, thorium
and uranium -- and the question asked of them is which of the three dominates
where. A ternary image answers it by drawing all three at once, one per
color.

    rv --ternary k.rvr th.rvr u.rvr
    rv --render ternary.png --ternary k.tif th.tif u.tif

The channels are the first three datasets in the order they were opened.
Nothing guesses which file is which mineral: a program that read that off a
filename would be right most of the time and silently wrong the rest. The
status line says which file has which color, and the readout gives all three
values at the probe rather than one of them.

The three ramps are **not** red, green and blue. The eye is not equally
sensitive to the primaries -- in CIELAB their lightnesses are 53, 88 and 32 --
so a unit of thorium on a green channel arrives looking nearly three times as
strong as the same unit of uranium on a blue one, and which mineral appears to
dominate depends partly on which channel it happened to be given. These are
Peter Kovesi's basis colors for ternary images, which reach lightness 50, 46
and 44, within six of each other.

Each channel keeps its own color range, because three counts of different
minerals in different units share no scale. `tab` picks a channel and `a`, `[`,
`]`, `{` and `}` stretch that one; the status line names the channel they are
working on.

A pixel needs a value in all three. Two counts and a hole is not a ternary
color, so it draws as nodata -- for the same reason a difference against
nothing is not zero.

## Satellite and aerial imagery

A satellite scene is one file to a band, and a picture of the ground is three
of them:

    rv --rgb red.tif green.tif blue.tif
    rv --rgb nir.tif red.tif green.tif
    rv --rgb photo.tif

The first is true color and the second the false color that shows vegetation
red; press `a` to stretch the three, which a band of reflectance needs. The
third is a file that already holds three bands -- an aerial photograph, a
scene's ready-made true color -- and is drawn as it is.

Sentinel-2 and Landsat bands, NAIP photographs, the Copernicus elevation
model and OpenAerialMap's drone surveys open as they are published. Where a file carries GDAL's scale and
offset the readout is the value rather than the stored count, and `I` says so.
What is not GeoTIFF -- JPEG 2000, HDF, netCDF -- is one `gdal_translate` and
a pipe away. `:h imagery` has the keys, and
[`docs/IMAGERY.md`](docs/IMAGERY.md) has where each product is downloaded
from and what each measured to.

## Shaded relief

`s` lights the surface from a low sun, so shape is read as shape rather than
inferred from color. Press it again for the light alone in gray, again for
off. `S` turns the light by 45 degrees, `2S` by 90.

    rv --hillshade survey.rvr
    rv --render fig.png --cmd "hillshade gray | hillshade az 45" survey.tif

Turning the light is the control worth pressing repeatedly: a feature running
*along* the light disappears in it, which is a property of the lighting and
not of the ground. A lineament seen at one bearing and not another is a
lineament; one seen at every bearing is a feature.

Two honest caveats, both of which the status line and `:h hillshade` state.

**It is the relief of what is on screen.** The gradient is taken across the
picture at the overview level the view is drawn from, so zoomed out it
describes the averaged surface -- gentler than the ground, without the small
features, because those are not on screen either. Shading the full-resolution
data instead would draw relief the screen cannot show. `G` is where the
shading is of the data itself.

**The vertical exaggeration is a choice unless your values are a height.**
`z` is the ratio of the value's units to the ground's: 1 for elevation in
meters on a meter grid, and undefined for counts per second against meters,
where relief is a metaphor. So unless you name one with `:hil z N`, it is
measured -- the value putting the steepest tenth of the frame at 45 degrees --
and the status line shows it with a star to say the program chose it:

    shade 315/45 z229* per meter

A geotransform in degrees is converted to meters first, at the latitude in
the middle of the view, and the line says so. Without that, a `z` of 1 would
be out by a factor of about a hundred thousand and out by different factors
east and north, which tilts the light rather than merely exaggerating it -- a
plausible picture of a survey nobody flew.

Nodata is not shaded and does not enter its neighbors' gradients; the edge
of the raster is the same case as the edge of a hole, so neither draws a rim
that is not in the data.

## Perceptually uniform color maps

`cet-l1`, `cet-l4`, `cet-r2` and `cet-d1a` are from the CET set published by
the Centre for Exploration Targeting, described in Peter Kovesi, *Good Colour
Maps: How to Design Them* (arXiv:1509.03700) and released under CC-BY. Equal
steps along them are equal steps to the eye.

An ordinary ramp is not. Measured on the maps this program already shipped,
the lightness step over an eighth of the map varies by 30% in `gray` and by
100% in `viridis`; in `cet-l1` it varies by 12%. `turbo` is not monotonic in
lightness at all -- ninety of its 255 steps go backward -- which is why it
draws boundaries that are not in the data. Through a map whose lightness races
and crawls, the same anomaly looks strong in one part of the range and weak in
another, and nothing on screen says which is which.

| map | what it is for |
|---|---|
| `cet-l1` | gray, done properly |
| `cet-l4` | black-red-yellow, for counts |
| `cet-r2` | a rainbow that is safe to use |
| `cet-d1a` | blue-white-red, for a signed field |

The tables are carried whole in `src/render/cet.c` rather than resampled onto
a few anchors like the other maps: sampling every eighth entry leaves about
1 dE of error against the real table, and it lands where the map curves most,
which is exactly where the uniformity is being paid for.
`tools/mkcet.py` regenerates them.

## From a script

`rv` does not need a terminal to draw:

    rv --render survey.png --size 1600x1000 --cmap magma survey.tif
    rv --render detail.png --goto 27.5S,147.5E --zoom 1 survey.tif
    rv --render fig.png --cmd "auto 5 95" --cmd "hist on" survey.tif
    rv --render fig.png --keys "10jv8l6ja" survey.tif

`--print` is the answering half: it writes what the viewer would have shown as
words rather than as a picture, so a program driving this one can act, ask and
see without a terminal anywhere.

    $ rv --print value --zoom 1 --cmd "goto 27.5S 147.5E" survey.tif
    47.5837326

`value`, `position` and `level` are one answer with no sentence around them,
which is what something parsing the output wants. **A place with no value
reads as a word rather than a number** -- `nodata` for a hole, `--` for outside
the raster -- so an answer can never be mistaken for a reading. `status` gives
the whole line instead:

    $ rv --print status --zoom 1 --cmd "goto 27.5S 147.5E" survey.rvr
    survey.rvr  4096x4096 float32  L0 1:1  549425.00 6958025.00 = 47.5837 ...

Keys and questions compose, so measuring an area needs no option of its own:
put a selection up with `--keys`, then ask for the line it changes.

    $ rv --keys v10j20l --print status survey.rvr
    -- REGION --  2048x1024  min 6.3683  mean 42.559  max 73.054  n=8192 ...

    $ rv --keys V20l10j --print status survey.rvr
    -- LINE --  2290 samples, 114.5 km  min 20.433  mean 39.859  max 65.515 ...

A program driving this one has the exit status and nothing else to go on:
**0** did what was asked, **2** the command line was wrong, **1** the command
line was fine and the work failed. `--cmd` and `--keys` differ there on
purpose -- a `--cmd` is an instruction and a refused one stops the run, while
keys are typing and typing something wrong is not a failure, so the complaint
goes to `--print messages` and the run still exits 0. `tools\exitcheck.ps1`
checks those, and that every option the manual names is one the parser accepts.

`:probe COL ROW` asks about a raster position whether or not it is on screen,
so a value can be read without arranging the view around it.

`--zoom 1` matters when a value is what you want: at any other scale the
readout reports the pyramid level it is drawing, which is an average of the
samples rather than one of them. The level is always named -- `L0` is the data,
`L3` is not -- so a printed line never claims more than it knows.

`--cmd` runs anything the `:` line accepts, which is what stops `--render`
needing an option per feature: whatever the viewer can show, a script can write
out. A command that fails stops the run and says which one, rather than
producing a picture that quietly is not what was asked for.

which makes a figure for a report, or a thousand of them for a directory of
surveys. `:write FILE.png` saves what is on screen from inside the viewer.

The PNGs are compressed by our own deflate -- about a quarter of a megabyte
for a 1200x800 view, against nearly three uncompressed.

## Pipes, and other programs

`-` is standard input, so a format rv does not read is one converter away and
no temporary file is left behind:

    ogr2ogr -f CSV -lco GEOMETRY=AS_XY /vsistdout/ wells.gpkg | rv -
    gdal_translate -q -of GTiff model.nc /vsistdout/ | rv -

The keys still work, because they come from the terminal rather than from the
pipe. What comes down a pipe is held in memory -- it cannot be read backward
-- so it is for what fits, and past 1024 MB the answer is a file.

Going the other way, three answers are shaped as another program's arguments:

    rv --print crs survey.tif          EPSG:32755
    rv --print extent survey.tif       xmin ymin xmax ymax
    rv --print region day2.rv          the box you drew, the same shape

so `$( )` is all the glue there is:

    rv --zoom 1 --print position survey.tif |
        cs2cs $(rv --print crs survey.tif) EPSG:4326
    gdalwarp -te $(rv --print region day2.rv) survey.tif crop.tif

The second is the whole division of labor: you draw a box with `v` and write
the session, rv hands over four numbers, and GDAL does the cutting. rv chose
where and wrote nothing.

From Vim, `:!rv %` looks at the file being edited and `:r !rv --print info
survey.tif` reads what rv says into the text; a session is a text file of rv
commands, so Vim is its editor. `rv --help shell` has all of it, including
which shells pass a raster through a pipe intact -- Windows PowerShell 5 does
not, and rv says so when one arrives re-encoded.

## Terminals

Developed against WezTerm on Windows, which supports the Kitty graphics
protocol, mouse reporting and ConPTY. Windows Terminal and mintty are checked
too -- all three by photograph, and each needs a different backend without
being told which.

At startup `rv` asks what the connection supports and picks a backend. An
advertised capability wins: if Sixel is offered in the device attributes, the
Sixel backend gets it -- which is how Windows Terminal is driven. That answer
comes from ConPTY rather than from the terminal, measured by how fast it
arrives, and that turns out to be the more useful of the two: it says whether
the *pipe* will carry Sixel, which is what decides whether a picture ever
reaches the far end. Failing that,
a terminal that names itself WezTerm or iTerm2 gets the iTerm2 inline image
protocol, since ConPTY drops the sequences Kitty graphics is built from before
the terminal ever sees them. Failing that, quadrant characters -- which is
what mintty gets, being the one of the three that implements no pixel protocol
this program can reach.

`--gfx sixel|iterm|sextant|quadrant|ansi` overrides the decision and is
never second-guessed -- but it is checked. If what the terminal said means the
named backend cannot draw, the status line says so and names one that can:

    iterm may not draw: mintty has no iTerm2 images -- :gfx quadrant

A blank window with a working status line looks exactly like a broken
program, so it is worth a line. Nothing is said when the terminal answered
nothing, because silence teaches nothing.

How many colors to ask for is read from `COLORTERM` and `TERM`, and from who
the terminal says it is -- `TERM_PROGRAM`, or its own answer to XTVERSION,
which crosses SSH where `TERM_PROGRAM` does not. The name counts because
several terminals have been 24-bit for a decade and still report
`TERM=xterm`: mintty is one, and read from the environment alone it drew a
viridis ramp as three blocks of gray, teal and yellow. A name can only raise
the guess, never lower it, and never over `--colors`.

The guess is still sometimes wrong in a way that looks like a broken
program -- tmux without `RGB` in its `terminal-overrides` passes a
24-bit escape through mangled, and a 256-color terminal at the far end of an
SSH session shows the wrong color rather than none -- so `:colors true|256|16`
and `--colors` override it.

**At sixteen colors, ask for a gray colormap.** A hue ramp has nowhere to
land: viridis collapses onto four unrelated hues and the structure goes with
it, while a gray ramp lands on the four grays the terminal has and still reads
as data. The program says so when it detects sixteen.

One rule is worth knowing if you are writing anything similar: **an inline
image is only drawn if the cursor is visible when the sequence arrives.** The
identical bytes are discarded with the cursor hidden, which is the state every
full-screen program is in. Each backend here shows the cursor around the image
and hides it again afterward.

If text output is all that gets through, the fallback is `quadrant`: 2x2
pixels to a character cell instead of 1x2, so twice the pixels -- 316x86
rather than 158x86 on a 158x43 grid. The price is that the four pixels in a
cell share two colors, which on a colormapped raster is hard to see. It is
also *cheaper* than half-blocks rather than dearer, 74 KB and 0.49 ms a frame
against 145 KB and 0.65, because quantizing a cell to two colors makes long
runs where exact per-subpixel color makes none.

`sextant` is half again as much detail, 2x3 to a cell, and is not chosen
automatically. No terminal can be asked whether it has the glyphs, and they
are not universal: photographed side by side, WezTerm draws them and Windows
Terminal shows a replacement character in every cell. So if `:gfx sextant`
gives a grid of boxes with roughly the right colors behind them, that is what
has happened, and `:gfx quadrant` is the answer. Press `g` in `termcheck` to
see which your terminal draws.

`ansi` is the only text backend that keeps color exactly -- one cell is one
pixel wide and two tall, each with its own color. Reach for it to tell a
color problem from a protocol one.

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

ConPTY is not uniform about this, and the asymmetry is useful: it forward
unrecognized **OSC** sequences to the terminal while dropping unrecognized
**DCS** (microsoft/terminal#17313). Kitty graphics is APC and Sixel is DCS;
the iTerm2 inline image protocol is OSC 1337. So `--gfx iterm` is the one
image protocol with a documented route through ConPTY, and it is worth trying
before giving up on pixels.

Two things to check on WezTerm specifically:

- `enable_kitty_graphics = true` is **not** the default. That advice used to
  stop there, which left the whole Kitty conclusion resting on measurements
  possibly taken with the protocol switched off at the far end. It was
  checked before the backend was removed: with
  `--config enable_kitty_graphics=true` the APC query still went unanswered
  and `--gfx kitty` still drew nothing, photographed at 0.01% of the window
  colored. The setting really was applied -- misspell the key and WezTerm
  refuses to start at all, so being started is the evidence that it was
  accepted. **There is no `kitty` backend now**; it drew in none of the
  three supported terminals and was deleted. `--gfx kitty` exits 2 and
  names the five that exist. The measurement is kept because it is the
  reason there is no such backend, and a reader who does not know it will
  propose writing one.
- WezTerm ships its own `conpty.dll` and prefers it over the system one; the
  20240203 release bundles one from February 2024, before the ConPTY work on
  Sixel passthrough. The version that decides this is whichever `conpty.dll`
  the terminal loaded, not Windows' own.

If no image protocol survives, text output is not a consolation prize -- it is
the whole product, which is why the mosaic backends exist.

## When something looks wrong

    :st[ats]                  the first screen to open: cache, terminal, frames
    :me[ssages]               what the status line showed and lost
    :log rv.log               write diagnostics to a file from here on
    set RV_LOG=rv.log  or from the start, before launching

`:stats` says which backend was chosen and what the terminal answered, the cell
and framebuffer size, the scale and pyramid level being drawn, how full the
tile cache is and how often it is hitting, how many tiles are still coming, and
the minimum, mean and maximum of the last thirty-two frames -- a mean on its
own hides the one bad frame, which is usually the interesting one. The same
block is written to the log on exit, so a log sent with a complaint already
carries the state that explains it.

The log records what the terminal answered when asked what it supports,
which backend was chosen and every input to that decision, what each file
turned out to be, the geometry of each new frame, any frame slower than two
frame times and what it was drawing, and every status message. It is the
difference between a bug report and a description of one.

`rv --render out.png` draws the same frame with no terminal involved, which
is how you tell a drawing problem from a terminal problem in one command.

## Documentation

- [`docs/ROADMAP.md`](docs/ROADMAP.md) — the goal, the plan, and what is broken
- [`docs/REVIEW.md`](docs/REVIEW.md) — the architecture, evaluated at the first objective
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — layers and the frame path
- [`docs/SPLITS.md`](docs/SPLITS.md) — what a second pane would cost, and why not yet
- [`docs/FORMATS.md`](docs/FORMATS.md) — every format it reads, tag by tag, and what it refuses
- [`docs/FORMAT.md`](docs/FORMAT.md) — the `.rvr` byte layout
- [`docs/IMAGERY.md`](docs/IMAGERY.md) — satellite and aerial products: where they are, what opened
- [`docs/TESTING.md`](docs/TESTING.md) — how this is tested, and by hand
