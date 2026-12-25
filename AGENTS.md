# AGENTS.md — geotty

## What this is

geotty is a self-contained, terminal-native **viewer for spatial data**: grids,
and the points and lines of a survey before anybody gridded it. It was built
for radiometric geophysical data and is aimed there first, but nothing in it
is specific to that and the aim is wider -- to be very good at showing
spatial data in whatever terminal it finds itself in.

It does one thing. Everything else -- converting, reprojecting, cutting,
editing text -- belongs to programs that already do it well, and geotty's part
is to sit beside them on a command line without friction: read standard
input, answer on standard output one fact to a line, exit with a status that
means something. GDAL, PROJ and Vim are companions, never dependencies.

It opens a raster larger than memory, pans and zooms from the keyboard and
the mouse, inspects values and coordinates, changes the color scale,
survives a resize, stays responsive while reading, and quits cleanly
(`docs/REVIEW.md`). It reads the rasters, vectors and point clouds listed in
`docs/FORMATS.md`, with nothing linked in to do it.

The project should stay small, understandable, and almost free of third-party
dependencies.

## What this is never

**geotty does not edit spatial data.** This is not a preference to be
revisited when a feature would be convenient. It is what the program is.

It never writes to a dataset. It never converts one. It never repairs,
reprojects, resamples-to-disk, georeferences, digitizes, or otherwise
produces spatial output of any kind. A raster it has opened is opened for
reading and is left exactly as it was found.

The only things it may write are:

- a PNG of what is on screen (`--render`, `:w FILE.png`)
- a diagnostic log (`:log`, or `GEOTTY_LOG` in the environment)
- a session file (`:w`, `:wq`) — where the data is and how it is arranged,
  written as the `:` commands that rebuild it; paths and settings, never
  a sample of anybody's data
- text on the system clipboard (`y` in a panel) — the characters already on
  the screen, selected by the person looking at them

All four are pictures of a session, not data. None is a spatial file.

The clipboard was the fourth and was added deliberately rather than let in.
The test it had to pass is the one above: it copies what is *already drawn*,
at the user's keystroke, and it cannot reach a sample the panel does not
show. A panel holds an extent, a projection, a command — the things somebody
needs in a report or in the next shell line. Handing those over is showing,
not writing. A yank that could reach into the raster and serialize values
would be a different thing and is not what this is.

The same rule is why a dataset arriving on standard input is held in memory
rather than spooled to a temporary file. A pipe cannot be seeked, so it has
to be somewhere; putting it on disk would be geotty writing a copy of somebody's
data, so it is held, bounded, and refused past the bound with the remedy.

If a task seems to need writing spatial data, the answer is an external tool
— `gdal_translate`, `gdalwarp`, `gdaldem`, `cs2cs` — and, at most, a message
from geotty naming the command to run. Naming the command is help. Running it is
not our business.

This rule exists because a viewer that edits is two programs, and the second
one needs a undo model, a save model, a conflict model, and a much larger
claim on the user's trust. Refusing all of that is what keeps this one small
enough to be correct.

Related and equally settled: this is not a GIS, not a layer manager, not a
processing pipeline, and not a text editor. Vim and Neovim remain the tools
for text; geotty is the visualization counterpart, and the two should
cooperate through a small command-line interface rather than being coupled.

## Current phase: compose

Consolidation is largely spent: the last deletion sweep found one dead
function among 317 and nothing else (`docs/HISTORY.md`). The work now is
outward -- making geotty something other programs and other terminals can rely
on -- and the test of every item below is the same: does this make geotty a
better neighbor, or a bigger program?

In priority order:

