# Architecture review at the first objective

`AGENTS.md` says to stop and evaluate when the first objective is met, before
adding features. It is met: on Windows 11, `geotty survey.gty` — and now
`geotty survey.tif` — opens a raster larger than RAM, pans and zooms from the
keyboard and the mouse, inspects values and coordinates, changes the color
scale, survives a resize, stays responsive while reading, and quits cleanly.

This is the evaluation. It is meant to be read again later, so it records what
was found rather than only what was changed.

## What the shape of the code says

    src/          9,800 lines           tests/     4,300 lines

    app/        1,300   state, keys, commands, panels, the loop
    data/       2,500   raster model, .gty, TIFF, GeoTIFF, tile cache
    render/       730   resampling, color, framebuffer, overlays
    terminal/   1,100   raw mode, VT input, five graphics backends
    util/       1,000   buffers, base64, PNG, inflate, deflate, LZW, log
    geo/          650   geotransform, extent, projections
    platform/     540   files, threads, timers, console, Windows
    ui/           260   viewport mathematics

> **Since:** ERS and Geosoft readers, contours, a coordinate grid and a local
> frame, hillshading, ternary images, half-resolution frames and a dozen
> checks later, it is
>
>     src/         23,500 lines           tests/    15,600 lines
>
>     app/        8,100   data/       5,700   render/     3,000
>     terminal/   2,300   util/       1,700   platform/     900
>     geo/          900   ui/           350
>
> Two and a half times the source and three and a half times the tests. The
> proportions have held -- `data/` is still where the world's complexity
> lives -- with one exception: `app/` has gone from an eighth of the source
> to a third, and is now the largest directory. That is the growth this
> section predicted, arriving from features rather than from a second pane.

The dependency direction holds with no exceptions: nothing above `platform/`
includes `windows.h`, `geo/` depends on nothing but itself, `ui/` on nothing
but `util/`. The one inversion is `util/log.c` calling `gty_time_ns`, which is
deliberate and documented — a timestamp is the whole point of the file.

> **Since:** that inversion is wider. `util/log.c` now calls `gty_file_create`,
> `gty_file_pwrite` and `gty_file_close` as well, because `fopen` on Windows
> reads the process code page rather than UTF-8, so `:log 地質.txt` wrote a
> mojibake file and reported success. Going through the platform layer is the
> only way to open a file by the name the user gave. The direction is the same
> one already argued for -- the file exists to write a file, and it cannot do
> that portably without the layer that opens files -- but it is three names
> now rather than one, and the other checks above still hold with no
> exceptions.

The proportions look right for what this is. `data/` being the largest is
correct: file formats are where the world's complexity actually lives, and
`geotiff.c` at 810 lines is the price of reading what other people write.

## What is genuinely wrong, and what was done about it

Four things came out of reading it rather than running it. All four are fixed
in the commit this document arrived with.

**A data race on the band.** `:band N` changed the raster's current band and
*then* destroyed the tile cache. Between those two statements a reader thread
could be inside `read_tile` using the field being written. The fix is
ordering: destroy the cache first, which joins the workers, and only then
change the band. The same ordering was wrong at startup and is now right for
the same reason. Nothing observable was broken — an `int` write does not tear
on any machine this runs on — but it is the kind of thing that stops being
harmless the moment somebody adds a second field.

**The render options were built twice.** `draw_frame` and `gty_app_write_png`
each assembled their own `gty_render_opts`, which is a slow way of arranging
for an exported image to stop matching what the user was looking at. One
function now, used by both.

**Failure paths in `gty_app_open` leaked.** An unknown colormap returned -1
with the raster and the cache still allocated. The process is usually about to
exit, so nothing was ever observed, but a test that opens a hundred bad files
should not grow by a hundred rasters.

**The command prompt was ASCII-only.** A path with an accent could be opened
from the command line and not typed at `:`, which is exactly the sort of
inconsistency that makes a program feel unfinished. The parser already hands
over codepoints; the prompt now encodes them back to UTF-8, and backspace
removes a character rather than a byte.

