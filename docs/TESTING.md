# Testing

    .\build.ps1 -Test            build and run everything
    .\build.ps1 -Asan -Test      the same, under the address sanitizer
    .\build.ps1 -Gcc -Test       cross-check with a second compiler

The suite runs in a couple of seconds and needs no terminal, so there is no
excuse for skipping it.

## One command

There are a dozen ways to check this project and there was no single door to
them, which meant coming back after a while and having to remember them all.
Counting them here would only be one more thing to keep in step, so it does
not.

    tools\check.ps1            build, test, and every headless checker
    tools\check.ps1 -Fast      skip gcc and the GDAL suite
    tools\check.ps1 -Visual    and photograph both terminals

    == build (msvc)            ok -> build/
    == tests (msvc)            263940 checks, 0 failures
    == build (gcc)             ok -> build-gcc/
    == tests (gcc)             263940 checks, 0 failures
    == the manual's examples   all 29 run (7 skipped)
    == exit statuses           35 checks
    == the frame a terminal    400x300 palette, 247 colors
    == a PNG read by zlib      400x300 truecolor, both checksums accepted
    == eleven encodings        one picture

    ok -- all 9 checks passed

`-Visual` adds two more steps -- every backend photographed in WezTerm and in
Windows Terminal, and each capture measured. That could not be part of this
door until recently, because a photograph had to be looked at; `matrix.ps1`
reduces one to a number and a verdict, so now it can. It is off by default
because it opens windows on the machine it runs on, which is not a thing to do
to somebody who typed `check`.

It runs nothing that needs a person: `termcheck`, `passthru` and
`glyphcheck` are further down this file and are run by hand, because a
photograph has to be looked at. `-Asan` builds and runs the suite under the
address sanitizer and is opt-in for time rather than for availability; the
gate finds the runtime beside the compiler.

## Breaking the thing a test names

A test is unverified until it has failed. `tools\mutate.py` does that
mechanically: it applies one wrong version of the code at a time, rebuilds,
runs the suite, and says whether anything noticed.

```
python tools\mutate.py tools\mutations\geotiff.py
```

A mutation file is plain Python assigning `SOURCE` to the file it mutates
and `MUTATIONS` to a list of `(name, old, new)` triples, or
`(name, old, new, why_it_survives)` for one that is *expected* to survive.
`old` must appear exactly once in the source. The run restores the source
afterward, including when it is interrupted.

The pairing used to live only on the command line, and the `old` strings
only in the mutation files -- so when the code under a mutation was renamed,
nothing noticed. The file still ran, applied nothing, and printed
"0 mutations nothing noticed": a verdict from nothing. That happened to
`split.py` and `outline.py`, and the first run of `mutcheck.py` found nine
more files the same way -- twelve mutations naming code that no longer
existed, and one whose `old` had come to match five places. `mutcheck.py`
now runs inside `check.ps1` and holds the precondition: every mutation's
`old` appears exactly once in its named `SOURCE`. It does not re-run the
mutations -- that is still `mutate.py`, by hand, and a repaired mutation is
only evidence again once the suite has been seen to catch it.

### What the first sweep found

Every reader, one guard at a time. The "before" column is what the suite
caught the first time each file was mutated:

| file | mutations | caught before | caught now |
|---|---|---|---|
| `data/geotiff.c` | 10 | 0 | 10 |
| `data/gdb.c` | 7 | 1 | 7 |
| `data/ers.c` | 7 | 6 | 7 |
| `data/native.c` | 5 | 4 | 5 |
| `data/grd.c` | 8 | 8 | 8 |
| `data/tilecache.c` | 5 | 3 | 3, and 2 that should survive |
| `util/png.c` | 9 | 9 | 9 |
| `util/inflate.c` | 13 | 5 | 12, and 1 the sanitizer catches |

The GeoTIFF reader was the worst of them and for two reasons that are worth
naming, because they are the two ways a suite ends up not testing something:

- **Every fixture was tiled.** The strip path had never run — not the
  clipping of the short last strip, not the rows-per-strip default, nothing.
  Both shapes are built now, including one strip covering the whole image.
- **No test made a file the reader ought to refuse.** The damaged-file test
  mutates a valid file at every offset and requires only that nothing
  crashes, which is right for fuzzing and cannot notice a guard being
  deleted. `test_geotiff_refusals` patches one field of a valid image seven
  ways instead.

The GDB reader had the same second problem in a smaller way: three of its
refusals — no channel capacity, positions that are all no-data, every reading
at one place — had no fixture at all, and its magic check was unreachable
because `gty_raster_open` dispatches on the magic before calling it. Same for
`gty_native_open`. Both are public entry points, so both keep the check and both
now have a test that calls them directly.

### Looking at a text backend without a terminal

`shot.ps1` photographs a real terminal and `shotmeasure.py` reduces the
photograph to a number, because that is the only way to check a pixel
backend. A text backend needs neither, and it took far too long to notice:
its framebuffer *is* the cell grid, and everything that reaches the screen is
decided by the two-color split in `gfx_text.c`. So the same answer can be had
by running that split over the framebuffer `gtybench --png` already writes.

`tools	extshot.py` does that, and with `-o` writes back the picture as the
terminal would show it. It is how the questions below were answered without
photographing anything.

**What was asked**: sextant graphics were reported to "look funny at certain
zoom levels". Four things were ruled out, and they are worth writing down
because each looked like the answer.

- **The pyramid level is not it.** Swept across zoom 0.5 to 32, every backend
  chooses the same level at every zoom. The anisotropy that made this
  plausible -- a sextant screen pixel is 4/3 as tall as it is wide -- does not
  reach the level choice, which takes the finer axis.
- **The framebuffer is not it.** Rendered at the sextant cell grid and looked
  at, it is smooth at every zoom tried.
- **The two-color split is not it, and this is the surprise.** The share of
  cells whose solid-or-split decision differs from the cell beside them --
  the speckle that would make a smooth gradient look wrong -- peaks at nearly
  half of them, at a different zoom for each backend:

  | zoom | 0.5 | 1 | 2 | 4 | 8 | 16 |
  |---|---|---|---|---|---|---|
  | sextant | 0.0% | 21.4% | **47.7%** | 21.7% | 1.1% | 3.3% |
  | quadrant | 0.0% | 5.3% | 36.4% | **44.7%** | 13.7% | 4.5% |
  | ansi | 0.0% | 0.0% | 10.2% | 47.3% | **59.9%** | 47.4% |

  And it is invisible. The threshold is `far <= 12`, a squared distance
  summed over three channels, so a cell flips at about two levels per
  channel; the picture either side of the flip is the same picture. Rendered
  back out through `-o`, the gradient is smooth. The peak moves with the
  backend because a cell's footprint does: ansi's is one framebuffer pixel
  wide and needs more zoom before neighboring subpixels differ at all.
- **The overlays are not it.** Grid lines, their labels, the color bar and
  the scale bar all survive the 2x3 quantization legibly, checked by looking.

**What it is, measured.** The sextant backend is the one place geotty mixes two
Unicode blocks in a single grid. Sixty of its sixty-four patterns are Legacy
Computing (`U+1FB00..`, Unicode 13, 2020). The other four -- empty, full, left
column, right column -- are Block Elements (`U+2588`, `U+258C`, `U+2590`,
Unicode 1.0), because Unicode left exactly those out of the sextant run on the
grounds that characters for them already existed.

So a cell is drawn from one family or the other *depending on what is in it*,
and a terminal that draws one family itself and takes the other from the font
disagrees with itself about where a cell's edges are. Empty and full cannot
show that -- a space has no ink and a full block fills the cell whatever its
metrics -- which leaves the two vertical halves, whose ink edge sits exactly on
the half-cell line. Those are the cells that would look shifted by half a cell
width, which is the reported symptom.

`textshot.py` counts them. Over `relief.gty` in an 80x25 window:

| zoom | 0.5 | 1 | 1.5 | 2 | 3 | 4 | 6 | 8 | 11 | 16 | 24 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| vertical halves | 0.0% | 0.7% | 10.1% | 8.1% | **18.6%** | 13.6% | **17.8%** | 11.3% | 13.6% | 8.8% | 7.0% |
| Legacy Computing | 0.0% | 22.0% | 41.7% | 52.6% | 68.0% | 77.6% | 80.8% | 88.3% | 85.4% | 70.5% | 47.8% |

At zoom 3 and 6 **close to one cell in five** comes from the other family. At
0.5 and 1 almost none do. A cell renders as an exact left or right column when a near
vertical edge crosses its midline, which is commonest when features are a few
cells across -- so the share peaks in the middle of the zoom range and falls
away at both ends, where the picture is either flat or smooth.

That is "at certain zoom levels", and it is the first thing found that both
depends on zoom and is specific to sextants. It predicts something falsifiable:
the oddity should be absent at zoom 0.5 to 1 and worst around 3 to 6.

There is no exact remedy inside the encoding. Unicode has no Legacy Computing
sextant for a vertical half, which is the whole reason the substitution exists.

**The remedy this file used to propose has now been measured, and it is not
one.** The idea was to refuse to *produce* those two patterns — move one
subpixel of the six into the other group, landing the cell inside the Legacy
run at the cost of one subpixel taking the other of two already-similar
colors — on the theory that it trades a possible half-cell shift for a
definite one-sixth-cell notch.

The colors are not already-similar. A cell takes a half block **because it
holds a vertical edge**, and a column is the only good way to draw one:

| | squared error |
|---|---|
| best partition that is not a column, summed over the sweep | 97,165,145 |
| …mean, per cell that would have to change | 78,613 |
| …worst, on one cell | 146,307 |
| for comparison: worst mis-split the old heuristic ever made | 17,641 |

The worst case is exactly a black-and-white vertical edge — four subpixels in
one group averaging to 64 and two in the other, which is `3·3·64² + 3·191²` =
146,307 to the level. So the remedy costs several times the worst defect this
encoder has ever actually had, on every cell it touches, to avoid a shift that
is still unconfirmed. `test_two_colors_are_the_best_two` pins the number, so
a future attempt to "just avoid the half blocks" meets it before it meets a
terminal.

**What is specific to sextants is the family, not the frequency.** Both mosaic
backends substitute, and quadrant does it more often — over a ramp under
gray, turbo and coolwarm at seven zooms:

| | inked cells | drawn from Block Elements |
|---|---|---|
| quadrant | 13,992 | 702 (5.0%) |
| sextant | 18,011 | 534 (3.0%) |

But every quadrant glyph is Block Elements — `U+2596`–`U+259F` and the halves
alike — so quadrant never mixes two families and cannot show this at all.
Sextant takes sixty glyphs from Legacy Computing and two from Block Elements,
and is the only backend that does. That asymmetry, not the share, is why the
report names sextant. `ansi` is immune for the same reason from the other
direction: one glyph, `U+2580`, everywhere.

This is now in `geotty --help terminal`, under "When the picture looks wrong",
because it is the one thing a user can act on: `:gfx quadrant` cannot show
it.

**The pyramid level boundary is not it either.** This was the last mechanism
tied to *particular* zoom values rather than merely visible at some: levels
change at scale 1, 2, 4, 8, and a picture that jumped as the renderer switched
between them would be zoom-specific in exactly the way the report describes.
Swept finely across two boundaries, sextant, quantization cost as the measure:

| zoom | 1.90 | 1.95 | 1.99 | **2.00** | 2.01 | 2.05 | 3.95 | **4.00** | 4.05 |
|---|---|---|---|---|---|---|---|---|---|
| level | 0 | 0 | 0 | **1** | 1 | 1 | 1 | **2** | 2 |
| cost | 0.640 | 0.640 | 0.650 | **0.650** | 0.650 | 0.660 | 0.990 | **0.980** | 0.990 |

Nothing happens at the crossing. The level changes and the picture does not.

**And zooming round-trips exactly.** Ten in-and-out pairs, three paths — the
keys about the center, a count on the keys, the wheel about a fixed cell — over
four backends: the scale comes back with **zero** relative drift and the center
with it. The wheel was the one worth suspecting, since it recomputes the center
from the anchor at every step rather than scaling about a fixed point, and it
is exact too. `1/sqrt(2)` and `sqrt(2)` are exact inverses in IEEE double at
these magnitudes.

**What the finer grid actually costs.** A mosaic cell carries two colors
whatever its size, so more subpixels means more of them sharing a color they
do not have. `textshot.py` now measures that: the mean difference, in levels
per subpixel, between the framebuffer the renderer produced and the picture the
terminal will show. Over `relief.gty` at 80×25 cells, gray:

| zoom | 0.5 | 1 | 2 | 4 | 8 | 16 | 24 |
|---|---|---|---|---|---|---|---|
| ansi 1×2 | **0.00** | **0.00** | **0.00** | **0.00** | **0.00** | **0.00** | **0.00** |
| quadrant 2×2 | 0.36 | 0.51 | 0.56 | 0.64 | 0.99 | 1.40 | 1.33 |
| sextant 2×3 | 0.38 | 0.53 | 0.61 | 0.91 | 1.54 | 2.17 | 2.01 |

Both tables above were re-measured after `split_cell` was rewritten to take
the best cut along the cell's own color axis. The cost fell everywhere it
was not already zero — sextant at zoom 16 from 2.29 to 2.17, at zoom 8 from
1.64 to 1.54 — which is the improvement showing up in a measure taken for a
different reason.

Three things worth having from that.

**ansi is exact.** One subpixel takes the foreground and one the background, so
there is nothing to choose and nothing to lose — its picture is the framebuffer,
at a cell per pixel. That is the compensation for its being the coarsest grid,
and it had never been written down.

**Sextants cost about sixty per cent more than quadrants**, at every zoom, and
the gap widens as the view zooms out. "Half again the detail" is half again the
color error too; it is a trade rather than an improvement, which is a better
way to describe it than the manual did.

**And the trend is monotone.** It was measured looking for a resonance — a
zoom at which the subcell grid beats against the raster sampling would show as
a spike, and would have explained "at certain zoom levels" exactly. There is no
spike. The cost simply rises as more raster detail is packed into each cell, so
whatever is zoom-dependent about the report is not the quantizer.

The measurement also found a flaw in the measuring tool: it ran the *mosaic*
split over ansi's 1×2 cells, which is not what `half_draw` does. The two agree
to within the solid-cell threshold, which is why it went unnoticed and why the
ansi row read 0.09–0.46 instead of zero. A checker that is nearly right about
the thing it checks is the failure mode this file exists to record.

**And a second mechanism, which is arithmetic and needs no terminal to
confirm.** A text backend cuts the character cell into a grid — 1×2 for ansi,
2×2 for quadrant, 2×3 for sextant — and a cell the grid does not divide has to
be rounded. One row or column of subpixels then comes out a pixel short of its
neighbors, in every cell, at every zoom.

| cell | ansi 1×2 | quadrant 2×2 | sextant 2×3 |
|---|---|---|---|
| 10×20 | even | even | **uneven rows** 7/6/7 |
| 8×16 | even | even | **uneven rows** 5/6/5 |
| 9×21 | uneven rows | **uneven both ways** | uneven columns 5/4 |
| 6×13 | uneven rows | uneven rows | uneven rows |
| 9×18 | even | uneven columns | uneven columns |
| 12×24 | even | even | even |

The middle band of a sextant on the common 10×20 is fourteen per cent short of
its neighbors; the narrow column on a 9×21 is twenty.

Note that this is **not a property of one backend**. A 10×20 cell divides 2×2
exactly and 2×3 not at all; a 9×21 is the other way round, and there quadrants
are uneven in both axes while sextants are uneven in only one. The first
version of this note, and of the message geotty prints, said it for sextants
alone — which on a 9×21 would have warned about the better of the two.

Exactly *how* a terminal rounds is its own business and not something geotty can
know. That it must round is certain, and it fits the report in a way the
Unicode mixing does not quite: it is present at every zoom and *visible* only
where the picture has fine horizontal structure, which is the middle of the
zoom range.

geotty says it now, for whichever backend is asked for:

    sextant: a cell of 10x20 does not divide 2x3 -- uneven rows
    quadrant: a cell of 9x21 does not divide 2x2 -- uneven rows and columns

and it no longer offers sextants as "50% finer" on a cell the 2×3 grid does
not divide. The remedy is a font size whose cell the grid divides — 12×24 and
9×18 divide 2×3; 8×16 and 10×20 divide 2×2 — or a backend that fits the cell
you have.

What is left, and is not yet established: the terminal itself. Windows
Terminal has no sextant glyphs and draws a replacement character in every
cell -- already recorded above, and `geotty` suppresses the *suggestion* to try
sextants there without refusing the backend if it is asked for. And contours
at a fine interval turn a text backend into noise, because a one-subpixel
line cannot be drawn on a 2x3 grid; that is zoom-dependent, which fits the
report, and it is not specific to sextants.

### Three tries to write one overrun

`util/inflate.c` is the decoder every compressed raster arrives through -- a
GeoTIFF strip, a Geosoft channel and a Geosoft grid are all zlib -- and eight
of its thirteen guards could be deleted with the suite green. Not because
nothing tested them, but because every fixture was well-formed: the streams
are compressed by zlib and checked in, and refusing a malformed one is half
of what a decoder is for. `test_inflate_refuses_bad_stored_blocks` builds
streams by hand instead, wrong in one respect at a time.

Two of the eight were **assertions that could not fail**, of the kind this
file already catalogs. The suite did check that a bad compression method
and a claimed preset dictionary are refused -- by flipping bits in bytes 0
and 1 of a good stream. But those two bytes carry a check value that must be
a multiple of 31, so flipping a bit in either breaks *that* as well, and the
header check refuses the stream before the guard under test is reached.
Deleting the compression-method check changed nothing. The helper now
computes header bytes that agree, so each guard is the only reason the stream
is refused.

The last one took three attempts, and both failures are worth more than the
test:

1. `LEN = 65535`, to run off the end of the input. It also runs off the end
   of the **destination**, and that check comes first, so the input check
   could still be deleted.
2. `LEN = 400`, which fits the destination and not the stream. Still nothing
   -- from either the result or the address sanitizer. The stream lived in a
   512-byte stack array, so reading past `b.len` was not reading past the
   allocation. A logical bound is invisible to a tool that watches
   allocations.
3. The same stream copied into a `malloc(n)` of exactly its length. Now
   removing the guard is a heap-buffer-overflow and the sanitizer says so.

Even then it survives a plain run, and is written down as an expected
survivor for that reason: reading past the stream produces garbage, the
Adler-32 rejects the garbage, and the answer is -1 either way. Only the
allocation boundary knows the difference. `tools\check.ps1 -Asan` is where
that guard is tested; nothing else can see it.

### The one file that was already covered

`util/png.c` is the first file swept where nothing was found: nine
mutations, nine caught, first time. The framing bit on a stored deflate
block, the length complement, the filter byte's contribution to the adler32,
the two halves of the adler32 the wrong way round, a row written past its
end, the palette written as truecolor, the CRC's final complement, the
slice-by-eight tables indexed backward, and the adler32 allowed to wrap --
all nine, between 4 and 28 failing checks each.

It is worth saying why, because it is not luck. The PNG tests do not check
that the encoder does what the encoder does; they **decode**, with a reader
written from the specification rather than from the encoder beside it, and
`tools\pngcheck.py` then does the same job again with somebody else's zlib
-- every chunk CRC, and the Adler-32 that zlib will reject if it is wrong.
An independent decoder is the strongest form a test of an encoder can take,
and it is why a hundred and nine lines of bit-fiddling could be reduced to
two shared helpers without anything to worry about.

### Which corner of the framebuffer is which corner of the cell

The one thing about a text backend geotty does not get to decide, and the last
step of the chain that had never been checked against anything outside geotty.

Get it wrong — transpose the axes, number the mask bits from the far end,
fill `px[]` down the columns while the glyph table reads along the rows — and
every cell is drawn with its contents rearranged *inside* it. The colors are
right and they are in roughly the right places, so it still looks like data.
It looks like data shifted up and over by part of a cell.

`test_a_subpixel_lands_where_it_was_lit` creates a backend directly, hands it
a framebuffer of exactly one cell with one subpixel lit, and reads back the
glyph. The oracle is Unicode: BLOCK SEXTANT-1 is the top left and they number
in reading order, so there is one right answer per position. All six sextant
positions, all six complements, all four quadrant positions, both half-block
substitutions, and both uniform cells: **all correct**.

Five mutations, all caught — column-major gathering (79), mask bits numbered
from the far end (89), the two half blocks exchanged (4), the sextant block
started one codepoint late (72), two quadrant corners swapped (2).

#### The test was wrong before the code was

It opened with two failures, and both were mine. I had written `U+1FB1F` for
a lit bottom-right subpixel and `U+1FB1C` for its complement, each one past
the right answer, because the count of skipped half-block patterns below a
mask is easy to get out by one.

Unicode says `U+1FB1E` is BLOCK SEXTANT-6 and `U+1FB1D` is BLOCK
SEXTANT-12345. The encoder emitted both.

Worth writing down because the failure looked exactly like the defect being
hunted — one position out of six, off by one glyph. An oracle taken from a
standard is only an oracle if it is *read from the standard*;
`python -c "import unicodedata"` is how these were settled, and
`tools\mosaiccheck.py` checks the whole table the same way.

#### A branch that is always true, and why it stays

`mosaic_draw` skips emitting a background color when the mask is all ones.
It never is: `split_cell` cuts between 1 and n−1, so both groups always hold
something, and a uniform cell takes the other path and comes out as a space
on its own color — white included. **No full block is ever emitted**, now
counted over every cell of the sweep rather than argued.

The line stays. It is what keeps that invariant local to `split_cell` instead
of something the emitter has to know, and it costs one comparison. But it is
a guard, not a case that happens, and it now says so.

### The two multiplied together, which is what a reader actually sees

Two mechanisms have been measured on their own. Neither is what reaches the
eye, because what reaches the eye is a sample's height in **screen pixels**,
and that is the band heights of whichever framebuffer rows the sample
happened to cover. They compound.

Sample height on screen, over cell heights that divide by three and that do
not, against ratios that are a whole number of rows per sample and that are
not:

| cell | rows per sample | 2.00 | 4.00 | 1.50 | 2.50 |
|---|---|---|---|---|---|
| **24** (divides) | | **16** | **32** | 8–16 | 16–24 |
| **18** (divides) | | **12** | **24** | 6–12 | 12–18 |
| 20 | | 13–14 | 26–27 | **6–14** | 13–20 |
| 22 | | 14–15 | 29–30 | 7–15 | 14–22 |

Read the extremes. The bands alone, at a clean zoom, give 13–14 on a
twenty-pixel cell: eight per cent, and easy to miss. The ratio alone, on a
cell that divides, gives 8–16: a factor of two, and hard to miss. **Together
on a twenty-pixel cell at 1.5 rows per sample they give 6–14** — neighboring
samples drawn at more than twice each other's height, in a pattern that
repeats with the beat of the two grids.

That is what "looks funny at certain zoom levels" is, quantitatively.

#### The rule, corrected by a failing check

The obvious reading of the table above — "both remedies have to be applied
together" — is wrong, and the test that was written to assert it found so.
It required that anything without a dividing cell must be uneven, and a 1×2
split of a **21-pixel cell at two rows per sample came out exactly even** and
failed.

The assertion was wrong, not the program. Two rows of a 1×2 grid is one whole
character cell, so the sample takes the 11 and the 10 both, every time: 21
pixels however the eleven and the ten fall. The real rule is

> every sample is the same height when the rows per sample is a whole number,
> and **either** the cell divides by the subdivision **or** the rows per
> sample is a multiple of it.

The second clause is the useful one, and it had been missed. It says the
unevenness cancels at 3, 6, 9 rows per sample in sextant and at 2, 4, 6 in
ansi and quadrant **whatever the font is doing** — which turns a remedy that
needed the font changed into one reachable with a single command. On the
20-pixel cell that has run through this whole investigation, three rows per
sample gives every sample exactly 20 pixels.

`test_a_sample_is_the_same_height_everywhere` now checks the rule as a
prediction over 72 combinations — two subdivisions, six cell heights, six
ratios — and requires it to be right in both directions, 40 exact and 32 not.
It also checks the two clauses separately, because a rule with an "or" in it
can be satisfied by the wrong half: a 20-pixel cell never divides by three,
so an exact picture there is the second clause alone.

### A short band, once every thirteen samples — the defect itself

**This is the first thing found that is a defect in geotty rather than a
property of the terminal, and it is what the report describes.**

A taller window was given to `gridcheck` so that high zooms would have
enough samples to judge. Sextant at 4:1 — the zoom geotty names as even, and
which measured even in a fourteen-row window — came back **uneven** in a
thirty-row one.

The picture explains itself. Down one column: twenty-five runs of 20 pixels,
and one of **13**, in the middle, with everything below it shifted up by 7:

    y=282  light 20
    y=302  dark  13    <-- one band short
    y=315  light 20

Seven pixels is one band of a 7/7/6 cell. One sample was drawn covering two
bands instead of three. It is a full-width horizontal band, identical in
every column, so it is in the picture and not in the measurement.

#### It is geotty's arithmetic, and here is the number

At this configuration — a 10×20 cell, sextant, 40×30 cells, `:zoom 4:1` —
the row-to-sample mapping is

    step_y   0.33333333333333337        (a hair more than a third)
    1/step   2.9999999999999996
    oy     113.66666666666666

and walking it gives **27 runs of 3 rows and a run of 2 at row 39**, in the
middle, with the runs at each end cut off by the window.

Three rows per sample is exact in the intended arithmetic: `N·cell_w·parts_y
/ (parts_x·cell_h)` is `120/40`. It is not exact in doubles, because a third
is not representable, and `oy` has a fractional part of two thirds — so the
boundaries land within a rounding of an integer and the accumulated error
crosses one after about thirteen samples. An 87-row picture gets two of them.

#### Why nothing caught it

`test_magnified_samples_are_drawn_evenly` requires every run to be
`floor(1/step)` or `ceil(1/step)`. Here that is **2 or 3** — because `1/step`
is 2.9999999999999996 rather than 3 — so a run of 2 is inside the allowance.
The test was written to permit the honest alternation of nearest-neighbor
magnification, and this hides inside it.

The photographic checks did not catch it either until the window grew: at
fourteen rows the picture holds nine samples, fewer than the thirteen it
takes to accumulate the error, so every earlier photograph of 4:1 was even.
**The defect was outside the window.**

`gridcheck` reports it now, as one mismatch out of twenty, and that report is
correct: geotty predicts even and the picture is not. The fix is not in this
commit.

### The check was comparing a prediction for the wrong cell

`gridcheck` asks geotty what zoom it expects to be even. geotty run without a
terminal — which is how `--print` answers anything — falls back to a default
cell and answers **for that one**, whatever font size the photograph was
taken at.

It agreed anyway, for eleven commits, because every font size tried gave a
cell exactly twice as tall as it was wide:

| font size | 9 | 10 | 11 | 12 | 14 | **20** |
|---|---|---|---|---|---|---|
| cell | 9×18 | 10×20 | 11×22 | 12×24 | 14×28 | **20×39** |

The sextant answer is 4:1 for every 2:1 cell, so a prediction made for 10×20
was right for all of them by accident. **Font size 20 gives 20×39**, which is
not that shape, and there it would have stopped being an accident.

So the cell is measured now, not assumed: `tools\cellmeasure.py` reads it off
a photograph of `U+2588`, which inks the whole cell, and the result is handed
to geotty with `--cell`.

