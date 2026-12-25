# Roadmap

> **Since:** this was the plan while the program was being built, and it is
> kept as a record rather than kept current. Points, lines and stacked layers
> arrived although it says they would not; the source is four times the size
> it quotes; the Kitty backend is gone. What is open now is listed in
> `AGENTS.md`, and what geotty does is in [`GUIDE.md`](GUIDE.md).

`ARCHITECTURE.md` describes what exists. This describes what we are building
toward, what we have learned that changed the plan, and what is next.

## The goal, in one sentence

**A terminal program that opens a geospatial raster of any size and lets you
look at it properly — immediately, with the keyboard, with real coordinates
and real values, and with no dependencies beyond the C library and the
operating system.**

The test of "properly" is deliberately concrete. Someone with a 40 GB airborne
radiometric survey on a remote machine, connected over SSH, should be able to
type

    geotty survey.tif

and within a second be looking at the whole survey, then pan to a lease
boundary, read the counts-per-second under the cursor, tighten the contrast to
see a subtle anomaly, and know the coordinate to hand to somebody else. No
file conversion, no X forwarding, no desktop, no GIS.

Everything in the plan below is judged against that scenario.

### The three properties, ranked

When two of these conflict, the earlier one wins.

1. **Truthful.** It shows the data, not a plausible picture of the data.
   Nearest-neighbor by default, nodata visibly distinct from a real low
   value, the value readout exact, the coordinate correct or absent. A
   scientific viewer that flatters its input is worse than useless.
2. **Immediate.** Something correct on screen in the first frame, always;
   input answered within a frame; refinement visible rather than stepwise.
   Bounded memory is part of this, not separate from it — it is what makes
   the first frame fast on a file larger than RAM.
3. **Small.** No runtime dependency we did not write. Every subsystem should
   be readable in an afternoon. The whole program is currently under 10,000
   lines and there is no reason for that to change by an order of magnitude.

### Explicitly not the goal

Not a GIS. Not an editor. Not a plotting library. No vector layers, no styling
language, no plugins, no embedded scripting, no web tiles, no 3D, no
collaborative anything. Analysis belongs in the tools that already do it well;
geotty is how you *look* at the result.

## Where the project actually stands

| | Milestone | State |
|---|---|---|
| M0 | Windows skeleton | done |
| M1 | Raw mode and input | done — dedicated reader thread, VT decoder, mouse |
| M2 | Pixel graphics | done, hard-won — Kitty, Sixel and iTerm2 backends; only iTerm2 survives ConPTY here |
| M3 | Static raster display | done — `.gty`, tiled, pyramided |
| M4 | Interactive pan and zoom | done |
| M5 | Tile cache, bounded memory | done — LRU, one pinned tile, a 21 GB raster opens instantly |
| M6 | Asynchronous I/O | done — worker pool, progressive refinement, never blocks a frame |
| M7 | Color mapping and inspection | done — five colormaps, contrast control, value readout |
| M8 | Geospatial coordinates | done — geotransform, extent, and a CRS that is now interpreted |
| M9 | Projections | UTM, MGA, both conics, Web Mercator and geographic; within a centimeter of PROJ, and read from GeoKeys when there is no code |
| M10 | GeoTIFF | uncompressed, Deflate and LZW, either predictor, BigTIFF, GDAL's overviews as the pyramid; eleven encodings of one raster give one picture |
| M11 | Vim-like polish | done — motions, counts, marks, a command line, abbreviations, selection, a manual |

The honest summary has changed twice. It was **the viewer is roughly finished
and the geospatial half has just started**, and then the projections and the
CRS work landed: a position can now be read in degrees or in the file's own
units, and `:crs` switches between them, so the asymmetry that drove the plan
is gone.

What it is now: **the objective is met and the work is maintenance of a
different kind.** Nothing in the definition of done is outstanding, and the
recent commits have not been features but the same fault found in eleven
places -- the program doing something reasonable with what it was given and
not saying that it was not what was asked for. A pan that walked off the
raster, a `--goto` that landed in a corner, a `--zoom` that became a different
number, a truncated file read as a survey with a hole in it, a status line
naming last frame's colormap, a manual too wide for the terminal it is read
in. None of those is a crash and none of them looks wrong in a screenshot,
which is why finding them took reading the output rather than the source.

What is deliberately not done is listed under Known defects and Decisions
still open, and both lists are short.

## What the terminal work taught us, and what it changes

Five things were learned the expensive way. Each one changes the plan, not just
the code.

**1. An inline image only draws if the cursor is visible.** Every frame we ever
emitted went out with the cursor hidden, so every protocol looked unsupported
while working perfectly in isolation. *Change:* no rendering claim is made
without a picture of a real terminal. `tools/shot.ps1` is infrastructure and
gets maintained like infrastructure.

**2. ConPTY decides what the terminal receives.** It forward unrecognized OSC
and drops unrecognized APC and DCS, so Kitty never arrives on Windows
regardless of what the terminal implements. *Change:* the iTerm2 OSC protocol
is the primary pixel path on Windows, not the fallback; and capability
detection must keep meaning "what got through", never "what the terminal
supports".

This said "Kitty and Sixel" until Sixel was measured properly and turned out
to draw in Windows Terminal: the system ConPTY implements Sixel itself and
says so in the device attributes, so the DCS never has to reach the terminal
at all. WezTerm bundles an older `conpty.dll` that does not, which is why the
same backend draws in one terminal and not the other. The lesson above is
unchanged and the example was half wrong -- "what got through" is decided by
the ConPTY in the middle, and it is not always the same ConPTY.

**3. Text output is not a consolation prize.** On a large fraction of real
Windows setups — and on any ssh session through something unhelpful — colored
character cells are the only thing that arrives. *Change:* the text backends
are a first-class rendering path with a quality bar of their own, not a
degraded mode. Sextants draw three times the pixels of half-blocks for the same
cost and in fewer bytes; the only thing keeping half-blocks the default is that
nothing can ask a terminal whether it has the glyphs. That is worth solving
rather than living with.

**4. Three plausible theories survived for weeks because the evidence was "the
user says nothing appears".** *Change:* when a subsystem cannot be observed, the
next commit builds the observation, not the fix.

**5. Measurement contradicted the design twice** — worker threads were initially
slower than synchronous reads, and two thirds of the Sixel encode time was in a
scan nobody suspected. *Change:* the benchmark stays in the repository and is
run before and after anything performance-shaped.

## The plan

Four phases. Each leaves a program more useful than the one before it, and none
of them is a rewrite.

### Phase A — Trust the picture

*Nothing else matters until what is on screen is right on the machines we have.*

- ~~Fix the viewport sizing defect: the image renders at the 10x20 fallback
  cell size instead of the terminal's real cell size.~~ Done. Two causes: the
  capability probe stopped as soon as DA1 arrived, and ConPTY answers DA1
  itself in a tenth of a millisecond, so the cell size that came back 30 ms
  later was never collected; and the fit computed against the provisional
  viewport was never revised once the real size landed.
- Screenshot-verify every backend at several window sizes and after a resize,
  and record the verdicts in `TESTING.md`.