## What is not wrong but will be

**`app/app.c` is 1,300 lines and does four jobs**: state, the key bindings,
the command vocabulary, and everything that draws. It is still navigable, and
splitting it now would be restructuring for a feature that does not exist. But
it is where a second pane will hurt, and the seams are already visible —
commands (230 lines), input handling (260), drawing (270). When splits arrive,
that is the file to divide, and the division is obvious enough that it does not
need designing in advance.

> **Since:** it reached 2,300 lines — region mode, the histogram, the manual
> and the message ring — and was divided along the drawing seam, which was the
> narrowest of the three. `draw.c` (660 lines) reads state and writes pixels
> and characters; `app.c` (1,660) owns the state and everything that changes
> it. The seam is nine names in `internal.h`, seven one way and two the other,
> and that count is the test of whether it was put in the right place. The
> other two seams were measured and rejected: commands would have needed
> fourteen names, because commands mutate state and drawing does not.
> Test count before and after: 247,113 both times, which is the evidence it
> was a move rather than a rewrite.
>
> **Since, again:** the seam is twenty-six functions and four constants, not
> nine. `internal.h` says of its own list that "if it starts growing, the
> split is wrong rather than merely inconvenient", so by the criterion this
> project set itself, that is a finding rather than a shrug.
>
> Three of the twenty-six are not coupling and should be read separately.
> `gty_want_coarse`, `gty_want_refine` and `gty_status_wanted` are pure
> predicates over a few scalars, with the four constants that go with them;
> they are shared the way `util/` is shared, and they live here only because
> there was nowhere else to put them. Lifting them into a unit of their own
> would leave twenty-three, which is the honest number: still two and a half
> times what the split started at.
>
> What the twenty-three say about where the next seam is: nine are drawing
> that app.c asks for (`draw_frame`, `relayout_view`, `render_help`,
> `info_text`, `status_text`, `region_box`, `line_samples`, `shade_text`,
> `log_stats`), and fourteen are state that draw.c reads (`swipe_column`,
> `probe_readout`, `ensure_shade`, `save_dataset` and the rest). The
> asymmetry is the same one the original split found and rejected commands
> for: drawing does not mutate, so the nine could move behind a narrower
> interface than the fourteen. Nobody should act on that until a second pane
> makes it pay -- the point of writing it down is that the measurement was
> taken, not that a refactor is due.
>
> **Since, a third time:** twenty-six was the wrong number too, and wrong in
> the direction that flatters nobody -- it was counting the file rather than
> the seam. Seven of the twenty-six are never called across it. They are
> declared in `internal.h` so a test can reach them without a terminal:
> `auto_backend`, `gty_want_coarse`, `gty_status_wanted`, `help_is_live`,
> `probe_readout`, `status_text` and `info_text`, each used only inside the
> file that defines it. An eighth, `shade_text`, was not even that: nothing
> outside `draw.c` had ever called it, tests included, and it is now `static`.
>
> So the seam is **eighteen** names -- ten of app.c that draw.c calls, eight of
> draw.c that app.c calls -- against nine at the split. Twice, not three times.
>
> The header now carries the two lists separately and says which measure is
> which, because reading them as one is how it came to look twice as wide as
> it is. The previous entry's division into "nine drawing, fourteen state" was
> drawn from the same bad list and is wrong in its particulars: `status_text`,
> `info_text` and `shade_text` are named there as drawing app.c asks for, and
> app.c asks for none of them. The asymmetry it describes survives -- drawing
> does not mutate, state does -- but the numbers to act on are ten and eight.
>
> **Since, a fourth time,** 28 August 2026, after `buffer.c` arrived and the
> panels were made one pager with a cursor. `internal.h` owns the count and
> now states the rule with it -- every function declaration between one
> banner and the next, comments removed, the two externs and the readout
> struct's fields left out. By that rule: **seventeen** at the seam,
> **sixteen** on the test-only list, and **four** more between `app.c` and
> `buffer.c`, which is a third crossing of the same kind.
>
> The eighteen above and today's seventeen do not decompose into each other
> and neither entry recorded its rule, which is why one is stated now.
>
> The number worth having is not any of those three: it is that the panel
> work added four names and **all four landed on the list that is not a
> seam** -- `help_line`, `help_yank_text`, `panel_home`, `draw_status_frame`,
> each used only inside the file that defines it and declared so a test can
> reach it without a terminal. Twelve became sixteen; seventeen stayed
> seventeen. Separating the two lists was done on the argument that they
> measure different things, and this is the first change that could have
> shown the argument to be decoration. It did not.

