# Architecture

scintilla is a terminal-native viewer for 2D scalar rasters. This document
describes what exists today, not what is planned.

## Layers

Dependencies point downward only. Nothing above `platform/` includes
`windows.h`.

    app/        state, keybindings, commands, the interactive loop
      app.c       state and everything that changes it
      draw.c      everything that turns state into pixels and characters
      help.c      the command table, the key table and the manual
      internal.h  the seam the first two share; it owns the count
    ui/         viewport mathematics
    render/     resampling, colour mapping, shading, framebuffer, overlays
    data/       raster model, seven format readers, tile cache
    geo/        geotransform, extent, CRS, projections
    terminal/   raw-mode state, VT input decoding, graphics backends
    platform/   files, threads, timers, console, clipboard
                                                     <- the only OS dependency
    util/       buffers, allocation, base64, PNG, inflate, deflate, LZW,
                PackBits, log

`util/` is used by everything; `platform/` is used by `terminal/`, `data/`,
`app/` -- and by `util/log.c`, the one documented inversion: a log needs a
timestamp and a file opened by the name the user gave, which `fopen` on
Windows cannot do.

`app/` is one module in four files rather than four modules. The split is
along ownership: `app.c` owns the state and everything commands and keys do
to it; `draw.c` owns everything that turns that state into pixels and
characters, including the view relayout a resize needs. `internal.h` is the
whole of what the two halves say to each other, and it owns the count of
names that cross -- if that list grows, the split is wrong rather than merely
awkward. Commands and keys were both measured as alternative seams and
rejected: they mutate state, so they belong with it.

## The frame

One pass, no incremental state:

    file  ->  tile cache  ->  renderer  ->  RGB framebuffer  ->  gfx backend  ->  terminal

- The **view** (`ui/view.h`) is a centre in raster pixel coordinates, a scale
  in raster pixels per screen pixel, and the shape of a screen pixel. Every
  navigation command is a change to those numbers, which is why pan and zoom
  can be tested without a raster, a renderer or a terminal.
- The **renderer** picks the coarsest pyramid level that still has at least
  one sample per screen pixel, then samples it nearest-neighbour. The pyramid
  has already done the averaging, so nothing more is needed at the zoom levels
  a viewer actually uses.
- The **tile cache** is the only thing between the renderer and the file, and
  the only reason a dataset larger than RAM stays usable. It holds a fixed
  number of decoded tiles, evicts the least recently used one, and serves
  misses on worker threads so a frame never waits on the disk.
- The **gfx backend** turns the framebuffer into escape sequences: an iTerm2
  image, Sixel, or coloured character cells on a 1x2, 2x2 or 2x3 subpixel
  grid — `ansi`, `quadrant` and `sextant`. There was a Kitty backend and
  there is not one now; the rest of this file explains why, because the
  reason is the whole shape of the terminal layer.

A frame is built entirely into one `sc_buf` and written with a single call,
so a frame never tears.

## Why nearest-neighbour with a pyramid

Zoomed out, the pyramid level already represents an average of the samples
that fall under each screen pixel, so interpolating between them adds cost
without adding information. Zoomed in, nearest-neighbour is what a scientific
viewer should do: it shows the data, not a smoothed guess at it. Interpolated
magnification can be added later as an explicit option.

## Shaded relief is of the picture, not of the file

The gradient is taken across the framebuffer, at the overview level the view
is drawn from, rather than across full-resolution data.

That is a deliberate choice and not an economy. Shading the file while drawing
an averaged picture would put relief on screen that the screen cannot show:
slopes from samples that no pixel represents, arriving as noise textured like
a landscape. A reader cannot tell that kind of noise from fabric, which makes
it worse than missing detail — it is a claim about the ground made out of a
fact about the sampling. Zoomed out, the honest picture is the relief of the
averaged surface: gentler slopes, small features absent because they are not
on screen either. `G` — one sample per pixel — is where the shading is of the
data itself, and it sharpens as tiles land for the same reason the picture
does.

Magnified past 1:1 the difference is taken between neighbouring samples
rather than over a fixed number of pixels. Over one pixel it would be a
waffle iron: flat inside each nearest-neighbour block and a cliff at its
edge.

**The paragraph that stood here was wrong, and is worth keeping as an
example.** It read:

> At a magnification that is not a whole number of samples — 6.7 screen
> pixels to a sample, say — a faint grid remains. A nearest-neighbour
> picture has a sample grid in it, and a gradient finds edges. It is the
> same grid the unshaded picture shows as a staircase, and it goes away at a
> whole number: 2, 4, 8 screen pixels to a sample. Not worth correcting: the
> fix is to snap the zoom, and snapping the zoom is a worse thing to do to
> somebody than a faint grid at 6.7.

The observation was right and the diagnosis was not. The mesh was not the
sample grid showing through a gradient; it was the shading stepping on a
*different* grid from the picture. The difference was taken over a whole
number of pixels, ceiled from the zoom, so at 5.56 pixels to the sample the
shade stepped every 6 against the colours' 5.56 and the two lattices beat —
a rim of the neighbour's shade beside every sample edge. Counting shade
edges that are not on the sample lattice, on `eagle_residualmag.ers` at
400x300 over forty rows:

    px/sample   before   after
    8.00        11/59    0/1789
    5.56        72/127   0/2548
    3.70        87/159   0/3801
    2.50       194/301   0/5331

Nor did it go away at a whole number, which the eight-pixel row shows: at the
edge of the frame the one-sided difference divided by a distance that shrank
pixel by pixel, so the shading fanned out inside the last sample.