**1. Draw correctly in any terminal.** This is the hardest part to get right
and the part with the least evidence under it. A terminal geotty has never met
must get a picture, and the right one. Evidence here comes in three grades
and they are not to be confused: *photographed* (a real terminal, a capture,
a number), *captured* (the terminal's real replies, replayed), and *recalled*
(what its documentation says). Every claim about a terminal says which.
Raising a row from recalled to captured is always worth doing.

**2. Compose on the command line.** Standard input in, one fact to a line
out, exit statuses that mean something, output that needs no taking apart.
An answer another program needs should be an argument it can take. When
something is awkward to script, that is a defect in geotty's interface and not
a reason for a feature inside geotty.

**3. Documentation to Vim's standard.** Every key, command and option with an
example that is run; a lesson a newcomer can do (`:h tutor`); a manual that
can be walked rather than only read -- Enter follows the reference under the
cursor, Ctrl-O comes back, and `/` finds a word in whatever panel is up.

**4. Open the major formats natively.** Decided on 24 December 2026, and the
reverse of what stood here before: converting is one command for one file and
a mess for a directory of them. A format earns a reader when many people have
files in it, its specification is public, and the reader stays small enough to
be fuzzed and checked against GDAL. What fails that test -- ECW and MrSID,
which are proprietary, JPEG 2000 and the Esri file geodatabase, which are very
large -- stays one converter and a pipe away, and the manual says which.

**5. Only then, features inside geotty.** And only with a concrete need.

### What does not change

The consolidation rules are standing rules, not a finished phase:

- **Delete what does not work.** Code no supported configuration exercises
  is unverified weight. No fake or partial implementations for theoretical
  portability.
- **Delete what earns nothing.** An option nobody needs, a second way to do
  something there is already a way to do.
- **Prefer a rewrite that removes lines to a patch that adds them.**
- **Where two mechanisms do one job, keep the better and remove the other.**

Every change must leave the checks green and the documentation true. A
removal that quietly drops behavior is a bug, not a simplification: say
what went, in the commit, with the measurement that justified it.

`app/` remains larger than anybody wants -- 18,711 lines -- and "meaningfully
smaller" has to be earned by deletion rather than by splitting: a
`command.c` split was measured at 44 names across the seam.

## Where things stand

Measured on 24 December 2026, except where another date is given. Older
entries, each with its own numbers and its own findings, are in
`docs/HISTORY.md`: they are a record of what was believed on the day and this
file is the rules.

### Size

Counted with `cat $(git ls-files DIR) | wc -l` in bash, pictures left out.

    src        60,595 lines in 123 files    tests     51,160
    docs       12,700 lines in 15 files     tools     18,685

    app/       19,203   data/    24,501   render/   4,468
    geo/        3,926   terminal/ 2,384   util/     3,761
    platform/   1,314   ui/         360

Nearly all the growth since November is formats, and what they say about
themselves: fifteen thousand lines in `data/` and two in `util/`, in files that touch nothing else. A reader is
allowed to be long; it is not allowed to be known about outside `raster.c`.

### What passes

    build\tests.exe                528,047 checks, 0 failures
    tools\exitcheck.ps1            102 checks
    tools\examplecheck.py          189 examples
    tools\check.ps1                all 25 checks pass
    tools\mutcheck.py              1,159 mutations in 172 files
    both compilers                 0 warnings

`tests.exe` runs its suites eight at a time; `tests.exe NAME` runs one.

### What it reads, and on what

Windows only; `platform/windows/` is the whole platform layer. WezTerm,
Windows Terminal, mintty and Alacritty are the four terminals anything has
been *photographed* in. What geotty decides in two dozen others is a table
that runs (`test_terminal_table`), and `docs/TERMINALS.md` says which rows
were captured and which were written from memory of a terminal's
documentation.

What it reads is in `docs/FORMATS.md`, each told apart by what is inside the
file where content can settle it, and any single-file format on standard input.
Anything else is one converter and a pipe away: `:h shell`.

### Least proven

- **What a file says about itself.** Hours old: titles, units, dates,
  processing history, the words of a shape, in every reader, shown by
  `:info`, `--print meta`, `--print feature`, the status line and the color
  bar. Attributes of 98 NetCDF and HDF5 files, tags of 36 TIFFs and 31,747
  text values of four vector files agree with GDAL. The Geosoft, ER Mapper,
  Surfer, ENVI, GDF2, KML and GPX side was read by eye. Which variable of an
  HDF5 file is a quality flag, and so listed last, is partly a guess from
  its name.
- **The curve, the traces and blink.** Hours old. Two hundred checks,
  twenty-six mutations and three photographs in WezTerm. One real survey
  has been drawn as traces, zoomed out, and it took 4.2 s to open and draw;
  the time per frame was not measured. Nobody has yet used blink to find
  something.
- **Following a session file.** New on 24 December 2026. `geotty day.geotty` replays
  the file when another program writes it, keeping the place unless the place
  is what changed; a dataset's companion files (`.ers` data, `.dbf`, `.prj`,
  `.gi`, `.xml`) are watched with it. Sixty-odd checks, eleven mutations and
  one pair of photographs in WezTerm. Everything is opened again on each
  replay, so a session over a large text survey or database pays its open
  time per save; not measured.