- ~~Decide the default text backend on evidence.~~ Done. The obvious probe —
  draw a sextant and ask where the cursor ended up — is not available to us:
  ConPTY answers `CSI 6n` itself, so the reply describes ConPTY and not the
  terminal. Nor would it answer the question if it did arrive, since it
  measures width accounting rather than whether a font has the glyph. So the
  evidence came from a photograph of each block in each terminal instead
  (`TESTING.md`), and it said the default should be quadrants: both targets
  draw them, only WezTerm draws sextants, and neither draws octants.
- ~~Terminal resize: no scrolling, no stale status lines, no torn frame.~~
  Done and photographed; `shot.ps1 -Resize` is how. A resize while tiles are
  still loading is clean too -- driven with the 21 GB raster and an 8 MB cache
  so reads are certainly outstanding. Whether a Kitty placement survives one
  cannot be asked on this machine: ConPTY drops APC, so none is ever made.
- ~~Wide-character file paths.~~ Done: paths are UTF-8 throughout and become
  UTF-16 at the Windows boundary, and the command line is recovered as UTF-16
  rather than taken from the C runtime, which had already mangled it into the
  process code page.

**Exit:** on WezTerm, Windows Terminal and one SSH session, every backend draws
correctly at three window sizes, and the sizing, resize and path defects are
closed. **Two of the three.** WezTerm and Windows Terminal are both verified by
photograph, and they need different backends -- iTerm2 and Sixel respectively --
both chosen without being told. An SSH session is still unverified, and is where
the capability probe has the least to go on.

The other two are now checked by a script rather than by remembering to look.
`tools\matrix.ps1` starts a real terminal for every backend at every size,
photographs it, and measures the capture: a frame covers 42-48% of the window
and a backend that draws nothing measures a third of one percent, so the
verdict is never close. Measured on this machine, WezTerm at three sizes and
Windows Terminal at the one size it can be started at:

| backend | WezTerm 80x24 / 120x30 / 40x12 | Windows Terminal |
|---|---|---|
| automatic | draws, draws, draws | draws |
| iterm | draws, draws, draws | blank |
| sixel | blank, blank, blank | draws |
| kitty | blank, blank, blank | blank |
| sextant | draws, draws, draws | tofu (see below) |
| quadrant | draws, draws, draws | draws |
| ansi | draws, draws, draws | draws |

Every blank there is correct behavior: Kitty graphics is APC and Sixel is DCS
and ConPTY drops both, so neither reaches WezTerm; Windows Terminal does not
implement the iTerm2 protocol. The script asserts only that the automatic
choice draws, because a check that fails on the truth is one people learn to
ignore.

**The kitty row is why there is no longer a kitty backend.** Blank in all
three supported terminals, in every window size, is not a portability margin
-- it is a protocol in every backend list, every warning, every manual topic
and every capability probe that had never once put a pixel on a machine
anybody runs this on. Removed in `55e404b`, the first job of the consolidate
phase. The row stays in this table because the measurement is the reason
there is no such backend, and a reader who does not know that will propose
writing one. Roughly a hundred and fifteen lines to write again if a platform
ever arrives where APC survives; `docs/TESTING.md` has the measurements.
Everything below that names `kitty` is a measurement taken while it existed
and is kept for the same reason.

The sextant row is the honest limit of measuring instead of looking. Windows
Terminal has no glyphs for those blocks and draws a replacement character in
every cell, in the foreground and background colors that cell asked for -- so
it measures 42.8% colored and four thousand colors, exactly like the frame it
is failing to be. Zoomed in it is a grid of question marks. That is why the
viewer neither chooses sextants nor suggests them there.

The reason it has least to go on is now fixed, which is the part that could be
done without a second machine. Over ssh there is no `TERM_PROGRAM`, and the
iTerm2 backend was chosen from `TERM_PROGRAM` alone -- so a WezTerm user
reaching this program over ssh got quadrants from a terminal that draws images
perfectly well. The probe now also asks **XTVERSION** (`CSI > 0 q`), which the
terminal answers with its own name, and a reply to a question crosses a wire
that an environment variable does not.

| | XTVERSION reply | device attributes |
|---|---|---|
| WezTerm | `WezTerm 20240203-110809-5046fc22` | no Sixel |
| Windows Terminal | no reply | Sixel present |

Measured through ConPTY with `passthru`, which now asks it. The two targets
are cleanly told apart with no environment involved at all -- and with
`TERM_PROGRAM` and `WT_SESSION` both cleared, WezTerm is still identified and
still draws, photographed.

The two columns are not the same kind of evidence, which this used to say they
were. The name is the terminal's: it comes back after 24.5 ms, having
traveled. The Sixel attribute is not -- it comes back in 0.0 ms, from ConPTY,
and the two pipes give different answers because they are different builds:

    WezTerm's bundled ConPTY   ?61;6;7;22;23;24;28;32;42
    the system one, via WT     ?61;4;6;7;14;21;22;23;24;28;32;42;52

Attribute 4 is Sixel, and only the newer one claims it. That reads at first
like the attribute being worthless, and it is the opposite: **what the bit
describes is whether the pipe will carry Sixel, which is exactly what
determines whether a picture arrives.** WezTerm implements Sixel and never
receives it; mintty implements Sixel and never receives it; Windows Terminal
receives it because the ConPTY in front of it forward it, and says so in
advance. A statement about the terminal's abilities would have been the less
useful of the two.

What remains unverified is a real ssh session end to end, which needs a second
machine or key-based login to this one.

### Phase B — Real data

*The step that turns a demo into a tool: open files we did not write.*

- ~~**GeoTIFF and BigTIFF reader.** Tiled and stripped, float32/float64 first,
  then the integer types real survey data actually uses. Overviews from the
  file when present.~~ Done for uncompressed files, and verified against
  fixtures written by GDAL rather than by us: tiled and stripped, both byte
  orders, both container sizes, int16 through float64, and overviews that
  match the average of the block beneath them exactly.
- Overviews when the file has none. Measured, on the same 6000x6000 float
  raster with and without them, fitted to a 1200x800 view:

  | | First frame | Tiles read | Resident |
  |---|---|---|---|
  | with overviews | 3.8 ms | 50 | 12.5 MB |
  | without | 149 ms | 576 — the entire raster | 144 MB |

  So a file without overviews is usable at a few thousand pixels square and
  unusable at forty thousand: the renderer touches every tile of the base
  level to draw a zoomed-out view, whatever the cache budget says. The viewer
  now says so at startup and names the `gdaladdo` that fixes it. Building a
  sidecar pyramid ourselves is the real answer and is not free -- it is
  `gdaladdo`, in our code, with a progress indicator -- so it waits until
  somebody actually has a file they cannot run gdaladdo on.
- ~~Compression: uncompressed and Deflate cover most scientific rasters.~~
  Done, with our own inflate (`util/inflate.c`), and both predictors: the
  integer one and the floating-point one, which is what makes float data
  compress at all. LZW followed, since that is what an archive from before
  Deflate contains. JPEG and ZSTD are refused with a message naming the
  `gdal_translate` that fixes them, and are not planned: one is lossy and has
  no business under scientific data, the other is a dependency.