The fix snapped no zoom. The taps are the pixels carrying the samples either
side, the base is the pixel carrying this sample, and the distance between
them is measured rather than assumed — so the gradient is a function of which
sample a pixel is in and of nothing else. The contours had been given the
sample lattice from the start and never had the fault; the shading had been
given a pixel count.

It is not free by construction, only by arrangement. The taps depend on a
pixel's coordinate along one axis and on nothing else, so a frame asks the
same question `w + h` times — but asked per pixel it is `6wh` questions and
each answer carries a divide. On a 1600x1000 frame of `data/survey.rvr` at
5.56 pixels to a sample, shading alone:

    baseline, fixed pixel step        23.1 – 23.3 ms
    sample lattice, asked per pixel   94   – 118  ms
    sample lattice, from a table      23.4 – 23.9 ms

So the first version of the fix cost four times the frame it corrected, and
a table of `w` entries built once gives it back. Worth stating because the
first measurement of it was wrong in the useful direction: comparing against
a half-reverted build said 47 ms and made the regression look like a doubling
rather than a quadrupling. A baseline has to be a commit, not an edit.

Two things to carry from it. A negative result is only as good as its
diagnosis, and this one named a cause that sounded inevitable — "a gradient
finds edges" — which is exactly the kind of explanation that stops anybody
looking again. And it was reported by somebody using the program, in one
sentence, after being written down here as settled.

## Vertical exaggeration has no natural value, so it is measured

`z` is the ratio of the value's units to the ground's. Elevation in metres on
a metre grid gives 1, and the slope on screen is the real slope. Counts per
second against metres gives nothing — relief is a metaphor there — so the
default is measured from what is on screen: the `z` that puts the steepest
tenth of the visible gradient at 45 degrees. The status line marks a measured
one with a star, because a number the program chose and a number the user
chose should not look alike.

It is re-measured when the zoom crosses into another overview level, and not
while panning. Re-measuring continuously would make the relief breathe as the
view moved — a picture changing while the data did not.

A geotransform in degrees is converted to metres at the latitude in the middle
of the view. Without that, a `z` of 1 is wrong by a factor of about a hundred
thousand, and wrong by *different* factors east and north, which tilts the
light rather than merely exaggerating it. The result is a plausible picture of
a survey nobody flew, which is the failure mode worth the most trouble to
avoid.

## Why the cache holds one tile at a time

`sc_cache_try` returns a pointer into the cache's own storage. The tile it
hands out is protected from eviction until the next successful call, so the
caller may hold exactly one at a time. That is all the renderer needs, and it
keeps the cache free of pinning, reference counts and lifetimes.

The renderer walks each row in runs that share a source tile, resolving once
per run rather than once per pixel. At the level the view selects a raster
sample is roughly a screen pixel, so a run is most of a tile wide and the
per-pixel work reduces to a lookup and a colour. Runs end at the *base* level
tile boundary even when the sample came from a coarser tile that spans much
more: a coarse tile can cover a whole row, and stopping there would leave the
finer tiles behind it unprobed, so the picture would take one frame per tile
to sharpen instead of one frame.


## Screen pixels are not square

A character cell is roughly twice as tall as it is wide — 12x25 on the
development machine — and a text backend subdivides one into a small grid, so
the pixel it produces is whatever shape that grid leaves over. A 1x2 grid gives
12x12.5, near enough to square to ignore. A 2x3 grid gives 6x8.33, which is
not: ignoring it would stretch the raster vertically by 39%.

So the view carries `par`, the physical height of a screen pixel over its
width, and the y scale is `scale * par`. The app derives it from the cell size
and the backend's grid, which yields exactly 1.0 for iTerm2 and Sixel, so the
pixel backends are unaffected.

The invariant worth remembering, because it is easy to get backwards: taller
pixels cover *more* raster per row, so a tall-pixel grid is bound by x sooner
than by y, not later. Fitting a square raster into a square grid of
double-height pixels is limited by width. What comes out square regardless is
a raster pixel on the glass, which is the whole point.

One consequence reaches further than the mapping: pyramid level selection has
to follow the *finer* of the two axes. Choosing it from the y scale alone
would pick a level that is adequate vertically while quietly blurring the
horizontal detail the view is showing.

## The first frame can still be laid out against a guess

Nothing can be drawn until the cell size is known, so the terminal is asked
before the first frame: `sc_app_attach_terminal` probes with a 250 ms budget,
and on the terminals supported here the answer is in within tens of
milliseconds. But a terminal may answer after the probe gives up -- over ssh
-- or never, if it does not implement the query, and then the first frame is
laid out against a fallback cell and corrected when the answer arrives.

What a size change should do depends on what the user is looking at, and the
view can answer that itself: `sc_view_is_fit_scale` asks whether the *scale*
is the one fitting this dataset would choose, wherever the view has been
panned to. If it is, the resized view is refitted -- a window framing the
whole survey still frames it. If it is not, the scale and centre are left
alone, so a window getting bigger shows more data rather than silently
zooming. Asking the stricter question -- is this view exactly the fit --
cost a real bug: a pan in the first fifty milliseconds meant the resize that
replaces the provisional cell no longer refitted, and left the raster at two
thirds of the window for the rest of the session. `src/ui/view.h` records
the measurement.

That test is derived, never remembered. A `fitted` flag would have to be
cleared by every command that moves the view, and the one that forgets is a
bug that only appears after a resize. There is nothing to forget here.