- **Standard input.** A day old. The readers are unchanged and a pipe is
  served to them as memory, so what is new is forty lines in `plat_win.c`.
  Checked through real `ogr2ogr` and `gdal_translate` pipes and by
  `exitcheck.ps1` through `cmd`. The keyboard-behind-a-pipe path (`CONIN$`)
  has a photograph in WezTerm and one in mintty behind it and no machine
  check; nobody has tried it in Windows Terminal, where the tool that
  photographs cannot post keys.
- **`--print crs`, `extent`, `region`.** A day old. Checked against `cs2cs`
  and `gdalwarp` once each, by hand; the shapes are held by `exitcheck.ps1`.
- **The terminal table's recalled rows.** Eighteen terminals whose replies
  nobody captured -- Alacritty and kitty were captured on 15 November and
  both were wrong in the recalled row about something. The table is right about geotty and unverified about them.
- **Searching inside a panel.** Hours old. Seventy-odd checks and sixteen
  mutations, and one photograph in WezTerm. It looks along lines as they
  are wrapped, so two words the window broke apart are not found together.
- **Following a reference in the manual.** Hours old. Twenty-odd checks
  and eleven mutations behind it, and two photographs in WezTerm: Enter
  from the tutor reached `:h limits`, Ctrl-O came back to the line. The
  panel's footer is drawn text the suite cannot see and was read off a
  photograph, once.
- **The clipboard**, still: one observation by hand in August.

- **The JPEG decoder.** Hours old, 482 lines, and the first lossy thing
  in the tree. Agrees with libjpeg to one count on six of its streams and
  to ten on a real orthophoto; 19 mutations, every prefix of three streams,
  a clean run under AddressSanitizer and a fuzz of two JPEG GeoTIFFs. One
  real file has been through it. Twelve-bit, progressive and arithmetic
  JPEG are refused untried, because no example of one in a TIFF was found.
- **Imagery.** Hours old: `:rgb`, a file's scale and offset, overviews
  that round down. Each was found by downloading a real product and has a
  fixture test and mutations behind it; the products themselves are in
  `data\satellite`, which is not in the repository, and
  `docs/IMAGERY.md` says how to fetch them again. Whether a per-channel
  stretch is a fair true color was judged by eye, once.

### Known open

1. Two character cells in 1,374 lose the line that says where a survey
   stops, above the color ramp. Not re-measured since 28 August.
2. `gty_render_vector` walks every reading each frame: 9.8 ms per million.
3. Contours cost 6.8 to 6.9 ms of a 1600x1000 frame. Not re-measured.
4. A delimited-text file's columns cannot be chosen by hand.
5. The caret sits on a double-width character rather than after it.
6. `--cmd` is one undo step per option, not per command; not in the manual.
7. **A damaged block in a Geosoft database is dropped and nothing says
   so.** TIFF, ERS, `.grd` and `.gdb` were fuzzed on 15 November --
   13,150 runs, no crash, no hang (`tools\fuzz.py`, `tools\fuzzgdb.py`) --
   and this is what the database run left open: single-page damage usually
   changes nothing visible, by design, and `:info` does not count the
   blocks it could not use. The database is also the least fuzzed of the
   four, two distinct refusals against TIFF's 111.