- ~~Multi-band datasets: read the band count, let the user choose one.~~ Done:
  `--band N` and `:band N`, both interleavings, with the band shown in the
  status line only when there is a choice. Not compositing, not RGB rendering
  — one scalar band at a time, which is what the data model is.
- A `gdal_translate` escape hatch documented for everything else, since GDAL is
  a companion tool by design and not a dependency.

**Exit:** a real survey GeoTIFF from an external source opens as fast as an
equivalent `.gty`, with correct extents, nodata and value range. **Met, with
one number to keep an eye on.** On the same 6000x6000 raster: `.gty` shows
data in 3.2 ms and resolves in 6.2; an uncompressed GeoTIFF 3.8 and 9.2; a
Deflate one with the floating-point predictor 6.5 and 40.2. Steady-state
panning is 5.3 ms for all three. The 40 ms is decompression of cold tiles and
is the only figure outside its budget; it is the price of the format, and the
viewer stays responsive throughout because the first frame never waits for it.

### Phase C — Real coordinates

*Making the readout mean something outside its own file.*

- ~~Projection mathematics for the cases that matter: geographic, Transverse
  Mercator / UTM, Web Mercator. Forward and inverse, tested against known
  points and for round-trip tolerance.~~ Done, to within a centimeter of PROJ
  at forty-eight reference points across thirteen systems -- now including
  both conics, which is what national and continental grids use: Lambert-93,
  the two Canadian Lamberts, Conus and BC Albers, and the Australian Albers
  that national radiometric compilations are published in.
- ~~Enough CRS identification to recognize the common EPSG codes and the
  GeoTIFF keys that encode them, and to say plainly when it does not know.~~
  Done, including the case that matters more than more codes would: a file
  that spells its projection out in GeoKeys is read parameter by parameter, so
  a system with no EPSG code at all still works.
- ~~Readout in a *chosen* CRS, not only the file's.~~ Half done: `p` switches
  the readout between the file's coordinates and degrees. Reading it in a
  *third* system -- a neighboring UTM zone, say -- is not there and needs a
  way to name one.
- Deliberately deferred: reprojecting the raster itself. Displaying in the
  file's own grid and translating coordinates covers the scenario above;
  warping is another program's job until it demonstrably is not.

**Exit:** open a UTM survey, read a coordinate as latitude/longitude, hand it
to `cs2cs`, and get the same answer to within a meter. **Met.** The viewer
reads `27.32528S 147.30325E` at the center of a zone 55S raster; `cs2cs` says
`-27.325278 147.303250`.

### Phase D — The workspace it is meant to become

*Only after A-C. This is where the original vision starts, and where scope
discipline matters most.*

- ~~Multiple datasets~~ — done, and it was the half worth doing first.
  `geotty a.tif b.tif` opens both, `tab` moves between them, and the view is
  shared and translated through each file's geotransform, so the second
  arrives showing the same ground at the same size. Everything else --
  contrast, colormap, band, readout units -- belongs to its own dataset.
- Splits: two of them on the screen at once. The review's point stands, and
  the work above confirmed it: the hard part is which state is per-pane, not
  any widget machinery. Multiple datasets answered that question for
  everything except the view, which splits will make per-pane too.
- ~~Compare two rasters: swipe. Linked views.~~ Both done: flipping between
  open datasets is a blink comparison, and `w` puts two of them on the screen
  at once across a movable line, with the readout following the cursor across
  it. What is left of this item is a difference view -- A minus B -- which
  needs the renderer to sample two rasters at once and is a bigger change than
  either of these was.
- ~~Export what is on screen and a headless render mode, so geotty is
  usable from a script.~~ Done: `:write FILE.png`, and `geotty --render out.png
  --size WxH --zoom S --goto ...` which needs no terminal at all. It needed a
  compressor -- `util/deflate.c` -- since a stored-block PNG of a 1200x800
  view is nearly three megabytes.
- The editor-adjacent interface: a stable command vocabulary, something a
  Neovim plugin could drive without either program knowing much about the
  other. `--goto` is the first piece and closes its own loop already -- what
  the readout prints, `--goto` and `:goto` accept, in degrees or in the file's
  coordinates, told apart by the hemisphere letters.

Linux comes after the Windows layer is complete, per the standing rule, and it
will be less work than it looks: the whole OS surface is `platform.h`, about a
hundred lines, and the terminal layer will be *easier* without ConPTY in the
way.

### Phase E -- The interface it deserves

Phases A to D made the picture trustworthy, the data real and the coordinates
honest. None of them asked whether the program is *pleasant*, and that is now
the gap. The direction, set by the user:

> Shift should change the action of a key, not repeat it. Distance comes from
> counts, not from a second key. Help is `:h`, never `?`. The help should be
> comprehensive and navigable, like Vim's, with examples, and an agent should
> get as much from it as a person. Partial matches should resolve like Vim's
> abbreviations. Use modes where they are natural. Only add a command when the
> benefit is apparent. Future work should focus on debugging, logging and
> documentation.

*E1, E2, E3 and E5 are done; E4 is done in the one form that earned it.*

Two things arrived alongside them that were not on the list and earned their
places anyway. **The distribution overlay** (`d`): the contrast keys were being
pressed blind, and the gray bars at each end of the histogram are exactly the
data being clipped. **`--cmd`**: any `:` command, run before the first frame,
which stops `--render` needing an option per feature -- whatever the viewer can
show, a script can now write out. It arrived because the screenshot harness
could not be relied on to deliver a keystroke, and turned out to be the better
tool.

The performance budget was re-measured after all of it: 3.77 ms mean for a
cached frame against a 16 ms budget, 8.43 ms cold at 1:1 against 20 ms. Again
in August 2026, after the interface and correctness work that followed: 2.09
ms mean cached, 8.9-9.1 ms cold at 1:1, 3.3 ms panning the 21 GB raster with a
64 MB cache. The first cold reading of a session comes in around 18 ms and is
the operating system's file cache rather than ours -- worth knowing before
reading a single number as a regression. The
interface work does not touch the frame path -- the region and the histogram
draw only when they are on, and the region's statistics are computed on the
keystroke that moves it, not per frame.

**E1 -- Key hygiene.** No key means the same thing shifted and unshifted.
`H J K L` go; `10j` is how you travel far, and `.` repeats the last action.
`,` and `.` stop being aliases for `<` and `>`. `?` is not the manual either, and
says where the manual is rather than nothing: a key pressed with a clear
intention and answered with silence leaves somebody deciding whether the
program heard them. Done when the key table has no
row whose action is another row's action with a bigger number in it.

**E2 -- Help worth reading.** `:h` opens an index; `:h TOPIC` opens a topic;
every command, key, mode and command-line option appears with an example.
Navigable -- scroll, jump between topics, get back. The same text is printed
by `geotty --help TOPIC` to standard output, which is what makes it useful to a
script and to an agent that has no terminal to draw on. Done when nothing a
user can type is undocumented, checked by a test rather than by eye.

That last clause was half met for a while: a test checked every *command*
against the commands topic, and nothing checked the keys, which are a
hand-written table beside a switch. Now every printable character is pressed
at a fresh app, and one that moves any observable state has to appear in the
key table. It passed first time -- and was then checked by deleting a row and
watching it name the key.