The alternative -- keep whatever world region was visible, whatever the view
was doing -- was implemented first and thrown away. It looks principled and it
accumulates: a fit is bound by one axis and leaves slack on the other, so
preserving the region preserves the slack, and after a few resizes a fitted
view has drifted visibly smaller.

A `--goto` position survives both paths, which the older code -- refit on
attach -- silently discarded.

## An image must be emitted with the cursor visible

This one cost more than it should have, so it is written down.

A terminal here draws an inline image only if the cursor is visible at the
moment the sequence arrives. The identical bytes, in the identical terminal,
draw with the cursor shown and are silently discarded with it hidden. Showing
the cursor immediately before the image restores it, and hiding it again
immediately afterwards is harmless.

The alternate screen is entered with the cursor hidden, which every full-screen
program does and which we do in `ENTER_SEQ`. So every frame the application had
ever drawn was emitted into the one state in which nothing would be drawn --
and each protocol looked unsupported while working perfectly whenever it was
tested on its own. `sc_gfx_show_cursor` / `sc_gfx_hide_cursor` bracket every
image a backend emits.

The lesson worth keeping is about method rather than cursors: three separate
theories about ConPTY, all plausible and all wrong, survived because the
evidence was "the user says nothing appears". What settled it was making the
terminal observable -- see `tools/shot.ps1`, which runs a command in a real
WezTerm and photographs the window, so a change can be checked by looking at it.

Observation infrastructure has to be calibrated, though, or it invents bugs of
its own. `shot.ps1` was DPI-unaware, so Windows handed it logical coordinates
and a rescaled copy of the screen: a 1760-pixel-wide window arrived as a
1458-pixel bitmap. Pixel counts measured there did not match the sizes the
terminal reported, and the discrepancy looked exactly like an image protocol
drawing everything a fifth too large. It was not; the ruler was. The script now
opts in to per-monitor DPI awareness before it measures anything, and a
comparison that has to hold is made inside a single frame -- an image beside a
text ruler of known length -- rather than between two screenshots. When a
measurement and a report disagree, suspect the instrument first.

## Capability detection

The measurements this rests on — which sequence classes survive ConPTY, and
how to tell a terminal's reply from ConPTY's own — are in `docs/TERMINALS.md`.

The terminal is asked what it supports before the first frame: XTVERSION so
it names itself, the text-area pixel size, and DA1 as a backstop. It used to
ask the Kitty graphics support question first, and the ordering was the
point — replies arrive in order, so a DA1 reply is proof that the graphics
query was seen and declined rather than merely slow. Without that backstop there is no
way to distinguish a terminal that has no pixel graphics from one that simply
has not answered yet, and the difference decides which backend to use.

That ordering does not survive ConPTY, and the probe now allows for it.
Measured here: DA1 comes back in 0.1 ms and the pixel size in 20-38 ms, from
the same terminal, in that order. ConPTY answers DA1 itself out of its own
screen model, so the backstop can arrive long before the queries it was meant
to bound -- and the Sixel bit inside it describes ConPTY, not the terminal.
The probe therefore waits for the pixel size as well, and DA1 shortens the
wait only when it plausibly came from the terminal: a reply in under 5 ms is
ConPTY answering for itself and says nothing, so the full budget stands, while
a slower one starts a grace of three of its round trips or 120 ms, whichever
is longer -- so a terminal that answers nothing else cannot cost the whole
budget, and a slow link is not cut off by a grace tuned for a fast one.

Getting that wrong was not cosmetic. Stopping at DA1 threw the cell size away,
so every first frame was laid out against the 10x20 fallback, and the fit
computed for that provisional viewport was never revised -- which is what made
a maximised window show a small raster adrift in a sea of background.

This matters more on Windows than elsewhere, and it is not hypothetical. On
the development machine — WezTerm, which implements Kitty graphics — the probe
answers the pixel-size query and DA1 but never answers the graphics query, and
565 consecutive image draws with replies unmuted produced no reply either. A
console program does not talk to the terminal directly: ConPTY sits in
between, and it does not forward the APC sequences the Kitty protocol is built
from. The terminal supports the protocol and never receives it.

Sixel was the obvious next thing to try, since it travels as DCS rather than
APC and announces itself through DA1, which is CSI and survives the same path
the working queries do. On this machine it does not arrive either. WezTerm
ships its own `conpty.dll` and prefers it over the system one, and the version
it bundles predates the ConPTY work that added Sixel passthrough — so the
version that decides this is neither Windows' nor the terminal's, but
whichever ConPTY the terminal happened to load.