**Nothing in the app is per-pane yet.** View, colormap, contrast, marks,
readout mode, the raster and the cache are all fields of `gty_app`. A second
pane wants the first six per pane and the last two shared or not depending on
whether the panes show the same file. That is the real content of the "splits"
work, and it is a data-layout question rather than a widget question — which
is the argument for having no widget tree.

**The cache cannot be invalidated.** Changing the band remakes it, which
costs the resident tiles. Fine at the frequency a band changes; wrong if
anything else ever needs to invalidate.

## What the tests cover, and what they do not

Two hundred and forty-six groups, 491,531 checks, run under two compilers and
the address sanitizer. Covered directly: view mathematics, geotransforms,
projections against PROJ, the raster model, `.gty` round trips, the tile cache
under eviction and with workers, color mapping, the renderer, the input
parser, the TIFF container, GeoTIFF end to end, inflate, deflate, LZW, damaged
files of two formats, and the key bindings driven through the real parser.

> **Since,** 7 September 2026: 245 groups and 491,870 checks. The two
> numbers above are left as they were written, which is what the last
> section of this file promises; the correction is that the group count was
> never 246. `grep -c gty_test_group tests/*.c` counts the definition in
> `test_main.c` along with the calls, and that is how it was taken. A run
> prints 245 names.
>
> Two things the checks could not see at all have since been fixed and are
> worth knowing here rather than in a commit: the suite's own verdict
> depended on the shell it was started in -- 133 of these checks name a
> color escape byte for byte, and the depth came from `TERM` -- and
> `gtybench` measured the gridded wrapper rather than `gty_render_vector`
> when it was handed a survey, so the one open performance item about
> vector drawing could not be measured with anything in the tree. Both are
> in the commit "Six things that were wrong, and the two benchmarks that
> could not see them".
>
> **Since, again,** later the same day: 253 groups and 492,091 checks. The
> group count is taken the way the note above says it must be — a run prints
> one line per group, and 253 lines agree with 254 `gty_test_group`
> occurrences less the definition in `test_main.c`, which is the arithmetic
> that was got wrong when this said 246.
>
> Eight groups arrived and what they cover is the interesting part: three of
> them name code that already existed and had never been asked anything.
> `gfx_sixel.c`, `gfx_iterm.c` and `gfx.c` are 573 lines and are how every
> pixel reaches a screen, and between them they had no mutations at all — so
> the list above, which names "the TIFF container" and "GeoTIFF end to end"
> among what is covered directly, was true about the readers and quietly
> silent about the writers.
>
> Three of those backend tests turned out to be measuring nothing, and the
> code was right in every case: a group that never named itself, so fifty
> checks were counted under another group's name; a palette-overflow case
> whose image had exactly 256 distinct colors against a limit of exactly
> 256, so the reduction never ran and the result was compared with nothing;
> and a decoder that skipped the one field a terminal sizes the picture by.
> `docs/TESTING.md` has all three with their numbers.
>
> One thing this section could not have said before and can now: **`main.c`
> is not in these 492,091 checks at all.** It is compiled into `geotty.exe`, and
> `tests.exe` links `gty_core` and the test files. What covers it is
> `tools\exitcheck.ps1`, 83 checks driving the binary from outside, and
> `mutate.py` now refuses a mutation file naming a source the suite cannot
> reach rather than reporting it uncaught.