**E3 -- Completion.** `:cma` resolves to `:cmap` when unambiguous, Tab
completes, and an ambiguous prefix lists what it could have meant. The same
rule for help topics. Done when every command has a shortest unambiguous
abbreviation and a test asserts they stay unambiguous as commands are added.

**E4 -- Modes. Done, once.** Region mode: `v` draws a box, `hjkl` size it,
and `a` stretches the contrast to what is inside it, `z` zooms to it, `o`
swaps corners. The status line reports count, minimum, mean and maximum over
the box, read at the pyramid level the screen is drawn from so the numbers
describe what is visible.

The line this file asked for, on what the mode made possible that a key could
not: **`a` on its own can only ever mean "stretch to what is on screen".**
Only a selection can mean "stretch to this anomaly, and leave the rest of the
survey out of it". Everything else the mode does -- zoom to the box, measure
the box -- came for nothing once a box existed.

No other mode was added, deliberately. One per property would spend a
keystroke to enter and one to leave in order to save none: `c` already means
colormap from anywhere. The rule for a future one is the paragraph above --
it has to enable something a key cannot express, not merely group keys that
already work.

**E5 -- Debugging and logging. Done.** The log now carries which backend
was chosen and every input to that decision, what each file turned out to be,
the geometry of each new frame, any frame over two frame times with what it
was drawing, and every status message. `:log [FILE]` turns it on from inside;
`:messages` shows what the status line threw away.

It paid immediately and twice. The file summary printed "0 bands" for `.gty`,
a field the reader never set and three call sites were compensating for. And
a region that would not appear in a photograph was diagnosed from the log
rather than by guessing -- the keys were arriving around a resize, not the
mode failing.

### Phase D progress

**The difference view is done.** `:diff` shows the current dataset minus the
next, resampled through one view and translated into each file's own pixels,
with a diverging ramp and a range symmetric about zero.

It needed the renderer to sample two rasters at once, which turned out not to
need a wider interface: `gty_render` was split into a walk that produces values
and a pass that colors them, so the difference is *resample, subtract,
color*. The walk is the part with the subtle rules in it -- the coarse-level
fallback, and ending a run on the base-level tile boundary -- and it is now
written once for both. Measured before and after: 3.75 ms against 3.77, so the
factoring was free.

**Shaded relief is done.** `s` cycles off, blended into the colors, and the
light alone in gray; `S` turns the light, which is the control worth pressing
repeatedly because a feature running along the light disappears in it.
`render/hillshade.c` is the whole of it: a gradient, a normal, a dot product.

Two decisions in it were the work, and both are the kind that produce a
plausible picture rather than an error when taken wrongly.

*What is shaded* is the resampled framebuffer at the overview level the view
is drawn from, not the file. At the scale the viewer draws, one framebuffer
pixel is about one sample of that level, so a difference across the picture is
a difference between neighboring samples of the data on screen -- and shading
level 0 at 1:256 would be drawing relief the screen cannot show, which is
aliasing noise into a landscape. The cost is stated rather than hidden: zoomed
out, the shading is the relief of the averaged surface. It also refines with
the picture, for free. Magnified past 1:1 the difference is taken over a whole
sample rather than a pixel, or the gradient would be zero inside each
nearest-neighbor block and enormous at its edges -- a waffle iron drawn from
the resampling.

*What a ground unit is* has three answers and the middle one is dangerous. A
projected grid is meters. A **geographic** grid is degrees, and an
exaggeration computed against degrees is out by a factor of about a hundred
thousand -- and out by different factors east and north, which tilts the light
rather than merely over-driving it. So the spacing is converted at the
latitude in the middle of the view and the status line says that it happened.
A file with no geotransform has no ground and no north: the gradient is per
sample, up the screen stands in for north, and the line says "per sample". A
north-up geotransform has a *negative* north-per-row, and taking its magnitude
would light the picture from the opposite side with nothing on screen to say
so; `gty_hillshade_geometry` is a separate function with a test for exactly
that reason.

And the exaggeration itself is a choice whenever the values are not a height.
For counts per second against meters no honest `z` exists, so unless one is
named it is measured -- the value putting the steepest tenth of the frame at
45 degrees -- taken again when the zoom crosses into another overview level
and not while panning, and shown in the status line with a star saying the
program chose it.

Measured, at 1200x800 on `data/survey.gty`, with `gtybench --hillshade`:

| | mean frame | of which shading |
|---|---|---|
| off | 3.34 ms | -- |
| blended | 13.00 ms | 9.70 ms |
| gray, 1:1 | 16.87 ms | 12.05 ms |

Nine to twelve milliseconds is real, and it is the price of a second walk over
the tiles plus a gradient and a lit fraction for every pixel. Two things about
it. It is paid only when the shading is on -- the unshaded frame measured 3.34
ms against 3.29 before this landed. And the first version was 20.4 ms rather
than 13.0: `sin` and `cos` of the azimuth and the altitude were being computed
per pixel, four transcendental calls a pixel all answering the same question,
which hoisting out of the loop removed. What is left is the per-pixel work
itself; going further would mean single precision or SIMD in the one loop that
is currently readable, and the frame it sits inside costs 35 ms to write to
WezTerm anyway.

What remains in Phase D is **splits** -- two independently navigable panes,
where the view becomes per-pane. `AGENTS.md` requires writing down what breaks
before building it, and that is now
[`docs/SPLITS.md`](SPLITS.md). Its conclusion is **not yet**: the cost is
concentrated in unwinding the working set that keeps the current dataset's
fields directly in `gty_app`, and the benefit is one use case -- an overview
beside a detail -- that nothing has asked for. `tab`, the swipe and `:diff`
cover comparing two surveys, and `:diff` arrived after that document was
outlined and covers more of the real need than a split would.

The document records the order to build it in if that changes, and the one
thing that would change it: something concrete wanting two views that move
independently.

## The first objective is met

Everything `AGENTS.md` lists under "Definition of Done" now works, so the
architecture was evaluated before going further, as that document asks.
[`REVIEW.md`](REVIEW.md) is the evaluation: what the shape of the code says,
the four defects reading it turned up, what will break when a second pane
arrives, and what the tests do not cover.

The short version: the layers held while three file formats, two compressors,
five graphics backends and a projection library were added underneath them.
`app/app.c` at 1,300 lines is where a second pane will hurt, and its seams are
already visible; splitting it before that feature exists would be guessing.

That sentence is quoted from the evaluation and its number is of that day.
`app.c` is 7,300 lines now and `draw.c`, split off along the drawing seam,
is another 3,200; `REVIEW.md` carries four successive recounts of how wide
the seam between them is, and `app/internal.h` owns the current figure and
states the rule it is counted by. `app/` remains this phase's stated target
and has not yet been made smaller.

## Standing rules

These are the invariants that keep the thing small. Breaking one should require
a paragraph in a commit message explaining why.

1. **No runtime dependency** beyond the C library and the OS. GDAL and PROJ are
   companion programs invoked by the user, never linked.
2. **Nothing above `platform/` includes `windows.h`.**
3. **Never load a whole raster.** Every path from file to screen goes through
   tiles.