ConPTY is not uniform about what it drops, though, and the asymmetry decides
the design. It forwards unrecognised **OSC** sequences to the terminal and
drops unrecognised **DCS** (microsoft/terminal#17313). Of the three image
protocols, Kitty is APC, Sixel is DCS, and iTerm2 is OSC 1337 — so iTerm2 is
the only one with a documented route through, which is why `gfx_iterm.c`
exists despite being the least capable of the three on paper.

It pays for that route twice over. The protocol carries an image *file* rather
than pixels, so a frame has to be encoded as a PNG (`util/png.c`). Normally
that is a *palette* PNG -- the frame comes off a 256-entry colormap plus a few
overlay colours, so it nearly always fits, and a byte a pixel is a third of
the payload -- with a truecolour PNG as the fallback when it does not. Either
way the deflate stream is made entirely of stored blocks, which is legal and
costs nothing to produce; `util/png.c` also carries a real deflate encoder,
and compressing frames with it was measured as a net loss -- nine times
smaller, fifteen times dearer, the numbers are in `gfx_iterm.c`. And there is
no chunking — the whole image is a single OSC string, so a terminal or
pass-through layer with a maximum string length will discard a large frame
outright. That risk is real and unmeasured.

Underneath all of it: on Windows, text output is not a consolation prize, it
is frequently the only thing that arrives, and it has to be good.

A backend that was not named on the command line is chosen from the answer. An
explicit `--gfx` is an instruction, not a preference, and is never overridden:
someone debugging a backend needs to be able to select it on a terminal that
has just denied supporting it, and a terminal that denies wrongly is exactly
the case worth being able to look at.

`termcheck` deliberately does not switch backends, since hiding the problem is
the opposite of its purpose.

## Encoding a frame

The backends cost very differently. Measured on the 89 MB survey raster,
each at the framebuffer size it actually uses on a 158x43 grid of 12x25-pixel
cells -- a text backend never sees 1896x1075, because that would be 1896 by
430 cells:

| Backend    | Encode  | Bytes per frame | Pixels drawn          |
|------------|---------|-----------------|-----------------------|
| kitty †    |  2.7 ms | 8.0 MB          | 1896x1075             |
| iterm      |  7.7 ms | 8.0 MB          | 1896x1075             |
| sixel      | 13.2 ms | 0.9 MB          | 1896x1075, 101 levels |
| sextant    |  0.8 ms | 0.11 MB         | 316x129               |
| quadrant   |  0.5 ms | 0.07 MB         | 316x86                |
| half-block |  0.7 ms | 0.15 MB         | 158x86                |

† Removed. Kept in the table because it is the cheapest thing here and
cannot be reached, which is the measurement the next person needs before
proposing to write it again.

Kitty was trivial to produce because it is just base64 of the framebuffer.
iTerm2 carries the same pixels wrapped in a PNG, and costs three times as
much for it. Where that goes, measured by compiling the two checksums out one
at a time on a 1760x989 frame:

| | |
|---|---|
| whole encode | 6.7 ms |
| of which base64 | 2.0 ms |
| of which CRC-32 | 1.8 ms |
| of which Adler-32 | 1.0 ms |
| the rest -- one copy, and buffers | 1.9 ms |

The deflate stream is *stored*, so none of this is compression: it is two
checksums, a base64 and two passes over five megabytes. Read against Kitty's
2.2 ms for the same pixels, the shape is plain: base64 is the part they share
and PNG framing is the 4.5 ms of difference.

Which makes the largest available win not an optimisation at all. **Kitty is
three times cheaper and cannot be reached**: it travels as APC, ConPTY drops
APC, and there is no way to ask ConPTY to stop. `ENABLE_PASSTHROUGH_MODE` was
proposed for exactly this in microsoft/terminal#1985, the issue is closed, and
no such constant exists in the Windows SDK on this machine -- 10.0.26100's
`consoleapi.h` defines fourteen console mode flags and none of them is it.
Checked rather than assumed, because a flag that existed would be worth more
than every encode optimisation in this file put together. Both checksums are required by
the format, and one obvious way to make each cheaper has been tried and does
not work. Unrolling the Adler sixteen bytes at a time, which is what zlib
does, measured 6.50-6.67 ms against 6.54 -- no change, because each `b`
depends on the `a` before it and the dependency chain is the floor rather than
the loop bookkeeping. What is left would be slicing the CRC by sixteen instead
of eight, worth perhaps a tenth of the encode for a doubled table, and fusing
the base64 into the PNG assembly to lose one five-megabyte pass. Neither is
worth its complexity while a frame plus its render fits a 16 ms budget with
six milliseconds to spare. These figures are for the truecolour PNG; the
palette PNG that is now the ordinary path sends a byte a pixel instead of
three, and the shape of the argument is unchanged.

Sixel costs real work: the frame must be reduced to a 256-colour palette and
then emitted once per colour per six-row band. It repays that with an order of
magnitude fewer bytes, which matters when the terminal has to parse them.

Three things made the Sixel encoder fast enough to use. Colour components are
quantised through a 256-entry lookup table rather than three divisions per
pixel. More importantly, each band is turned into a list of (column, colour)
entries and counting-sorted by colour, instead of scanning every colour's full
column span: a colour's span often stretches across most of a band while the
colour appears in only a handful of columns, and scanning the span was two
thirds of the time. Together those took a frame from 27 ms to 16 ms with
byte-identical output.

The third was to *remove* an optimisation. The palette pass used to skip the
hash when a pixel repeated the previous colour, and deleting that check made
the pass 15% faster — 6.2 ms a frame to 5.3 at the size Windows Terminal
actually uses. Remembering the last colour is a loop-carried dependency, and
the chain it sits in — three table lookups, a multiply, a dependent load from
the hash — is long enough that serialising the iterations costs more than the
branch saves. It is not free everywhere: magnified twenty times, where one
sample covers twenty pixels, the run cache was worth 1.2 ms against 1.5. But
that case is already four times cheaper, so the trade improves the frame that
was near the budget and slightly worsens one that never was.

The three text backends are cheap because they draw thousands of pixels where
the others draw two million. Among them there is barely a trade at all: the
mosaic grids draw two and three times as many pixels as half-blocks, in the
same time or less and in fewer bytes. They come out smaller because a cell of
one colour needs only a background, and most cells of a smooth raster are
close enough to one colour to take that path -- which is also why the coarser
mosaic is the cheaper of the two.

What the mosaics cost is colour: the pixels in a cell share a foreground and a
background, and both are colours the cell actually holds. Six subpixels give
at most fifteen pairs of distinct colours, so `split_cell` tries every pair,
each subpixel joins the nearer of the two, and the pair with the least total
error wins -- ties going to the pair furthest apart, which is what keeps an
overlay's ink and its halo from collapsing into the colour of the data between
them. Averaged colours were tried and rejected: an average of a group is a
colour no subpixel has, and at the corner where four samples meet it drew a
small square matching none of its neighbours -- 16,304 cells of one sweep
emitted a colour the cell did not contain. A cell holding three genuinely
different colours still loses one of them: that is the format, not the
algorithm.

Which mosaic is the default is settled by glyph coverage, not by detail.
There is no way to ask a terminal what it can draw -- the cursor-position trick
measures width accounting, not whether a font has the character, and on Windows
ConPTY answers it anyway -- so the question was settled by photograph instead.
Both target terminals were driven with each grid and the window captured:

| | half | quadrant | sextant |
|---|---|---|---|
| WezTerm | draws | draws | draws |
| Windows Terminal | draws | draws | replacement character in every cell |

So quadrants are the automatic choice: twice the detail of half-blocks, fewer
bytes, and Block Elements from Unicode 1.0 that predate anyone needing to ask.
Sextants stay a manual switch, and are not even suggested on the terminal
known to tofu them.

A text frame is mostly escape sequences, so how many colours the terminal is
allowed to be asked for decides how big it is:

| bytes per frame | 24-bit | 256 | 16 |
|---|---|---|---|
| quadrant, 316x86 | 74.5 KB | 25.6 KB | 18.0 KB |
| sextant, 316x129 | 109.3 KB | 31.9 KB | 22.7 KB |
| half-block, 158x86 | 145.0 KB | 42.6 KB | 30.4 KB |

Those figures are after fixing something the first version got wrong. The run
suppression that keeps a frame from being 12 MB emits an SGR only when the
colour changes -- and "changes" has to mean changes *in the escape that will
be written*, not in the RGB it came from. Below twenty-four bits the colour
becomes a palette index, and neighbouring cells that differ slightly in RGB
collapse onto the same index, so comparing RGB wrote an escape setting the
colour the terminal already had. Sixteen colours cost 43.2 KB that way, barely
under the 46.9 that 256 cost, when sixteen colours cannot express a fraction
of the changes. Comparing the index is what makes a low-colour terminal
actually cheap -- which is the terminal at the far end of an ssh session, or
inside a tmux without RGB in its overrides.

The doubling is all horizontal. Both grids put two subpixels down a cell, so
at 80x24 cells the framebuffer is 160x38 for quadrants against 80x38 for
half-blocks — photographed, from termcheck's own header. That also makes a
quadrant pixel twice as tall as it is wide in a typical 1:2 cell, where a
half-block pixel is square; the view undoes it through the same pixel-aspect
path the sextant grid already needed, which derives the ratio from the
backend's subcell grid and the terminal's real cell rather than from a table
of backends. Nothing had to be added for quadrants, and the survey comes out
square in the capture.

## Autowrap is off

The alternate screen is entered with `DECAWM` disabled, and that is not a
detail. A status line longer than the window wraps, and wrapping on the bottom
row scrolls the alternate screen — once per frame, so the display marches
upwards and fills with stale status lines. It only appears in a window narrow
enough for some line to overflow, which is exactly why it looked like a
half-screen bug and vanished when maximised.

With autowrap off, an overlong line is simply truncated at the right edge,
which is the correct behaviour for a full-screen program.

## Terminal input

Input is read on a dedicated thread into a ring buffer. The UI thread waits
on that buffer with a timeout, so it can also poll for a window resize
without ever risking a blocking `ReadFile` on a console handle.

The VT decoder (`terminal/input.c`) handles ordinary keys, the common CSI
function keys, SGR mouse reports, and the replies the capability layer
depends on -- the text-area pixel size, DA1 and XTVERSION. It ignores
everything else rather than guessing. A bare ESC is
ambiguous until the terminal goes quiet, so it is resolved by `sc_app_idle`
after an idle period rather than by a timer inside the parser.

The terminal is asked for its text area in pixels with `CSI 14 t`; the reply
arrives through the ordinary input path as an event. Until it does, a
fallback cell size is used, which only affects the aspect ratio of the first
frame.

## Testability

`sc_app_open` builds the entire application except the terminal. Tests drive
real keystrokes through the real parser into the real handlers and inspect
the resulting state, so the keybindings are covered by automated tests rather
than by hand. `sc_app_attach_terminal` is a separate step that `rv` calls and
the tests do not.

The parts that genuinely need a terminal are checked with `termcheck.exe`,
which draws a test pattern and echoes decoded input.

## Concurrency

One UI thread, one console reader thread, and a small pool of tile readers
(two by default, `--workers N`).

A cache miss does not stall the frame. `sc_cache_try` schedules the read and
returns NULL; the renderer falls back to a coarser pyramid level and draws
immediately, and the picture sharpens as tiles land. A tile arriving marks the
frame stale, and while reads are outstanding the loop wakes at 8 ms instead of
33 ms so the refinement is visible rather than stepwise.

The one thing a frame will wait for is the **coarsest** level. That is not a
compromise, it is what makes the design work: the pyramid is built until the
whole level fits in a single tile, so the wait is bounded at one tile read per
frame and every frame shows real data instead of a placeholder colour.

Locking is one mutex over the table, the LRU list and the queue. A worker
touches a tile's payload only while that slot is LOADING, and a LOADING slot
is never evicted or handed out, so the payload itself needs no lock. Ordering
through the mutex supplies the happens-before that makes it safe.

### What the measurements actually said

Worth recording, because the result was not the expected one. On this machine
(NVMe, warm page cache) synchronous reads are so cheap that workers *cost*
more than they save: an early version was slower than no workers at all, and
its first frame was a placeholder colour rather than data.

Two changes turned that around, and both are why the code looks as it does:

- waiting for the coarsest level, so the first frame is real data;
- resolving the source tile once per tile-run instead of once per pixel.

Cold data at 1:1 now shows real pixels in 8-9 ms against 13-14 ms
synchronous, and fully resolves by 17-18 ms. Synchronous remains competitive
on fast local storage and is one flag away (`--workers 0`); the reason to keep
workers on is the bound, not the average, and the bound is what matters on a
slow disk or a network share.

## What is deliberately absent

No widget tree, no event framework, no plugin system, no abstraction over
the renderer beyond two functions -- one that walks the frame and one that
colours values. A single-pane viewer does not need them, and adding them
before a second pane exists would be guessing at the requirements.

The panels are the case worth naming. The manual, `I`, `:ls`, `:layers`,
`:marks`, `:messages` and `:stats` are one mechanism: text generated into a
buffer, wrapped to the window, moved through by a cursor. What differs between
them is only which text is generated. Seven "screens" and no screen
abstraction.

It was six screens and one exception, and the exception is the argument. `I`
had a panel of its own -- `SC_PANEL_INFO`, dismissed by any key, with its own
drawing function that stopped at `row < a->term.rows` and dropped the rest
saying nothing. On a short window the coordinate system was simply not there.
Nobody had written a second mechanism on purpose; one panel had been added
without being made a panel, and the defect was the difference. Merging it in
deleted `draw_info` and fixed the scrolling as a side effect, which is what a
mechanism with one member fewer is worth.

The cursor came with the merge rather than after it. A panel holds an extent
to paste into `:goto`, a projection to put in a report, the command about to
be typed into a shell -- so the keys move a cursor, `v` and `V` select, and
`y` puts the selection on the clipboard through `platform/`. That is the only
place in the program that writes anything a user did not name a file for, and
the rule that lets it exist is in CLAUDE.md: **what is copied is what is
drawn.** A yank that could reach into the raster and serialise values would be
a different program.

## Reading somebody else's file

A raster arrives as whatever somebody's pipeline produced, and the dispatcher
in `data/raster.c` tells seven formats apart by what is inside the file rather
than by the name: `.rvr`, TIFF, Geosoft's `.gdb` and `.grd`, ERS, shapefiles
and delimited text, in that order, with the signatureless ones tried last. A
GeoTIFF may be called `.tif`, `.tiff`, `.gtiff` or nothing at all, and one
with the wrong extension should still open. `docs/FORMATS.md` is the
reference; what follows here is the TIFF path, which is the one with layers
in it.

The TIFF side is two layers. `data/tiff.c` is the container and knows nothing
about images: header, directory chain, tags, and one conversion through which
every numeric type funnels, so a caller can ask for a pixel scale without
caring whether the writer stored it as DOUBLE, RATIONAL or SHORT -- which real
files do, interchangeably. `data/geotiff.c` turns a directory into a level of
the raster model.

Two decisions there are worth stating. The file's own block geometry is not
exposed: whatever it uses -- 128x128 tiles, or strips as wide as the image --
is gathered into the 256x256 tile the rest of the program expects. That one
choice covers tiled files, stripped files, overviews with a different block
size from the base image, and the padding TIFF puts in edge tiles, which must
arrive as missing rather than as data. And a later directory is taken as an
overview only if it halves the one before it, because the renderer addresses
levels by derived dimensions; a chain that stops halving is stopped rather
than misrepresented.

Deflate is decompressed by `util/inflate.c`, which is ours. The dependency
policy asks what a library would buy: zlib would be the project's first
third-party runtime dependency, on every platform, for a decoder that is
completely specified and fits in three hundred lines. It is tested against
streams zlib itself compressed, because a decompressor can only be checked
against somebody else's encoder -- one written to match it would agree with it
about any mistake they shared.

LZW (`util/lzw.c`) is the other half of the compression story, and the one
with a trap in it. TIFF's variant is not GIF's: codes are packed most
significant bit first, and the code width grows one code earlier than the
algorithm suggests -- a bug in an early encoder that was written into the
specification and is now what every file contains. Getting either wrong
decodes the whole stream into plausible rubbish rather than failing, which is
why the fixtures are streams GDAL compressed rather than anything of ours.

Both TIFF predictors are undone here too. The integer one stores differences
between neighbouring samples; the floating-point one splits each row into a
plane per byte position, most significant first, and takes differences of
bytes -- which is what makes float data compress at all, since the exponent
bytes of neighbouring samples are usually identical while the mantissa bytes
are not. Reassembling those planes is the one place where the file's byte
order, the plane order and the host's order all meet, and it took a test in
all four combinations to get right.

The value range is estimated when the file does not record one, which is
almost always -- only our own writer stores it. It comes from the coarsest
pyramid level and at most sixteen of its tiles, so the cost does not grow with
the dataset. The placeholder this replaced, zero to one, rendered a GeoTIFF of
counts per second as a solid yellow rectangle.

## The colour scale is drawn into the framebuffer

A picture of numbers with no scale beside it is a picture, so the ramp is
drawn in a corner of every frame. It goes in the renderer rather than the
terminal layer because the framebuffer is what every backend draws, from an
iTerm2 image down to half-blocks: one implementation covers all of them, and the
alternative -- drawing it as coloured text cells -- would need doing again for
each.

It sizes itself to the framebuffer, which is 1760x989 for pixel graphics and
96x39 for the sextant grid. A fixed size would be invisible on one and cover a
quarter of the other. The frame around it is drawn only where there is
resolution to spare: on the text grid a one-pixel border is a third of the
bar's height and stops being a frame.

A framebuffer has no font, so there is a five-pixel one -- digits, a decimal
point, a minus, and the handful of letters "10 km" and "1.2e-05" need. Five
pixels is the smallest height at which digits stay apart, and it is chosen for
the sextant grid rather than for pixel graphics, which draw the same glyphs at
two or three times the size. With it, both scales label themselves: the ramp
with the range it is showing, and the distance bar with a round number of
metres or degrees.

Where the labels will not fit they are dropped rather than shrunk. On a
96x39 framebuffer three rows of legend under a thirteen-row picture is not a
trade worth making, so the ramp is drawn alone and the numbers stay in the
status line, where they are anyway. The distance bar is all or nothing: a bar
with no number on it measures nothing.

## More than one dataset, one view

Several files open together and `tab` moves between them. What belongs to a
file -- the raster, its cache, its contrast, colormap, band and readout units
-- lives in an `sc_dataset`; the current one is kept live in `sc_app`, and
switching saves those fields back into their slot and loads the next. A
working set. Reaching through `a->ds[a->cur]` everywhere would have rewritten
two hundred call sites to say the same thing at greater length.

The view is deliberately *not* per dataset. Two surveys of the same ground are
compared by flipping between them, and that is only a comparison if the second
arrives showing the same place at the same size -- so the view is shared and
translated on the way: the centre through both geotransforms, and the scale by
the ratio of the two pixel sizes, because a raster pixel is a different
distance on the ground in each file. Where either file has no geotransform
there is no ground to speak of and the pixel coordinates are kept, which is
right for two rasters of the same shape and is the only available answer
otherwise.

This is the half of "splits" worth having first, and it settled the question
the architecture review raised: the hard part of a second pane is deciding
which state is per-pane, not any widget machinery. That is now answered for
everything except the view itself.

The swipe is the second half arriving early. `w` puts two datasets on the
screen at once, split by a line, and it needed exactly one new primitive:
rendering a dataset into a vertical band of the framebuffer. The band is a
window onto the shared view, so the sub-view keeps the scale and shifts the
centre by however far the band's middle is from the frame's, then converts
into the other file's pixels the same way switching does. Two bands with one
line between them is a swipe; the same primitive with two views instead of one
is a split, whenever that is wanted.

Rendering into a scratch image and copying rows is deliberate. Teaching the
renderer about destination rectangles would widen the one interface this
program keeps narrowest, and a row memcpy is not what a frame's time goes on.

The readout follows the cursor across the line -- hovering right of it reports
the right-hand file, at the same place on the ground. A comparison where the
numbers came from one file whichever half you pointed at would be worse than
no comparison.

## Contrast is a percentile, not a range

`a` stretches to what is on screen between the 2nd and 98th percentiles rather
than between its minimum and maximum. Minimum to maximum is the obvious rule
and the wrong one for real data: a radiometric survey has spikes, edge
artefacts and the occasional unflagged value, and any one of them squeezes
everything of interest into the middle two colours of the ramp. Clipping is
what every GIS does by default. `:auto 0 100` asks for the extremes, and
remembers that it was asked.

It samples the visible view on a 128x128 grid through the renderer's own
progressive lookup, so the cost does not grow with the zoom and the answer is
about the pixels on screen rather than about pixels still loading. Sixteen
thousand samples are sorted per keystroke, which is under a millisecond and
exact; binning would avoid the sort and would have to guess a bin width.

There *is* a histogram, but for a different job: `d` draws the distribution of
what is on screen, each bar in the colour the picture is giving that value and
grey where the value falls outside the display range. The grey is the point --
it says how much data is being flattened onto the ends of the ramp, which is
the question the contrast keys are pressed to answer and which they otherwise
give no way of seeing. Its bars are square-rooted: a radiometric channel is
mostly background, and a linear axis draws one spike and sixty empty bins, so
the tail -- the part being looked at -- disappears. The bin count follows the
width available rather than being a constant, or the whole overlay refuses to
draw on a small framebuffer.

## Coordinates that mean something elsewhere

`geo/proj.c` is deliberately not PROJ. It covers what gridded geophysical data
is delivered in -- geographic degrees, a transverse Mercator zone, the two
conics that national and continental grids use, and Web Mercator -- and says
plainly when it does not recognise a system. Guessing would be worse than
admitting ignorance, because a wrong coordinate looks exactly like a right one.

A system arrives one of two ways. Most files name an EPSG code: the UTM and
MGA zones are derived arithmetically, and the conics come from a short table
whose every row was read out of PROJ rather than remembered. But a file may
also spell its projection out in GeoKeys, parameter by parameter, and some
describe systems that have no code at all -- so those are read too, and a
projection built from them directly. That is not an exotic case: a processing
pipeline that picks its own standard parallels produces exactly it, and
refusing them would mean refusing a good deal of processed data.

The mathematics is Snyder's series, which holds to a few millimetres inside a
UTM zone: far below the pixel size of any survey and far below the accuracy of
the data. It is checked against twenty-one points computed by PROJ, spread
across each zone rather than clustered at its centre, and separately by round
trip -- because a forward and inverse pair can be each other's exact inverse
and both be wrong.

None of it transforms the raster. The grid stays as it was written; only the
position under the cursor is translated, and which system the numbers are in
is always named. Reprojecting the data is a different program's job until it
demonstrably is not.

## The vocabulary is a table, not a parser

Everything a user can type lives in `app/help.c` as data: a row per command
with its canonical name, how few characters may stand for it, its arguments,
a summary and an example; a row per key; and the topics of the manual.

The `:` parser resolves what was typed through that table before dispatching,
so every branch below compares against the canonical spelling and no command
remembers its own abbreviations. `rv --help` prints from the same table. A
command therefore cannot exist without documentation, and a test asserts both
directions: that every declared abbreviation still resolves to its own command,
and that every command appears in the manual.

Abbreviation follows vim's rule rather than "shortest unique prefix". Each
command declares its own minimum, so `:w` stays `write` when a `:wipe` is added
one day. Deriving the minimum instead would mean every new command silently
changed what an old abbreviation meant -- and the test caught exactly that when
`:hist` arrived and `:h` had to keep meaning `help`.

Because the parser is the only vocabulary, `--cmd` can hand a script the whole
of it: any `:` command, run before the first frame. That is what keeps
`--render` from needing an option per feature.

## Region mode

One of four modes -- move, look, region and line, in `app/app.h` -- and the
one that shows why a mode has to earn its key. `v` anchors a box at the
readout, `hjkl` size it, and what is pressed next acts on what is inside it.

It earns its place on one key. `a` alone can only ever mean "stretch the
contrast to what is on screen"; only a selection can mean "stretch to this
anomaly and leave the rest of the survey out of it". Zooming to the box and
reporting statistics over it came for nothing once a box existed. That is
vim's actual idea -- select, then operate -- and it is worth more here than a
mode per property would be, which would spend a keystroke to enter and one to
leave in order to save none.

The statistics are read at the pyramid level the frame is drawn from. Reading
finer data than the user can see would report numbers the picture does not
show, which is a good way to make somebody doubt the picture.

## One walk, colours or values

The difference view needed two rasters sampled at once. That turned out not to
need a wider renderer: the frame walk now writes either colours or floats, and
`sc_render` is the walk plus a colouring pass.

The walk is the part with the subtle rules in it -- falling back to a coarser
level while a tile loads, and ending a run at the base-level tile boundary even
when the sample came from a coarser tile, so a view sharpens in one frame
rather than one frame per tile. Writing that twice would have been the real
cost of the feature. As values, anything that is not a real sample is NaN:
outside the dataset, nodata, or not loaded. A caller differencing two rasters
wants all three treated alike, and NaN is already how the raster model spells
"no value".

`:diff` is then resample, subtract, colour. Both sides go through the same
view, translated into each file's own pixels on the way, so a pixel of the
result is one place on the ground in both surveys. Where either side has no
value the difference has none -- a difference against nothing is not zero.

It borrows a diverging colormap and a range symmetric about zero rather than
owning them: the dataset's own colour state is already saved in its slot, so
turning the difference off restores it without this having to remember
anything. Measured before and after the factoring: 3.75 ms against 3.77, so it
was free.

## Diagnostics are part of the program

A number only a debugger can see is not a diagnostic. `:stats` reports the
backend chosen and what the terminal answered, the cell and framebuffer size,
the scale and pyramid level, cache residency and hit rate, tiles in flight, and
the last thirty-two frame times as minimum, mean and maximum -- three numbers
rather than a mean, because a mean hides the single slow frame that is worth
explaining.

`status()` does three things from one place: sets the line, keeps a copy in a
ring of sixty-four for `:messages`, and writes it to the log. A message worth
showing a user is worth having in a bug report. The diagnostics block is
written to the log on the way out too, so a log sent with a complaint already
carries the state that explains it.

Writing that block found its first bug immediately: `.rvr` reported "0 bands",
a field the reader never set and which three call sites were quietly
compensating for.

## Current limitations

- **Single pane.** Up to sixteen datasets open together and `tab` moves
  between them; two can be swiped or differenced. What does not exist is two
  independently navigable views. `render_band` is the primitive; what is
  missing is deciding which state is per-pane, which the dataset work answered
  for everything except the view itself.
- **No reprojection.** A position is translated for the readout; the raster
  stays in the grid it was written in. A CRS outside the recognised list is
  shown but not interpreted.
- **A TIFF without overviews opens**, but the renderer then samples the base
  level everywhere: 149 ms against 3.8 ms on one survey. `gdaladdo` is the
  fix and the status line says so.
- **JPEG and ZSTD TIFF are refused**, with a message naming the
  `gdal_translate` that would convert them. Deflate, LZW and PackBits are
  read directly.
- **Prefetching is one ring** of tiles around the viewport, and only when it
  is free: a guess never evicts a tile something actually asked for.
- **Scale and offset tags are ignored.** No file here has used them.
- **Windows only**, by design, until the Windows layer is complete.
- **On Windows Terminal the frame is drawn at fewer samples than the display
  can show**, because ConPTY answers the size queries itself with a nominal
  cell. The geometry is right -- the terminal scales to match -- but the
  picture is softer than it needs to be, and there is no channel left to ask
  through. `:cell WxH` overrides it by hand.