8. **What the newest readers have still not met.** Some two hundred files
   from agencies and other people's programs were opened on 24 December 2026
   and compared with GDAL at a few cells or by extent and point count
   (`docs/FORMATS.md`, under each format): NetCDF and HDF5 products, SRTM,
   Surfer 6 to 10, Esri grids and shapefiles, LAS 1.0 to 1.4, KML, GPX,
   GeoJSON, QGIS GeoPackages and ASEG-GDF2. Ten defects came of it, four of
   them a wrong position or a wrong system. Not opened: anything NASA keeps
   behind a login (ICESat-2, SMAP, MODIS), a `.flt` or GeoPackage written by
   ArcGIS, a whole ENVI scene. An ICGEM grid is refused. Not fixed: an extent in
   radians or kilometers does not name its unit. HDF-EOS corners and ODIM's
   gain and offset are shown and not applied.
9. `tools\shot.ps1 -Post` loses some letters on the way into WezTerm --
   p, r, t, u and z at least -- so `:picture zoom` arrives as `:ice oom`.
   Found photographing search; not explained. A posted word has to be
   spelled from letters that arrive, and older photographs taken with
   `-Post` are worth a second look.
10. `--print info` is laid out for a person. A program wanting the pixel
    size or the band names still takes a paragraph apart.

### Patterns worth carrying

Each of these was paid for; `docs/HISTORY.md` has the receipts.

- **Check what the instrument is measuring before you believe what it says
  about the program.** A green check that is not looking is the most
  expensive thing in the tree, because nobody re-examines it.
- **A new test is unverified until it has failed.** Break the thing it
  names and watch it catch that.
- **A document nothing reads is a document that is wrong.** Where a claim is
  mechanical -- a name, a count, a list -- write the checker with it.
- **Grep for the principle, not the symptom.** The comments in this tree are
  searchable specifications.
- **Before believing a disagreement, ask whether its size is the size of the
  error you are hypothesizing.**
- **A check that fails, passes and fails again with no edit between is two
  different binaries**, not a flaky check.
- **A shell between you and a file eats backslashes.** New on 15 November,
  and it had already happened before anybody noticed: `examplecheck.py`
  held a single byte 0x01 where `\1` was meant, invisible in every editor
  and every diff, and for that reason had never run five README examples.
  The same thing happened four more times that day while writing patches
  through a here-document. Write anything with a backslash in it to a file
  with a tool that takes the text literally, and `file FILE` afterward --
  "data" where "text" was expected is the tell.

## Documentation standard

Documentation is not a chore attached to this project. It is most of what
makes the project worth having, and it is held to the same standard as the
code.

**Everything a user can type is documented, with an example.** Every command,
key, and option. `geotty --help TOPIC` is the manual; `:h TOPIC` is the same
text in a panel.

**Comments say why, not what.** The code says what. A comment earns its place
by recording the reason, the alternative that was rejected, and the
measurement that settled it. "Measured at 15.1 ms, and 14.6 with the buffers
kept — three per cent, not worth the state" is a comment. "Encode the frame"
is not.

**Negative results are written down.** An idea that looked obviously right
and did not work is worth more than silence, because the next person will
have the same idea. Record what was tried, what it measured, and why it was
dropped, next to the code it concerns.

**Two audiences, two texts.** A person at a keyboard wants a short entry that
says what to press; a program driving `geotty` wants exit statuses, output
shapes, and as many worked examples as exist. One text serving both serves
neither. So human topics are brief, structured like Vim help, and carry only
examples that are obvious at a glance; agent topics are marked `hidden` in the
topic table, are left out of the index, answer to their name, and are as long
as they need to be. `geotty --help agent` is the first of them, and `geotty
--help` names it in the shell output only.