4. **A frame never blocks on I/O**, and a frame is written in one call so it
   cannot tear.
5. **Never fabricate data.** Interpolation is opt-in, nodata is never averaged
   into a real value, and an unknown coordinate is printed as unknown.
6. **A rendering change is verified by looking at a real terminal**, not by
   reasoning about the bytes.
7. **Mathematics gets a test with a known answer**; transforms get a round-trip
   test with a stated tolerance.
8. **Measure before optimizing, and again afterward.**
9. **Shift changes what a key does**; it never means "the same thing, but
   more". Distance is a count, and `.` repeats.
10. **Anything a user can type is in the help, with an example** -- keys,
   commands, modes and command-line options alike.
11. **Only add a command when the benefit is apparent.** The key namespace is
   small and every binding spends part of it.
12. **Say when what happened was not what was asked for.** Clamping a pan,
   substituting a zoom, stopping a `goto` at the edge, filling a failed read
   with nodata -- every one of those is the right thing to do and the wrong
   thing to do silently. The rule is not "never adjust"; it is that an
   adjustment the user cannot see is a lie about their data.
13. **Read the output, not the source.** Nearly every fault found lately was
   invisible in the code and obvious in what the program printed: a manual
   whose source lines were all under eighty and whose rendered lines were
   not, a status line naming the previous colormap, a `--print stats` with
   nothing in it. Run it, read what comes out, at the width it will be read
   at.
14. **A new test is unverified until it has failed.** Break the thing it
   guards and watch it complain, by name. Four tests written recently passed
   for reasons unrelated to what they were meant to check -- an invariant that
   was true of any input, a fit that only tightens in one direction, an
   assertion about a message that a different message satisfied.

## Performance budget

Measured on the development machine, at a 158x43 grid on an 89 MB raster.
These are the numbers a change must not regress:

| | Budget | Now |
|---|---|---|
| Startup to first frame | < 200 ms | 1.0-38.6 ms on a 21 GB file, see below |
| Frame, cached | < 16 ms | 3.7-3.8 ms |
| Frame, cold at 1:1 | real data < 20 ms | 8-9 ms, resolved by 17-18 ms |
| Key to redraw | < 1 frame | met |
| Encoding a frame | < 16 ms with the render | see below |
| Memory | cache budget plus one frame | met, `--cache MB` |

Where the iTerm2 encode goes, measured by compiling each stage out in turn
rather than by reasoning about it: of 6.7 ms for a 1760x989 frame, base64 is
2.0, CRC-32 is 1.8, Adler-32 is 1.0, and the remaining 1.9 is one copy and the
buffers. Unrolling the Adler sixteen at a time changes nothing, which is the
sort of thing worth recording so it is not tried twice.

The three times that Kitty is cheaper for the same pixels is not reachable
here: it travels as APC, ConPTY drops APC, and the console mode that would
turn that off was proposed in microsoft/terminal#1985 and never shipped --
`consoleapi.h` in SDK 10.0.26100 defines fourteen console mode flags and none
of them is a passthrough.

### Startup, with a terminal actually attached

"Instant" is what this table used to say. Measured from the program's own log,
opening the 21 GB raster, in each of the three terminals:

| | open | first frame | what the wait is |
|---|---|---|---|
| WezTerm | 5.3 ms | 38.6 ms | the probe: its replies take 24-38 ms |
| Windows Terminal | 0.3 ms | 1.0 ms | nothing; ConPTY answers in 0.1 ms |
| mintty | 0.3 ms | 1.6 ms | nothing; ConPTY answers the attributes |

The file's size appears nowhere in it -- the fit view of a 65536-square raster
is one tile at level 8 -- and every figure is two orders under the target.

What the wait *is*, where there is one, is the terminal answering. geotty asks
before it draws so the first frame is laid out against a real cell size rather
than a guess, and in WezTerm that costs 33 ms of the 38.

That could be avoided: draw immediately against the fallback cell and relayout
when the answer arrives, which is machinery that already exists for a pixel
size that turns up late. **Not done, and worth saying why.** Thirty-eight
milliseconds is under one frame; what it would buy is a first picture at the
wrong aspect ratio, corrected visibly a moment later, in exchange for nothing
anybody can perceive.

The case where it *would* matter is a slow link, where the probe can now run to
its full 250 ms budget -- so the trade changes from "invisible gain, visible
flicker" to "quarter of a second, visible flicker". That is worth revisiting
if a real ssh session is ever measured; it is not worth guessing about before
one is.

### What the budget was not measuring

The figures above are the renderer and the encoder. They are not the frame.
A frame also has to be *written*, and on the primary target that is where
almost all of the time goes -- measured from the program's own log, in
WezTerm, at the size it actually chooses:

| framebuffer | payload | frame |
|---|---|---|
| 880x483 | 1.7 MB | never logged; below the two-frame threshold |
| 1760x989 | 6.8 MB | 69-78 ms |
| 3520x1978 | 27 MB | 258-325 ms |

Those are the truecolor figures the budget was written against. The palette
encoder below replaced them; measured again in WezTerm on 25 August 2026, at
the nearest sizes this screen can be made to produce:

| framebuffer | payload | encode | frame |
|---|---|---|---|
| 880x483 | 0.54 MB | 2.5 ms | still below the logging threshold |
| 1870x1075 | 2.6 MB | 10.2 ms | 35 ms |
| 3740x2150 | 10.2 MB | 30.7 ms | 127-133 ms |

The middle rows are within six percent of each other in pixels, so 69-78 ms
becoming 35 is a like-for-like halving; the largest rows differ by fourteen
percent and show the same. The largest framebuffer is reached by `--cell
44x86` in a window that could not otherwise hold one -- the frame is built at
that size and the terminal scales it down, which measures the cost of building
and writing it exactly. Everything is linear in pixels, encode included.

Render is about 4 ms of that and encode 6.7, so roughly sixty of the seventy
is the write: 6.8 MB through ConPTY in 32 KB pieces, about 100 MB/s. The
relationship is linear in bytes, which is what the three rows are for --
quadrupling the pixels quadruples the frame.

So **the 16 ms target is met by the renderer and not by the program**, at full
resolution on this machine. It is met comfortably at half the framebuffer,
which is what a smaller window gets anyway.

The obvious remedy does not work, and was measured rather than assumed. The
iTerm2 payload is a PNG with a *stored* deflate stream, so compressing it
should trade CPU for bytes -- and it does, in the wrong direction:

| | encode | payload |
|---|---|---|
| stored | 6.7 ms | 6801 KB |
| deflated | 99.0 ms | 976 KB |

Nine times smaller and fifteen times dearer. Ninety-nine milliseconds of
compression to save about sixty of writing is a net loss of forty, and our
deflate is doing about 53 MB/s to get there.

It said here for a long time that a faster compressor -- one with a level knob
that stops looking for matches sooner -- might turn this round. **It does
not**, and that is now measured rather than hoped.

Our deflate has exactly one such knob: `MAX_CHAIN`, how far the hash chain is
walked. Timed with `geotty --render` at 1870x1075, which is 6.03 MB of RGB, with
the 12 ms of startup and rendering taken off:

| chain | deflate | throughput | payload | ratio |
|---|---|---|---|---|
| 32 (today) | 100.0 ms | 60 MB/s | 658 KB | 9.4x |
| 8 | 62.1 ms | 97 MB/s | 755 KB | 8.2x |
| 4 | 49.7 ms | 121 MB/s | 826 KB | 7.5x |
| 2 | 47.6 ms | 127 MB/s | 906 KB | 6.8x |
| 1 | 47.3 ms | 127 MB/s | 1014 KB | 6.1x |

There is a real knee at 4 to 8 -- chain 8 keeps 87% of the compression for 62%
of the time -- and for a PNG written to a *file* none of it matters, because
nobody is waiting on a frame and the smaller file is the better one. So the
default stays at 32.

For the frame it does not pay at any setting, and the reason is a single
comparison: **compression tops out at 127 MB/s and the console write already
runs at about 100.** Trading writing for compressing only wins when the
compressor is much the faster of the two, and it is barely faster at all. Put
through the two sizes that were measured earlier:

| | today | with chain-4 deflate |
|---|---|---|
| 1870x1075, 1.96 MB | 10.2 encode + 25 write = **35 ms** | 10.2 + 16 + 7 = **33 ms** |
| 3740x2150, 10.2 MB | 30.7 encode + 96 write = **127 ms** | 30.7 + 84 + 27 = **142 ms** |

A wash at one size and worse at the other. For this to come out differently
the compressor would have to run at several hundred MB/s, which means an
LZ4-class encoder, which produces a format no terminal will accept -- the
payload has to stay a PNG.

Two things could still change the arithmetic and neither is a compressor.
Compressing and writing could be *pipelined*, which turns a sum into a maximum
-- 84 ms rather than 127 at the large size -- at the cost of a thread and a
chunked encoder, for about 12%. Or the frame could carry fewer pixels, which
is what the palette encoder below already did once and did far better.

For reference, zlib on the same palette payload: level 1 gives 3.9x at
151 MB/s, level 6 gives 4.7x at 49. Ours at chain 4 is within 20% of level 1
on speed, so this is not a deficiency in our deflate to be fixed -- the
ceiling is the arithmetic, not the implementation.

It was once written here that a faster compressor was *the only* route from
here. That was wrong, and the thing that showed it was counting rather than
reasoning: a real 1760x989 frame with the color bar and the scale bar on it
holds **251 distinct colors**. Of course it does -- the picture is a
256-entry colormap plus a handful of overlay colors. So the frame does not
need three bytes a pixel; it needs one byte and a table, which is a palette
PNG, which is a format we were already writing and only had to write
differently:

| | encode | payload | frame in WezTerm |
|---|---|---|---|
| truecolor | 6.7 ms | 6801 KB | 69-78 ms |
| palette | 8.2 ms | 2269 KB | 34.9 ms |

A millisecond and a half of encoding to remove four and a half megabytes of
writing. The frame halved, at the size the terminal actually chooses, and the
80x24 default is now comfortably inside a 60 Hz budget where it was not.

The fallback matters as much as the win: a frame that does not fit 256 colors
is encoded truecolor instead, which costs one wasted pass over the pixels and
no correctness. Nothing this program draws today should ever hit it -- but a
continuous colormap with more than 256 entries would, and when it happens the
log says so, once, because a frame that silently triples in size is otherwise
an unexplained slowdown.

Writing in larger pieces does not help either, which was the other thing worth
trying: a 6.8 MB frame is 213 calls at the 32 KB chunk size, and three runs at
each of 32 KB and 1 MB gave a best frame of 63.1 ms and 63.4 ms. The cost is
what ConPTY does with the bytes rather than the number of times it is handed
them.

Encoding is measured separately, at the framebuffer size each backend
actually uses rather than at one size for all of them -- a text backend never
sees 1600x900, because that would be 1600x450 character cells:

| | encode | bytes per frame |
|---|---|---|
| kitty, 1760x989 | 2.2 ms | 6814 KB |
| iterm, 1760x989 | 6.7 ms | 6801 KB |
| sixel, 1200x580 | 5.2 ms | 436 KB |
| sextant, 316x129 | 0.8 ms | 109 KB |
| quadrant, 316x86 | 0.5 ms | 75 KB |
| ansi, 158x86 | 0.7 ms | 145 KB |

`iterm` was 12.2 ms until the CRC-32 in the PNG wrapper was changed from a
byte at a time to slicing by eight. That mattered because iterm is the default
on WezTerm, the primary target: 12.2 ms of encoding plus 3.8 of rendering left
no headroom in a 16 ms frame, and 6.7 leaves plenty. The CRC alone was 7.3 ms
of the 12.2, measured by stubbing it out rather than guessed at.

Every figure above was measured on `.gty`, which is our own format and so the
easiest possible case. These are the same measurements on GeoTIFFs GDAL wrote
-- 4096x4096 float32, 256-pixel tiles, `gdaladdo` overviews -- panning at 1:1
with two reader threads, which is what the viewer actually runs:

| | to first pixels | fully resolved | mean frame |
|---|---|---|---|
| uncompressed, 85 MB | 7.1 ms | 12.6 ms | 10.3 ms |
| Deflate + float predictor, 46 MB | 12.0 ms | 48.0 ms | 11.7 ms |

**First pixels is the number that matters** and both are inside the 20 ms
budget. The 48 ms is decompression of cold tiles finishing behind the frame,
which no keystroke waits for -- and it is the price of the format, not of the
viewer: the same data uncompressed resolves in a quarter of the time and takes
twice the disk.

One number here is worth watching rather than fixing. The mean frame is
*higher* with workers than without -- 10.3 ms against 5.3 -- because with
workers there are more frames of partly-loaded data, and drawing those goes
through the coarser-level fallback rather than a straight hit. It is doing
more work per frame in exchange for never blocking, which is the trade the
whole design makes, and 10 ms is still inside the frame budget. If it ever is
not, the fallback path is where to look.

### The text backends, and a comparison that is backward

mintty made this worth measuring: it is the first terminal where the automatic
choice lands on a *text* backend, so quadrant is now on a real user's critical
path rather than being the fallback nobody reaches.

The obvious comparison is wrong, and it is wrong in the alarming direction.
Timed at the same framebuffer -- 1200x800 -- the text backends look terrible:

| backend | encode | payload |
|---|---|---|
| iterm | 5.1 ms | 1252 KB |
| sextant | 19.0 ms | 2524 KB |
| quadrant | 21.6 ms | 3136 KB |
| ansi | 43.8 ms | 8818 KB |

Four to nine times dearer than the pixel backend, and I was most of the way
into looking at the quadrant encoder before noticing that the comparison has
no meaning. A text backend's framebuffer is *cells times its subcell grid*.
1200x800 for quadrant is a six-hundred-column terminal; for `ansi`, whose cell
is one pixel wide, it is twelve hundred columns. Nobody has that terminal.

At the same *terminal* -- 200x50 cells, mintty's 9x17 cell for the pixel
backend -- the order reverses and the margin is an order of magnitude:

| backend | framebuffer | render | encode | payload |
|---|---|---|---|---|
| quadrant | 400x100 | 0.07 ms | 0.75 ms | 100 KB |
| ansi | 200x100 | 0.06 ms | 0.92 ms | 197 KB |
| sextant | 400x150 | 0.13 ms | 1.10 ms | 147 KB |
| kitty | 1800x850 | 3.76 ms | 2.03 ms | 5990 KB |
| iterm | 1800x850 | 3.76 ms | 7.21 ms | 1995 KB |
| sixel | 1800x850 | 3.76 ms | 10.25 ms | 697 KB |

The two pixel backends that work on Windows sit at opposite ends of that
trade, and the automatic choice already picks the right one for each
terminal. `iterm` builds a palette PNG: cheaper to encode, three times the
bytes. `sixel` is the dearest encode here and puts a third of `iterm`'s
payload on the wire, which is the better half of the trade on a path where
the write runs at about 100 MB/s -- roughly 17 ms a frame all in against 27.
Windows Terminal, the one terminal of the three that takes Sixel, is the one
that gets it. `kitty` is cheapest of all to build, being raw RGB, and its six
megabytes never reach a terminal on Windows anyway.

Which is obvious once stated: a text backend draws one glyph per cell, and a
pixel backend draws a pixel per pixel, so at a given window the text backend
is resampling and encoding twenty times fewer pixels. The whole frame is under
a millisecond and the payload is a tenth.

So there is nothing to optimize here, and the useful output of the exercise is
the rule rather than the numbers: **backends are only comparable at the same
terminal size, never at the same framebuffer size.**

A rule is worth writing down only if the right thing is also the easy thing to
type, and it was not -- `gtybench --size` takes a framebuffer, so the wrong
comparison was one flag and the right one was arithmetic I got wrong the first
time. It now takes `--cells COLSxROWS` as well, works the framebuffer out from
the backend's own subcell grid, and prints the assumption it made:

    200x50 cells at 2x2 px  ->  framebuffer 400x100
    quadrant encode: mean 0.78 ms, worst 1.31 ms, 99.6 KB per frame

A pixel backend has no subcell grid of its own -- its cell is the terminal's,
and there is no terminal in a benchmark -- so 9x17 is assumed, said out loud
on that line rather than buried, and overridable with `--cell WxH`.

## Known defects

Kept here rather than in an issue tracker because there is one developer and
this file is version-controlled.

- ~~**Kitty placements can outlive a crash.**~~ Mostly closed. The sequence
  the terminal is left with now begins by deleting every placement, and it is
  emitted from three places: a normal quit, `gty_fatal`, and a console control
  handler for the ways the console is taken away rather than left -- the
  window closed, Ctrl-Break, a logoff, a shutdown. A terminal that does not
  implement the protocol ignores the unrecognized APC, so it costs nothing
  elsewhere.

  What is still not covered, and cannot easily be: a hard kill, or a crash
  that never reaches `gty_fatal`. Windows gives no opportunity to write to the
  terminal in either case. Photographed after a normal quit: the shell comes
  back with its cursor, its colors and no image.

  **Closed outright since, by deletion:** there is no kitty backend, so there
  are no placements to outlive anything. See the table above for why. Left
  here because the reasoning about what a program owes a terminal it is
  leaving applies to the two protocols that remain.
- ~~**No sextant capability probe**, so three times the detail sits behind a
  manual switch.~~ Closed, though not the way it was written. There is no
  probe to be had -- the cursor-position trick measures width accounting
  rather than glyph coverage, and on Windows ConPTY answers it before the
  terminal sees it -- so the question was answered by photograph instead, and
  the answer was that sextants are the wrong thing to reach for. Windows
  Terminal shows a replacement character for every one of them.

  What was actually sitting behind a manual switch was **twice** the detail,
  in a block both target terminals draw: the quadrants, U+2596..259F, Block
  Elements since Unicode 1.0. They are now the automatic text backend. They
  are also cheaper than the half-blocks they replace -- 74 KB and 0.49 ms a
  frame against 145 KB and 0.65 -- because quantizing a cell to two colors
  makes long runs where exact per-subpixel color makes none. Sextants stay a
  manual switch and are no longer suggested on the terminal that cannot draw
  them.