#### And the awkward cell is where the arithmetic earns its keep

At 20×39, geotty answers **13:1** — a number nobody would guess, and the reason
is worth following. 39 divides by three, so the bands are equal (13/13/13);
what is left is the requirement that a sample cover a whole number of rows,
and `rows = N·20·3/(2·39)` = `10N/13`, which is whole only when N is a
multiple of 13. Then it is ten rows, or 130 screen pixels.

Photographed:

| zoom | runs |
|---|---|
| 1:1 | 13, 26 |
| 2:1 | 13, 26 |
| 3:1 | 26, 39 |
| 4:1 | 39, 52 |
| **13:1** | **130, every one** |

Every sample 130 pixels, exactly as computed. This is the case that makes the
argument for computing the answer rather than documenting a rule of thumb:
"a multiple of three" and "an even width and a height divisible by three"
both give the wrong answer here, and the right one is 13.

### The other axis, in a picture at last

"Shifted up **and over**." Every photograph so far measured runs down a
column. The across direction had been measured on rows of isolated glyphs and
never in a picture geotty drew.

`mkraster --pattern vstripes` is `stripes` turned ninety degrees, and
`runmeasure.py --across` walks a row instead of a column.
`gridcheck.ps1 -Across` runs the pair. The condition is simpler than the one
for rows, because `N:1` **is** the columns per sample: every whole N is even
where the cell width divides by the grid, and only the multiples of the grid
are even where it does not.

Sextant, two cell widths:

| cell width | 1:1 | 2:1 | 3:1 | 4:1 | 1.41:1 |
|---|---|---|---|---|---|
| 10 (even) | even, 5 | even, 10 | even, 15 | even, 20 | uneven |
| 9 (odd) | **uneven, 4 and 5** | even, 9 | **uneven, 13 and 14** | even, 18 | uneven |

Exactly the rule, and the top-left cell of that table is the artifact itself:
at a 9-pixel cell and 1:1 the runs are **4 and 5 pixels**, which is the 5/4
column split measured on glyphs long ago, now showing in a picture as
neighboring samples a fifth different in width.

Note also that a 9-wide cell is *even* at 2:1 and 4:1. The uneven columns
cancel whenever a sample covers a whole cell — 4+5 is 9 wherever the four and
the five fall — which is the same mechanism that makes 3:1 work down the
screen on a cell of any height.

#### The data outline is a sample-shaped lie

The first across readings said "runs of 5, 15" on a cell whose columns are
provably even.

Where the data stops, geotty draws a white line one subpixel wide. Down a column
that line is the first and last run and gets dropped with them. Across a row
it sits *inside* the scan, and one subpixel among samples of three is exactly
what a badly drawn cell would look like.

`runmeasure.py --across` now finds where the picture stops being background
and comes in a twentieth of its width before measuring. Worth recording
because this is the same trap as the edge-walk that returned x=129 earlier in
this file, met again from the other direction, and because it produced a
plausible defect in a case that had none.

### The grid measurements are now a tool, not a transcript

Everything above was measured with scripts written for the occasion and
thrown away. The numbers went into this file and into `geotty --help terminal`,
where a reader is asked to act on them — and nobody could retake them, which
makes a measurement an assertion with a number in it. They are all
measurements of one machine on one day, not properties of the protocols.

`tools\gridcheck.ps1` retakes the lot:

    tools\gridcheck.ps1                    # every text backend, four zooms
    tools\gridcheck.ps1 -FontSize 12       # a different cell
    tools\gridcheck.ps1 -Backends sextant

It draws `mkraster --pattern stripes` at one sample per subpixel, photographs
it through `shot.ps1`, and reduces each capture with `tools\runmeasure.py`,
which counts run lengths down a column. At font size 10 — a 10×20 cell:

| | 1:1 | 2:1 | 3:1 | 4:1 | 1.41:1 |
|---|---|---|---|---|---|
| **ansi** (geotty says 1:1) | even, 10 | even, 20 | even, 30 | even, 40 | uneven |
| **quadrant** (geotty says 2:1) | flat | even, 10 | uneven | even, 20 | uneven |
| **sextant** (geotty says 4:1) | uneven | uneven | uneven | **even, 20** | uneven |

**Every even row is a multiple of what `even_zoom` names, and every other row
is uneven.** That is the whole claim of the last several commits, in one
table, reproducible.

It is not part of `check.ps1`: it needs a terminal it can open and
photograph, and takes a couple of minutes.

#### The tool caught itself on its first run

Its first verdict called **sextant at 2:1 even**. It was counting run lengths
per color, and that picture's light runs were all 7 and its dark runs all 13
— perfectly uniform within each color, and samples of two different heights,
which is precisely the defect being looked for.

A sample is a run whatever color it came out, so the count is over the union.
Worth recording as the second time in this investigation that a measure was
uniform along the axis it looked at and wrong along the one that mattered —
the first being the readout probed at pixel centers.

### The mouse-anchored zoom, photographed at last

The bug that started this investigation was that zooming did not keep the
point under the mouse fixed. It was fixed early and checked in code ever
since; it had never been checked with a real mouse in a real terminal, which
is the only place the whole chain runs — wheel event, terminal, escape
sequence, parser, view arithmetic, renderer, glyphs.

`shot.ps1 -Click "X,Y,wheelup"` delivers a real wheel event at a real pixel.
The subject is a raster of four blocks meeting at one point, so the picture
has one internal boundary whose position can be measured, and a √2 zoom about
an anchor must move it to `anchor + (old − anchor)·√2`.

| anchor | predicted | measured | error |
|---|---|---|---|
| 450, 300 | x=265 y=212 | x=259 y=218 | −6, +6 |
| 200, 150 | x=368 y=274 | x=369 y=268 | +1, −6 |
| **320, 238** (on the boundary) | x=319 y=238 | **x=319 y=238** | **0, 0** |

**Zooming on the feature leaves it exactly where it was.** Off-anchor the
picture scales about the anchor to within six pixels, and six is the right
size: the terminal reports the mouse in character cells, 10 wide and 20 tall
here, so the anchor geotty receives is quantized to the cell and half a cell
scaled by √2 is 7 across and 14 down.

#### Two measurements that had to be thrown away first

Both looked like results.

**The centroid of the light blocks is the corner only while both blocks are
whole.** They are diagonally opposite and symmetric about the corner, which
is what makes the centroid exact — and zooming in clips them against the
window, after which the centroid measures the clipping. The giveaway was in
the numbers all along: the light area grew from 78,540 pixels to about
99,000 where a √2 zoom should have doubled it. Three anchored-zoom readings
were taken with that method and discarded.

**And the first edge-walk found the wrong edge.** geotty outlines where the data
stops with a one-pixel white line, so the first color change along a row is
the raster's own border and not the boundary inside it — the measurement came
back x=129, which is the left margin. Taking the change nearest the middle of
the data instead gives x=319, which is the corner.

Neither of these is a defect in geotty. Both are a measurement that stopped
meaning what it meant when the thing being measured changed, which is the
recurring hazard of photographing a program rather than asking it.

### All three backends, photographed against geotty's own suggestion

`even_zoom` computes the smallest zoom at which every sample is drawn the
same height. On a 10×20 cell it answers 1 for ansi, 2 for quadrant and 4 for
sextant — three different answers on one font, which is why it is computed
rather than explained. All three are now photographed:

| backend | geotty says | photographed |
|---|---|---|
| ansi | 1:1 | 1:1 → every run 10, 2:1 → 20, 3:1 → 30 |
| quadrant | 2:1 | 2:1 → every run 10, 4:1 → 20 |
| sextant | 4:1 | 4:1 → every run 20, 8:1 → 40 |

And the failures where predicted: ansi at 1.41:1 alternates 10 and 20, and
sextant at 3:1 gives 13, 14 and 20.

#### Quadrant at 1:1 measures nothing, correctly

The one reading that came back empty. At 1:1 in quadrant the vertical step is
`N/2` = half a row per sample, so the view is *minified* down the screen even
though 1:1 sounds like neither. The stripe raster alternates every sample, and
sampling every second one of those returns the same parity every time — the
pattern aliases to a flat color and there is nothing to measure.

That is nearest neighbor behaving exactly as it must at the Nyquist limit,
not a defect, and the measuring script says "flat, nothing to measure" rather
than reporting a number from it. Worth recording because a picture that has
lost a period-2 feature entirely looks like a broken renderer, and it is the
correct answer to what was asked.

#### The axis `even_zoom` never mentions

It reasons about rows. Columns have the same problem — a cell nine pixels
wide splits 5/4 for a sextant, a fifth, larger than any of the vertical
errors — and `N:1` *is* the columns per sample, so the condition there is
that N be a multiple of `parts_x` or that the width divide.

`even_zoom` checks neither, and does not have to: with a two-column grid and
an odd width, making the rows come out whole already forces N even, because
the 2 in the denominator has to come from somewhere and an odd width cannot
supply it.

That is an argument, and arguments have not had a good record here, so it is
swept instead: every cell shape from 4×6 to 20×40 against all three grids.
**1,729 shapes have an even zoom, 504 of them with a width the grid does not
divide, and in every one the answer is even across as well as down.** The
sweep also requires that the awkward half be a real part of it — without odd
widths the column check is satisfied trivially and proves nothing.

### ansi, photographed across the zoom range

The instruction that drove this investigation begins with ansi, and ansi had
been the least photographed of the three. geotty's own arithmetic says a 1×2
grid on a 10×20 cell is even at **every** whole ratio — the subpixel is 10×10,
square, and twenty divides by two, so the bands are equal and any whole number
of rows works. That is a prediction, so it was tested.

geotty drawing the stripe raster in ansi on a 10×20 cell, run lengths down a
column of the photograph:

| zoom | runs |
|---|---|
| 1:1 | **10, all nine of them** |
| 2:1 | **20, all** |
| 3:1 | **30, all** |
| 1.41:1 | 10 and 20 |

Exactly the prediction, including the failure: at 1.41:1 the runs alternate
between one and two subpixels, which is the hundred per cent difference the
ratio table gives for that zoom.

**ansi zooming works well**, and now with evidence rather than by argument.

#### The trap that leaves behind

Naming the even zoom once, when the backend is chosen, is not quite enough. A
reader who zooms around afterward can land on 3:1 — which on a 10×20 cell in
sextant is whole, prints without a decimal point, and looks exactly as
settled as 4:1, and is not even.

So a ratio asked for by name gets an answer when there is a better one:

    zoom 3:1; 4:1 is the even one on a 10x20 cell

Only by name — the keys pass through hundreds of scales and a message on each
would be worse than the confusion it prevents — and only when there is
something to say, so an even zoom is silent, and so is every whole ratio in
ansi on that cell, where they are all even.

`test_a_whole_zoom_that_is_not_even_says_so` covers all three text backends.
It clears the status line before each command, which is not incidental: a
command that says nothing leaves the previous message standing, and the
previous message there is the backend warning, which names the even zoom
itself. Without the clear, the check would have read that and passed for the
wrong reason — the same shape of mistake as probing at pixel centers, and the
fifth of its kind in this file.

#### The advice was wrong, and a photograph caught it

The rule above is about subpixel **rows** per sample. The status line's `N:1`
counts subpixel **columns**. Those are the same number only when a subpixel is
square, and a sextant subpixel on the usual 10×20 cell is 5 wide and 6.67
tall — so N across is 0.75N down, and the zoom that draws every sample alike
is **4:1**, not the 3:1 that "a multiple of three" suggests.

The last commit told the user 3:1. Photographing it settled it — geotty drawing
the stripe raster in sextant on a 10×20 cell:

| zoom | run lengths on screen |
|---|---|
| 2:1 | 7 and 13 |
| 3:1 | 13, 14 and 20 |
| **4:1** | **20, every one** |
| **8:1** | **40, every one** |

A test over the same arithmetic could never have caught this. The computation
was right about rows and the sentence about it was wrong, and both agreed
with each other. It took a camera.

#### So geotty computes it instead of explaining it

    rows per sample = N * cell_w * parts_y / (parts_x * cell_h)

`even_zoom` searches for the smallest N where that is a whole number and
either a multiple of `parts_y` or the cell divides. It is named in the same
message that reports the uneven sizes, because that is where somebody is
already looking:

    sextant: a 10x20 cell gives rows 7/7/6, not thirds; :zoom 4:1 is even

The answer is not the same for every backend on one font, which is the other
reason to compute it. On a 10×20 cell: sextant 4:1, quadrant 2:1, and **ansi
1:1** — ansi is already even there, because its subpixel is 10×10 and twenty
divides by two.

`test_the_suggested_zoom_is_even` checks the suggestion against cells worked
by hand, checks that it is even for the reason claimed, and checks that no
smaller N would have done — a suggestion that is merely *a* correct answer
rather than the nearest one is a worse suggestion. Three of its six expected
values were wrong when first written, and recomputing them by hand is what
found that the function was right.

#### And `:zoom` now reads what the status line writes

The zooms that are exact are whole numbers of pixels per sample, which is
what `N:1` says and what `1/N` does not — and 3:1 is a third, which nobody
types accurately. `:zoom 3:1` works, as do `1:4` and the plain number.

A colon commits to the ratio reading. Falling back to the plain parser when
it failed took `zoom 3:0` as a scale of three, which is a silent answer to a
question nobody asked.

### The part that really does depend on the zoom

The uneven bands belong to the character cell and do not change with the
zoom, so they cannot be the whole of "looks funny at *certain zoom levels*".
This is the part that is purely about the zoom, and it had not been measured
either.

Nearest-neighbor magnification gives each sample `floor(1/s)` or `ceil(1/s)`
pixels. That is checked elsewhere and it is correct. What nothing said is how
*visible* the alternation is, and it varies enormously — swept over a ramp in
sextant, run lengths along one row:

| pixels per sample | 2.00 | 4.00 | 5.00 | 8.00 | 1.25 | 1.50 | 2.22 | 2.50 | 2.86 | 3.33 |
|---|---|---|---|---|---|---|---|---|---|---|
| run lengths | 2 | 4 | 5 | 8 | 1–2 | 1–2 | 2–3 | 2–3 | 2–3 | 3–4 |
| took the shorter | 0 | 0 | 0 | 0 | 94/126 | 54/106 | 54/70 | 31/62 | 8/54 | 30/46 |

**At a whole number of pixels per sample there is no alternation at all** —
every run exactly equal, at 2, 4, 5 and 8. Between whole numbers there are
two run lengths, always one apart, and the *relative* difference is what the
eye sees: at 1.5 pixels per sample every other row is twice the thickness of
its neighbor; at 3.33 it is a third thicker; at 8 it would be an eighth.

So it is worst just magnified from 1:1 and fades as the zoom grows. That is
"at certain zoom levels", it is specific to no backend, and unlike the band
problem it has nothing to do with the font.

It is not a defect. ROADMAP puts truthfulness first and nearest-neighbor is
what that means here; smoothing it away would draw values the data does not
have. But the remedy is free: **zoom to a whole number of pixels per sample**
— `:zoom 0.5`, `:zoom 0.25`, `:zoom 0.125` — and it is not there.

#### `:zoom 0.5` is exact and two presses of `=` are not

The obvious next sentence — "from `:zoom 1`, every second press of `=` lands
on one of those" — is false, and the test that was written to confirm it
found so:

    after 2 presses scale is 0.49999999999999989, wanted 0.5
    after 4 presses scale is 0.24999999999999992, wanted 0.25

`sqrt(0.5)` is not representable, so squaring the key's step does not give a
half. No multiplier would: the exact value is not reachable in two steps from
1 whatever the step is.

The test now checks what the reader actually cares about — that the scale is
within a rounding of the exact ratio, that it is *not* exactly it, and that
the runs it draws are all one length. The error is one part in 10¹⁶, so the
first sample to take an extra pixel would be about that many pixels along.
The help says `:zoom 0.5` is the exact way and that the keys get there.

That makes three documented claims this investigation has caught being
wrong — a comment quoting a measurement of something else, a test whose
oracle was miscounted, and now a help line that was true of the arithmetic
and false of the floating point.

### The bands are uneven, measured, and there is a font size that fixes it

The oldest surviving explanation for the sextant complaint was that a 2×3
subdivision of a character cell whose height is not a multiple of three has to
be rounded, so one band is short in every cell at every zoom. It was argued
from arithmetic and never measured, and the arithmetic was written down wrong.

Now measured. One row of each single-band glyph — `U+1FB00` inks the top
third, `U+1FB03` the middle, `U+1FB0F` the bottom — photographed in WezTerm
and the ink counted scanline by scanline:

| cell height | 18 | 20 | 22 | 24 | 28 | 39 | 43 |
|---|---|---|---|---|---|---|---|
| sextant bands | 6/6/6 | 7/7/6 | 8/7/7 | 8/8/8 | 10/9/9 | 13/13/13 | 15/14/14 |
| even? | ✓ | | | ✓ | | ✓ | |

Seven font sizes, all three remainders. **The remainder goes to the earliest
bands** — but that order is the terminal's choice and another may round the
other way. The *sizes* are not a choice: twenty pixels cannot be three equal
bands whoever draws it.

At a 20-pixel cell the short band is **a seventh under** its neighbors, and
that error repeats in every cell down the screen. geotty renders on the
assumption of equal thirds, so within each cell the picture is stretched and
squeezed by up to a pixel, in a pattern with the period of the character grid.
That is a subtly uneven grid, and it is the mechanism that survives.

#### The remedy demonstrated in a real picture, not just in glyphs

Everything above measures glyphs printed on their own. The claim that follows
from it — that a cell height divisible by three makes geotty's *picture* even —
was still an inference.

`mkraster --pattern stripes` writes a raster that alternates every row.
Drawn at one sample per subpixel, each character cell gets three bands that
differ from their neighbors, so a photograph of the terminal becomes a
measurement of where that terminal put the band boundaries. Nothing else in
the generator alternates fast enough; the checker's period is sixty-four
rows.

A column of the picture, run lengths of light and dark down the screen:

| font_size | cell | light runs | dark runs |
|---|---|---|---|
| 10 | 10×20 | 6 (×7), 13 (×2) | 14 (×7), 7 (×2) |
| 12 | 12×24 | **8 (×11)** | **16 (×10)** |

At the divisible cell every run is 8 or 16, and 16 is exactly twice 8 — the
band structure is uniform to the pixel, across the whole column. At the
indivisible one the same picture comes out with four different run lengths,
and 13 is not twice 7.

That is the remedy working, measured through geotty and a real terminal rather
than argued from the glyph tables. It is also the first time in this
investigation that the reported symptom — a picture whose grid is subtly
irregular — has been produced and then removed on demand.

#### And the other axis, which is the half the report actually named

"Shifted up **and over**". The bands above are the vertical half; the columns
had not been measured at all. Same method, `U+258C` and `U+2590` inking one
column each:

| font_size | 9 | 10 | 11 | 12 | 14 |
|---|---|---|---|---|---|
| cell | 9×18 | 10×20 | 11×22 | 12×24 | 14×28 |
| columns | **5/4** | 5/5 | **6/5** | 6/6 | 7/7 |
| rows | 6/6/6 | **7/7/6** | **8/7/7** | 8/8/8 | **10/9/9** |

At font_size 9 the right column is **a fifth narrower** than the left, in
every cell — a horizontal error larger than any of the vertical ones, and
invisible to every measurement taken before this one because they all looked
at rows.

**The remedy, now stated for both axes: a font size whose cell has an even
width and a height that is a multiple of three.** In this WezTerm,
`font_size 12` gives a 12×24 cell, which divides on both. `:stats` says what
your own cell is.

Note what the table shows about the two axes together: of five sizes, one is
exact on both, two are wrong on one axis, one is wrong on the other, and one
is wrong on both. Picking a size that fixes the rows can break the columns.

#### Twelve numbers from outside geotty

Every other check of this arithmetic compares geotty against geotty. These
twelve came off photographs, and all twelve match what `split_sizes` prints —
order included. `test_split_matches_a_photographed_terminal` pins them.

That the remainder goes to the *earliest* bands is WezTerm's choice, and
another terminal may make the other one. The test says so, and says what to
do if such a terminal turns up: stop naming an order, rather than change the
order named. The multiset is arithmetic; the order is not.

#### What geotty says now

The warning used to be `a cell of 10x20 does not divide 2x3 -- uneven rows`.
It now names the sizes, because the sizes are the part that is true in every
terminal:

    sextant: a 10x20 cell gives rows 7/7/6, not thirds
    quadrant: a 9x21 cell gives cols 5/4, rows 11/10

`test_cell_does_not_divide` checks the sizes rather than the word "uneven",
over six cell shapes and three backends, and requires silence — no `/` in the
message at all — where the grid divides exactly.

#### A comment that was wrong for as long as it existed

The code beside that message said a 10×20 cell gives sextants **7/6/7**, with
the middle band short. It gives 7/7/6. Nobody had measured it; the number had
been derived, badly, and then quoted in the help text and in this file.