**A word gets an answer, not a list of places to look.** A reader has an
extension, or what their last program called the thing. `:h words` is the
table of those (`src/app/words.c`): one screen each, what it is, something to
type, what surprises people. A new format or a new idea is not finished until
it has one, under every name people have for it. `tools\wordcheck.py` opens
each by each name, runs every command it gives, and fails when a reader has
no entry.

**The reason lives in `docs/`, not in the manual.** A topic that has grown
into an essay is a topic somebody will stop reading. Move the derivation, the
measurement and the rejected alternative into `docs/`, keep the conclusion in
the topic, and name the file — `refcheck` checks that the file still exists,
the same way it checks a `:h` reference.

**Documentation is checked, not asserted.** `tools\check.ps1` verifies that
every command, format, colormap and cross-reference the manual names actually
exists, that every documented example runs and changes the picture, and that
every status message fits the window it will be read in. When you add a kind
of documentation, add the check that keeps it true.

**American English.** Color, center, meter, gray, behavior, -ize. The tree
was British until 15 November 2026 and was converted in one commit;
`docs/HISTORY.md` was left as written. A British spelling survives only where
it is not prose: a token geotty must go on reading (`:hillshade grey`,
`:colours`, `probe centre`, the `metre` of a WKT unit), a word a reader may
search the manual with (the synonym table in `help.c`), and a proper name.

**Say what is not known.** A claim that is argued rather than measured should
say so. A limit that cannot be tested should be named as a limit. `TESTING.md`
and `REVIEW.md` are meant to be read again later; both are more useful for
recording what was *not* established than for listing what was.

## Design philosophy

1. Prefer simple, explicit structure over frameworks and abstraction.
2. Prefer boring, inspectable code. Clever is a cost paid at every reading.
3. Minimize third-party runtime dependencies.
4. Implement core mechanisms ourselves when they are small and inspectable.
5. Treat GDAL and PROJ as optional external command-line companions, never as
   runtime dependencies.
6. Keyboard interaction is primary; mouse interaction is optional and good.
7. Never block the interactive UI on disk I/O or expensive computation.
8. Never assume a raster fits in memory.
9. Keep startup fast.
10. When uncertain between the simple thing and the general thing, choose the
    simple thing.

## Architecture

The layers, and the direction of dependency:

    app/        state, keys, commands, panels, the loop
    ui/         viewport mathematics
    render/     resampling, color, framebuffer, overlays
    data/       raster and vector models, a reader per format, tile cache
    geo/        geotransform, extent, projections
    terminal/   raw mode, VT input, graphics backends
    platform/   files, threads, timers, console — Windows only
    util/       buffers, base64, PNG, inflate, deflate, LZW, JPEG, ZSTD, LERC, log

Nothing above `platform/` may include `windows.h`. `geo/` depends on nothing
but itself. `ui/` depends on nothing but `util/`. These hold today; check
them rather than assume them.

One inversion is deliberate and documented: `util/log.c` calls `gty_time_ns`
and the `gty_file_*` family, because a log needs a timestamp and needs to open
a file by the name the user gave, which `fopen` on Windows cannot do.

`app/` is the largest directory, and the seam between `app.c` and `draw.c`
is `app/internal.h`. That file holds two lists and they are not the same
measure: the seam proper — names one half calls in the other, nine when the
file was split — and a second list of names used only inside the file that
defines them, declared so a test can call them without a terminal. Reading
the two as one is how the seam came to look twice as wide as it is, so the
count is not repeated here: `app/internal.h` owns it, and says of the first
list that growth means the split is wrong rather than inconvenient.
Narrowing it is squarely within the current phase; `REVIEW.md` records how
the names divide.

## Language

C. Not C++ for convenience, and no UI framework.

The reasons are minimal runtime assumptions, direct access to platform
facilities, control over memory and I/O, a small inspectable dependency
surface, and easy interoperation with scientific C libraries.

## Dependencies