Not covered by automated tests, and unlikely to be:

- **`platform/windows/`** — threads, files, the console. Exercised constantly
  through everything else; nothing tests it directly.
- **`terminal/term.c` and the graphics backends against a real terminal.**
  This is what `tools/shot.ps1` is for, and the answer is photographs rather
  than assertions. The bytes each backend emits *are* checked.
- **Anything about how it looks.** Three defects this month were found by
  looking at a picture and would not have been found any other way: a legend
  that vanished on the sextant grid, a panel that wrote onto the status line,
  and a help screen too wide for an ordinary window.

## What the measurements say

| | Budget | Now |
|---|---|---|
| Startup to first frame | < 200 ms | instant on a 21 GB file |
| Render stage, cached | < 16 ms | 3-6 ms small, 10-12 at 2640x1419 |
| Whole frame, WezTerm | < 16 ms | **65 ms**, 17.5 at half detail |
| Whole frame, Windows Terminal | < 16 ms | 20-21 ms |
| Whole frame, mintty | < 16 ms | 1.6-2.2 ms |
| Frame, cold at 1:1 | < 20 ms | 8-9 ms, resolved by 17-18 |
| Deflate GeoTIFF, cold | < 20 ms | 6.5 ms, resolved by 40 |
| Memory, panning a 21 GB raster | cache budget | 53 MB peak of 256 |

The second row is a correction, and the reason it is worth spelling out is
that the first version of this table did not have it. "Frame, cached: 3-6 ms"
measured the *render stage* -- coloring samples into a framebuffer, which is
what a headless benchmark times -- and called it the frame. A frame is three
things: render, encode, write. Split in the log, at 120x34 cells of 22x43
pixels in WezTerm, they are 10, 17 and 38 milliseconds. Sixty-five, not four,
and the budget missed by four times rather than met by three.

The write is three fifths of it, and is the bytes going through the pipe
rather than the terminal's work with them -- measured against a control, an
inline image and an OSC of the same size that the terminal discards cost the
same at every size. So the frame follows the framebuffer, and the framebuffer
is the window in cells times the cell in pixels. That is why the three
terminals differ by a factor of thirty with the same code: WezTerm reports a
real 22x43 cell, Windows Terminal a nominal 10x20 whatever the font, and a
text backend defines its own.

Half-resolution frames while the view is moving bring the worst case to 17.5
ms, and are drawn only above 24 ms so the other two terminals never give up a
pixel. That is the budget approached rather than met, and it is honest to say
so: the one place this program does not hit its own number is a large window
in a terminal with a large cell.

The other row outside its budget is the last stage of a compressed GeoTIFF,
and it is decompression of cold tiles. The first frame never waits for it, so
the viewer stays responsive; it is the price of the format.

## The judgment

The architecture has not needed rescuing. The layers held while three file
formats, two compressors, five graphics backends and a projection library were
added underneath them, and none of that reached the parts above. The two
decisions that paid best were the narrowest ones: `gty_raster` exposing nothing
but `read_tile`, so GeoTIFF arrived without the renderer noticing, and the
framebuffer being the only thing a graphics backend sees, so the color scale,
the distance scale and the labels were written once for all five.

The decision worth re-examining is not in the code but in the plan:
**reprojection stays out**. Every phase so far ended with a smaller program
than a general one would have been, and the readout translating a position
covers the scenario the goal is written around. If that stops being true, it
will be because somebody wants two rasters in different systems on the screen
at once — which is Phase D, and is the point at which to ask again.

## Reading this later

This file is the evaluation taken at the first objective, and the numbers in
it are the numbers of that day with one block of updates marked **Since:**.
It is kept as it was written rather than rewritten in place, because a review
that is edited to stay true stops being evidence of anything.

For what is true now -- size, what passes, what is settled, what is days old,
what is open, and what has not been established at all -- read **Where things
stand** in `AGENTS.md`. That section carries a date and a commit and is meant
to be re-measured rather than believed.