- **On Windows Terminal the frame is drawn at fewer samples than the display
  can show.** Measured again in August 2026 and unchanged: a 1718x907 window,
  120x30 cells, ConPTY replying `1200x600 px` -- exactly 120x30 nominal 10x20
  cells -- when the real cell is about 14x30. So the frame is 1200x580 for a
  window that could show roughly 1718x870, and Windows Terminal upscales it.
  The geometry is right; the picture is softer than it needs to be.

  Three routes have now been ruled out by measurement rather than argument.

  **Asking for the cell directly does not help.** `CSI 16t` asks a terminal
  for its cell size in pixels, and it is answered here -- with a constant.
  Measured with `passthru`, which now puts all three geometry questions to the
  terminal at once:

  | | `CSI 14t` text area | `CSI 16t` cell | `CSI 18t` cells |
  |---|---|---|---|
  | WezTerm, 80x24 | 1760x1032 px | 22x43 px | 80x24 |
  | Windows Terminal, 120x30 | 1200x600 px | 10x20 px | 120x30 |
  | Windows Terminal, 100x20 | 1000x400 px | 10x20 px | 100x20 |
  | conhost, 120x30 | no reply | no reply | 120x30 |

  The cell Windows Terminal reports is 10x20 at both grids, and the pixel area
  is exactly the grid times that cell, so the pixel answer is computed from a
  fixed nominal cell and carries no information about the window. The real
  cell in that window is about 14x29. There is no second query to cross-check
  against, because all three agree with each other -- they have one author.

  **Nominal, and provably so.** August 2026: the font was shrunk three times
  in a running window with Ctrl+Minus, so the grid grew 120x30 -> 129x32 ->
  140x35 -> 152x38 in a window that never moved. The reported cell stayed
  exactly 10x20 at every one of the four, and the reported pixel area stayed
  exactly the grid times it. A number that does not change when the thing it
  describes changes is not a measurement of it.

  **Which author, settled by timing.** Every probe reply is now timed from
  the query going out, and the answer is unambiguous:

  | | DA1 | XTVERSION | pixel size |
  |---|---|---|---|
  | WezTerm | 0.0 ms | 24.5 ms | 24.5 ms |
  | mintty | 0.0 ms | 14.5 ms | 14.6 ms |
  | Windows Terminal | 0.1 ms | never | **0.1 ms** |

  A reply in a tenth of a millisecond did not reach a terminal. Under Windows
  Terminal the pixel size is answered on the way out; under WezTerm and mintty
  the same query travels and comes back tens of milliseconds later. This file
  used to say the author was unclear because WezTerm answers truthfully and
  conhost not at all -- both are consistent with the timing, since WezTerm
  bundles a ConPTY of its own that forward the query, and conhost simply does
  not implement it.

  **A fourth route, and it fails where it is needed.** `CSI ?1016h` asks a
  terminal to report the mouse in *pixels* rather than cells, which would give
  the real cell size as a ratio against the cell report -- the one measurement
  nothing else provides. Tried, by turning it on and clicking three times at
  known window pixels:

  | | reported | |
  |---|---|---|
  | WezTerm | `30,2` `750,2` `30,322` | pixels: the deltas are the 720x320 that were clicked |
  | mintty | `51,22` `771,22` `51,342` | pixels |
  | Windows Terminal | `3,1` `55,1` `3,12` | cells, unchanged -- the mode is ignored |

  So the two terminals that report the mouse in pixels are the two that
  already report their cell size honestly, and the one with the nominal cell
  ignores the mode. The route is closed for this defect.

  It is not worthless, though, and it is written down here because it is
  evidence for a different thing. The readout currently points at the center
  of a *cell*, and WezTerm's cell is 22x43 pixels -- so at 1:1 the value under
  the cursor can be forty-three raster rows from where the user is pointing.
  Pixel mouse reporting would make that exact in the two terminals that
  support it. The danger is that a terminal ignoring the mode reports cells in
  the identical SGR format, so misreading one as the other is silent and
  lands the probe in the wrong place: it would have to be turned on only for
  terminals known by name to answer it, the way the truecolor list works.

  Asking the terminal instead was tried and cannot be done. `CSI ?1016$p`
  asks whether the mode is set, and all three terminals answer
  `ESC[?1016;0$y` -- "not recognized" -- in under a millisecond, which is
  ConPTY's timescale rather than a terminal's. It is false for two of them.
  So there is no runtime check available: the choice would rest on a name
  with nothing to verify it against, and the failure it guards is a probe
  that silently reads a value from somewhere else on the raster.

  **Left unbuilt, deliberately.** The gain is sub-cell precision for the
  *mouse* readout, in two of three terminals. The keyboard probe is already
  exact, `x` recenters it, and the mouse is documented as the optional half
  of the interaction. That is not enough to buy an unverifiable assumption
  in the one place this program most needs to be trustworthy -- the number
  it prints for the point you are indicating.

  Two further routes were ruled out earlier.
  Sending more pixels does not help: Windows Terminal scales Sixel by the
  ratio of its real cell to the nominal one, so the useful ceiling is
  `nominal cell x cells` however much is sent, and `--cell` overshoots and
  distorts.

  That scaling has now been measured on its own rather than inferred from a
  frame, with `tools\mksixel.py` -- a solid rectangle of a stated size, no fit
  and no overlays to confuse the answer -- photographed in the same 1718x907
  window as the table above:

  | declared | drawn | scale |
  |---|---|---|
  | 300x300 | 420x420 | 1.400 x 1.400 |
  | 600x300 | 840x420 | 1.400 x 1.400 |
  | 900x300 | 1260x420 | 1.400 x 1.400 |
  | 1200x580 | 1680x784 | 1.400 x 1.352 |

  Exactly 1.4 in both axes, which is 14/10 and 28/20 -- the real cell over the
  nominal one. The aspect is preserved, so nothing is distorted; the last row
  is not a different scale but the bottom running out of rows and being cut
  off. Two things follow. Sending `1200x580` for a 120x30 grid is right, and
  the softness is Windows Terminal's upscale rather than our arithmetic. And
  an image taller than the rows left below the cursor loses its bottom
  silently, which is worth knowing before anything is drawn anywhere but the
  top of the screen.

  Having a trustworthy instrument then caught one of ours. A frame
  photographed in the same window measured 644 pixels of raster where 812 was
  right, and the rectangle above proves the terminal was not at fault. It was
  the viewer: the session had been started with `--keys jj`, and a pan before
  the terminal answers the pixel query used to cost the layout that answer
  pays for. Every session lays the viewport out twice -- once against a
  provisional character cell, once against the real one -- and the second
  layout only refitted a view that was *exactly* a fit, center included. One
  press of `j` and the dataset stayed at the provisional scale for the rest of
  the session. A resize now asks whether the *scale* is the fit scale and
  keeps the pan, which is also the better answer for a window resized after a
  nudge: `gty_view_is_fit_scale`, and `relayout_view` in `app/draw.c`, which is
  now one function rather than the same block written twice. And **Windows Terminal does not implement the iTerm2 inline image
  protocol** -- driven with `--gfx iterm` it draws a black screen while the
  status line renders normally, which is what a terminal that ignores OSC 1337
  looks like. Windows Terminal 1.22 did add CSI 14t support, and the
  reply that comes back is nominal -- see the table above, which was written
  after this line and contradicts the explanation it used to carry.
- ~~**`passthru` reports drawn/not-drawn from the cursor position**, which
  ConPTY answers itself, so those verdicts are meaningless on Windows.~~ Half
  right, and the half that was wrong was the dangerous half: the tool was
  printing "never draws: this protocol is unavailable here" about a protocol
  that draws. On WezTerm the iTerm2 image reports a cursor that stayed put,
  and photographs of that same terminal show it drawn perfectly.

  Not meaningless, though. A cursor that *moves* is proof the image was
  decoded and given room -- nothing else moves it. A cursor that stays is
  simply no evidence either way. So the tool now reports the measurement it
  actually takes, says in its own output which way the inference runs, and
  names the counterexample rather than leaving somebody to rediscover it.
  For Sixel the cursor and the photograph have agreed everywhere this has been
  run; for APC and OSC images, only the photograph settles it.
- ~~**Sixel support is read from a DA1 that ConPTY writes**, so the answer
  describes ConPTY rather than the terminal.~~ Measured, and it does not.
  `passthru` now prints the reply rather than only whether one arrived:

  | | device attributes | attribute 4 |
  |---|---|---|
  | WezTerm | `61;6;7;22;23;24;28;32;42` | absent |
  | Windows Terminal | `61;4;6;7;14;21;22;23;24;28;32;42;52` | **present** |
  | conhost | `61;1;6;7;21;22;23;24;28;32;42;52` | absent |

  Windows Terminal and conhost sit on the same system console layer and give
  different answers -- Windows Terminal adds `4` and `14` and drops `1` -- so
  the reply is not written by a shared ConPTY. And the bit the viewer actually
  reads is right in all three: Sixel draws under Windows Terminal and does not
  under the other two, which is exactly what attribute 4 says.

  This does not prove nothing is ever rewritten in passing. It does prove the
  answer tracks the terminal on every machine configuration tried here, which
  is what the decision needs.

## Decisions still open

Recorded with a current preference, to be settled with evidence rather than
argument.

- ~~**Inflate: write it, or restrict the format?**~~ Written, in about 300
  lines, tested against streams zlib compressed. No dependency was added.
- ~~**Integer raster types.**~~ Settled the way the preference said: converted
  on read, the model stays float, and the file's real type is carried
  separately so the status line can say `uint8` rather than calling it
  `float32`. Scale and offset are still not read; no file has needed them
  here yet.
- ~~**Sextants by default.**~~ Settled against the preference, by evidence.
  The probe the preference was waiting on cannot exist, and the photograph
  taken instead shows Windows Terminal tofuing every sextant. Quadrants are
  the default instead: two thirds of the detail, no glyph risk on either
  target, and fewer bytes than what they replace.
- ~~**A second pane.**~~ Written down, in [`SPLITS.md`](SPLITS.md), and
  settled for now: not yet. Three cheaper things already put two datasets in
  front of a user, and the one case they miss -- two views moving
  independently -- has not been asked for. The analysis stands ready if it is.