As few as possible. Use the C standard library, the Windows API behind
`platform/`, standard terminal escape sequences, direct file I/O, native
threads and timers.

Before adding a library: establish that the functionality is genuinely
substantial, estimate a small internal replacement, prefer a small stable
dependency to a framework, document why it exists, and reject anything that
would dictate the architecture. Never add one to make a prototype faster.

## Terminal layer

The terminal layer is independent of the UI and the renderer. It abstracts
raw keyboard input, modifiers, mouse, size, cursor, the alternate screen,
ANSI/CSI output, graphics protocols, and capability detection.

### What actually works, measured

Every Windows console program's output passes through ConPTY, which parses
the stream and re-emits it. It forwards unrecognized **OSC** and drops
unrecognized **DCS** and **APC**. That one asymmetry decides everything
below.

| backend | protocol | WezTerm | Windows Terminal | mintty |
|---|---|---|---|---|
| iterm | OSC 1337 | **draws** | no | no |
| sixel | DCS | no | **draws** | no |
| kitty *(removed)* | APC | no | no | no |
| sextant / quadrant / ansi | text | draws | draws | draws |
| automatic choice | | iterm | sixel | quadrant |

Sixel reaches Windows Terminal because the system ConPTY implements it and
says so in the device attributes; WezTerm bundles an older `conpty.dll` that
does not.

**The Kitty backend drew in none of the three targets and is gone.** It was
APC, and ConPTY never let it out; keeping it meant a protocol in every
backend list, every warning, every topic and every capability probe that had
never once put a pixel on a supported terminal. Removed in `55e404b`, which
was the first job of this phase. The row stays in the table above because
the measurement is the reason there is no such backend, and a reader who
does not know that will propose writing one. If a platform ever arrives
where APC survives it is roughly a hundred and fifteen lines to write again,
and `docs/TESTING.md` has the measurements.

Do not depend on WezTerm-specific behavior beyond the capability layer. Do
not assume any terminal has pixel graphics; the text backends are the
fallback and must stay good.

### Input

Vim-like interaction, through standard terminal protocols rather than
hard-coded terminal-specific sequences. Handle resize cleanly.

## Rendering

CPU only. No Vulkan, OpenGL, Direct3D or CUDA.

    file -> tile reader -> cache -> resampling -> color -> framebuffer
         -> terminal protocol -> terminal

A frame is three things — render, encode, write — and they are not close to
equal. Measure all three before optimizing any of them; the write is usually
the largest and is the one nobody suspects, because it does not appear in a
profiler.

The renderer keeps a clean interface so that a GPU renderer could replace it,
but no GPU work should begin until measurement demands it.

## Large data

Never assume a raster fits in memory. The viewer operates as:

    dataset -> viewport -> resolution -> tiles -> async reads -> cache -> renderer

Requirements: bounded memory, asynchronous I/O, tile caching with eviction,
prefetch where it helps, progressive refinement, no UI stall on disk, no
full-raster copies.

Demonstrated: a 48 GB raster — half again this machine's memory — panned at
1:1 with an 82 MB peak working set. Frame cost follows the framebuffer, not
the file.

If a file's storage layout makes random access expensive, say so rather than
pretending otherwise.

One exception, deliberate and bounded: a dataset on standard input is read to
its end and held, because a pipe cannot be seeked and geotty does not write
temporary copies. It is refused past 1024 MB. A file has no limit and is the
remedy the refusal names.

## Geospatial core

Deliberately small: coordinate, CRS, extent, transform, projection. Support
the systems that make radiometric viewing useful and expand from real need.
Implement the mathematics directly where practical.

Do not attempt to reproduce PROJ. Interoperating broadly — recognizing and
emitting EPSG codes, PROJ strings and WKT — is a different and cheaper thing
than transforming broadly, and a CRS that is recognized but not computable
must say so rather than silently produce wrong coordinates.

## Interaction