Worth recording because it is the third kind of wrong claim this
investigation has turned up, after a comment that argued from a real
measurement of a *different* thing (the readout's ulp) and a test whose oracle
was miscounted (the sextant codepoints). All three looked like knowledge.

### Photographed at last: WezTerm draws both glyph families to one grid

The half-block mechanism above is the best explanation this investigation
produced, and it has now been tested at the terminal rather than argued
about. **It is not what is happening in WezTerm.**

Forty copies of a glyph, then a `|`. The bar is drawn after forty advances,
so where it lands *is* the advance width, measured rather than counted.
Photographed in WezTerm at its default font and settings, `tools\shot.ps1`
driving `glyphcheck.ps1`:

| row | glyph | bar x |
|---|---|---|
| ascii | `#` | 1209 |
| sextant | `U+1FB00` BLOCK SEXTANT-1 | 1209 |
| sextant-6 | `U+1FB1E` BLOCK SEXTANT-6 | 1209 |
| quadrant | `U+2598` | 1209 |
| half-block | `U+258C` | 1209 |
| right-half | `U+2590` | 1209 |
| full-block | `U+2588` | 1209 |
| upper-half | `U+2580` | 1209 |

One column, all eight — 288 scanlines of ink at x=1209 and nothing else
near it. Block Elements are East Asian Width **Ambiguous**, so a terminal
configured to draw ambiguous characters wide would advance two cells for six
of those rows and one for the others; that is the mechanism, and WezTerm does
not do it. The other two checks in the same capture agree by eye: the
alternating left-edge rows sit flush in one column, and the right-half /
left-half pairs make even bars with even gaps.

So the family mixing is real, the cells that take a half block are real, and
in this terminal they are drawn to the same grid as everything else. It stays
in `geotty --help terminal` as **a thing to rule out**, with the measurement,
not as the answer — a font supplying its own Legacy Computing glyphs, or
`custom_block_glyphs = false`, is still how the two families could come apart,
and `glyphcheck.ps1` shows it in whichever terminal is in front of you.

#### The measurement tool was broken, in a way that looked like something else

Two attempts at this photograph failed with *"no new wezterm window matching
class geotty-shot appeared"*, and the obvious reading — WezTerm folding
the new window into the user's already-running instance, so the class label
never applied — was wrong. Testing it settled it: `--always-new-process`
made no difference, and the window appeared without it.

The real cause was in the command: `-Command` is handed to `cmd.exe /c`, and
cmd will not run a program whose path is written with forward slashes. It
fails at once, the terminal closes before drawing, and from the script's side
that is indistinguishable from a terminal that never started.

`shot.ps1` now says so when the command contains one, and its header says it
too. Worth the note because the wrong diagnosis was the plausible one, and
because a measurement tool that fails obscurely is a measurement that does
not get taken — this one went untaken for three sittings, while the question
it answers was the one actually being asked.

### The corner squares: a color that was in the picture and not in the data

Reported from a real survey at 12:1 — *"little grid cells being drawn on the
corners of larger grid cells"*, everything else fine. It is the plainest
defect this investigation found and the plainest to state.

A cell straddling the point where **four** samples meet holds three or four
colors in its six subpixels. Two of them can be drawn. The encoder chose a
partition and represented each group by its **mean** — and the mean of a group
holding two colors is a color no subpixel has. At a corner that is always
the case, so every such corner got a cell in a color matching none of its
four neighbors: a small square, one character cell across.

Measured over a sweep of a ramp in quadrant and sextant at seven zooms:

| | cells |
|---|---|
| holding three colors or more | 35,959 |
| **emitting a color the cell does not hold** | **16,304** |

ROADMAP's first principle is that the viewer "shows the data, not a plausible
picture of the data". An averaged color is exactly a plausible picture: it
says a reading was taken that was not.

#### The fix made the encoder smaller

If both colors must be ones the cell holds, then with six subpixels there
are at most six distinct colors and so **at most fifteen pairs** — and trying
all of them is smaller than being clever about it. `split_cell` went from 118
lines to 55: the projection onto the axis through the two most distant
colors, the insertion sort, the sweep of the n−1 cuts and the rule for
picking a representative all went, replaced by two nested loops.

It is also exactly optimal in the family that matters. The previous version
was optimal among partitions represented by their means, which is the wrong
family — a lower bound the encoder should not want to reach.

| | before | after |
|---|---|---|
| cells worse than the best available pair | — | **0 of 32,061** |
| cells emitting a color they do not hold | 16,304 | **0** |

The oracle changed with it: `best_real_cost` searches every pair of the
cell's own colors rather than every partition scored by group means.

#### What it costs

Quantization error rises — a real color is further from a group than that
group's mean, by construction. On the same frame `textshot.py` reports a mean
of 0.08 levels per subpixel against 0.03. That is the trade, and ROADMAP
settles it: truthfulness first, and the error was never the thing anybody
could see. The corner squares were.

`tools/mutations/split.py` was rewritten with the encoder — its six previous
mutations all matched code that no longer exists, and a mutation file that
matches nothing reports "0 mutations nothing noticed", which is a verdict
from nothing. Six new ones, all caught; the one that averages the pair back
together is caught at 82 failures.

### The overlay that shared a cell with the data

Reported from the same survey, after the corner squares were gone: *"Borders
do not always work, around data or around text. The pixel in the middle
problem still occurs."* Three separate causes, and only the first is in the
encoder.

#### One: a tie, broken by whichever pair came first

An overlay is two tones — near-white ink at (235,235,238) and a dark halo at
(20,20,24) — so that it reads over data of any color. Data behind it almost
always lies **between** the two. Keeping ink and data then costs exactly what
keeping ink and halo costs, because either way the third tone is drawn as
whichever of the two it is nearer.

Measured on the cell that started it: white ink, three halo subpixels, two of
the survey. Keeping ink and halo, and keeping ink and data, both cost 19,992.
The search kept whichever it met first, so the halo was drawn in the color of
the survey: the box around "5 km" broke open with data showing through it, and
inside a glyph the tones alternated cell by cell into a checkerboard.

Ties now go to the pair furthest apart, which costs nothing on the measure
they were tied on. Over a sweep of two fixtures, two colormaps, two backends
and seven zooms:

| tone drawn more than 1500 from itself | before | after the tie-break |
|---|---|---|
| ink | 185 | 153 |
| halo | 123 | 70 |

Real, and nowhere near enough.

#### Minimax was tried and is measurably not the answer

If least squares discards a lone outlying subpixel, minimizing the **largest**
subpixel error instead should keep it. Measured over 43,453 cells:

| | total error | worst subpixel |
|---|---|---|
| least squares | 26,662,217 | 58,123 |
| minimax | 30,427,303 | 49,163 |

It pays 14% more error everywhere to move the worst case by a sixth, and the
worst case does not go away — because three colors far apart in one cell
cannot be drawn in two, whatever is minimized. Rejected, and written down
because it is the obvious next idea.

#### Two: the fix is geometric, not arithmetic

A character cell is two framebuffer pixels wide and three tall, so an ink
pixel can share its cell with anything up to one pixel sideways and two up or
down. A halo one pixel deep does not cover that box, so a cell holding ink can
also hold data — three colors where two fit, and the arithmetic that chooses
which to keep does not know that two of them are an overlay.

Cover the three-by-five box and the case cannot arise. `HALO_OFF` has fourteen
offsets, the same reach is given to the line that says where a survey stops,
and the scale bar's dark surround — which was the union of a halo around the
bar and a halo around each glyph, and so not a rectangle — became one plate.
The plate is one `fill_rect` against forty-two, occludes about a third more of
the survey, and closes the gap that let a column of data run straight through
the middle of what reads as a box.

| tone drawn more than 1500 from itself | before | after |
|---|---|---|
| ink | 153 | **0** |
| halo | 70 | **0** |
| the line where the survey stops | 4 of 1,374 | **2 of 1,374** |

The two that are left are one cell, and it is a real three-into-two: the edge
of the data passes directly above the color ramp, so six subpixels hold the
line, the background beyond it and two colors of the ramp. Four tones, and no
choice of two is right. Giving the ramp a plate of its own would answer it and
is not worth doing for two cells in fourteen hundred.

#### Three: the pixel in the middle was in the font

The mangled `k` in "5 km" is not the mosaic at all. Rendering the identical
framebuffer straight to a PNG — no character cells involved — shows the same
shape. `'k'` was `{ 4, 5, 6, 5, 5 }`, whose second row is `x . x`, and that
right-hand pixel touches nothing orthogonally. At the text scale the mosaic
backends use it is a lone two-by-two island beside the letter.

It is the only glyph in the table with such a pixel; the full stop is the
other and is one on purpose. `'k'` is now `{ 4, 5, 7, 5, 5 }` — the arm meets
the stem through the crossbar — and a test renders every glyph and fails on
any pixel with no orthogonal neighbor.

#### The check had to be fixed before it could catch anything

The first version of the sweep used only the plane-with-a-hole fixture, whose
corner is background rather than data. An overlay over the background is two
colors in a cell and cannot go wrong, so the plate was never exercised: a
mutation that shortened it to the height of the bar, leaving the number
sitting on the survey, was **not noticed at all**. The sweep now runs a second
fixture that fills the frame.

The second gap was subtler. Ink drawn straight onto data with no plate is two
colors in a cell and comes out **exactly** — it is simply unreadable. No
check that looks at what the cells emit can see that, so the property is
stated where it belongs, on the picture: no ink pixel of the scale bar has a
non-overlay pixel within one across or two up and down of it.
`tools/mutations/overlay.py` has seven mutations and all seven are caught.

### A defect in the sextant picture, found by asking for the best answer

The framebuffer is exact (below). The step after it was not.

A terminal draws a character cell in one foreground and one background, so a
2×3 cell's six subpixels have to become two colors and a shape. `split_cell`
chose them with a heuristic: take the two most distant colors as seeds,
assign every subpixel to the nearer, average each group — one pass of
k-means with farthest-pair seeding. Nothing had ever asked whether that was
the best split available, and with six subpixels the question is small enough
to answer exactly.

It usually was, and occasionally was badly wrong:

| | cells | worse than the best split | worst one |
|---|---|---|---|
| heuristic | 7,218 | 51 (0.7%) | 17,641 |
| after | 32,003 | 854, none by more than a rounding | 2 |

**0.7% is the worst possible shape for this defect.** A cell whose split is
wrong draws its boundary a subpixel from where the data puts it — a third of
a cell vertically at 2×3 — so the picture is right nearly everywhere with a
handful of cells that look shifted. That is what was reported.

Iterating the assignment to a fixed point fixes **2 of the 51**. The seeding
is the trap, not the number of passes.

What works is noticing that the colors in a cell come from a colormap, so
they lie near a curve rather than filling the cube, and the best partition of
points strung along a curve is a cut across it. Project onto the axis through
the two most distant colors, sort, and try the n−1 cuts: five candidates for
a sextant cell instead of the 2⁶ an exhaustive search needs. **It found the
optimum on every one of the 7,218, the 51 included.**

The residue in the table's second row is arithmetic, not partitioning: the
oracle scores partitions with means rounded to whole levels, while the cut is
chosen from the exact continuous objective. A misplaced boundary costs
hundreds or thousands — the heuristic's worst was 17,641 — and what is left is
at most 2.

#### What it cost

| | before | after |
|---|---|---|
| sextant encode, 200×60 | 1.75 ms | 1.88 ms |
| quadrant encode, 200×60 | 1.08 ms | 1.10 ms |

0.13 ms on twelve thousand cells. The first working version cost 2.44 ms
because it recomputed each candidate cut from scratch; sweeping the cut with
running sums makes each candidate O(1), since squared error within a group is
`Σ|px|² − |S|²/n` and the first term is common to every cut.

That rewrite introduced a bug worth recording, because it looks right. The
quantity to maximize is `|S₀|²/n₀ + |S₁|²/n₁`; multiplying through by
`n₀·n₁` clears the division — but that factor is **different for every
candidate**, so scaling each by its own is not a comparison. It chose a worse
cut than the heuristic it replaced, on 376 cells instead of none. Compared as
a fraction by cross-multiplication instead.

#### The input made two answers identical, again

Six mutations, and one survived: sorting by brightness instead of along the
cell's own axis. Both orders are the same order on a **gray ramp**, which was
the only thing the test drew. `turbo` and `coolwarm` turn corners in color
space, where two subpixels can be equally bright and nothing alike — sweeping
those three colormaps catches it.

This is now the third time in this file that a check was blind because its
input made two answers coincide (the readout probed at pixel centers; the
tile walk swept only even window widths). The pattern is worth naming:
**when a test compares two definitions, the input has to be chosen where they
disagree** — and that is not the same as choosing a lot of input.

### The sextant question, answered as far as geotty can answer it

The complaint: at some zooms the sextant picture looks as though a few cells
have been shifted by half a cell, while the rest of it is right. Thirteen
candidate mechanisms had already been eliminated by measurement. Two more
tests now close off geotty's own arithmetic.

A cell that looks shifted is a cell drawn a different width from its
neighbors, and nearest-neighbor magnification permits exactly two run
lengths — `floor(1/step)` and `ceil(1/step)` — and nothing else.
`test_magnified_samples_are_drawn_evenly` measures every run in every row and
column, across three text backends, six character-cell shapes and five
zooms: **461,248 runs, none outside the two permitted lengths**.

Evenness is not correctness, though, and the second test is the stronger one.
`test_every_pixel_holds_the_sample_it_should` predicts the whole picture in
closed form — on a ramp, screen pixel `(x, y)` must hold
`2^L*(lx+ly) + 2^L - 1` for `lx = floor(x_origin + x*step)` — and checks it
pixel by pixel over 1,584 views: magnified and minified, centered and panned
to every edge and corner, four window shapes, a cache too small to hold a
view. **6,383,520 pixels, 3,519,784 of them on the raster, none wrong, none
missing, and none drawn where the raster does not reach.**

So the framebuffer geotty produces is exactly right, and whatever the eye is
seeing is not in this arithmetic. What remains is the terminal's half: a 2×3
subdivision of a character cell 20 pixels tall cannot have three equal bands,
and comes out 7, 7, 6. That is real, visible, and not measurable from here —
`:stats` now names it, and `tools\glyphcheck.ps1` photographs it.

#### Two mutations that found nothing, and why that mattered

Three mutations of `x_reaching` survived the first version of both tests,
against 585,147 pixels. Two reasons, and each was a hole worth closing.

**The coverage mask was thrown away.** `gty_render_values` writes NaN for two
unrelated things: a pixel the raster does not reach, and a pixel it does
reach whose tile has not arrived. The test skipped every NaN — which is
exactly the failure it existed to find, since a run boundary one pixel too
long paints background over a pixel that is on the raster. Passing `cov`
separates them; the check became "on the raster, so the walk must have
reached it".

**A fixed window never reaches the code.** The corrections inside
`x_reaching` fire on rounding error in `(target - x_origin)/step`, and an
80×25 window never produces it, however many zooms and positions are swept —
counted directly: 0 firings across 396 views and 3,041,280 pixels. One test
in the whole suite reached them, the one that resizes the window, because an
odd pixel width puts a half into the row origin. Sweeping four window shapes
reaches them 1,770 times, and the mutation is then caught at 698 wrong
pixels.

Both are the same lesson as the four false checks recorded further down: the
test was not too small, it was pointed at the wrong place. Three million
pixels of the wrong window shape measure nothing about a path an odd width is
required to reach.

#### What `x_reaching`'s two walks are actually for

Counting them settled a thing that reading them had not.

| walk | what it prevents | measured |
|---|---|---|
| backward (`x--`) | a run ending one pixel inside the next tile, drawn from this one at the same offset — a whole tile's width out | deleting it draws **698** wrong pixels |
| forward (`x++`) | a run ending early, which the caller simply resolves again | **1,088,420** tile-run resolves with it, **1,097,137** without — 0.8% |

The backward walk is correctness. The forward walk is a 0.8% optimization,
and it is also why `ceil` in that function could be `floor` without any test
noticing: the walk corrects the undershoot that `floor` would cause. Two
mechanisms doing one job. Both are documented in place, and the forward walk
is named in `tools\mutations\evenness.py` as a deliberate survivor rather
than a gap.

### The other half of the status line, which nothing had ever checked

The section below compares the readout's *value* against the picture. Nobody
had compared its *position* against its own value.

They disagreed. The value came from the sample the pixel drew; the position
was wherever the mouse happened to be inside that pixel. Those are different
places, and not by a rounding error: the renderer samples pixel centers, so
the cursor sits up to half a pixel of ground away, and a sample boundary
falls in between whenever the mouse is on the far side of one.

How often is half the pixel's width measured in samples, so it grows with
the zoom instead of staying negligible:

| view | level | points compared | naming a different cell |
|---|---|---|---|
| 0.47 raster units per pixel | 0 | 129 | 28 (22%) |
| 3.77 raster units per pixel | 1 | 129 | 88 (68%) |

A viewer whose job is inspection was printing `512340E 7043210N, 580 nT`
where the 580 belonged to the cell next door, two times in three at a
comfortable zoom. ROADMAP's first principle asks for "the value readout
exact, the coordinate correct"; each half was exact on its own and the
sentence they made together was wrong.

**Fixed by letting the pixel decide both.** The position reported is now the
center of the sample whose value is shown. The cost is that it steps a cell
at a time rather than gliding with the mouse, which is the truthful picture:
inside one cell there is one answer, and a position that keeps moving implies
a resolution the data does not have.

#### The ramp is what made this checkable

`write_ramp` stores `x + y`, and a pyramid level is the mean of its block, so
a level-L sample at `(lx, ly)` is worth exactly `2^L*(lx+ly) + (2^L - 1)`. A
value read back *names the sample it came from*. That turns every question
here from a comparison against another approximate answer into an equals, and
it is why `test_readout_names_the_sample_it_drew` needs no tolerance at all:
3840 pixels of an 80x48 window, every one exact.

It also settled a thing that had only ever been assumed. Mapping a pixel's
**center** back through `gty_view_to_raster` reproduces the renderer's choice
of sample for all 3840, with nothing near enough to a boundary to need an
excuse; mapping its **corner** is wrong for every pixel, by a half-pixel that
looks exactly like a one-sample shift when zoomed out. The first version of
the test mapped the corner and reported 3840 failures, which is how the
convention got established rather than guessed.

#### The negative result: the probe point made the test blind

The first version probed at `px + 0.5, py + 0.5`. It passed — and so did the
mutation that put the old behavior back, at nought failures out of nine
thousand.

At the center of a pixel the cursor's own position **is** the center of the
sample that pixel drew. The two definitions coincide exactly there, so a test
that only ever probes there cannot see which one the code uses, no matter how
many pixels it sweeps. Probing away from the center — spread through the
pixel by a rule with no relation to the sample grid, never landing on 0.5 —
catches it at 9292.

This is the same failure as the four found in a single day and recorded
above: a check that passes while measuring nothing, because the input was
chosen where the property holds for an unrelated reason. Coverage did not
help; 3840 pixels were swept either way.

`tools\mutations\readout.py` keeps it honest. Six mutations, all caught: the
old behavior, the corner instead of the center in each axis, the level
forgotten, and the value taken from the point rather than the pixel in each
axis.

#### What the profile does, and why it is allowed to differ

`gty_render_sample_line` answers for the *point*, not the pixel: it divides the
raster coordinate down to the level and takes the sample it lands in. So the
plot under a transect and the status line can differ, and at 3.77 units per
pixel they differ at 88 points of 129.

That is not a defect — it is what makes each right about its own question. The
profile reports the data along the line; the readout reports what was drawn
under the cursor. `test_profile_names_the_sample_at_the_point` pins both
exactly against the ramp and requires their difference to be a **whole number
of samples**, which is what "which sample got drawn" can produce and an
arithmetic error cannot.

### The readout and the picture, compared for the first time

Two implementations of one idea had never been put beside each other.
`probe_readout` takes the pyramid level, divides the raster coordinate down to
it and floors. `render_core` walks a row in runs of one tile, stepping in
level space from an origin computed a different way. Between them sits the
question a user actually asks: is the number in the status line the number
that was drawn in the cell under the cursor?

`test_readout_matches_the_picture` asks it, over four backends, eight zoom
steps and a grid of pixels, against `gty_render_values` — the renderer's own
answer in the raster's units, so it compares two numbers and not two colors.

They agree everywhere except **one screen column per zoom step, out of
eighty**, where they differ by exactly one sample at the level in use: +8 at
level 3, +4 at level 2, −1 at level 0. Constant all the way down the column,
and it goes both ways.

That was not a shift. It was the two arithmetics straddling a sample
boundary:

    renderer   cx/lscale + (x + 0.5 - w/2) * scale/lscale
    readout    (cx + (sx - w/2) * scale) / lscale

the same real number, not always the same `double`. Within an ulp of an
integer the two floors differ by one and the readout named the sample beside
the one that was drawn. Invisible in the picture — one sample — and a real
inconsistency in the readout, which is the part of the program whose whole job
is to be exact.

**Fixed by giving both one expression to share.** `gty_render_pixel_origin`
answers where screen pixel (0, 0) lands in a level's samples and how far one
pixel steps; the renderer walks its rows from it and the readout asks it for
the one pixel under the cursor. They now compute the number the same *way*
and not merely to the same value.

The readout also asks a better question than it did. It used to ask which
sample the *point* falls in; it now asks which sample the *pixel* took. What
somebody points at is a cell of the picture, and what they want to know is
what was drawn in it.

**62 of 5044 pixels, then 0.** The test demanded agreement to within one
sample while the disagreement existed, and bounded how often the tolerance was
needed — loosening a comparison without bounding its use is how a tolerance
becomes a blindfold. The reason for it is gone, so the tolerance is gone: the
comparison is exact now. A tolerance kept after its cause is fixed is worse
than one never added, because the next person reads it as a limit of the
method rather than as a bug somebody meant to come back to.

### A property asserted for years, never once measured

`test_stress.c` has always checked that zooming about a point leaves that
point where it was: a random view, a random factor, a random point, a
thousand times a run. It never failed, and it was never able to.

The check zooms and asks in the same breath, and clamps the scale only
afterward. The bug lived in the gap between those two: `gty_view_zoom_at`
multiplied the scale, computed the center from the multiplied scale, and left
the caller to clamp — so at either end of the zoom range the center belonged
to a scale the view did not keep, and the point under the cursor moved by the
difference. Once per wheel click, in the same direction, for as long as the
wheel turned. Nothing in the loop ever put a clamp between the zoom and the
question, which is the only arrangement in which the property is false.

Two things about it are worth keeping:

- **The property was right and the test was not.** No amount of re-reading
  the assertion would have found this; what was missing was a state the
  fixture never reached. The new check drives the scale to the floor and to
  the ceiling deliberately, and asserts the scale *is* being clamped as well
  as that the anchor holds — because a version that never clamps at all
  anchors perfectly and would otherwise pass.
- **The backend decided whether anybody could see it.** The error is a
  fraction of a screen pixel. On `iterm` a screen pixel is a tenth of a
  character cell, so it is invisible; on `ansi` a screen pixel *is* a
  character cell, so the ground under the cursor visibly walks. It was
  reported from `ansi`, and reproduced headlessly by asking `--print
  position` for the ground under one cell after each of six wheel clicks and
  watching the answer change.

What is still true after the fix: at the far zoom-out limit the point under
the cursor moves once and then holds. That is `gty_view_clamp`, not
`gty_view_clamp_scale` — holding the anchor there would need the view center
off the dataset, which panning deliberately forbids. Four mutations in
`tools\mutations\zoom.py` cover the floor, the ceiling, and both wrong
places to put the clamp.

### The .gdb scan window: five survivors, and none of them a gap

`scan_file` walks the file a megabyte at a time and reads 512 bytes past the
end of each window, so that a record straddling a boundary is found whole.
Which window may *claim* such a record is then the whole of the correctness:
each of the four scans compares against `proper`, the window's own bytes,
rather than `n`, everything it read. Get that wrong and every record in the
overlap is found twice.

Splitting the four scans out of one 178-line function gave those two lengths
names and made five mutations obvious. All five survive the suite, and the
first reading of that -- written here, wrongly, when they were found -- was
that the fixtures are too small: every `.gdb` built in `test_gdb.c` is
smaller than one scan window, so the loop runs once and the overlap never
exists. The conclusion drawn was that three megabyte fixtures would close it.

That was wrong, and the way it was found wrong is worth more than the
mutations. The project has one real `.gdb`: 635 MB of GeoDAWN, which is 605
scan windows, so every one of these guards runs 604 times on it. Applying
each mutation to *that* file and comparing the rendered PNG and `--print
info`, then instrumenting the guards to count how often they fire:

| guard | fires on 635 MB | output changes |
|---|---|---|
| page overlap | 11 times | no |
| channel overlap | never | no |
| line overlap | never — 0 of 280 candidates | no |
| line alignment filter | never — rejects 0 of 280 | no |
| registry residue filter | rejects 63 of 116 | no |

So three of the five are **no-ops on every input this project has**, in the
suite and out of it, and a no-op proves nothing in either direction — the
same lesson as `h = l->bh`, arrived at from the other end. A fixture would
have made them *detectable* without making them *defects*. The page guard
does fire, and a duplicate block writes the same value into the same cell:
waste, not error. The residue filter fires hard — 63 rejected — and nothing
observable changes, so the evidence says those 63 were unnecessary, not that
they were wrong.

Two things came out of asking the file instead of reasoning about it:

- **A comment was asserting a measurement that the evidence contradicts.**
  `keep_aligned_lines` said "across the corpus this rejects every false
  positive while keeping every real line". On the only corpus to hand it
  rejects nothing. The filter is kept — one line record invented out of
  ordinary text is a whole survey line that does not exist, and the format
  permits the shape — but it is kept on the argument, not on evidence, and
  the comment now says so.
- **All five are written down as expected survivors** in
  `tools\mutations\gdb.py`, with the numbers, so a later run does not
  report the same five false gaps for ever. What would change any of this is
  a second real `.gdb`.

### Assertions that cannot fail

Three of the gaps were not missing tests but assertions too loose to
distinguish anything:

- A four-byte `.gdb` was refused by `gty_raster_open`'s own "too short to be a
  raster" before it ever reached the GDB reader, so a check for `too short`
  passed whether or not the reader had a length check. The fixture is 104
  bytes now — past the dispatcher, short of the header.
- `strstr(err, "CellType")` matched both "an ERS header with no
  RasterInfo.CellType" and "CellType Foo is not one of", so deleting the
  first guard changed nothing. It looks for the whole phrase now.
- `CHECK(err[0] != 0)` — some error happened — cannot tell which error.

### One seam, five bugs, and a sanitizer used as a clock

`draw_frame` softens a moving view by rendering it into a half-size image, and
puts the fine view straight back. For the length of that render `a->img` and
`a->view` agree; from the moment it returns until the next full frame, they
differ by a factor of two.

Five defects came out of that seam in three days, and they are one sentence
repeated:

| what | what it did |
|---|---|
| the readout | indexed the image and bounds-checked the view, so it said `--` over pixels the picture had drawn |
| `:w` | rendered a whole view into a half-size image: **half the ground at full magnification**, written to a file that has no next frame |
| the swipe readout | compared a view coordinate against an image column, and named the wrong survey from a quarter of the way across the window |
| two tests | compared a coarse picture against a fine readout and reported it as a disagreement — 110 failures, twice |

**The sanitizer found them by being slow, not by finding memory errors.**
Nothing here was a memory fault. `-Asan` makes every frame slow enough to be
softened, so a path that fires once a week fires every time. That is worth
knowing as a technique: *if something looks right and fails intermittently,
run the suite under the sanitizer before theorizing about it.*

**And the count was a false clue.** 110 failures, then 110 again, then 33,
then clean. The repetition read as determinism and the variation as
interference — two sessions really were sharing the tree — and it was neither.
It is however many sample points a coarse frame happened to disagree on. Three
ticks were spent on that wrong answer, and what ended it was making `check.ps1`
print the failing test names, which it had never done.

**The last one was found by sweeping, not guessing.** After four found one at a
time, `grep` for every reader of `a->img` took a minute and turned up
`swipe_column` immediately. The rule is now stated once, on `draw_frame`, where
the swap happens.

### The harness lied again, and this time about the suite

`check.ps1` judged the test step with

    (LastLine $out) -match "0 failures"

which is a regex substring match against `274901 checks, N failures`. When N
ends in a zero — 10, 20, 100, **110** — the line contains the text `0
failures` and the step passes. A run with a hundred and ten failures was
reported as green, under a final line reading `ok -- all 16 checks passed`.

It is now matched against `checks, 0 failures`, which cannot be satisfied by
any other count. Checked the way the rule here says to check: the old
expression passes 110, 10 and 100; the new one fails all three and passes only
0.

Two harness bugs of the same shape now — the mutation runner's `FAIL (\S+):`
that could not match a group name with a space in it, and this. Both produced
a *good* verdict from bad input, which is the only kind of harness bug that
matters, because a harness that reports a false failure gets fixed within the
minute.

### A deletion sweep, and what it did not find

The phase's first two priorities are deleting what no supported configuration
exercises and deleting what earns nothing. Both were swept for deliberately
rather than opportunistically. The result is mostly negative, which is worth
writing down: it says the priorities are largely answered, and it stops the
next person repeating the search.

**What was found.** One genuinely dead function. `gty_proj_set_oblique` —
twenty-six lines, a declaration in `proj.h` with a paragraph explaining when
to reach for it, and no caller anywhere in the tree. The oblique Mercators
are built from a PROJ string and from WKT, which set the fields directly and
never go through it. Deleting it left `gty_proj_set`'s refusal of `OMERC` and
`SOMERC` pointing at a setter that no longer exists, so the reason was
rewritten to the real one: the call has nowhere to put an azimuth and a
rectified grid angle, and building one here would leave both at zero, which
computes and is not the projection the file names.

EPSG 26931, 3375 and 2056 — two Hotine variants and the Swiss — round-trip
through `gty_proj_from_epsg` and still pass, which is the evidence that
deleting the setter removed no capability.

And one surface reduction: `gty_help_render_keys` was exported and used only
inside `help.c`, tests included. Now `static`, on the rule `shade_text` was
made static under.

**What was looked for and is not there.** Each of these was measured, and
each answers a question this phase would otherwise keep asking:

| swept for | found |
|---|---|
| exported functions with no caller | 1, now 0 of 317 |
| struct fields never read (six main structs) | none |
| `#if 0`, non-Windows branches | none |
| `TODO`, `FIXME`, `XXX`, `HACK` | none |
| tools nothing references | none — the three that looked unreferenced are a module imported four times and two generators of checked-in fixtures |
| commands nothing exercises | none of 56 |

**Two candidates that were rejected, with the numbers.**

`--keys` is documented as "the same thing as `--cmd "normal KEYS"`", which by
the phase's rule about two mechanisms for one job makes it a deletion
candidate. Counted: **61 uses of `--keys` across the tree against 1 of the
long form.** It is the form everyone actually writes, and removing it would
lengthen sixty-one sites to shorten one file by a dozen lines. Kept, and the
rule read the other way round than it first appears.

`:bar`, `:border` and `:hist` are three consecutive blocks in `cmd_picture`
that differ only in a field name and a word — the shape rule 3 names as
wanting one shared form. Written as a table it comes to **20 lines against
21**, because `offsetof` and a loop cost what the repetition costs. Rejected:
"prefer a rewrite that removes lines to a patch that adds them" is not
satisfied by one line, and a table is cleverer than three explicit blocks,
which design rule 2 charges for at every reading.

**The half of dead code no compiler can see, and the check for it.** gcc
covers `static` functions — `defined but not used`, and the build is held at
zero warnings — so static dead code cannot survive a commit. A non-static one
can survive for ever: the linker keeps it because it is exported and nothing
objects. That is how `gty_proj_set_oblique` lived, and it was found by
reading, which does not scale.

`tools\deadcheck.py` is the check, and it is in `check.ps1` as the
twenty-fourth. Two things about it are deliberate. It refuses to give a
verdict when it parses fewer than 150 exported functions, because a broken
pattern and a tidy tree produce the same tidy output. And it strips comments
and ignores prose: `gty_proj_set_oblique` is named in `AGENTS.md`, and **the
first version of this check counted that mention as a caller and reported the
tree clean** — a name surviving only in a sentence about it is dead code with
an obituary, not a caller.

Shown to fail, as everything here must be: an exported
`gty_proj_deadcheck_probe` added to `proj.c` and declared in `proj.h` is
reported by name and exits 1. The first version also reported `gty_event_init`
and `gty_event_wait`, which are defined once and called once in the same file
— the test is that a name occurs in its own file exactly once, as its
definition, and never again.

### The file the mutation runner could not see

`src/main.c` is 658 lines and is the whole of what a script sees: which
option takes an argument, what a bad one costs, and the difference between
exit 2 — the command line named something that does not exist — and exit 1 —
the work did not come off. Both statuses are documented, and `geotty --help
agent` is written for programs that branch on them.

Five deliberate faults were written against it. All five came back **NOT
CAUGHT**, which reads as a finding about the tests. It was a finding about
the tool: `main.c` is compiled into `geotty.exe` alone. `tests.exe` links
`gty_core` and the test files, and `mutate.py` runs only `tests.exe` — so it
had not executed a single line of the file it was reporting on. A verdict
from nothing, in the direction that looks like news.

`mutate.py` now takes an optional `VERIFY` naming a second checker to run
beside the suite, and **refuses outright** for a source it knows the suite
cannot reach:

    src\main.c is compiled into geotty.exe, not into tests.exe, so the suite
    cannot see a fault in it and every mutation would be reported NOT CAUGHT.
    Set VERIFY = 'tools\exitcheck.ps1' in the mutation file.

Refusing rather than warning, on the same rule `mutcheck.py` already states
about a mutation whose `old` matches nothing: a tool that cannot measure the
thing it was pointed at must say so, not produce a number.

With `exitcheck.ps1` as the second verdict, two of the five were caught
immediately and three were real gaps in it. All three are now checked:

- **`geotty --help FILE` must not read the filename as a topic.** A topic
  contains no dot, and what that guard protects is the *answer*, not the
  status — `--help` prints and exits 0 whatever follows it, so no exit-status
  check can tell the two apart. Without it the name is looked up as a word
  and the index is replaced by "no help for data\small.gty", telling the
  person who typed it that their file does not exist. The check asserts the
  output. **The first version of it asserted the status and passed against
  both**, which is the same fault it was written to catch, one level up.
- **A session and a loose dataset on one command line.** A session names its
  own files; allowed, the session opens and everything beside it is dropped
  in silence.
- **One `--print` past the limit.** `>=` against `>` writes a slot past the
  end of the array. Measured on the mutant: seventeen `--print` options exit
  0 where they should exit 2, and eighteen is an access violation.

### A rebuild that did not happen, and four runs spent on it

Worth writing down because it wasted more time than any of the defects, and
because the shape is one this file already has a name for.

Testing the off-by-one by hand meant editing `main.c`, building, measuring,
then restoring the file from a copy taken beforehand. `Copy-Item` restored
the *content* and, with it, the backup's timestamp:

    src\main.c   14:25:23
    build\geotty.exe  14:26:30

Ninja compares those two numbers and correctly concludes there is nothing to
do. So `build.ps1` printed `ok -> build/`, `geotty.exe` stayed the mutant, and
every run afterward tested a binary that disagreed with the source in front
of me. `exitcheck.ps1` failed, passed, then failed three times running, and
the intermittency was the restore landing on either side of the build.

The tell was there and was read too late: **a check that fails, passes, and
then fails again with no edit in between is not a flaky check.** It is two
different binaries. `(Get-Item src\main.c).LastWriteTime = Get-Date` and a
rebuild settled it in one command.

The same family as the stale CMake cache in `build.ps1`: a build system
answering correctly about the wrong inputs. And the same rule as everywhere
else here — *before believing a disagreement, ask whether its size is the
size of the error you are hypothesizing.* A check that is flaky in a program
with no threads and no clock in that path is not flaky.

### The two backends that draw the pixels, and had no mutations

`gfx_sixel.c`, `gfx_iterm.c` and `gfx.c` are 573 lines between them and are
how every pixel this program draws reaches a screen: sixel is what the
automatic choice lands on under Windows Terminal, iterm under WezTerm. None
of the three had a single mutation. They had tests — a Sixel decoder written
in the suite against the format rather than against our encoder, which is
exactly the right shape — and nobody had ever broken the encoder to watch the
decoder notice.

Seventeen mutations later, three of the tests were wrong and none of the code
was.

**A group that named no group.** `test_sixel_roundtrip` never called
`gty_test_group`, so its fifty-odd checks were counted under whichever group
ran before it — `test_gfx_output`'s "graphics backends", which exercises the
ansi backend and nothing else. A Sixel encoder fault would have reported a
name that sends the reader to the wrong function.

**A palette-overflow case that never overflowed the palette.** The image was
`i*7`, `i*13`, `i*29` truncated to bytes. Every one of those has period 256
in `i`, so pixels `i` and `i+256` are the same color: 1,536 pixels, exactly
**256** distinct, against a `MAXCOL` of exactly 256. It fitted. The reduction
the case existed to exercise never ran once — and it would not have mattered
if it had, because the case decoded the result and never compared it with
anything. An encoder that quantized every pixel to one color passed.

Both halves are fixed. The image now puts the high byte of `i` in the green
channel, so all 1,536 pixels differ and the fallback has to happen; the
result is checked three ways, because a tolerance alone passes a flat frame
and a color count alone passes noise. The worst channel error went from
**1** (the reduction not running) to **25** (the reduction running), against
a bound of 32.

**A field the decoder skipped.** Sixel's raster attributes — `Pan;Pad;Ph;Pv`
— carry the width and height a terminal sizes the picture by. The decoder
walked past them to the first color, so emitting them as height-then-width
round-tripped perfectly: everything after that point is positional, and the
decoder had been told the size by its caller. That mutation survived the
whole suite. The decoder reads them now and checks them against what the
caller expects rather than believing them, which is the distinction that
makes it a check at all.

**And the wrapper nothing tested.** The PNG inside an iterm frame was checked
twice over — by a reference implementation in the suite and by zlib through
`pngcheck.py` — but never through `iterm_draw`: `gtybench --png` calls
`gty_png_encode_paletted` directly. So the framing, the base64, and the `size=`
field a terminal reads to know where the payload ends had no test at all.
`test_iterm_frame` takes the sequence apart against the protocol and decodes
the payload with a base64 decoder written against RFC 4648, then requires the
bytes to be the PNG of those same pixels.

One mutation there survived the first pass and is worth keeping: **dropping
the last base64 character changed nothing.** When the payload length is not a
multiple of three that character is `=` padding, and a decoder stops at
padding, so the bytes returned are identical. The sequence is still malformed
— base64 is defined in quanta of four — and the only thing that sees it is
the character count, which is now asserted against `gty_base64_len`.

**The bracket that cannot be tested and is asserted anyway.** `gfx.h` records
that an image emitted with the cursor hidden is *silently discarded*: the
identical bytes draw with it shown. So a frame missing its
`ESC[?25h` … `ESC[?25l` bracket is correct in every pixel and does not appear.
Nothing checked that either backend still emitted it. No test here has a
terminal to be discarded by, so what is asserted is the bracket and not the
drawing — and that is the reason it is worth asserting, because the failure
it guards can otherwise only be found by a person looking at a screen.

Seventeen mutations, all caught after the three test faults were fixed:
seven on the Sixel encoder, six on the iterm wrapper, four on the factory.

One of the seven had to be rewritten rather than kept. `bands = (h + 4) / 5`
fails, but by walking `s->idx` past its end, so the suite reported an access
violation instead of a wrong picture. `bands = h / 6` drops the last partial
band, which is the fault the mutation names. **A mutation should make the
suite say no for the reason it claims to be testing**; one that crashes has
proved the sanitizer works and nothing about the check.

### The suite writes 126 MB to stdout, and always has

Noticed while measuring something else, and recorded because the *reason* it
went unnoticed is the interesting half. `draw_frame` ends in `gty_term_flush`,
which writes to fd 1 — correctly, since the tests drive the real path
including the write — so every frame any test draws is emitted for real.

    build\tests.exe > out.txt        126,057,323 bytes
    (Get-Content out.txt).Count             302 lines

A frame is escape sequences and cursor positioning with no newlines in it, so
126 MB arrives as about three hundred lines and every line-oriented look at
the file — which is every look anyone had taken — reports a small tidy
output. `check.ps1` captures it and reads the last line, so nothing was ever
wrong. Run `build\tests.exe` in a real terminal, though, and it paints
garbage over the screen for as long as it takes to write 126 MB.

Not fixed here: suppressing the write would stop the tests exercising the
path they are there to exercise, and the honest fix is a flush the tests can
redirect, which is a change to `term.c` for a cosmetic problem. Written down
because the next person to run the suite directly will think something broke.

### Testing a command whose whole job is a judgment call

`:swapxy` reads a survey's two coordinate columns the other way round. It
exists because a delimited file with no header, whose coordinate columns both
fit inside ninety degrees, cannot be told apart by anything in it — so there
is no rule to test against, and the obvious assertions are all worthless:

- **"the picture changed"** — passed by any mutation that moves the points.
- **"the extent is transposed"** — passed by transposing the extent while
  leaving the arrays alone, which draws the survey in the wrong place inside
  a correctly-shaped frame.
- **"swapping twice is the identity"** — passed by a swap that does nothing
  at all.

What makes it testable is that the same survey exists both ways. The suite
already wrote the real numbers twice, with a header and without, for the
group that checks the guess is announced; the headed one is read correctly by
rules `:swapxy` has no part in. So the assertion is that **the headerless
file, swapped, agrees with the headed file** — same origin, same ground per
pixel, same width and height — on the geotransform every later coordinate
comes out of.

On the files that stands in for: `data/south_africa/africa.ast` opens at
origin -34.9960 32.7467, `africa.xyz` at 11.9083 -17.3333, and after
`:swapxy` the `.ast` prints the second to every digit either prints.

**And the pictures are the same file, byte for byte.** Rendered at 500x400:

    geotty --render headed.png  africa.xyz             2FB840B3...
    geotty --render swapped.png --cmd swapxy africa.ast    2FB840B3...
    geotty --render raw.png     africa.ast             13F21A06...

The first two SHA-256s are equal. That is a stronger statement than the
origin comparison and was worth taking: the geotransform agreeing leaves open
that the readings inside it are placed differently, and an identical PNG does
not. Looked at as well as hashed -- the swapped one is the South African
coastline with the Cape at the lower left, and the raw one is the same
outline lying on its side.

Four mutations, all caught, and the list is the argument for the shape of the
test: arrays swapped with the raster face left describing the old extent;
extent transposed with the points left alone; the swap not recorded; the
derived quantities not recomputed. Three of those four change the picture.

**One mutation survived and the gap was real.** `session.c` writes the line
only for a survey that is swapped; written for *every* survey it would swap
an unswapped one on the way back in — the session turning into exactly the
fault it exists to prevent. The round-trip test covered only the swapped
case, where the two are indistinguishable. It now runs both ways round, and
the mutation is caught. Recorded because the one-way version looked complete:
it wrote a session, reloaded it, and compared the geotransform to the digit,
and it could not see a bug that changes what every unswapped survey does.

**What is not established.** The byte-identical render above is a rendered
PNG, not a photograph of a terminal, so it says the framebuffer is right and
nothing about how a swapped survey draws through a mosaic backend -- though
there is no reason it would differ, the geometry being settled before the
encoder sees it. The command is one day old, which is the same standing as
everything else in the maturity list that has only its own tests behind it.
And the swap has been exercised on one survey: the africa pair is the only
file in reach with the ambiguity it is for.

### And a third time, about the build

`check.ps1` built with both toolchains and judged each step with

    $LASTEXITCODE -eq 0

so a build that succeeded was a build with nothing to say. gcc had 52 things
to say and MSVC 8, and the step printed `ok` over every one of them.

Counted 7 September 2026, from a clean build of each:

| | gcc | MSVC |
|---|---|---|
| missing initializer for `hidden` | 29 | — |
| misleading indentation | 10 | — |
| shadowed declaration | 8 | 7 |
| unused function | 1 | — |
| may be used uninitialized | 2 | — |
| comparison always true | 1 | — |
| unused variable | 1 | 1 |
| **total** | **52** | **8** |

Twenty-nine of the fifty-two were one deliberate choice repeated.
`gty_help_topic` ends in `hidden`, and `help.h` says of it that it is "omitted
from every ordinary topic, which C zero-fills, so adding one costs nothing
anywhere else" — so every ordinary topic omits it and every one warns. That is
the same shape as `-Wno-unused-parameter`, which this project already turns
off for the same reason, and it is now off beside it with the reason written
in `CMakeLists.txt`. **The cost of leaving it on was not the noise; it was
that nobody could read past the noise to the twenty-three that meant
something.**

Three of those twenty-three were defects rather than style:

- **`band_of` in `render/overlay.c` had no callers** — none in `src`, none in
  `tests`, none in `tools`. The reasoning its comment carried, about staying a
  `double` because an integer would overflow, is already carried better at the
  live site that inlines the same arithmetic. Deleted.
- **`app.c` tested an array member against NULL.** `a->ds[i].raster->name` is
  `char[128]`; the test could not fail. Harmless, and it reads as a guard.
- **An `else` in `help.c` did not cover the line indented under it.** This one
  was user-visible and is written up below.

Two more were false positives worth a line each. `ers.c` sets `cell`, `csize`
and `dtname` from one row of `CELLS` and reads them only after a guard on
`cell < 0`, which gcc cannot see and neither can a reader — they are set
together at the top now. And the ten misleading-indentation reports were all
`if (...) x; if (...) y;` on one line, correct as written and reading as
though the second were guarded; `overlay.c`'s three became two
`GTY_MIN`/`GTY_MAX` lines and `gdb.c`'s six now put `break;` on its own line,
which is what the two cases beside them already did.

`GTY_MIN` re-evaluates its arguments and the contour cell loop is hot, so that
one was measured rather than argued. 1600x1000, `--zoom 0.2 --contour 2` over
`relief.gty`, three runs of sixty frames each, against `HEAD`'s own
`overlay.c` rather than against a half-reverted edit:

    before   7.34  7.56  7.36 ms a frame
    after    7.36  7.37  7.34 ms a frame

The same, which is what four local doubles with no side effects should cost
whether they are read once or twice. Worth recording because the first
attempt to measure it was measuring nothing: `--contour 5` at the default
zoom returns -2 from `gty_draw_contours` before the loop is reached, and
gtybench still prints a time for the pass -- 3.16 ms of value sampling and no
contouring at all, under the word `refused` that is easy to read past.

**The check that keeps it true builds from clean, and that is the whole of
it.** An incremental build recompiles nothing and prints no warnings, so a
check reading the second run's output reports a clean build from no evidence
— the failure this file keeps finding. Measured rather than argued: with the
dead `band_of` put back,

    build.ps1 -Gcc -Clean      exit 0, 1 warning
    build.ps1 -Gcc             exit 0, 0 warnings

with the function still in the file both times. The first is what the step
runs; the second is what it would have reported if `-Clean` were left off.

Three harness bugs of this shape now — the mutation runner's `FAIL (\S+):`
that could not match a group name with a space in it, `check.ps1`'s `0
failures` that matched `110 failures`, and this. All three produced a *good*
verdict from input that did not support one.

### The else that put a line for programs into a panel for people

`geotty --help` ends by naming the topic written for programs. Its comment
says it is "said out here and not in the panel", and the documentation
standard says why: two audiences, and one text serving both serves neither.

It was said in both. The `else` had no braces:

    if (for_panel)
        gty_buf_printf(out, "\n  q or Escape closes this. ...");
    else
        gty_buf_printf(out, "\n  geotty --help all prints every topic ...");
        /* Said out here and not in the panel. ... */
        gty_buf_printf(out, "\n  geotty --help agent   a reference for programs "
                           "driving geotty, with examples\n");

so every `:h` index a person opened carried a sentence about running `--help`
from a shell.

Two things had to miss it and both are worth keeping. The test beside it
checks that the two forms differ — the panel has no `geotty [options]`, the
printed form no `Escape closes this` — and it never asked about this line, so
the assertion that would have failed is the one nobody wrote. And gcc had been
calling it `-Wmisleading-indentation` since the day it was written.

Both directions are asserted now, and the suite's count is unchanged at
491,881 rather than up by the two checks added — which is a subtraction worth
saying out loud. The group above them walks every line of both index forms and
requires each to fit 78 columns; the panel form lost exactly two lines, the
blank and the agent line. Plus two, minus two.

`tools\mutations\an_else_without_braces.py` is the code as it was. Run, not
read: baseline 0 failures, mutation caught with 1.

### The suite cannot be run twice in one directory at once

The 110 failures above were real and are not reproducible: twelve consecutive
runs of the same binary were clean, and the failing one happened inside a long
`check.ps1` while a second Claude session was working in the same tree.

Every suite writes its fixtures into the current directory under fixed names —
`gty_test_interaction.gty` and a dozen more. Two `tests.exe` processes in
one directory therefore overwrite each other's fixtures, and what that looks
like is a large number of failures once, in tests that have nothing to do with
each other, never again.

This is written down rather than fixed. Making the names unique per process is
about forty mechanical edits across nine files, and the only situation that
needs it is two people — or two agents — sharing a working tree, which is a
thing to stop doing rather than to build for. If it happens again and is not
explained by a second process, this note is wrong and the fixtures are the
place to look.

### The harness lied first

It read its verdict from `FAIL (\S+):`, which does not match a group whose
name has a space in it, so its first run reported ten uncaught mutations in a
suite that had already caught one of them. It reads the failure count out of
the summary line now. A tool that can produce a good verdict from nothing is
worth less than no tool, and this one produced a bad one from a regex.

And it lied a second time, in a quieter way: it restored the source and left
`build\` holding the last mutant. A mutated binary looks exactly like a
working one. The run after a sweep of `draw.c` spent twenty minutes on a bug
in `:line` reporting every line as "0 samples" long -- which was the last
mutation in the list, still linked, doing precisely what it was written to
do. `mutate.py` rebuilds from the restored source now and says so, and says
loudly if that rebuild is not clean.

The general rule both of these are instances of: a tool that produces a
verdict must not be able to leave a wrong answer where the right one goes.

Two more things learned the same way:

- **A no-op is not a mutation.** `h = l->bh` looked like "remove the
  clipping" and was the value the variable already held. `old` appearing
  exactly once is checked; a mutation that changes nothing is not, and has to
  be read.
- **Not every survivor is a gap.** Leaving the level out of the tile cache's
  hash costs collisions and nothing else, because `find_bucket` compares the
  whole key. And the `s != c->held` guard in `reserve_slot` is reachable only
  when every other slot is loading, which needs worker threads and more
  outstanding reads than slots — a race rather than a sequence. Both are
  written down as expected survivors in `tools\mutations\tilecache.py`, so a
  later run does not report the same two false gaps for ever.

Deleting a guard is also how dead code shows up: `reserve_slot` assigned
`SLOT_FREE` to the slot it had just taken, and changing that to `SLOT_READY`
altered no check, because every caller follows it with `begin_load` three
lines later. The assignment is gone.

Adding a stripped fixture also turned up a bug in the *test* writer: a
single-strip image keeps its whole block table inside the directory entry,
because one `LONG` fits in the four bytes an entry has for a value. Written
out of line instead, the block offset read back as the address of the block
offset and all 6000 samples were wrong. Eight-block tiled images had never
had to obey that rule.

## Sweeps that found nothing, and are worth saying so

Four checks run on 27 August 2026 against real data. None found a defect,
which is the reason they are here: an area nobody has looked at and an area
somebody looked at and found clean read the same way in silence.

**Every switch, against the rule it follows without stating it.** `:bar`,
`:border`, `:hist` and `:crs` say nothing when they succeed. `:grid`,
`:contour`, `:hillshade`, `:ternary`, `:swipe`, `:diff`, `:layers`, `:line`,
`:region`, `:spread` and `:syntax` all answer. The rule that separates them
is that a switch speaks when it has something to say that the picture does
not: `grid on, every 200` names a spacing the user did not type,
`hillshade` names the light and the exaggeration it measured, `ternary`
says which file got which color. The four silent ones add nothing a glance
would not give. It is not written in the manual and it holds in every case
tried, which is the most that can be said for it today.

**The three spreads on a signed field.** `data/examples/eagle/grids_ermapper/
eagle_residualmag.ers`, magnetic residual from -703 to 1072 nT, stretched
2-98 and drawn through `linear`, `equal` and `log`. All three differ from
each other, all three are legible, and each color bar is drawn through its
own transfer function — the equal-area bar is not the ramp, which is the
promise `gty_render_colorbar` makes in a comment and the one that is easiest
to break by accident. `log` on a field that crosses zero is a presentation
choice rather than an error and is left as one.

**The hillshade on the difference path.** `:diff on` composes two datasets
into one value field, so it is the one composite that is shaded. Shade edges
that are not on the sample lattice, over forty rows at 5.56 pixels to a
sample: zero. The lattice fix reaches it because `render_diff` resamples
through the current raster's view, which is the view `shade_lattice` asks
about.

**Contours at twelve pixels to a sample.** Drawn as interpolated curves that
cut across cells, not as steps around them. Worth recording because at four
pixels to a sample the same lines *look* stepped — a marching-squares segment
is at most four pixels long there — and reading that as a defect cost a
detour. The documented floor is three pixels per sample; three is where a
curve becomes possible, not where it becomes obvious.

### The projections, against arithmetic this program did not do

Run 27 August 2026, after `docs/CRS.md` made claims about what geotty
computes. A Snyder inverse written out in Python for the occasion, given the
parameters read from each file rather than from geotty, against what geotty
puts on its status line.

    file                          system                 apart      cell
    eagle_residualmag.ers         UTM 7N,  WGS84         112.7 m     80 m
    22103_mag_a1.gdb              UTM 11N, WGS84          50.7 m   32.6 m
    AZ_SE_ternary.tif             UTM 12N, WGS84          50.7 m     30 m
    cba.tif                       UTM 11N, NAD27         500.9 m    500 m
    Abitibi ... mag_res_mask.GRD  LCC 2SP, GRS80         797.5 m    800 m

Every one is inside one to two cells, which is what the readout promises:
`:h inspect` says the position given is the center of the cell whose value
is shown. The Eagle case reproduces `cs2cs` exactly -- 64.59103, -142.22154
-- which is the same figure `docs/CRS.md` checked independently.

The extent is the sharper test, because an extent is computed from the
geotransform and snapped to nothing. On the Abitibi grid the corners agree
to every digit geotty prints:

    geotty   47.32236N 83.29850W  ..  50.31524N 73.33008W
    here     47.32236  -83.29850  ..  50.31524  -73.33008

Its parameters are not in the `.gi` as text. They are binary doubles in the
OLE stream -- 6378137 and 0.081819191 at one offset, then 50, 70, 40, -96 --
so standard parallels 50 and 70, origin 40N, central meridian 96W, on GRS80.
Reading them out of the file is what makes this a check on geotty rather than a
check that geotty agrees with itself.

Two ellipsoids and two projection families, then: Clarke 1866 as well as
GRS80/WGS84, and the conic as well as the transverse cylinder. Nothing was
found wrong. What is *not* established: the oblique Mercators, Krovak, the
polar aspects, and every datum shift -- geotty recognizes far more systems than
this compared, and five files is not a survey of them.

### The mouse, swept and found sound

27 August 2026, SGR reports fed through the input parser -- the only way to
drive it here, since `tools\shot.ps1` moves the real cursor and raising the
window has failed on this machine. Every promise in `:h mouse` holds on
`eagle_residualmag.ers`:

- the readout follows the pointer, and `x` puts it back on the center --
  byte-identical status to a run with no mouse at all;
- the wheel zooms about the pointer and `=` about the center, which is the
  one difference the topic calls out. After a wheel at cell (20, 10) the
  ground under that cell moved by less than a pixel; after `=` the center
  held instead;
- a drag pans, is **one** undo step however many reports it spans, and `u`
  restores the frame byte-identically.

The suite already had the sharper half of this: `test_zoom_geometry` checks
the wheel's fixed point across five backends and seven cell positions, and
counts what it skipped at the margins so a precondition cannot quietly
exclude everything. Nothing was added, and that is the result.

The one trap worth writing down is a harness one. Comparing readout
*positions* across a drag says nothing, because the probe stays where the
drag released it: pre-drag 441520 7163440, post-undo 445920 7133760, and the
view had in fact returned. Press `x` first, or compare frames.

### A harness that produced a verdict from nothing

The switch sweep first reported `:crs nonsense` exiting 1 in silence, which
would have been a real defect: a refusal with no word. It was the harness.
The loop piped each run through `Select-Object -SkipLast 1` to drop the
`no overviews` note, and a run whose entire output *is* one line has that
line dropped instead — so a correct refusal read as silence.

The same shape as the `run()` function that wrote its PNGs nowhere, and the
same lesson in a different place: a filter written for the common output
length is a filter that lies about the uncommon one. Match what you mean to
drop, do not count lines.

It happened again in the projection check above and was caught by the
numbers being absurd. The first run asked `--cmd "crs latlon|goto X Y"`,
which sets the readout to degrees and *then* hands `goto` a pair of meters
to read as degrees; every position was clamped to the nearest edge and the
five files came out 500 m to 7 km from where the arithmetic said. The
projection was never in question. Order the commands the way a person would
type them, and check that a disagreement is the size of a real error before
believing it: 7 km is not a projection being slightly wrong, it is a
different question being answered.

## What is covered

`tests\test_core.c` — the mathematics and the file format.

- geotransform apply, invert and round trip, including rotated and singular
  transforms
- viewport round trips, fit, zoom-about-a-point, pan, pyramid level selection
- non-square screen pixels: that y alone is stretched, that round trip and
  zoom-about-a-point still hold, that fit is bound by the axis it should be,
  that a raster pixel comes out physically square for any aspect, that the
  pyramid level follows the finer axis, and that a nonsensical aspect is
  refused rather than propagated into every coordinate
- raster indexing, tile counts, level derivation with odd dimensions
- `.gty` write/read round trip with predictable values, checked sample by
  sample, including float64 and nodata
- 2x2 pyramid means, including groups partly filled with nodata
- tile cache hits, eviction and the level being part of the key
- colormap endpoints and monotonicity, base64 vectors, the VT input decoder
- PNG: seven image sizes encoded and decoded again by a decoder written
  against the format, checking the signature, every IHDR field, both the
  chunk CRCs and the zlib adler32, that the deflate blocks are well-formed
  stored blocks, and that the pixels come back byte for byte; that the size
  hint is exact rather than approximate; and that a truncated file is
  rejected rather than half-read
- the capability replies: a Kitty `OK`, a refusal and its reason, DA1, and
  that other private sequences and other APCs are still skipped rather than
  misread as keystrokes
- that text over the picture reads over any picture: ink over a light field
  leaves dark pixels and ink over a dark field leaves light ones, and that the
  plain un-haloed form still leaves nothing over white, which is what the
  haloed one exists to fix
- that no glyph in the font has a pixel with no orthogonal neighbor, the full
  stop excepted, because at the text scale a mosaic backend uses such a pixel
  is a lone island that reads as a fault in the picture
- that no ink pixel of the scale bar has a non-overlay pixel within one across
  or two up and down of it -- the reach of a character cell -- so an overlay
  cell never holds ink, plate and data at once

`tests\test_interaction.c` — the application, driven the way a user drives it.

`gty_app_open` builds everything except the terminal, so real keystrokes go
through the real parser into the real handlers:

- every keybinding, count prefixes, and that fast motions are exactly five
  times normal ones
- zoom is centered and `+`/`-` are exact inverses
- pan and zoom limits, so the view cannot be lost
- colormap cycling in both directions, contrast narrowing, widening, shifting
- marks remembering position *and* zoom
- the command line: typing, backspace, escape, and every command including
  its failure cases
- mouse wheel zoom about the pointer, drag panning, clicks on the status line
- a headless render at every zoom decade, checked to write every byte of the
  framebuffer
- progressive loading: a cold view rendered with workers, then drained and
  re-rendered, must equal the frame a synchronous cache produces exactly, and
  a warm view must need no reads at all
- the Kitty and half-block escape sequences, structurally, including the
  support query and that verbose mode really does unmute the transmit
- Sixel end to end: eight image sizes, including ones that do not divide into
  six-row bands, encoded and then decoded again by a decoder written against
  the format rather than against our encoder, every channel compared within
  the one step of 100 levels the format can represent; plus an image with more
  distinct colors than the palette holds, which must fall back to a coarser
  grid rather than fail or truncate
- that a cell's two colors are the best two: over three colormaps, two
  mosaic backends and seven zooms, every split checked against an exhaustive
  search of the cell's own colors, and that neither emitted color is one the
  cell does not hold
- that an overlay survives the split: over two fixtures, two colormaps, two
  mosaic backends and seven zooms, how far each overlay tone is drawn from
  itself.  Zero for the ink and the halo; bounded, with the reason, for the
  line that says where a survey stops
- that switching backend sizes the new one, and that the half-block backend
  keeps its own 1x2 cell rather than being given the font's
- the name suggester behind "did you mean viridis?": a dropped letter, a
  doubled one, a swapped pair, a wrong one and the wrong case all resolve;
  a word that is simply something else (`rainbow`, `jet`) resolves to nothing,
  which is the half worth testing -- a confident wrong suggestion is worse
  than none. Also that the backend list the error messages print is the
  factory's own: every name in it constructs, and nothing else does
- truncation, in both readers and at many lengths: a cut file has a complete
  header and a complete directory, because those live at the front, so it
  opens and then reads NaN for the missing bytes -- which the renderer draws
  as nodata. Both readers now compute where the data must end and refuse a
  file shorter than that, saying how much never arrived; one byte short is
  checked as the boundary, and a file with trailing bytes still opens. A
  raster whose reads simply fail covers what is left: the cache must fill
  every sample of the tile with nodata rather than leave the tail holding
  whatever the pool held, and must count the substitution -- the count is what
  lets the status line say so, and writing that test found a third call site
  that was not counting
- a compressed TIFF block whose stream stops early: this used to be zero
  filled, on the reasoning that the last strip of a stripped image is short.
  It is not -- `block_bytes` already clips the last strip, so a conformant
  encoder decodes to exactly the size asked for. Zero is the worst possible
  filler, since nought is a plausible reading and a damaged block would show
  as a flat plateau of real data. It is now a failed read, which becomes
  nodata, gets counted and gets logged with the block number and the
  shortfall. Checked before changing it: none of the eleven GDAL encodings,
  overviews included, decodes short. Checked after: a deflate stream with two
  thousand bytes flipped renders as a clean nodata rectangle rather than as
  data
- the sextant grid: all 62 patterns two colors can express, each checked
  against a codepoint derived by counting the four patterns Unicode skipped
  rather than by repeating the encoder's own loop; that a cell of one color
  emits no foreground at all; that two colors in a cell survive exactly; and
  that a grid whose size is not a multiple of the cell reads nothing out of
  bounds
- a zoom that cannot be given. The scale is clamped at both ends -- not finer
  than a fixed floor, and not more than eight times out from the fit, because
  a dataset drawn as a speck is not a view of anything -- and both were
  silent, so `--zoom 100000` quietly became 71.2. An explicit scale that is
  not honored now says both numbers. Asking again for the number it used is
  in range and silent, which is what makes the message mean 'not what you
  asked for' rather than 'you are at a limit'; the stepping keys reach the
  same limits and stay quiet, because a key that stops moving is its own
  answer
- going where the file is not: a `goto` outside the raster is clamped to the
  nearest edge, which is right, and used to be silent, which is not -- `--goto
  60N,10E` on an Australian survey landed in a corner and said nothing, so a
  script that went on to ask for a value got one from somewhere else entirely.
  Checked in all four directions, that the view still goes as far as it can
  rather than refusing, and that a position on the boundary the raster does
  contain does not trigger it
- a command too long to hold, which is refused rather than cut. `--keys`
  arrives as one `normal ...` line, so a long key sequence is a long command,
  and cutting one is invisible and changes what it does: six hundred
  keystrokes ending in `gg` ran the six hundred and lost the `gg`, leaving
  the view at the edge of the raster with nothing said. Half a command is not
  a smaller command. Checked at both ends -- a sequence that fits runs to its
  last key, and one that does not is refused with both numbers and leaves the
  view exactly where it was
- that nothing is said about writes that were fine. A frame that does not
  fully reach the terminal is now counted and reported -- an image protocol
  discards a truncated payload whole, so the symptom is a picture missing or
  torn with nothing on screen to say the bytes are the reason. Only half of
  that is testable here: with nothing dropped, nothing may be said, because a
  diagnostic that cries wolf on every run is worse than one that is missing.
  This machine has never dropped a byte -- `passthru` pushes payloads to
  1600x960 without one and a frame is about seven megabytes -- so the other
  half belongs to the tools that push until something breaks
- that the status line is not a stale copy of what the viewer is doing. It
  reads the current dataset's slot rather than the live working set, because
  while swiping it answers for the side the cursor is on -- and the keys that
  change a colormap or a contrast change the working set. The two had parted:
  `c` drew the new colormap and the readout went on naming the old one, which
  is invisible in a screenshot of a picture that looks right. Checked through
  both the key path and the command path, for the colormap, the invert marker
  and both ends of the contrast window. A transient message wins over the
  readout until the next keystroke, so the test clears it first, which is what
  the next redraw does
- that panning cannot lose the data. Eight presses of `l` at the fitted zoom
  used to leave a black window, a readout saying `--` and a selection
  reporting 'nothing inside'; the clamp allowed half a screen of overshoot in
  each direction, which is enough to push the raster out of sight. The center
  is now bound to the raster -- to the first and last samples, not the
  corners, so the readout at the limit reports a value rather than `--`. The
  pan test measures distances and had to zoom in first: a step is a tenth of
  the window, and at the fitted zoom the window holds the whole raster, so
  three steps reach the edge and the clamp rather than the binding decides
- `:cell WxH`, the escape hatch for a terminal that reports its cell size
  wrongly -- which Windows Terminal does, answering every geometry query out
  of a nominal 10x20 whatever its font is doing. A wrong cell is not cosmetic:
  the pixel aspect the view corrects for is the ratio of the real cell to the
  backend's subcell grid, so the raster comes out stretched and a distance
  read off it is wrong. Three shapes give three exact aspects, nonsense is
  refused without changing anything, and the framing has to follow. That last
  one only tests something in one direction: told the cell is *squarer*, a
  pixel covers less ground and the scale has to grow or the view stops
  reaching the bottom of what it was framing. Told it is taller, a view that
  covers too much still covers enough, and the check passes either way --
  which is how the first version of it passed with the scale deliberately
  left behind
- that nothing documented is unimplemented. The dispatcher resolves a verb
  through the command table before doing anything, so a handler with no table
  row is unreachable and an undocumented command cannot exist; the other
  direction can, and the bottom of the dispatch chain has a line that says
  'documented but not implemented' for it. Nothing was pulling on that line.
  Every command is now run, and so is its shortest allowed abbreviation, on a
  fresh app each time because several are not reversible. Checked by adding a
  table row with no handler and watching it fail by name
- and so do the information and diagnostics panels, which is a different
  problem: the manual is written here and can simply be kept short, while
  those two carry a file name, a CRS, and the values of COLORTERM, TERM and
  TERM_PROGRAM, whose length is somebody else's decision. Each is clipped
  with the same '>' the status line uses. Checked with an absurd environment
  rather than the ordinary one, because these lines are only too long when
  somebody else's value is -- and checked that the long values still reach
  the screen, or the width check would be passing on an empty panel
- that every line of the manual fits an eighty-column terminal. Autowrap is
  off inside the alternate screen -- it has to be, or a status line longer
  than the window scrolls the screen once a frame -- so a help line that does
  not fit is not wrapped but cut. The command table is where that bites, being
  a fixed three-column layout: eight of its summaries were too long, one by
  twenty-three characters, which took 'generic, radiometric, magnetic,
  gravity' down to 'generic, radiometric, magn'. The check also requires the
  widest line to be over sixty columns, or it would pass whatever anybody
  wrote next
- that nothing on the command line is undocumented. The parser used to keep
  its own list of options while the manual described them from memory, and
  `--colors` and `--mode` had been accepted by one and missing from the other
  while the index promised 'every option'. There is one table now, in
  `help.c`, and the parser reads it; the test checks every entry appears in
  the options topic, and `exitcheck.ps1` checks the other direction from
  outside -- every option the topic names is one the parser accepts, which is
  what catches a typo in prose that looks like documentation
- that nothing typeable is undocumented, asked of the program rather than read
  out of it. The commands topic is already checked against the command table,
  but the key table is a hand-written list while the keys themselves live in a
  switch, so a key added to one and forgotten in the other works and is
  mentioned nowhere. Every printable character is pressed at a fresh app and a
  fingerprint of the observable state -- view, contrast, colormap, panel,
  selection, pending operator, command line, message count -- is compared
  before and after; a character that moved anything must appear somewhere in
  the key table. Digits are skipped, being counts and documented once as
  '5j  12l'. The sweep is required to find more than twenty keys, or it would
  be asserting nothing, and it was checked by deleting one row from the table
  and watching it fail on that key by name
- windows nobody would choose: 1x1, 2x1, 1x25, 80x1, 200x1 and six more.
  People drag windows small, tile them into a corner and split a terminal four
  ways, and every one of those arrives as a cols/rows pair the layout has
  never seen -- a viewport of rows - 1, a fit that divides by the height,
  overlays that want a corner. Each size opens, prints its status, its value
  and its statistics, takes a box and a line selection, draws a frame with the
  histogram on, and is then panned and zoomed in every direction; nothing may
  say 'nan' and the view must stay inside the raster. Run under ASan this is
  also what says nothing steps outside a one-pixel framebuffer. All of it
  already worked
- clipping a line to the width of a window: the obvious `"%.*s"` counts bytes
  where columns are meant, so a file name with an accented character in it
  both under-fills the line and can be cut in half, putting an incomplete
  UTF-8 sequence on the wire. Checked at every width from 0 to 11 against
  two-, three- and four-byte characters and a mixture: the output must be
  valid UTF-8 every time, and a line that was cut must say so in its last
  column. The first version of that check asserted the last byte is never a
  continuation byte, which is wrong -- a string ending in an accented
  character legitimately ends in one
- values a survey should not have. An infinity is not a measurement -- it
  arrives from a division somewhere upstream -- and one of them crashed the
  renderer. The range became [-inf, inf], every sample normalized to NaN, and
  the clamp that turns a normalized value into a colormap index was written as
  two comparisons: NaN answers false to both, so it passed through, and
  (int)NaN is INT_MIN. ASan called it an access violation with rbx = 80000000.
  Both halves are fixed and both are tested: the range scan skips what is not
  finite, and the clamp is written so NaN lands at zero. Also checked that the
  largest floats there are, which are ordinary numbers, are not mistaken for
  infinities -- and that the test file has one pyramid level, because an
  overview averages 2x2 blocks and launders an infinity into a NaN beside a
  finite number, which hid the bug until the fix was removed and the test
  still passed
- that two numbers under a color bar are two numbers. The bar is a quarter
  of the frame and the labels are whatever the data needs, so at 400 pixels a
  range of 1.247e-05 to 85.82 came out as '1.247e-086.82' -- one wrong number
  rather than two right ones. Tested at the decision the renderer makes rather
  than in the picture, and the first attempt at the picture is why: two
  overlapping labels still leave gaps, inside a zero and between strokes, so
  scanning the row for a blank run found eighteen columns in the broken case
  and forty-four in the fixed one, which is a threshold tuned to two
  particular numbers rather than a property. A pixel cannot say which label it
  belongs to. Every width from 1 to 260 at every text scale is now checked
  instead: either the renderer says draw neither, or both fit with a gap
- a geotransform that cannot be inverted. With no scale in it every sample
  maps to one point, so the readout printed the same plausible-looking pair of
  numbers wherever the cursor went and a distance measured off the picture was
  zero. The samples and the picture are fine -- only the georeferencing is not
  -- so the file opens, draws, and says once that positions will not mean
  anything. `goto` refuses rather than moving, and now reports the refusal:
  it used to say 'not invertible' on the status line and exit 0, so a script
  was told the move had happened and read a value from wherever the view
  already was
- a contrast window always has width, by every route to one: opening a file
  whose samples are all the same number, stretching to the screen, stretching
  to the full extent, stretching to a selection. Zero width is the division by
  zero that produced the NaN above
- a survey with nothing in it, every sample nodata: the readout says the word
  rather than a number, stretching the contrast to the screen says nothing is
  visible, a box says nothing is inside and a line says nothing is along it,
  and none of the four contains 'nan' or 'inf'. Those three sentences existed
  in the source and no test reached any of them, which is how a message meant
  for a person ends up reading 'min inf mean nan max -inf'. The frame is also
  drawn twice and compared byte for byte -- not for uniformity, since the
  color bar and the scale bar are part of it, but for determinism, which is
  what fails when a value that was never computed is drawn anyway
- run suppression below twenty-four bits: two colors a shade apart share one
  xterm palette entry, so at 256 colors at most one foreground escape and one
  background escape may be written for a cell holding both -- and two colors
  far enough apart must still write both, or thrift has become corruption. The
  test asserts the shared entry rather than assuming it, so a change to the
  palette fails there instead of misleading here
- the quadrant grid, the same way, and the same reason for the independence:
  its 16 patterns come from a table rather than a run, so the expected
  codepoint is recovered by parsing the *names* Unicode publishes -- "UPPER
  LEFT AND LOWER RIGHT" and the rest spell out the mask -- instead of
  restating the table. A test that re-ran the encoder's own table would agree
  with it however the two halves were transposed

`tests\test_stress.c` — randomized and adversarial, fixed seed so failures
reproduce.

- 33 raster geometries, fixed and random: 1x1, single row, single column,
  exactly one tile, one sample past a tile edge, non-square tiles, odd
  dimensions all the way down the pyramid. Every sample of every level is
  compared against an independently computed reference, including the padding
  inside edge tiles.
- 20 000 random cache lookups against a cache too small to hold the working
  set, each compared with a direct read, then a sweep proving the hash table
  strands nothing after thousands of evictions
- 4 000 randomized cache operations against three worker threads, mixing
  blocking reads, non-blocking probes and prefetches, every result compared
  with a direct read; then teardown with reads still queued, which must not
  hang
- 20 000 random byte strings through the input decoder, plus a check that
  feeding a script one byte at a time produces exactly the same events as
  feeding it in one block
- 20 000 random viewports checked for round-trip and zoom-invariance, plus
  NaN, zero and degenerate inputs
- 400 random renders with a cache of 8 tiles, each rendered twice over
  different fills to prove every byte is written
- damaged files: empty, wrong magic, wrong version, zeroed header, truncated
  level table, corrupted level dimensions, and a file whose data has been cut
  off — which must open and then report read failures rather than return
  stale memory
- index arithmetic for a 10^12-sample raster, which will not fit on any disk
  here but must not overflow

Around 244 000 assertions in total. The whole suite also runs clean under the
MSVC address sanitizer, which is what makes the fuzz tests worth having, and
matters most for the threaded cache.

`tools\check.ps1 -Asan` builds it and runs the suite under it. That used to
say here that it could not be done from the gate, because the sanitizer
runtime has to be on `PATH` and that is "a property of the machine rather than
of the project". Wrong on the facts: `clang_rt.asan_dynamic-x86_64.dll` ships
beside the compiler, and the project already locates the compiler for itself
with `vswhere`. So the gate locates the runtime the same way. It is opt-in
because it takes a few minutes, not because it is unavailable.

Without the runtime a sanitized binary dies with `0xC0000135` and no message
at all, which reads as the suite having crashed -- worth knowing, because that
is what the first attempt looked like.

Controlled by reading one byte past a stack array, which is the fault the
sanitizer exists for and the one an ordinary build cannot see:

    ==35856==ERROR: AddressSanitizer: stack-buffer-overflow on address ...
    SUMMARY: AddressSanitizer: stack-buffer-overflow ...

The step prints those two lines rather than the last line of the run, because
the sanitizer aborts and the last line is `==35856==ABORTING`, which says
nothing about what happened.

### Windows that are too small to draw in

Every overlay has a size below which it refuses: the color scale, the
distribution, the profile, the manual. A window can be smaller than all of
them at once, and the suite drives the whole application at 80x24, 40x12,
20x6, 10x4, 4x2 and 1x1 with every overlay on, a selection up, and each panel
opened. What must happen is that the program keeps working and draws less --
not that it draws outside the frame or divides by a dimension that turned out
to be zero. Run under the address sanitizer, which is what makes it a check
on the arithmetic rather than on whether it happened to crash.

### Windows too narrow for the words

A separate problem from the one above, and a worse one, because it fails
without looking like a failure.

Both the status line and the metadata panel used to be cut to the width of the
window, and what the cut landed in was almost always a number. Measured on the
4096x4096 survey at the widths a split terminal actually has:

| columns | what the status line showed |
|---|---|
| 102 | `... L3 1:8.9  602400.00 6897600.00 = 37.6786  [0.2384,87.47] viridis  0.0ms` |
| 80 | `... 602400.00 6897600.00 = 37.6786  [0.238>` |
| 70 | `... 602400.00 6897600.00 = 37.67>` |
| 60 | `... 602400.00 6897600.>` |

`37.67` is not the value and `6897600.` is not the position, and both read
exactly like a value and a position that are. The `>` was there, sixty columns
away from where the eye reads.

Neither surface clips now. The status line is built from ranked fields and
sheds whole ones -- frame time, color range, size and type, name -- until it
fits, and says `>` when it has. The metadata panel folds its long lines
instead, indenting the continuation. Photographed at sixty columns in WezTerm:

    survey.gty  L2 1:6.8  673634.78 6897600.00 = 48.7439  >

and at sixty-two, the extent running onto a second line with every digit
intact:

    extent 500000.0000 .. 704800.0000, 6795200.0000 ..
        7000000.0000

Both are checked at every width, not at one: the status line from 140 columns
down to 20, the panel at 100, 80, 70, 60, 50, 40 and 30. The invariant is not
"it fits" -- it is that the readout is whole or absent, never partial, and
that every word of the panel carrying a digit survives folding. Both checks
were run against the old behavior first: the status line fails at 106 columns
and in four other places, the panel at twelve widths.

The one case neither can fix is a window narrower than the readout itself. The
line is then the readout alone and the clip returns, which is the right answer
because at that width the `>` is next to the number rather than far from it.

## Checking the TIFF reader against something we did not write

The suite builds its own TIFFs byte by byte, which is right for coverage and
wrong for one thing: it cannot tell us whether we agree with the rest of the
world. GDAL's command-line tools do that, and they are a companion rather than
a dependency, so this is a manual check rather than part of the suite:

    gdal_translate -of GTiff -ot Float32 -a_srs EPSG:32755 -a_nodata -9999         -co TILED=YES -co BLOCKXSIZE=128 -co COMPRESS=NONE grid.asc tiled.tif
    gdaladdo -r average tiled.tif 2 4 8

Then read every sample back and compare it with the values the source was
generated from. What that turned up, and what to look for again: the geometry
agreed exactly for tiled and stripped files, int16 through float64, classic
TIFF and BigTIFF; and each overview level matched the average of the block
beneath it to the last bit, which is the check that catches a pyramid indexed
one level out.

That was a check somebody had to sit and do. It is now a script:

    .\tools\gdalcheck.ps1
    .\tools\gdalcheck.ps1 -Keep     leave the files behind to look at

It writes an ESRI ASCII grid -- the one raster format a script can produce
with no library at all, which keeps our own code out of the chain from values
to file -- then has GDAL store it eleven ways: stripped, tiled, Deflate, LZW,
both predictors, BigTIFF, float32, float64, and 512-pixel blocks. Every one
holds the same values, so **`geotty --render` must produce byte-identical
PNGs**, and the SHA-256 of each says whether it did. A decoder that is wrong
for one variant produces a different file and the table names it.

    stripped           E975E95880C0
    tiled              E975E95880C0
    deflate            E975E95880C0
    ...
    ok -- 11 ways of storing one raster, one picture

Fixing the size and the color range with `--cmd "range 0 100"` is what makes
the comparison meaningful: with an automatic stretch, two files could differ
in the data and agree in the picture.

The last line matters as much as the rest. A test that cannot fail proves
nothing, so the script also stores the grid with every value halved and
requires *that* to come out as a different picture. If the control ever
matches, the harness is comparing something other than the pixels and its
agreement above meant nothing.

It skips rather than fails when GDAL is not on PATH: GDAL is a companion
program here, never a dependency.

### Running the manual

A command line in a manual is the first thing anybody copies, and one that no
longer works is worse than no example at all -- it costs the reader the time
to work out whether they mistyped it. So the examples are run:

    python tools\examplecheck.py
    python tools\examplecheck.py --geotty build-gcc\geotty.exe
    ok -- all 36 examples in the manual and README run (8 skipped)

They come from the two places a reader arrives at: `geotty --help all`, which is
the same text the panels show, and README.md, which is the front door. Both
are read as output rather than as a list kept beside them, and an example that
appears in both is run once.
Three kinds are treated differently and each is worth stating. Notation is
skipped: `...` means "and the rest", `<CR>` is a keystroke, `[options]` is the
shape of a command line. A deliberate failure -- the manual uses two of them
to show what a refusal looks like -- has to fail. And an example with no
`--print` or `--render` is asking for a session, so it is run anyway and
required to get as far as complaining that there is no terminal, which is what
says every option in it parsed and every file in it opened.

### Checking the exit statuses

A program driving this one has the exit status and nothing else to go on, so
the three codes are a contract, and `geotty --help options` now states it.
Nothing held it there: `main.c` is not linked into the test binary, so the
codes are only observable by running the thing.

    tools\exitcheck.ps1
    tools\exitcheck.ps1 -Geotty build-gcc\geotty.exe
    ok -- 41 checks: every exit status and every documented option

| | |
|---|---|
| 0 | it did what was asked |
| 2 | the command line was wrong -- unknown option, unknown value, no dataset |
| 1 | the line was fine and the work failed -- no such file, unwritable picture, refused `--cmd` |

The case worth knowing is the last of the zeros: `--keys` is typing, and
typing something wrong is not a failed run. The complaint goes where a
complaint goes on screen and `--print messages` fetches it, while a `--cmd`
that is refused stops the run and exits 1.

### Checking the PNG against zlib

Our own suite parses what `gty_png_encode` produces and checks both checksums
against a reference implementation written beside it. That proves the encoder
agrees with our understanding of PNG. `tools/pngcheck.py` closes the other
half:

    build\geotty.exe --render out.png --size 400x300 data\survey.gty
    python tools\pngcheck.py out.png
    ok  400x300  truecolor  250 colors drawn  filters [1] -- every chunk
    inflated the stream, which means it accepted the Adler-32

zlib recomputes every chunk CRC, and inflating the stream is what checks the
Adler-32 -- a check we cannot write ourselves without writing zlib. It covers
`--render`, which goes through **our own deflate**, so it is also the standing
version of the manual zlib check described below.

### Checking the compressor against zlib

Our deflate is tested by round trip through our own inflate, which proves the
two agree and not that either is right -- two halves written together can
share a misunderstanding and be perfectly consistent about it. What settles it
is asking zlib:

    defbench raw.bin out.z          # compresses with gty_deflate_zlib
    python -c "import zlib; ..."    # decompresses, compares with raw.bin

Last run: 4 MB of frame-shaped data compressed to 36,666 bytes at 436 MB/s,
and zlib returned the original exactly. zlib at level 6 makes it 14,377
bytes -- ours is 2.55x larger, which is what fixed Huffman codes cost and is
the trade this compressor exists to make. An exported 1200x800 view is 258 KB
against 2.9 MB uncompressed.

The other direction is covered by the inflate fixtures, which are streams zlib
compressed. Both directions together are what make the pair trustworthy.

### What compression costs

Two files of the same 6000x6000 float raster, both with overviews, fitted to
1200x800 and panned twenty frames:

**These three figures are optimistic and the last of them is unreliable.**
`gtybench --pan` used to walk five percent of the width east every frame with
nothing to stop it, so at the *fit* zoom -- where a 6000-square raster
occupies about 800 of 1200 pixels -- it left the dataset around frame
seventeen and the last frames of the run drew an empty screen. The two
cold-frame numbers come from frame zero and are unaffected; the steady-state
pan is a mean over frames that were not all pictures. Worth re-measuring when
those two files exist again. `--pan` turns back at the edges now, and gtybench
says so when a run ends on a blank frame.

    uncompressed          3.8 ms to first pixels,   9.2 ms fully resolved
    deflate + predictor   6.5 ms to first pixels,  40.2 ms fully resolved
    steady-state pan      5.3 ms mean either way

The decompression is the difference, and it is worth knowing how ours compares
with the library we did not link. On 16 MB of raster-shaped float data --
which compresses about 1.14 to 1 and is therefore almost all literals:

    zlib   262 MB/s
    ours   195 MB/s      (106 MB/s before the nine-bit lookup table)

On highly compressible data, where long matches dominate and the Huffman
decoder matters less, ours reaches 790 MB/s against zlib's 1309. Three
quarters of zlib's speed for a decoder that fits on three screens is the trade
this project is happy with; the next lever, if one is ever needed, is a wider
table and a dedicated literal loop.

### What overviews are worth

Measured with `gtybench` on the same 6000x6000 float raster written twice, once
with `gdaladdo -r average 2 4 8 16 32` and once without, fitted to a 1200x800
view:

    build
vbench.exe --frames 3 --workers 2 big_ovr.tif
    build
vbench.exe --frames 3 --workers 2 big_noovr.tif

    with overviews     3.8 ms to first pixels,  50 tiles,  12.5 MB resident
    without          149.3 ms to first pixels, 576 tiles, 144.0 MB resident

576 tiles is the whole raster. The renderer has to touch every tile of the
base level to draw a zoomed-out view when there is nothing coarser to sample,
so the cost scales with the file rather than with the window -- which is why
the viewer says so at startup rather than letting it look like a mystery.

## Damaged TIFF, ERS and GRD files, at last

On 7 September `.gty`, `.shp` and `.csv` were fed 240 damaged files and the
other four readers were not, "because nothing in the tree writes one to
corrupt and `gdal_translate` is not on this machine's PATH". It is now, so
on 15 November they were.

`tools\fuzz.py` is the tool, and `python tools\fuzz.py` makes the run below
again: the damage is seeded, so a finding can be reproduced. It is not in
`check.ps1`, because it needs GDAL to make its seeds and GDAL is a companion
this project does not require. It refuses to give a verdict without
`gdal_translate`, and it says "not a verdict" for any reader whose mutants all
went the same way, rather than printing "0 bad" over a reader it never
reached.

**Seeds.** Thirteen GeoTIFFs made by `gdal_translate` from one 200x200
window of `terrain_tile_z9.tif`: stripped, tiled at 64, Deflate with and
without the horizontal predictor, LZW likewise, PackBits, BigTIFF, Float32
with the floating-point predictor, Int16, Float64, big-endian, and one with
two levels of overviews from `gdaladdo`. Two ERS pairs, 16-bit and Float32.
Two Geosoft grids as delivered, 695 KB and 3.3 MB. All seventeen open.

**Damage.** Nine kinds, chosen at random: truncation anywhere; truncation
inside the first two kilobytes; one to five bit flips in the first kilobyte;
up to twelve random bytes anywhere; a 2-, 4- or 8-byte field in the first two
kilobytes set to 0, 1, 0xff, 0xffff, 0x7fffffff, 0x80000000, 0xffffffff,
or the file's own length give or take one (twice as likely as the others,
because that is where the counts, offsets and dimensions are); the same
anywhere in the file; a run of up to 4 KB zeroed; and a run of up to 2 KB
duplicated in place. For an ERS pair one half is damaged and the other left
whole, half the time each, so the reader gets past whichever is sound.

**Asked.** Three questions of every mutant: `--print info`; `--zoom 1 --print
value --print status`, which reads a tile; and `--render` at 200x150, which
reads all of them. A reader may refuse, which is exit 1, or open, which is 0.
It may not crash, hang for thirty seconds, or exit with anything else.

| reader | runs | opened | refused | distinct refusals |
|---|---|---|---|---|
| TIFF / GeoTIFF | 9,750 | 7,167 | 2,583 | 111 |
| ERS | 1,500 | 1,059 | 441 | 15 |
| Geosoft GRD | 1,500 | 993 | 507 | 97 |

12,750 runs. No crash, no hang, no other exit status, and nothing took five
seconds. The last column is the one that says the runs reached anything: a
fuzzer whose every mutant is refused by the same sentence has tested one
`if`. The commonest TIFF refusal accounts for 285 of 2,583.

That it reached anything was checked before the number was believed, because
"0 bad" from a new instrument is the result this project has learned to
distrust. The first run printed only the count. The second printed the
histogram above, and it is the reason the Geosoft database is not in the
table -- see below.

### What it found: a file could drive the terminal

Not a crash. One ERS refusal came back with bytes of the damaged header in it:
`CellType Signed16B<garbage> is not one of: ...`. A reader that quotes what it
refuses is doing the right thing, and the quote is the file's bytes.

So a header was written on purpose with `CellType = Sig`, `ESC [ 2 J`, `ESC ]
0 ; owned`, `BEL`, `ned`. geotty refused it, correctly, with a message that cleared
the screen and set the window title on its way to standard error. The same was
true of a band name in `--print info`, of the `:info` panel, and of any status
message naming something out of a file.

`gty_text_scrub` turns every control byte into `?` -- C0 except newline and
tab, DEL, and C1 as UTF-8 spells it, since U+009B is CSI to a terminal reading
UTF-8. It is applied where text leaves the program rather than where it
enters: there are seven readers with a dozen fields each, and four ways out
-- the error stream, `--print`, the status message and the panels. The reader
still hands back the name the file gives, bytes and all, and a test asserts
that, because a reader that edits what it reads is a second place for the
truth to go missing.

There were five ways out for an hour. The readout line was scrubbed too, on
the argument that it names the band being shown, and the mutation that removed
that scrub survived. It was right to: the readout says `b1/2` and never a
band's name, so nothing out of a file's contents reaches that line. The scrub
was taken out rather than kept as a precaution nobody could show working.

Eleven mutations in four files, ten caught and that one deleted. The six in
`scrub.py` run in two directions on purpose -- three let something through,
three eat something that is not a control -- because a scrub that also took an
accent out of a survey's name would be a defect this project has had before.

### The Geosoft database, which was fuzzed twice and tested once

The first attempt made 250 mutants of the first three megabytes of
`22103_mag_a1.gdb`, and all 750 runs were refused -- 249 of the 250 mutants
with one sentence, "a Geosoft database with no channel data in it", and the
other as too short to be one. A truncated database is refused before anything
else is looked at. Two `if`s, 750 times.

The second copied all 635 MB and wrote random bytes into the first four
megabytes of the copy, in place. All 240 runs opened, exit 0, with no refusal
of any kind. That measured the mutations rather than the reader:
`docs/GDB.md` says the reader walks no index, it scans the file for pages
beginning `cc cc 00 ff` and reads fields at fixed offsets from each, and
random bytes in 635 MB almost never land on one.

The third, `tools\fuzzgdb.py`, finds the pages the way the reader does --
7,596 of them in this file -- and writes over the fields it relies on: the
symbol id, the two sizes, the row count, the type code, the compression word,
the sentinel, the start of the payload, the page magic itself, the header's
channel capacity, and one field on fifty pages at once.

200 mutants, 400 runs, nineteen minutes. No crash, no hang, the slowest 4.4
seconds. This time it reached something: 38 of the mutants that opened said
something different about the file than the undamaged one does, and 14 runs
were refused, by two sentences -- "the header declares no channel capacity"
and "the x and y channels hold no positions at all".

That is a weaker result than the other three readers have and it should be
read as one. Two distinct refusals against TIFF's 111. Most single-page
damage changed nothing visible, which is what the design predicts -- one
block of one channel of one line among 7,596, usually not the channel being
shown -- but it also means **a damaged block is dropped and nothing says
so**. Whether `:info` ought to count blocks it could not use is a question
this raised and did not answer.

### Not established

- **Anything about a TIFF geotty did not get from GDAL.** Every seed is GDAL's
  idea of a TIFF. Files from Geosoft, ER Mapper or a scanner arrange their
  directories differently, and none was mutated.
- **JPEG-in-TIFF, tiled Float64 with overviews, multi-band planar.** Not
  among the seeds.
- **Slow rather than wrong.** The bar was thirty seconds. A mutant that made a
  reader allocate a gigabyte and succeed would have passed.
- **The scrub against a terminal.** It is asserted byte for byte and has not
  been photographed. That a terminal does nothing with `?[2J` is not in doubt;
  that no fifth way out exists is argued from reading the code.


## Pipes, other programs, and the shells between them

Added 15 November 2026 with standard input and `--print crs`, `extent` and
`region`. What follows is what was tried, with what, and what was not.

### What was run against the real programs

GDAL 3 and PROJ from `C:\programs\gmt6\bin`, in Git Bash unless it says
otherwise.

| pipeline | result |
|---|---|
| `ogr2ogr -f CSV -lco GEOMETRY=AS_XY /vsistdout/ st.gpkg \| geotty --print info -` | 168 readings, `x=Longitude_NAD83 y=Latitude_NAD83` -- a GeoPackage, which geotty does not read |
| `gdal_translate -q -of GTiff tile.tif /vsistdout/ \| geotty --print crs --print extent -` | `EPSG:3857` and the extent the file itself gives, to every digit |
| `geotty --zoom 1 --print position f \| cs2cs $(geotty --print crs f) EPSG:4326` | `28d2'37.118"S 148d2'31.605"E`, against geotty's own `28.04364S 148.04211E` |
| the same on `22103_mag_a1.gdb`, whose system is named in words | `37d44'59.535"N 117d40'49.276"W`, against `37.74987N 117.68035W` |
| `gdalwarp -te $(geotty --print region box.geotty) AZ_SE_ternary.tif crop.tif` | asked for `600000 3550000 650000 3600000`; `geotty --print extent crop.tif` says exactly that, 1000 x 1000 |
| `vim -es -c "r !geotty --print crs --print extent survey.gty"` | both lines in the buffer |

Each of those was run once, by hand. `examplecheck.py` runs geotty's half of
every pipeline the manual prints and `exitcheck.ps1` holds the shapes, but
neither starts GDAL, PROJ or Vim, deliberately: they are companions this
project does not require, and a check that needed them would be skipped on
exactly the machines where nobody has looked. So the rows above are
observations, not a regression suite, and a GDAL that changed what
`/vsistdout/` writes would not turn anything red here.

`gdalinfo` printed nothing at all in this shell, for any file, with exit
status 0. Not investigated; `gdal_translate`, `gdalwarp` and `ogr2ogr` from
the same directory all worked. It is why the extent comparison above is
against geotty reading the file rather than against `gdalinfo`.

### Two photographs

Both in WezTerm, with `tools\shot.ps1`, keys posted to the window by handle.

**The keyboard behind a pipe.** `type data\survey.csv | build\geotty.exe -`,
then `c`, `c`, `b` posted. The survey drew -- twenty-four flight lines -- in a
colormap that is not the first one, with `color scale off` on the status line.
So all three keys arrived, from a process whose standard input was a pipe that
had already been read to its end. That is `CONIN$`, and a photograph is the
only evidence there can be for it: no check can put a keyboard behind a pipe.

The same in mintty, `-Terminal mintty`: the survey drew in quadrants, in the
changed colormap, with `color scale off`. A second photograph of the same
file opened by name, for comparison, is identical but for one white cell that
sits wherever the mouse pointer was -- which is there with or without a pipe
and is the probe, not a defect in this.

Not tried in Windows Terminal. `shot.ps1` cannot post keys to it -- its
top-level window is a frame around a child control, as that tool's header
says -- so a photograph there would show a picture and prove nothing about
the keyboard.

**geotty started from Vim.** `vim -u NONE -S run.vim data\survey.csv` where
`run.vim` is the one line `!build\geotty.exe %`, Vim 9.1, then `c` and `b`
posted. The same picture, the tab titled `!(build\geotty.exe data\survey.csv)`,
and `color scale off`. So `:!geotty %` hands the terminal over and the keys
reach the viewer.

The first attempt at the second photograph showed Vim with an empty buffer
and "1 of 2" in the title, which reads as `:!` not working. It was the
command line: `+!build\geotty.exe\ %` through `cmd /c` opened a file called `%`.
The harness, not the program -- the eighth entry in that list.

**Following a reference.** `build\geotty.exe --cmd "h tutor" data\survey.gty`
with `7j` and Enter posted: the panel showed *What geotty does not do*, which is
the `(:h limits)` on the tutor's eighth line. The same again with Ctrl-O
posted after it: the tutor, with the cursor on that eighth line and the footer
reading `(8/120)`. So both keys arrive through a real terminal as the codes
the panel looks for, which the suite cannot show -- it hands the parser bytes.

The footer is the one piece of this the suite cannot see at all: `draw_frame`
empties its buffer when it flushes, so a test has nothing to read. Two more
photographs, cropped to the last rows: the manual says `-- more --  hjkl,
Enter follows, v selects, y copies, q closes  (1/120)` and `:info` says `hjkl
moves, v selects, y copies, q closes  (1/11)`. Read once, by eye. A test that
could see drawn text would need the footer composed somewhere a test can call,
which is one more name across the seam in `app/internal.h`, and that was not
judged worth it for a line of advice.

**Searching inside a panel.** Added later the same day, and the footer above
changed with it: `/ finds` took the place of `hjkl` in the manual's and joined
it in the others, because both would not fit in eighty columns. `--cmd
"h tutor"` with `/come`, Enter and `n` posted, in WezTerm: the cursor block on
the `c` of "comes back" in the tutor's last paragraph, and the bottom row
reading `/come  the only one`. So the prompt, Enter and the redraw all work
through a real terminal, and the row shows a slash.

That photograph took four tries and the first three were the harness.
`-Post "/zoom"` arrived as `/oom` and `-Post "/picture"` as `/ic`; so did
`:picture zoom`, as `:ice oom`, with and without a panel and on the commit
before search existed. `shot.ps1 -Post` loses p, r, t, u and z on the way into
WezTerm -- at least those -- and delivers c, e, i, m, n, o and the
punctuation. Why was not established. A word for a posted test has to be
spelled from the letters that arrive, and anything photographed with `-Post`
before this is worth a second look if its keys included the others. In
Alacritty a posted character closed the window, so nothing is posted there.

### Which shell passes what

Measured with `gdal_translate ... /vsistdout/ | geotty --print crs -`:

| shell | a table of text | a raster |
|---|---|---|
| cmd | arrives | arrives |
| Git Bash, `MSYS_NO_PATHCONV=1` | arrives | arrives |
| PowerShell 7.6 | arrives | arrives |
| Windows PowerShell 5.1 | arrives | **re-encoded**: the stream began `ef bb bf 49` |

Windows PowerShell 5 decodes what one native program writes and encodes it
again for the next. A table survives that, because the text reader drops a
byte-order mark; a TIFF does not. geotty recognizes a TIFF behind a UTF-8 mark
and names the shell, which is the one case it can see. With a different
`$OutputEncoding` the damage takes another shape and is not recognized: the
stream then begins `II` and fails inside the TIFF reader as a corrupt file.

In Git Bash without `MSYS_NO_PATHCONV=1`, `/vsistdout/` is rewritten to
`C:/Program Files/Git/vsistdout/` and GDAL fails to create it. `//vsistdout/`
does not help: GDAL then writes nothing geotty recognizes.

### What the example checker had not been doing

It is in the commit and in `tools\examplecheck.py`, and belongs here because
this file is where a tool's blind spots are recorded.

- A single byte `0x01` stood where `\1` was meant, in the line that strips a
  shell prompt from a README example. Invisible in an editor and in a diff.
  Five README examples had never run; four of their printed answers were
  wrong. `file tools\examplecheck.py` said `data`, which is the tell.
- "Already run" was keyed on the command line, so an example printed once
  without an answer hid the copy printed with one. The options topic said
  `n=16384` for a selection the program measures as `n=8192`.
- An answer ending in `...` was exempt from comparison whole. It is held to
  everything before the dots now.

148 examples run where 127 did. Sixteen print an answer that is compared,
where nine did.

### Not established

- Whether a pipe of more than a few megabytes behaves. The bound is 1024 MB
  and nothing larger than a 400 KB tile has been sent down one.
- Whether `ogr2ogr` to CSV is a good route for anything but points. It is
  not a route at all for lines and polygons, which come out as WKT.
- Anything about Neovim. `:terminal geotty file` is the obvious thing to try in
  it and there is no Neovim on this machine.
- The clipboard to Vim: `y` in a panel and `"+p` in Vim. Written in the
  manual from how the clipboard works, not from having done it.


## Benchmarks

### On a GeoTIFF rather than on our own format

`.gty` is the easiest possible case: our tiling, our layout, no compression.
Numbers from it say what the renderer and cache cost and nothing about what a
real file costs. To measure that, build one with GDAL and point `gtybench` at
it. The source is a raw float32 block plus a `.vrt` header describing it,
which is the cheapest way to hand GDAL 64 MB of floats:

    python mkraw.py src.raw 4096          # numpy, writes src.raw and src.raw.vrt
    gdal_translate -co TILED=YES -co BLOCKXSIZE=256 -co BLOCKYSIZE=256 \
        src.raw.vrt plain.tif
    gdal_translate -co TILED=YES -co BLOCKXSIZE=256 -co BLOCKYSIZE=256 \
        -co COMPRESS=DEFLATE -co PREDICTOR=3 src.raw.vrt deflate.tif
    gdaladdo -r average plain.tif 2 4 8 16
    gdaladdo -r average deflate.tif 2 4 8 16

    build\gtybench.exe --size 1600x900 --zoom 1 --pan --cache 64 --workers 2 deflate.tif

`--workers 2` matters: without it the reads happen on the calling thread and
the worst frame includes a decompression the viewer would never make anybody
wait for. The numbers are in ROADMAP.md's budget table.

`gtybench` renders frames without a terminal and can write the result as a
PPM, so the render path can be timed and looked at in isolation.

    build\gtybench.exe --size 1600x900 --frames 60 data\survey.gty
    build\gtybench.exe --size 1600x900 --zoom 1 --pan --cache 64 data\huge.gty
    build\gtybench.exe --zoom 0.25 --auto --ppm out.ppm data\huge.gty

`--png` writes the same frame as the PNG the iTerm2 backend would send --
palette when the frame fits 256 colors, truecolor when it does not. That is a
different encoder from the one `geotty --render` uses for a file on disk, and
it is the one the display depends on, so `tools\check.ps1` reads both back
through zlib:

    build\gtybench.exe --frames 1 --size 400x300 --png frame.png data\survey.gty
    python tools\pngcheck.py frame.png

`--auto` sets the contrast from what the view covers rather than from the
whole file, which is the only way a deep zoom into a large dataset shows
anything: magnified far enough, the local values span a tiny fraction of the
dataset's range and everything else maps to one flat color. It is the same
computation the viewer's `a` key performs.

### Handed a survey, gtybench measured the wrong renderer

Until 7 September 2026 it drew only `gty_render`, which walks the framebuffer
and asks the data what is at each pixel. For a vector-backed raster that is
the grid `gty_vector_as_raster` synthesizes so the view has something to
frame; it is not what the viewer puts on the screen, because `draw.c`
follows it with `gty_render_vector`, which walks the readings. So a survey of
a million readings benchmarked at **1.39 ms a frame** -- a thousand times
too fast to be the pass that transforms every one of them -- and nothing
said so. The `--pan` note four sections up already warns that a benchmark
which quietly starts measuring nothing is worse than one that refuses; this
was the same fault one screen down in the same file.

It draws the readings now when the file has them, timed on its own line the
way `--contour` and `--border` are, because what a survey frame costs is not
what drawing the readings costs. That made the open item about
`gty_render_vector` measurable for the first time, and then fixable:

    build
vbench.exe --frames 30 --size 1600x1000 survey.csv

    30 frames: mean 11.22 ms, worst 11.83 ms
      of which the 1000000 readings: 9.78 ms a frame

One run of several; they land between 11.1 and 11.3 ms with the second line
between 9.7 and 9.8.

Before the transforms were composed it was 15.2 ms of a 16.6 ms frame. Each
reading went through the raster's inverse geotransform and then the view;
both are affine, so the pair is one affine map built once a frame, and the
two divisions per reading go with it. The four survey fixtures render
byte-identical PNGs across that change.

A survey to measure is not in `mkdata.ps1` -- `mkraster` writes grids -- so
write one:

    python - > big_survey.csv <<END
    import math
    print("LINE,EAST,NORTH,MAG")
    for L in range(500):
        e = 500000.0 + L * 50.0
        for i in range(2000):
            n = 6500000.0 + i * 25.0
            print("%d,%.1f,%.1f,%.3f" % (10010 + L, e, n,
                  52000 + 300 * math.sin(e / 9000.0) * math.cos(n / 12000.0)))
    END

Half a million to a million readings is where the pass starts to show
against a frame budget; six hundred stations cost 0.01 ms and prove
nothing.

Measured on this machine (Release, 1600x900 framebuffer):

Steady state, warm page cache, synchronous:

| Dataset            | View            | Cache  | Mean    | Worst    |
|--------------------|-----------------|--------|---------|----------|
| 4096 sq, 89 MB     | whole extent    | 256 MB | 3.90 ms |  5.24 ms |
| 4096 sq, 89 MB     | 1:1, panning    | 256 MB | 3.27 ms | 13.17 ms |
| 65536 sq, 21.3 GB  | whole extent    | 64 MB  | 3.98 ms |  5.30 ms |
| 65536 sq, 21.3 GB  | 1:1, panning    | 64 MB  | 6.53 ms |  8.64 ms |

Cold data, at 1:1 over regions of the 21.3 GB file never read before. Two
numbers matter: how long until something real is on screen, and how long until
it is fully sharp.

| Workers | To real pixels | Fully resolved |
|---------|----------------|----------------|
| 0       | 13.4 - 14.5 ms | 13.4 - 14.5 ms |
| 4       |  8.2 -  9.3 ms | 17.5 - 18.3 ms |

Workers roughly halve the wait for a first look and cost about 30% on the way
to fully sharp. On fast local storage synchronous is competitive and is one
flag away; the reason workers are the default is the bound rather than the
average, and the bound is what matters on a slow disk or a network share.

Encoding the frame is separate from rendering it, and `--gfx` times that too:

    build\gtybench.exe --size 1896x1075 --gfx sixel data\survey.gty

| Backend    | Encode  | Bytes per frame | Pixels drawn          |
|------------|---------|-----------------|-----------------------|
| kitty *    |  2.7 ms | 8.0 MB          | 1896x1075             |
| iterm      |  9.7 ms | 2.7 MB          | 1896x1075, palette    |
| sixel      | 13.2 ms | 0.9 MB          | 1896x1075, 101 levels |
| sextant    |  0.8 ms | 0.11 MB         | 316x129               |
| quadrant   |  0.5 ms | 0.07 MB         | 316x86                |
| half-block |  0.7 ms | 0.15 MB         | 158x86                |

\* There is no `kitty` backend any more -- it drew in none of the three
supported terminals and was removed. The row stays because it is the
cheapest thing in the table and unreachable, which is the measurement
somebody needs before proposing to write it again. `--gfx kitty` exits 2.

The text backends are cheap because they draw thousands of pixels where the
others draw two million. Sixel costs the most to produce and the least to
transmit, which is the trade that matters when a terminal has to parse it.
Among the three text backends there is barely a trade at all: the mosaic
grids draw two and three times the pixels in the same time or less, and in
fewer bytes.

The two full-resolution backends carry the same picture at very different
weights. `kitty` sends raw RGB and is the cheapest to build; `iterm` sends a
palette PNG, three times as dear to build and a third of the bytes -- which is
the better half of that trade on Windows, where every byte goes through
ConPTY at about 100 MB/s. `iterm` is also the only one of the two that gets
through ConPTY at all, so on the primary target this is not a choice.

Startup including the first frame is 21-26 ms and does not depend on file
size.

Memory is bounded by the cache budget and nothing else, which is the whole
point of the design and is worth stating with the workload attached -- a
figure without one reads as *the* number and is only a number. Panning the
21.3 GB raster at 1:1 into an 1800x850 framebuffer, four workers, two hundred
frames, peak working set sampled every 20 ms:

| `--cache` | peak working set | cache resident | evictions |
|---|---|---|---|
| 16 MB | 33 MB | 16.0 MB (full) | 486 |
| 64 MB | 81 MB | 64.0 MB (full) | 230 |
| 256 MB | 138 MB | 120.8 MB | 0 |

Peak is the resident cache plus about seventeen megabytes of everything else
-- framebuffer, scratch, runtime -- and the file's size appears nowhere in it.
**Thirty-three megabytes of RAM to pan a twenty-one gigabyte raster at full
resolution**, with a 99.98% cache hit rate over 2.7 million lookups.

An earlier line here said 51.5 MB at a 256 MB budget. That is not in conflict:
it was a gentler pan that never touched enough tiles to fill the cache, which
is the same sentence as "the cache reserves its budget but only touches what
it uses" -- it just did not say which pan it was.

The other half of the trade, on the same raster, is what workers buy:

| workers | mean frame | worst | to something on screen | fully resolved |
|---|---|---|---|---|
| 0 | 7.75 ms | 16.20 | 16.20 ms | 16.20 ms |
| 4 | 14.88 ms | 16.39 | 8.28 ms | 15.79 ms |
| 8 | 14.18 ms | 15.11 | 7.95 ms | 15.02 ms |

The mean frame roughly doubles and the time to *something* halves, because
with workers there are more frames drawn from a mix of pyramid levels while
the full-resolution tiles are still arriving. That is the trade the whole
design makes, and both columns stay inside the frame budget.

## Looking at the terminal without a human

Set up the state with geotty's own `--keys` rather than with the harness's
`-Keys`, wherever it can be reached before the first frame:

    tools\shot.ps1 -Command "build\geotty.exe --keys xv8l6j data\survey.gty"

`-Keys` goes through `SendKeys`, which needs the window to have focus and
does not reliably get it -- several photographs during this work came back
showing a program that had received no keystroke at all, which looks exactly
like a feature that does not work. `--keys` is applied by the program before
it draws anything and cannot miss. Reserve `-Keys` for what must happen
*after* startup.

Photographing one backend at a time is fine once and useless as a check:
nobody repeats it after every change, and a backend that quietly stops drawing
looks exactly like a backend nobody has looked at lately. `tools\matrix.ps1`
drives the whole matrix and *measures* each capture instead of showing it:

    tools\matrix.ps1                        # WezTerm, three sizes
    tools\matrix.ps1 -Terminal wt           # Windows Terminal, one size
    tools\matrix.ps1 -Backends auto,sixel -Keep

`tools\shotmeasure.py` is what reduces a capture to a number -- how much of
the window is drawn on, and where the block sits. A frame covers 45-51% of the
window depending on its shape; a backend that draws nothing measures four
tenths of one percent. Two orders of magnitude apart, so the verdict is never
close.

"Drawn on" and not "colored", which it used to be: the test was for a spread
between the red, green and blue of a pixel, and a grayscale frame has none.
`--colors 16 --cmap gray` drew a perfectly readable picture -- four grays,
structure everywhere -- and measured 0.01%, reported as NOTHING DREW. That is
the configuration geotty itself recommends at sixteen colors, so the tool was
blind to the case it most needed to see, and would have called a working
backend broken for anybody who looked. A pixel now counts if it has hue or is
simply lighter than the terminal's background.

Two things are asserted. The backend the viewer *chooses for itself* must draw.
And a backend that draws nothing must have said so -- most of the blanks in
that table are correct behavior on Windows, since Kitty graphics is APC and
Sixel is DCS and ConPTY drops both, and Windows Terminal has no iTerm2 images,
but a blank window that explains itself is a limitation and a blank window that
says nothing is a bug. The explanation goes to the log as well as the status
line, so the check is a search of the log rather than a reading of the screen.
A check that fails on the truth is one people learn to ignore, which is why
nothing else in the table is a failure.

It measures whether something was drawn, not whether it was the right thing.
Windows Terminal has no sextant glyphs and draws a replacement character in
every cell, in the colors that cell asked for -- which measures exactly like
a working frame, and looks like a grid of question marks when you zoom in.
`-Keep` leaves the captures on disk for when a text backend is what is in
doubt.

`--render` writes the same bytes every time, and `examplecheck.py` leans on
that. Two identical command lines used to produce different files -- 119636
bytes and 119681, run back to back -- because a tile that has not arrived is
drawn as the coarser one already in the cache rather than as a hole, so the
picture depended on which reads happened to finish first. Correct on screen,
where the next frame fixes it; a file has no next frame. It renders until two
renders running agree now, and is byte-identical across runs *and* across
`--workers 0`, `1`, `2` and `4`, which is the stronger property: the picture
does not depend on threading at all.

That is what makes a cheap check possible. Any example that both configures
something and draws it must differ from the same line with its `--cmd` and
`--keys` removed -- otherwise either the example is wrong about what it
demonstrates, or the thing it demonstrates does nothing. The manual is its
own list here, so nothing has to be maintained beside it. The count of
comparisons is printed, and zero is a failure rather than a pass: a check
that silently ran no times reads exactly like one that ran and found nothing.

Resizing is checked the same way, by `tools
esizecheck.ps1`. It has a sharp
assertion to lean on: a square raster must be drawn square. The view fits the
dataset to the window with a margin, so the picture's aspect is the
framebuffer size, the cell size and the pixel aspect all agreeing -- and a
resize is exactly where those three are recomputed. Get one wrong and a
square survey comes out a rectangle, which is the shape this bug took the
last time it happened.

    tools
esizecheck.ps1
    tools
esizecheck.ps1 -Terminal mintty -Keep

Four window shapes, deliberately awkward: much wider than tall, much taller
than wide, near-square, and narrow. A fit that is subtly wrong looks fine at
the shape it was developed at and wrong at the extremes. The second assertion
matters as much as the first -- the block must *change* size with the window,
because a viewer that stopped redrawing altogether would draw a perfectly
square picture of the wrong size for ever and sail through a check that only
looked at the aspect. Confirmed against a deliberate break: with the relayout
disabled, all four shapes fail, the widest by 902 pixels.

Memory is the other headline claim -- a raster larger than RAM, navigated
without loading it -- and it had no number written down anywhere. Measured on
`data/huge.gty`, which is 65536x65536 float32 and 21.3 GB on disk, panned
with forty whole-screen jumps while a background job sampled the process:

    peak working set 53.1 MB, over 86 samples

against a tile cache budget of 256 MB. The cache accounts for itself the same
way: at a fitted view, 21 tiles resident and 5.2 MB; at `--zoom 1`, where
every screen wants full-resolution data, 93 tiles and 23.2 MB with no
evictions at all. The pyramid is why the first number is so small -- a
zoomed-out view of a huge file reads a handful of coarse tiles, not the file.

That much shows the working set is bounded. It does not show reads coming off
a disk that cannot be cached: this machine has 31.7 GB of RAM and that file is
21.3 GB, so the operating system could be holding most of it.

So one was made that could not be. 98304x98304 float32, ten pyramid levels,
**48.0 GB against 31.7 GB of RAM** -- half as large again as the machine, so
no amount of caching holds it. Written by `mkraster` at 38 MB/s, which is
twenty minutes, and deleted afterward; the command is

    build\mkraster.exe --size 98304x98304 --pattern survey bigger.gty

Panned at `--zoom 1`, where every screen wants full-resolution samples and the
pyramid cannot help:

    peak working set 82.1 MB, over 140 samples
    cache 91 tiles resident, 22.8 MB of 256 MB, level 0 of 10, no evictions
    frames 61-74 ms at 2640x1419, the same as on the 21 GB file

The last line is the point worth keeping: frame cost follows the framebuffer,
not the file. A raster half again the size of memory costs the same per frame
as one a fiftieth of it, and 82 MB to look at.

What the three targets actually cost, measured through the log with
`GEOTTY_FRAME_LOG_MS=0` so that every frame is recorded rather than only
the slow ones. Each is the backend the viewer chose for itself, panning a
65536x65536 float32 raster with nothing left to read from disk:

| terminal | backend | framebuffer | a frame |
|---|---|---|---|
| WezTerm | iterm | 2640x1419 | 65 ms full, 17.5 ms at half detail |
| Windows Terminal | sixel | 1200x580 | 20-21 ms |
| mintty | quadrant | 200x58 | 1.6-2.2 ms |

The spread is not the terminals being fast or slow. It is the size of the
framebuffer, which is the window in cells times the cell in pixels, and the
cell is what differs: WezTerm reports a real 22x43, Windows Terminal a
nominal 10x20 whatever the font, and a text backend defines its own. A pixel
backend sends the whole picture every frame, so the bytes follow the
framebuffer and the write follows the bytes. Half-detail frames engage only
above 24 ms, which is why the first row has them and the other two do not --
and why nothing was given up on a terminal that did not need it.

When what is in doubt is the *terminal* rather than the viewer, photograph
something with nothing else in it. `tools\mksixel.py` writes a solid Sixel
rectangle of an exact size, which `type` can hand to a terminal directly:

    python tools\mksixel.py 300 300 sq.sixel
    tools\shot.ps1 -Terminal wt -Command "type sq.sixel & timeout /t 25 > nul"

A frame from the viewer has a fit, a colormap, overlays and a pan in it, so a
picture that comes back the wrong size names no culprit. A rectangle of a
stated size has one number to measure. That is how the 1.4 Sixel upscale in
ROADMAP.md was pinned down, and how the same measurement showed the aspect
ratio is *not* disturbed -- which a frame alone had made look doubtful.

One more thing worth knowing when photographing a mode or a status line: pass
`--gfx` explicitly. Choosing a backend automatically leaves a message on the
status line ("no Kitty graphics here; using..."), which is correct behavior
and sits exactly where the thing being photographed would be.

    tools\shot.ps1 -Command "build
v.exe demo.gty" -Wait 5 -Out shot.png

Runs the command in a WezTerm of its own and photographs that window, so a
rendering change can be verified directly rather than described second hand.
It identifies its window by an exclusive `--class`, never by process: WezTerm
often puts a new window inside an already running process, and a process
exposes only one window handle however many it owns, so matching by process
finds either nothing or somebody else's session.

Having found the window it must also get it in front, because the capture
copies screen pixels rather than window contents -- `PrintWindow` avoids
stealing focus but comes back black, WezTerm drawing on the GPU. Raising it
used to be one call to `SetForegroundWindow`, whose result was not checked.
Windows refuses that call whenever the caller does not already own the
foreground; it returns false, says nothing, and the photograph is then of
whatever is on top. In August 2026 that made the backend matrix fail three
times running with a different set of backends each time -- `sextant` and
`quadrant` are pure text and cannot draw differently between two runs -- and
one manual capture came back showing the session that had asked for it. The
verdict read as a finding about the program and was a finding about the
desktop, which is worse than no test.

The window is now made topmost first, which needs no foreground rights and is
what actually guarantees nothing overlaps it, and the foreground is then
checked rather than assumed: up to twelve attempts over three seconds, and a
refusal to photograph at all if it never arrives. Three consecutive matrix
runs passed afterward where three consecutive runs had failed before.

    tools\shot.ps1 -Command "build
v.exe demo.gty" -Wait 3 -Resize "900x700"

`-Resize` moves the window to a new size once the program has drawn, which is
the only way to check that a resize is survived: no scrolling, no stale status
lines, no torn frame, and a view that still frames what it framed. The program
hears about it through the console, exactly as it would from a person dragging
the corner.

Nothing it does touches a window it did not open.

It opts in to per-monitor DPI awareness before it measures anything, and that
is not optional. Without it Windows hands the script logical coordinates and a
rescaled copy of the screen -- a 1760-pixel window arrives as a 1458-pixel
bitmap -- so pixel counts taken from the capture cannot be compared with the
sizes the terminal reports, and the difference looks convincingly like a bug in
whatever was being tested.

The stronger discipline, when a measurement has to be exact, is to put both
things in the same frame: draw the image and print a ruler of known character
length beside it. If they end at the same column the answer holds whatever the
capture did to the pixels. Comparing one screenshot against another is how two
false conclusions got made here in an afternoon.

## Seeing what the program did

    $env:GEOTTY_LOG = "geotty.log"
    build
v.exe survey.gty

A full-screen program cannot print: stdout is the display. With that variable
set, `geotty` writes a timestamped line for each thing worth knowing -- what the
terminal answered and when, which backend was chosen, why a size was rejected,
what size each frame came out. Unset, it costs a load and a branch.

It is what turned "the image is too small" into a fifteen-line trace showing
the pixel-size reply landing 30 ms after the first frame, and the fit never
being revised.

### Windows Terminal

    tools\shot.ps1 -Terminal wt -Command "build
v.exe survey.tif"

The harness can drive Windows Terminal as well as WezTerm. Identifying its
window is the awkward part: there is no equivalent of WezTerm's `--class`, so
every one of its windows carries `CASCADIA_HOSTING_WINDOW_CLASS`, including
the user's. `--window -1 new-tab --title geotty-shot` gives ours a name
nothing else has, and the match is class *and* title, against a snapshot of
what already existed.

It also clears the terminal identity it inherited before launching anything.
That is not tidiness. Started from WezTerm, the harness handed
`TERM_PROGRAM=WezTerm` to Windows Terminal, the viewer believed it, chose the
iTerm2 protocol that Windows Terminal does not implement, and drew a black
screen -- a bug in the measurement that looked exactly like a bug in the
program.

What the run turned up, all of it worth knowing:

- **Sixel works.** Windows Terminal advertises attribute 4 in its device
  attributes and draws what we send.
- **The size queries are answered by ConPTY, not by the terminal.** `CSI 14 t`
  says 1200x600 for a 120x30 grid and `CSI 16 t` says a 10x20 cell, whatever
  the font really is -- here the real cell is 14.3x30.2. ConPTY cannot know
  the font metrics, and it answers rather than forwarding.
- **That is self-consistent, so the picture is correct anyway.** The terminal
  scales a Sixel image by the ratio between its real cell and the nominal one,
  so a frame drawn for the reported 1200x580 fills the window exactly. A
  square raster measures square: 812x804.
- **Which makes `--cell` a footgun there.** Forcing the true 14x30 produces a
  frame the terminal then scales *again*, and the same square raster comes out
  1109x804 -- stretched by a third and clipped. The override is for a terminal
  that reports the wrong size and does not rescale; Windows Terminal is not
  one.

The cost that does remain is resolution: the frame is drawn at 1200x580
samples for a display showing 1718x877, so it is softer than it needs to be,
and there is no way to ask for better through a channel ConPTY answers itself.

### What has been looked at

WezTerm on Windows 11, a 3000x2400 survey raster, at a full window (80x24
cells) and after resizing to 900x700 pixels:

| Backend | Full window | After resize | Notes |
|---------|-------------|--------------|-------|
| iterm   | correct     | correct      | fills the height, letterboxed either side |
| sextant | correct     | correct      | 1:47 where half-blocks manage 1:94 |
| quadrant| correct     | correct      | |
| ansi    | correct     | correct      | |
| kitty   | nothing     | nothing      | APC never reaches the terminal through ConPTY |
| sixel   | nothing     | nothing      | DCS likewise -- on WezTerm; see above |

The `kitty` row is why there is no such backend: this photograph, and the
two like it in the other terminals, are the measurement it was deleted on.
It cannot be reproduced now without writing it again.

Re-photographed in August 2026 after a week of changes to the frame path, this
time with a box selection up so the overlays are in the picture: `iterm`,
`quadrant` and `ansi` all draw the raster, the color bar, the scale bar, the
selection and a status line clipped with `>` where it does not fit.

One thing that looked wrong in those photographs was not. The selection box
has what appears to be a heavy black band around its white outline on the text
backends, and does not on `iterm`. Rendered to a PNG at the text backend's own
158x86 and read back pixel by pixel, the outline is what the code says it is:

    column 100:  ..........KW............WK..........

One dark pixel and one light one, which is the least a pair can be -- and a
pair is needed, because one color cannot be seen against every colormap:
white vanishes on the top of viridis and black on the bottom of gray. What
looks like a band is a single pixel scaled up by nine, which is what a 158x86
frame in a 1370-pixel window means. The eye was wrong and the measurement was
quick; that is the order to take them in.

On Windows Terminal, chosen automatically: Sixel, correct, square, filling the
window. The two terminals need different backends and both are picked without
being told.

### Which mosaic glyphs each terminal actually has

Photographed in August 2026, by writing runs of each block to a real window and
looking at the capture. This is the only way to find out: there is no query,
and the cursor-position trick measures width accounting rather than whether a
font has the character -- and on Windows ConPTY answers that query itself.

    tools\shot.ps1 -Terminal wt ^
        -Command "powershell -NoProfile -File tools\glyphcheck.ps1" -Out wt.png
    tools\shot.ps1 ^
        -Command "powershell -NoProfile -File tools\glyphcheck.ps1" -Out wez.png

A row of empty or question-marked boxes is a block that terminal cannot draw.

| Block | WezTerm | Windows Terminal |
|-------|---------|------------------|
| U+2580 half, U+2588 blocks | draws | draws |
| U+2596..259F quadrants | draws | draws |
| U+1FB00.. sextants | draws | replacement character |
| U+1CD00.. octants | no glyph in any font | replacement character |

So `quadrant` is safe to choose automatically and `sextant` is not, which is
what the backend choice now does. A sextant frame on Windows Terminal is a
grid of tofu with roughly the right colors behind it -- recognizable enough
that the help says so by name.

The octant row is why there is no 4x2 backend: Unicode 16 added the shapes
that would make one, and neither terminal can draw them. WezTerm says so out
loud, popping a "No fonts contain glyphs for these codepoints" notification
over the window. Worth rechecking when fonts catch up; nothing to build until
they do.

`termcheck --gfx iterm` draws its pattern in exactly the rows it claims and
leaves all five status lines uncovered.

### Long paths

Windows refuses a path of 260 characters or more through the ordinary API, and
the refusal is a lie about a file that is sitting there: `CreateFileW` returns
"the system cannot find the path", and the message built on top of it said
"no such directory in that path" about a directory that exists. Measured by
lengthening a name one step at a time under a twenty-deep directory: 258
characters opened and 264 did not.

The wide path now gets the `\\?\` prefix when it is long enough to need one,
after being normalized by `GetFullPathNameW` -- the prefix turns off path
normalization as well as the length limit, so a path carrying `..` or forward
slashes would then be refused for a different reason. A UNC path takes
`\\?\UNC\` with its two leading backslashes replaced.

Only long paths take that route, so every path an existing run uses is
untouched. Checked afterward at 264 and 288 characters -- open, status, and
render to a long output path -- and that an ordinary path, a relative one, an
accented one and a missing one all behave as they did.

### What a path can be

Swept once, from outside, because a path is the one input every run has and
the ways one can be spelled on Windows are not obvious:

| | |
|---|---|
| `data/small.gty` | forward slashes, relative |
| `data\small.gty` | backslashes |
| a folder with spaces | opens |
| `levé-survéy.gty` | UTF-8, opens |
| 264 and 288 characters | opens, since the `\\?\` work above |
| `\\localhost\c$\...` | UNC, both slash spellings |
| a directory | `it is a directory` |
| `nul`, `con` | `not a file -- Windows keeps names like CON and NUL...` |
| a file another program holds | `another program has it open` |
| a file that is not a raster | `not a raster this program reads` |
| a name that is not there | `no such file` |
| an empty name | `empty file name (an unset variable...)` |

The last one was the only thing that came back wrong. `geotty ""` -- which is
how `geotty "$FILE"` arrives with `FILE` unset, and therefore how it will
actually happen -- said "cannot open : no such directory in that path",
describing the filesystem rather than the mistake.

### The legacy console, and why it is not photographed

`passthru` runs under a console started by `conhost.exe` and answers from
there, which is how the third row of both tables below was measured: no Sixel
in the device attributes, no answer at all to the pixel-size queries. Under
those conditions the viewer chooses `quadrant` and falls back to a nominal
10x20 cell, which is the most conservative path it has.

The viewer itself has been *run* there -- started that way it stays up and
writes nothing to standard error -- but it has not been *photographed* there,
and cannot be on this machine. Windows delegates console launches: with
`HKCU:\Console\%%Startup` holding the all-zero GUIDs that mean "let Windows
decide", `conhost.exe` hands the session to the default terminal application,
and the window that appears belongs to that rather than to the classic
console. Enumerating top-level windows after such a launch finds no new one at
all, because it arrives as a tab in a Windows Terminal that was already open.

So `shot.ps1` takes `wezterm` and `wt` and not `conhost`. A third option was
written and removed again rather than shipped: one that cannot find its own
window would produce a photograph of something else, which is worse than not
offering it.

### What each terminal says it can do

`passthru` prints the device attributes reply, not just whether one arrived,
because that reply is what picks the Sixel backend:

| | device attributes | attribute 4 |
|---|---|---|
| WezTerm | `61;6;7;22;23;24;28;32;42` | absent |
| Windows Terminal | `61;4;6;7;14;21;22;23;24;28;32;42;52` | **present** |
| conhost | `61;1;6;7;21;22;23;24;28;32;42;52` | absent |

Windows Terminal and conhost share the system console layer and still differ,
so the reply is not something a shared ConPTY writes on the terminal's behalf.
Attribute 4 is right in all three cases: Sixel draws under Windows Terminal
and not under the other two.

### What each terminal says about its own geometry

`passthru` puts all three geometry questions to the terminal and writes the
answers to `passthru.txt`, so this needs no photograph:

    tools\shot.ps1 -Terminal wt -Command "build\passthru.exe" -Wait 12
    type passthru.txt

| | `CSI 14t` text area | `CSI 16t` cell | `CSI 18t` cells |
|---|---|---|---|
| WezTerm, 80x24 | 1760x1032 px | 22x43 px | 80x24 |
| Windows Terminal, 120x30 | 1200x600 px | 10x20 px | 120x30 |
| Windows Terminal, 100x20 | 1000x400 px | 10x20 px | 100x20 |
| conhost, 120x30 | no reply | no reply | 120x30 |

Read the second and third rows together: the cell is the same at both grids
and the pixel area is exactly the grid times that cell, so Windows Terminal's
pixel answer is arithmetic on a nominal 10x20 rather than a measurement. Its
real cell in that window is about 14x29. `passthru` says so itself, by
dividing 14t by 18t and comparing with 16t -- the three answers agree with
each other, which is what tells you they have one author rather than three.

A resize **while tiles are still loading** is clean. Driven with the 21 GB
raster and an 8 MB cache so that reads are certainly outstanding, and resized
a third of a second in:

    tools\shot.ps1 -Command "build\geotty.exe --cache 8 data\huge.gty" ^
        -Resize 900x700 -Wait 0.35

The frame is refitted to the new window, the color bar and the scale bar
land where they belong, and there is no tearing, no scrolling and no stale
row. It also turned up the status line being cut mid-word, which is below.

Whether a **Kitty placement** survives a resize cannot be checked here at all:
ConPTY drops APC, so no Kitty placement is ever made on this machine. Left
open, but as a question for a machine that can ask it rather than as a thing
to get round to.

### A fourth environment: run from a WSL shell

Not a terminal, an *interop* -- a Windows binary launched from a Linux shell,
which is how a good many people on this platform work: editor and shell in
WSL, data on the Windows filesystem.

    wsl -e /mnt/c/.../build/geotty.exe --print status C:/path/to/survey.gty

It works, unchanged, with no special handling anywhere -- the console goes
through the same ConPTY and the picture draws. Worth knowing, because it was
never tried and could as easily not have.

It draws, too -- photographed in Windows Terminal, 42.8% of the window
colored, color bar and scale bar where they belong. But **it draws with
quadrants where the same terminal natively gets Sixel**, and that turns out to
be right rather than a loss to fix.

The probe explains it in one line:

    probe: DA1 after 0.0 ms, sixel=0
    gfx: chose quadrant -- sixel=0 answered=1 graphics=0 name=(no reply)

Natively that same terminal answers `sixel=1`. The interop relay is a
different pipe and gives a different answer, which is exactly what the device
attributes are *for* -- they describe what the pipe will carry, not what the
terminal can draw. Checked rather than assumed: forcing `--gfx sixel` through
the interop draws nothing at all, 0.01% colored. The attribute was telling
the truth and the automatic choice was right to believe it.

This is the first prediction that model has made. Everything before it was
explaining measurements already taken; here the rule said "a different pipe
may answer differently, and the answer is about the pipe", and the picture and
the forced test both agreed. The warning also names the right thing without
being touched:

    sixel may not draw: the attributes came from ConPTY -- :gfx quadrant

The one thing that does not work is the path, and it is the first thing anyone
there will type, because it is what their shell completes:

    geotty: cannot open /mnt/c/.../survey.gty: no such directory in that path

Windows cannot resolve `/mnt/c/...` and reports `ERROR_PATH_NOT_FOUND`, which
came out as a sentence meaning "the file is missing". It is not missing; it is
the same file under a name this side of the boundary cannot spell. It now says
so, and hands back a path that can be pasted:

    geotty: cannot open /mnt/c/.../survey.gty: that is a WSL path and this is a
    Windows program -- try C:/Users/you/geotty/data/survey.gty

Forward slashes and all, because Windows opens those perfectly well -- checked
before writing the message, since telling the reader to convert them would
have been work for nothing.

### A third terminal: mintty

Git for Windows installs mintty, which makes it the one terminal on this
machine that is neither WezTerm nor Windows Terminal -- and therefore the only
independent check that the program is not quietly built around the habits of
two. `tools\shot.ps1 -Terminal mintty` photographs it.

Two things had to be got right before it would run anything at all. mintty is
a Cygwin program and re-splits its own command line, so `-e cmd.exe /c
"build\geotty.exe survey.gty"` opened an interactive shell and ran nothing --
which photographs as a command prompt and reads as a program that produced no
output. The command now goes into a one-argument batch file that cannot be
re-split. And `ConfirmExit=no`, or the WM_CLOSE at the end raises a "close?"
dialog instead of closing: that left a `geotty.exe` running, holding its own
binary open, and the next build failed with `LNK1104: cannot open file
geotty.exe`.

What it found, in order of how much it mattered:

- **The color depth was wrong, badly.** mintty has been truecolor since
  2015 and hands a native Windows program `TERM=xterm` and no `COLORTERM`,
  which the environment rules read as sixteen colors. Photographed, a viridis
  ramp came out as three blocks of gray, teal and yellow over a flat gray
  field -- not a dull color scale but no color scale. Fixed by asking who
  the terminal says it is, from `TERM_PROGRAM` at startup and from the
  XTVERSION reply once it arrives; the same photograph now shows the survey in
  full viridis with a smooth bar
- **A DCS reply comes back from mintty -- and it was wrong to read that as
  the class surviving.** `passthru` reported it as "answered", and this entry
  said so, and both halves of the conclusion drawn from it were false. Timed
  since: the reply arrives in **0.0 ms**, which is ConPTY answering DECRQSS
  itself. The query never reached mintty. And mintty *does* implement Sixel,
  so "mintty simply does not implement it" was wrong too -- the attributes
  that said otherwise were also ConPTY's. The picture does not draw because
  the Sixel data is dropped on the way out, which is the same outcome by a
  different route. `passthru` now times every round trip and labels anything
  under five milliseconds as never having left the pipe
- **OSC replies do not come back**: the color query got no answer while the
  fence did, the opposite of WezTerm. Nothing depends on it today, which is
  worth knowing before something does
- `CSI 14t`, `16t` and `18t` all agree with each other -- a 9x17 cell -- which
  is more than Windows Terminal manages

Running the whole backend matrix there -- `tools\matrix.ps1 -Terminal mintty`
-- then found two more, both of which only a third terminal could find:

- **The automatic choice drew the survey stretched across the whole window.**
  It measured 76.8% of the window colored where every other backend measured
  23%, and photographed as a fifth of the raster smeared over a 3.5:1 area.
  mintty is the first terminal where the automatic choice lands on a *text*
  backend -- WezTerm and Windows Terminal both draw iTerm2 images, so the
  switch there is between two backends whose cell is the terminal's own and
  nothing moves. Here the cell went from 9x17 to 2x2, the pixel aspect changed
  with it, and by the time the frame noticed the framebuffer had shrunk from
  1000x300 to 200x30 the view no longer looked fitted, so it was not refitted
  and kept the old scale. `sync_cell_size` now asks whether the view was
  framing the whole dataset *before* it changes the aspect, and refits if it
  was. A view somebody had zoomed is left alone. Checked by `:gfx`, which is
  the same code path and needs no terminal
- **`--gfx iterm` drew nothing and said nothing.** The blind-backend warning
  knew three cases and one of them was "Windows Terminal has no iTerm2
  images", which is a fact about one terminal standing in for the rule. The
  rule is the one `terminal_draws_osc_images` already applies, and it now
  names the terminal that answered: `iterm may not draw: mintty has no iTerm2
  images -- :gfx quadrant`

Both fixes landed in commit `4c62a71` rather than in a commit of their own:
they were sitting uncommitted in a shared tree when another agent staged the
directory. The test and this entry are the record of what they are.

### Anything that produces a number, checked against nothing

Three instruments in this repository were found lying in one week. A fixture
whose lattice a slope renderer drew as creases. A checker that green-lit the
exact defect it was named for. A benchmark that panned off the dataset and
timed an empty screen. None of them failed; each produced a confident number
from nothing.

So the rest were audited against the same question -- *can this print a good
verdict about a picture of nothing?* -- and two more could:

- `examplecheck.py` pulls its examples out of `geotty --help all` and out of
  markdown by pattern. Either pattern could stop matching, and the tool would
  print `ok -- all 0 examples in the manual and README run` and exit 0. Both
  sources certainly contain examples, so zero from one of them is the
  extraction having gone blind, not the documentation having emptied. It says
  so now and stops
- `pngcheck.py` verified the *container* -- every chunk CRC, the Adler-32,
  every palette index inside the table -- and none of that touches the
  picture. A blank frame is a perfectly well-formed PNG. It now defilters the
  image and counts the colors actually drawn, and refuses fewer than five:

      the picture has 1 distinct color -- this is a well-formed PNG of
      nothing, and every check above passes on it

  Which also made the report more useful in the ordinary case, because the
  palette entry count and the number of colors the picture uses are two
  different things and it now prints both.

The suite itself was the worst of them, and the last to be looked at.

Sixty-one places in the interaction tests alone return early -- a fixture that
would not write, an app that would not open, a backend that is not built. Each
prints a line and returns, and the run reports "0 failures", because nothing
failed. Nothing happened either. Two hundred and sixty-five thousand
assertions is not a number anybody reads closely enough to notice ten thousand
missing.

So a group that reaches its end having asserted nothing is now a failure, not
a warning -- a test that did not run is not a test that passed:

    FAIL the status line in a narrow window  checked nothing -- the group
    ran and asserted not one thing, which is not the same as passing

No group in the suite currently does. That was worth knowing on its own.

A whole suite that is never *called* is the same fault one level up: add
`tests/test_foo.c`, declare `gty_tests_foo` in `test.h`, forget the line in
`test_main.c`, and it silently never runs. The gate compares the two files --
two greps and a set difference, exact rather than heuristic, and the answer is
a name:

    gty_tests_forgotten is declared in test.h and never called
    11 suites declared, 10 called

The ones that already had it, for the record: `shotmeasure.py` fails a window
that is under five percent colored, `matrix.ps1` requires the automatic
choice to have drawn, `mousecheck.ps1` requires three clicks to come back,
`keycheck.ps1` requires a letter and an arrow and control-and-a-letter,
`gtybench` now warns on a single-colored frame, and the unit suite fails a group
that asserted nothing and a suite nobody called.

The rule, since it has earned being written down: **a tool that produces a
verdict must be unable to produce a good one from nothing.** Reaching that is
not the same as the tool working -- all five of these worked -- and it is
cheap enough that there is no reason to leave it out.

### A checker for stale sentences, and why there is not one

The commonest defect found in this project lately is not in the code. It is a
sentence that used to be true: a message is reworded, the manual is updated,
and the README goes on quoting the old one -- or a checker gains a case and
the document showing its output keeps the old count. Four of those were found
by reading in one week. The gate refuses a command with no documentation and
an option the parser does not know, but a *sentence* can rot for weeks because
it still reads perfectly.

An attempt was made to check it mechanically, and it does not work. Recorded
here so the next attempt starts further along than this one did.

The idea: documentation quotes output in indented blocks, and a message in
this project is written `<what> -- <why>`, so a line of that shape in an
indented block is almost always something that was printed. Compare it against
every string literal in `src/` and `tools/`; if nothing could produce it, it is
quoting something nothing says any more.

Three ways of comparing, each failing differently:

- **A run of N words appearing anywhere.** Catches nothing. `iterm may not
  draw` is four words that survive any rewording of the rest of the message,
  so the check passed the exact line it had been built to catch -- the stale
  `iterm may not draw: Windows Terminal has no iTerm2 images -- :gfx sixel`
  that had been sitting in the README, put back deliberately to test it. A
  check that passes the case it exists for is worse than no check
- **The whole line, flattened to letters, inside one source string.** Catches
  that line, and also reports two correct ones: PowerShell interpolates with
  `$ran`, which is not a format specifier and cannot be told from a word, and
  a line quoting real output contains the *substituted* text -- `truecolor`,
  `[1]` -- which by definition is not in the format string
- **The format string's fragments, in order, inside the line.** Fixes both
  false positives and loses the true one again, because `%s may not draw: %s
  -- :gfx %s` genuinely can produce the stale line. The program really can say
  that shape. What was wrong was *which terminal the example named*, and no
  amount of string matching reaches that

The reason it cannot be done this way, stated once: the defect is that an
example is no longer the right example, and being the right example is not a
property of the string. It is a property of what the reader is being taught.

What the attempt was worth: three genuinely stale lines in this file, found on
the way and fixed -- the example count, the exit-status count, and a
`pngcheck` line written before the palette encoder added a color-type field
to it.

**Since, 28 August 2026: the conclusion above is right and was read too
broadly.** "A sentence cannot be checked" was allowed to stand in for "the
README cannot be checked", and the README then drifted nineteen ways under
that cover -- `kitty` still offered as a backend long after that backend was
deleted, six abbreviations longer than the program had since made them, ten
commands and one option named nowhere at all.

None of those nineteen is a stale *sentence*. Every one is a **name, a count
or a list**, and all three are mechanical. `tools\readmecheck.py` reads the
names out of `geotty --help commands` and `geotty --help options` -- the
program's own text, not a list kept beside the README -- and compares. It
found all nineteen, and each of its five rules was afterward shown to fail by
breaking the thing it names, which is this project's rule for a new check.

So the line is not between documents that can be checked and documents that
cannot. It is inside each document:

- **Mechanical, and must be checked**: every name a reader can type, every
  count, every enumeration that claims to be complete, every path or file
  referred to. If it is written down twice it can disagree with itself.
- **Not mechanical, and must not be faked**: whether an example is still the
  right example, whether a paragraph still describes the program, whether an
  explanation still explains. `readmecheck.py` says in its own docstring that
  it does not look at prose, because a checker that is green about something
  it never examined is the expensive kind.

The three-way analysis above stands as the record of *why* the second half
cannot be automated. What it does not license is leaving the first half
unchecked, which is what happened for four hundred commits.

A second thing that attempt got right and this one confirms: the false
positives are the whole design problem. `readmecheck.py` deliberately does
not catch a command written in the README's table without its bracket --
`:swipe` where the program says `:s[wipe]` -- because the shape that would
find it, four spaces then a colon then a name, is also the shape of every
example line in the file, `:syntax magnetic` and `:spread equal` among them.
Six false reports to catch one omission is the same trade this section
refused, and it was refused again for the same reason.

### A fixture that cannot be lit, and one that can

`data/survey.gty` is built from *value* noise -- a random height at each
lattice point, interpolated with smoothstep. Smoothstep exists to meet its
neighbor smoothly, and it does that by having zero derivative at both ends.
So the surface is flat along every lattice line, in both directions,
everywhere in the raster.

Color that and it looks like a survey. Light it from the side and the flat
lines light differently from their surroundings, and the generator's grid
appears across the picture as creases about forty-five pixels apart. It looks
exactly like a bug in the shading, and the only way to be sure it is not is to
render the same view from a fixture built differently.

So `mkraster --pattern relief` exists: the same survey, from *gradient* noise,
which puts a random slope at each lattice point rather than a random height,
so nothing is forced flat anywhere. Quintic smoothing on top -- zero first and
second derivative at the ends -- so a slope renderer finds no edges the data
does not have. Rendered at the same size and the same 1:1 zoom, the creases
are gone.

`survey` is deliberately unchanged. Every payload size, color count and
compression ratio in this file and in `ROADMAP.md` was measured on it, and
quietly changing what that word generates would leave a shelf of figures that
no longer describe anything. `tools\mkdata.ps1` makes both.

The rule this is an instance of: a fixture is a measuring instrument, and an
instrument with a defect in the quantity being measured is worse than no
instrument, because it produces confident wrong answers.

### Two copies of the suite at once

The suite writes its fixtures under fixed names -- `gty_test_*.gty` and
friends -- in whatever directory it was started from. Fine once, wrong twice.
Two copies of `tests.exe` running together write and remove each other's
files, and what comes out is a scatter of failures in whichever run lost the
race, in files neither run has touched.

That was not hypothetical: it happened while four agents shared this tree, and
one of them reported it as pre-existing rather than something it had caused,
which was right. A failure that belongs to another process is the most
expensive kind to read, because every instinct points at the code in front of
you.

The fixture names are not the thing to fix. There are over a hundred of them
and several are compile-time concatenations -- `"open " TMPFILE2`, `BASE
".dat"` -- so making them run-time values would touch every suite to solve a
problem none of them has. `tests.exe` now creates `geotty-tests-<pid>`,
enters it before the first test and removes it after the last. Not one fixture
name changed.

Measured against the failure it exists to prevent. Two suites started
together, with the change:

    264991 checks, 0 failures
    264991 checks, 0 failures

and with `enter_scratch()` disabled:

    264716 checks, 35 failures
      FAIL tiff container:889  gty_raster_estimate_range(r, ...

-- and three fixtures left in the repository afterward, which the change also
stops. The directory is only removed when it is empty, so a test that forgets
to clean up now says so by name instead of leaving litter that looks like part
of the project.

## Driving the mouse

Mouse reporting was the last part of the terminal layer that had never been
driven by anything but a hand. The unit tests feed synthetic SGR byte
sequences to the parser, which proves the parser and nothing about whether a
click on Windows survives ConPTY at all -- and Kitty graphics and Sixel do
not, so the question was open rather than obvious.

`tools\mousecheck.ps1` answers it, and takes no photograph. A photograph is
the right evidence for "did it draw"; it is the wrong evidence for "what did
the terminal send", which is text and should arrive as text. `termcheck
--report FILE` writes the cell size, the terminal's name and every input it
decoded, and the checker reads that.

    tools\mousecheck.ps1                 # WezTerm
    tools\mousecheck.ps1 -Terminal wt
    tools\mousecheck.ps1 -Terminal mintty

`shot.ps1` gained `-Click "X,Y"` -- several separated by `;`, and
`X,Y,wheelup` / `X,Y,wheeldown` -- in the window's own pixels, so a coordinate
written into a check still means the same place when the window opens
somewhere else. The system cursor really moves, because that is the only path
that reaches a terminal emulator: none of them accept a synthesized
`WM_LBUTTONDOWN` from outside. It is put back afterward.

Three clicks: an origin, one moved in x alone, one moved in y alone. That
tests the obvious thing -- a click arrives, and moving right moves the column
and not the row -- and one less obvious one. The difference in reported cells
over a known number of screen pixels **measures the terminal's real cell**,
which is not always the cell it reports:

| terminal | reports | measured from the mouse | ratio |
|---|---|---|---|
| WezTerm 20240203 | 22x43 | 21.8 x 45.7 | 0.99 x 1.06 |
| mintty 3.7.1 | 9x17 | 9.0 x 16.8 | 1.00 x 0.99 |
| Windows Terminal | 10x20 | 13.8 x 29.1 | **1.38 x 1.45** |

That is the third independent sighting of Windows Terminal's nominal cell,
through a channel that has nothing to do with the first two: not the image
geometry, not the reported pixel size, but where a click says it landed. And
it is the one that matters for input, because the reported cell and the mouse
column are multiplied together on the way to a framebuffer pixel. They cancel
today -- Windows Terminal scales a Sixel image by the same 1.4 -- which was
confirmed by clicking on a known place in the raster with `--gfx sixel` and
reading the position back: 537075.86 6961158.62 against 537070 6961027
measured off the photograph, within the width of the edge estimate. If either
half ever changed alone, the probe would land in the wrong place, and this is
what would notice.

A click is quantized to a cell, so crossing N cells measures the cell to about
one part in N. The tolerance is computed from N rather than assumed: the first
version used a flat 5% and cried wolf about WezTerm, whose seven rows of
vertical travel cannot measure better than a seventh. Seven rows is not
laziness -- WezTerm's cell is 43 pixels tall and its window is already as tall
as the screen.

Two harness faults surfaced while writing it, both worth keeping fixed:

- `shot.ps1` reported "could not bring the window to the foreground" when the
  window had *gone*. The raise cannot succeed and never will, and the cause is
  almost always the command -- a bad argument, a quoting mistake, a missing
  exe. It now says so, and names the command to run by hand. That message
  found the next fault in one run
- which was that a quoted path inside `-Command` comes out of `cmd /c` with
  its quotes nested, so the program never started. The report path goes
  through `GEOTTY_TERMCHECK_REPORT` instead, the same way `matrix.ps1`
  already hands `GEOTTY_LOG` down
- and sending `q` to a program whose job is to quit used to be an error,
  because the capture came afterward and the window had gone. That is the run
  doing what it was asked; it now says "no capture taken" and exits 0

### Being interrupted

The viewer installs a console control handler so that being interrupted still
puts the terminal back -- leaves the alternate screen, shows the cursor, turns
mouse reporting off. The damage it prevents outlives the program, so it is
worth more than an assurance, and it had never been fired by anything but
hope.

It cannot be fired from outside in the ordinary way. `SendKeys` delivers the
*keystroke* Ctrl+Break to a window and no terminal here turns that into a
console control event; the photograph of that attempt shows geotty still
running, unbothered. So `tools\interrupt.c` asks Windows directly: let go of
its own console, attach to the target's, raise `CTRL_BREAK_EVENT`. It takes a
process id or an image name -- a name, because the alternative is a script
finding the number and passing it through `cmd /c`, which has broken this
harness twice already. When several processes share a name it takes the newest
and says so, since interrupting last week's leftover and reporting it as this
run is the failure that would look like success.

`shot.ps1` gained `-Run` for it: a command run on *this* machine after the
wait and before the photograph. `-Keys` and `-Click` reach the program through
the terminal; `-Run` reaches it any other way.

    tools\shot.ps1 -Terminal mintty -Command "build\geotty.exe data\survey.gty" `
                  -Wait 4 -Run "build\interrupt.exe geotty.exe" -Out int.png

The handler works. In mintty the screen after the break is normal -- cmd's
`^CTerminate batch job (Y/N)?` on a clean screen, cursor visible, no raster,
no alternate screen. In Windows Terminal it is `^C` and `[process exited with
code 3221225786 (0xc000013a)]`, which is `STATUS_CONTROL_C_EXIT`, on an
equally clean screen.

In WezTerm there is nothing to photograph: the break ends the `cmd /c` that
was started, and WezTerm closes its window when its command exits. That is not
coverage, and is not counted as any. `shot.ps1` reports "window closed after
-Run; no capture taken" and exits 0, which is the run doing what it was asked.

One thing this found that had nothing to do with interrupts: `shot.ps1` had no
explicit exit status, so it handed back whatever the last native command
returned. With `-Run` that is somebody else's program, and a capture that
succeeded reported 58 -- which any caller checking the status would have read
as a failed photograph.

### Driving the keyboard

`tools\keycheck.ps1` is the other half of the same idea: `mousecheck` asks
whether a click arrives, this asks whether a *modifier* does. It sends ten
real keystrokes into a real terminal and reads back what `termcheck --report`
decoded.

| sent | WezTerm | Windows Terminal | mintty |
|---|---|---|---|
| `a` | `key a` | `key a` | `key a` |
| Ctrl+A | `key C-a` | `key C-a` | `key C-a` |
| Left | `key LEFT` | `key LEFT` | `key LEFT` |
| Ctrl+Left | `key C-LEFT` | `key C-LEFT` | `key C-LEFT` |
| Shift+Left | `key S-LEFT` | `key S-LEFT` | `key S-LEFT` |
| F1, Home, PageDown, Tab | all | all | all |
| **Alt+A** | `key M-a` | `key M-a` | **`key a`** |

Everything arrives everywhere except Alt in mintty -- and what arrives there
is not *nothing*, it is the bare letter with the modifier gone. That is the
worst of the three possible outcomes. A key that does nothing is a puzzle; a
key that quietly does something else is a bug report nobody can write, because
in this program `a` stretches the contrast and the user pressed Alt+A.

Nothing binds Alt today, and the comment above the key table in `help.c` now
says why nothing should. That is the durable half of this finding: a table of
measurements in a document is a fact, and a sentence where the next binding
would be written is a rule.

A missing modifier does not fail the check. A terminal is entitled to keep
Alt+F for its own menu, and calling that a defect in this program would be
wrong. What does fail it is the floor -- a letter, a bare arrow,
control-and-a-letter -- because without those there is no keyboard at all.

### The wheel, and the point it keeps still

`:h motion` says zooming keeps the point under the mouse fixed, and
`test_mouse` has always checked that arithmetic -- feeding the parser
`ESC [ < 64 ; 20 ; 10 M` and asserting the raster point under the cursor comes
back to the same screen pixel. What no test could reach is whether a real
wheel notch in a real terminal ever gets that far.

It does. Two wheel-ups at the same window pixel, photographed before and
after:

    L4 1:69.9   532545.74 6952213.33 = 62.0535
    L4 1:34.9   532545.74 6952213.33 = 62.0535

The scale halves -- two steps of the square root of two -- and the position
and the value under the cursor are identical to the last digit. Nothing was
changed as a result; this is the check passing.

One thing that looked wrong and was not: wheeling *out* with the cursor
outside the raster moved the easting while the northing stayed put. That is
the zoom-out clamp -- "zooming out stops once the dataset is an eighth of the
screen", and the clamp moves the center -- not a failure of the fixed point.
The fixed point is a property of the zoom, and the clamp is a separate rule
applied after it.

### How long each answer takes, and who actually answered

Every probe reply is timed from the query going out, and the numbers say
something the capability flags cannot: *who replied*.

| | DA1 | XTVERSION | pixel size |
|---|---|---|---|
| WezTerm | 0.0 ms | 24.5 ms | 24.5 ms |
| mintty | 0.0 ms | 14.5 ms | 14.6 ms |
| Windows Terminal | 0.1 ms | never | **0.1 ms** |

A reply in a tenth of a millisecond did not reach a terminal. So on Windows
**DA1 is answered on the way out, by ConPTY, from its own screen model** --
which the code had asserted in a comment for a long time and never measured.
And in Windows Terminal the *pixel size* is answered there too, which is a
better account of the nominal 10x20 cell than "Windows Terminal reports it
wrongly": the question never gets there. `:h terminal` said the wrong thing
about that and now says the measured one, because the difference decides
which project a bug report should go to.

It also found a defect. A locally-answered DA1 was starting the 120 ms grace
that exists so a terminal answering DA1 and nothing else does not cost the
whole budget -- and since ConPTY answers DA1 instantly and always, that grace
started at once, every time, capping the budget for the terminal's own replies
at 120 ms rather than the 250 it was given. Locally invisible: 38 is
comfortably under 120. Over a link with a round trip longer than the grace it
is not, and the cell size and the name never arrive at all -- the frame laid
out against the fallback guess, the terminal unidentified for the color depth
too. That is the ssh case, characterized without an ssh session.

A DA1 that comes back in under five milliseconds is now taken as evidence
about the emulator and none about the terminal, and does not shorten
anything. One that did travel is a measurement of the link, and its round trip
times three is the allowance given to replies that were sent before it. The
cost is that a terminal answering DA1 alone now waits the full 250 ms rather
than 120; the common case is unchanged, still exiting at 25 ms with both
answers in.

The limit that remains, stated rather than discovered later: a link whose
round trip exceeds the 250 ms budget still loses the cell size, and falls back
to the guess. That is honest -- `:stats` says the answer was not measured --
but it is a limit.

### Checking the caveat the documentation kept telling people to check

The README has said for a long time that `enable_kitty_graphics` is not on by
default in WezTerm and should be set "before concluding it is blocked". Good
advice to give a reader, and the project had never taken it -- so every
measurement of Kitty graphics might have been taken with the protocol
switched off at the far end, and the whole conclusion with it.

`shot.ps1 -TermConfig KEY=VALUE` passes settings to the terminal itself, so
this is now a photograph rather than an argument:

    tools\shot.ps1 -Terminal wezterm -TermConfig "enable_kitty_graphics=true" `
                  -Command "build\geotty.exe data\survey.gty --gfx kitty"

With the protocol explicitly enabled, the APC round trip is still unanswered
and the frame still measures 0.01% of the window colored. The conclusion
stands, and now stands on evidence.

The control matters as much as the result. A setting that was quietly ignored
would produce exactly the same photograph as one that applied and did not
help. Misspelling the key -- `enable_kitty_grafix` -- makes WezTerm refuse to
start at all, and no window appears; so a window appearing is proof the key
was accepted. Without that check this measurement would have been worth
nothing.

### Why no private mode can be capability-checked on Windows

`CSI ? <n> $p` -- DECRQM -- asks a terminal whether a private mode is set, and
the reply says 1 for set, 2 for reset and **0 for "I do not recognize that
mode"**. It is the obvious way to find out whether a mode one has just
switched on actually took, and on Windows it does not work at all.

Asked for mode 1016 -- pixel mouse reporting -- immediately after setting it:

| | reply | when |
|---|---|---|
| WezTerm | `ESC[?1016;0$y` | 0.7 ms |
| Windows Terminal | `ESC[?1016;0$y` | 0.9 ms |
| mintty | `ESC[?1016;0$y` | 0.6 ms |

Three terminals, one answer: *not recognized*. And it is false for two of
them -- WezTerm and mintty both honor 1016, measured by clicking and reading
the coordinates back. The timings say who is lying: under a millisecond is the
ConPTY timescale, not the terminal's, which is 15 to 32 ms for a reply that
travels. **ConPTY answers DECRQM itself, and answers "no" whatever the truth
is.**

That is the third query found to be answered on the way out, after DA1
everywhere and the pixel size under Windows Terminal, and it is the one with
the widest consequence: *no* private mode can be capability-checked on
Windows. Anything beyond the modes ConPTY itself implements has to be decided
some other way -- which is why this program decides by name, and why the
terminal's own answer to XTVERSION is worth as much as it is.

Worth writing down for anyone building something similar, because the failure
is quiet: the query is answered, promptly, in the right format, with the wrong
answer.

## What typing a command costs, and what pasting one loses

Reported from use, and the report was right twice over: "responsiveness to
typing ':' is too slow, and the typing in the command line is noticably
laggy. Not major lag, just barely too slow." And separately, "support for
pasting content into the command line should be supported."

Measured before believing either, in WezTerm on a 1760x989 viewport of
`22103_k_a1.grd`, with `GEOTTY_FRAME_LOG_MS=0` so that every frame is
logged, and characters posted to the window one at a time 220 ms apart:

    tools\shot.ps1 -Command "set GEOTTY_LOG=type.log&& set
      GEOTTY_FRAME_LOG_MS=0&& build\geotty.exe 22103_k_a1.grd"
      -Wait 3.0 -Post ":cmap turbo" -PostGapMs 220

Eleven characters drew six full frames and five coarse ones:

    53.5 ms (render 12.5, encode 18.3, write 22.7 of 2269 KB)
    82.4 ms (render 27.4, encode 31.7, write 23.3 of 2269 KB)
    101.5 ms (render 29.4, encode 39.8, write 32.3 of 2269 KB)

-- the raster re-rendered and 2.2 MB re-transmitted per keystroke, to change
one character on the bottom row. The second half of that is the part the
report calls lag and a profiler would not: the coarse-while-moving rule reads
exactly these frames, so it fired, and the picture dropped to half resolution
while a command was being typed and re-sharpened at every pause.

Afterward, thirty-four characters drew **one** frame, and that one is the
window activation rather than a keystroke -- posting eleven and posting
thirty-four both produce it, once.

**The harness lied here too, and it lied in the direction of the program.**
The photograph after the change read `:cma ce2 and moe tng hee` for a posted
`:cmap cet-r2 and more typing here`, which reads exactly like a program
dropping input. It is `-Post`: the baseline photograph, taken before any
change, reads `:cma bo` for a posted `:cmap turbo` -- four of eleven lost
against ten of thirty-four. `shot.ps1`'s own header says posted keys can
miss. Count what the *log* says, and use the photograph only to see that
the picture and the line are both there.

### The paste, end to end

`-Post` cannot test a paste at all: it delivers one `WM_CHAR` per character,
where a paste is one write of the whole string to the pty. `shot.ps1` runs
its terminal under its own `--class`, which is a separate WezTerm instance
that `wezterm cli` cannot reach, so the route is a pane of one's own:

    $pane = wezterm cli spawn --new-window -- build\geotty.exe FILE
    wezterm cli send-text --pane-id $pane --no-paste ":e <295 characters>"
    wezterm cli send-text --pane-id $pane --no-paste "`r"
    wezterm cli get-text  --pane-id $pane
    wezterm cli kill-pane --pane-id $pane

Two things this establishes that a unit test cannot. WezTerm delivers a
paste as ordinary bytes -- geotty asks for no bracketed-paste mode, and does not
need one. And the whole string arrives: the path repeated a 31-character
segment nine times, and the log's `command:` line, which is written before
anything else can shorten it, has all nine. The status line shows only 80
columns of it and ends in `>`, which is why the log is where to look.

It did not arrive before. `gty_input_feed` holds 256 bytes and, given more in
one call, keeps the tail and discards the head -- right for a keyboard, where
a burst that size is a stuck key, and exactly wrong for a paste, which is
where the beginning of the path lives. 295 characters arrived as the last
256. The prompt itself then held 128 bytes against `gty_app_command`'s 512,
so a command that could be run from `--cmd` could not be typed.

**Not established.** Whether Windows Terminal and mintty deliver a paste the
same way. There is no reason to think they differ -- none of the three is
sent a bracketed-paste request, so all three have only ordinary characters to
send -- but it was measured in WezTerm and nowhere else. `wezterm cli` is
what made the measurement possible, and the other two have no equivalent.

## Asking the terminal instead of looking at it

`termcheck` shows a picture and leaves a human to judge it. `passthru` does
not need one:

    build\passthru.exe

It measures two things and prints them. First, whether each class of escape
sequence survives the round trip -- CSI, OSC, DCS and APC each have a query
with a defined reply, and each is followed by a DA1 fence. DA1 travels as CSI,
which is known to arrive, so a fence that answers when the query did not
proves the terminal was reached and the sequence was not. That separates
"dropped somewhere in the middle" from "the terminal is just slow".

Second, it repeats an image draw at five sizes, because a protocol that draws
a small image and not a large one has a length limit rather than a support
problem -- and a length limit is fixable by chunking.

**Its cursor verdicts run in one direction only.** They work by homing the
cursor, drawing without the flag that suppresses cursor movement, and asking
`CSI 6n` where the cursor ended up. A cursor that *moved* is proof the image
was decoded and given room -- nothing else moves it, and that direction is
sound. A cursor that stayed is no evidence either way: on WezTerm the iTerm2
image reports a cursor that stayed put, and photographs of that terminal show
it drawn perfectly.

The tool used to print "never draws: this protocol is unavailable here" on
that reading, which is a false statement about a working protocol and is
worse than no measurement. It now reports the movement it measured, says
which way the inference runs, and names that counterexample in its own
output. For Sixel the cursor and the photograph have agreed everywhere this
has been run; for APC and OSC images, use `shot.ps1` and look.

The report also flags `[WRITE TRUNCATED]` if the payload never fully left the
process, which otherwise looks exactly like a terminal ignoring it.

## Checking the terminal by hand

The terminal layer is the one part that cannot be tested without a terminal.
`termcheck` exists so that a display problem can be pinned on a layer instead
of guessed at:

    build\termcheck.exe
    build\termcheck.exe --gfx sixel

It reports the cell grid, the cell size in pixels, what the terminal said when
asked about its capabilities, the name the terminal gives for itself, and its
reply to each image it draws. It then draws a test pattern and echoes every
decoded keypress and mouse event. Press `q` to quit.

The name comes from XTVERSION rather than from the environment, so it is the
one line here that survives being pasted into a bug report: `TERM_PROGRAM`
describes the machine the report was written on, and this describes the
terminal that answered. It is printed in full when `termcheck` exits, and
shortened on the status line while it runs.

Unlike `geotty`, it never switches backend on its own: the point is to show what
the terminal actually said.

Read the two report lines first — they decide whether the rest is worth
looking at:

Press `g` to cycle Kitty, Sixel and half-blocks in one run -- the quickest way
to find which protocol actually reaches this terminal.

- **`kitty: yes`** — the protocol reaches the terminal. If the test
  pattern is still missing, the fault is ours, and the *reply to the last
  drawn image* line says which key the terminal objected to.
- **`kitty: NO -- terminal replied, but not to the image query`** — the
  terminal is answering queries, so the graphics query was seen and declined.
  Either it has no Kitty support or something between us and it is eating APC
  sequences. On Windows that something is ConPTY. Check the `sixel:` field on
  the same line and press `g` to try it.
- **`kitty: NO -- terminal replied to nothing at all`** — nothing is
  getting back, so the pixel-size query will have failed too and the cell size
  is a guess. Check that this really is a terminal and not a pipe.

If the query succeeds, the pattern should show:

1. **An orange border on all four sides.** A missing edge means the image is
   being clipped or mis-sized.
2. **Eight color bars** across the top, in order: white, yellow, cyan,
   green, magenta, red, blue, dark gray.
3. **A wedge of checkerboards** below them, squares halving from left to
   right: 16, 8, 4, 2, 1 pixels. Read off where they stop resolving — that is
   the backend's real resolution. Kitty and Sixel should hold all five.

   The text backends hold all five too, which looks wrong and is not: a
   checkerboard of single pixels is *exactly* what two colors in a cell can
   express, so it is the one pattern a mosaic grid reproduces perfectly. The
   wedge measures whether the terminal is scaling the image, which is what it
   was written for; it does not rank the text grids against each other. What
   separates those is how many pixels there are in the first place, and
   termcheck's own header line says so directly -- photographed at 80x24
   cells, `quadrant` reports `image 160x38` where `ansi` reports `image
   80x38`. Blurring in the coarse bands means the terminal
   is scaling the image; a moiré pattern means the cell size is wrong.
4. **The pixel-size query is answered.** If it is not, the cell size falls
   back to 10x20 and the aspect ratio will be wrong. This query is separate
   from the graphics one and can fail on its own.
5. **Keys decode correctly.** Arrows, shift-arrows, Ctrl combinations, page
   up and down, function keys, and a bare Escape (which should appear only
   after a short pause).
6. **Mouse reporting works.** Moving, clicking and the wheel should all
   appear on the input line.

Then the viewer itself:

    .\tools\mkdata.ps1
    build\geotty.exe data\survey.gty

- The dataset appears immediately, filling the window, with the nodata hole
  visible in gray.
- `hjkl` pans smoothly, `5j` moves five steps, `.` repeats, and Ctrl-F
  moves a whole page.
- `+` and `-` zoom about the center; the status line's coordinate readout
  tracks the center.
- `gg` returns to the full extent from anywhere.
- `c` cycles colormaps without flicker.
- **Resize the terminal window** while it is running. The image should
  re-fit, and nothing should be left behind on screen.
- `q` quits and leaves the terminal in a sane state: prompt visible, echo
  working, cursor showing, no stray colors.

The last point is worth repeating deliberately, including quitting from
inside the command line and while the mouse is held down.

## A place is not a pixel

The readout answers for the pixel under the mouse. With no mouse it answered
for "the pixel at the middle of the window", and an even window has no such
pixel: it took the one past the middle, whose center is half a pixel on. At
1:1 that is half a sample. So `--goto 0,90 --zoom 1` on an NCEP temperature
grid, a place that is exactly a sample's center, printed -29.2428 at
`2.5 87.5`. The sample asked for holds -28.1347. The value and the position
agreed with each other, which is why nobody noticed.

Found on 24 December 2026 by comparing real files with GDAL, after half a
million checks had passed over it. Now the middle of the view is a place, and
the sample holding it answers. A mouse still answers for its pixel.

The manual had two of the wrong numbers in it, checked on every run against
the program that had made them. And `--goto` off the data printed `--` as
promised only because the overshoot fell outside, at three corners of four.
It is asked for now.