Borrow Vim's interaction philosophy without being Vim: keyboard first,
composable commands, marks, jumps, splits, a status line, predictable motion,
and modes only where they earn their place. Modes are editor states — moving,
profiling, recoloring. A dataset's kind is not a mode; it is closer to a
filetype.

`:q` quits. A bare `q` closes a panel or a selection and says so; it does not
quit, because leaving by accident is worse than pressing one more character.

Design for ergonomics rather than copying Vim's bindings.

## Performance

Responsiveness is a requirement, not an optimization.

- near-instant startup
- input response within one frame
- roughly 60 FPS for cached viewport updates
- visible content immediately, refining progressively
- no visible stall from disk

Measure before optimizing, and measure again afterward. Keep benchmarks in
the repository. Where a target is missed, say so in `REVIEW.md` with the
number rather than rounding it into a pass.

## Concurrency

A UI thread, I/O workers, and computation workers only if measurement demands
them. No elaborate scheduler. All shared-state ownership explicit.

## Testing

Tests are required for the mathematics and the data handling: raster
indexing, coordinate transforms, projection round trips against known
tolerances, window and tile calculation, cache behavior, color mapping,
zoom and pan arithmetic, nodata, file boundary conditions, large dimensions,
and resize.

**A new test is unverified until it has failed.** Break the thing it names
and watch it catch that, every time. The failure mode is not a test that
fails wrongly; it is a test that passes while measuring nothing, because the
property held for a reason unrelated to the code — background that was
already dark, a character that appears in every line, a message no test ever
emits. Four such checks were found in a single day, and every one of them
looked green.

The same applies to any tool that produces a verdict. A tool must be unable
to produce a good verdict from nothing, and its inputs are worth checking as
carefully as its output.

What automated tests cannot cover — the terminal itself, and how anything
looks — is covered by photographs: `tools\shot.ps1` drives a real terminal
and `tools\matrix.ps1` reduces a capture to a number. Use them. Several
defects were found only by looking at a picture.

## Working practice

Work incrementally. Every substantial change should build, pass the tests,
pass a focused terminal check when terminal behavior is involved, update the
documentation, and land as a coherent commit.

Keep the program buildable at every point. Prefer vertical slices to
subsystems built in isolation. Do not spend long on speculative
infrastructure.

Commit messages carry the reasoning and the numbers: what was wrong, what was
measured, what was rejected. They are part of the documentation.

## Windows-first rule

Absolute. **Do not implement Linux or macOS platform code until the Windows
layer is complete.** Portable interfaces are fine; fake or partial
implementations to make the architecture look portable are not.

When Windows is complete, Linux, then macOS.

## Agent behavior

Behave like a long-running senior systems programmer.

Before writing anything substantial: read the existing code, read the
existing notes — `TESTING.md` and `REVIEW.md` record what has already been
tried and what is known not to work — understand the interfaces, find the
smallest useful increment, and check whether the problem is already solved.
Going looking for something the project has already written down is a
recurring and avoidable waste.

Do not expand scope without a concrete reason. Do not introduce third-party
frameworks silently. When uncertain between the simple implementation and the
general one, choose the simple one.

The one place this differs from earlier guidance: *do* rewrite working code
when the rewrite makes it meaningfully simpler or smaller. That is the
current phase. It is still not license to rewrite for taste — the test is
whether the result is smaller, plainer, and as well covered.

## Definition of "done" for this phase

The program keeps everything it does today, and:

- every terminal in the table has been raised from recalled to captured, or
  is marked as one nobody could reach
- a dataset in any format GDAL or OGR reads can be looked at with one
  pipeline, and the manual shows the pipeline
- every answer a script needs is one line it can use as an argument
- the manual can be navigated from inside the viewer: a reference followed
  and a word found (both done)
- every user-visible thing is documented with an example, and a check keeps
  that true
- the whole of `tools\check.ps1` passes, and each check has been shown to
  fail when the thing it names is broken

The objective is not to accumulate functionality. It is to leave a viewer
small enough that its correctness is obvious, and well-mannered enough that
nobody needs it to be bigger.
