# CLAUDE.md — scintilla

## What this is

scintilla is a self-contained, terminal-native **viewer** for 2D scientific
rasters, aimed first at radiometric geophysical data. The program is `rv`.

The first objective is met and was evaluated (`docs/REVIEW.md`). It opens a
raster larger than memory, pans and zooms from the keyboard and the mouse,
inspects values and coordinates, changes the colour scale, survives a resize,
stays responsive while reading, and quits cleanly. It reads `.rvr`,
GeoTIFF/BigTIFF, ERS and Geosoft's `.gdb` and `.grd`, with nothing linked
in to do it.

The project should stay small, understandable, and almost free of third-party
dependencies.

## What this is never

**scintilla does not edit spatial data.** This is not a preference to be
revisited when a feature would be convenient. It is what the program is.

It never writes to a dataset. It never converts one. It never repairs,
reprojects, resamples-to-disk, georeferences, digitises, or otherwise
produces spatial output of any kind. A raster it has opened is opened for
reading and is left exactly as it was found.

The only things it may write are:

- a PNG of what is on screen (`--render`, `:w FILE.png`)
- a diagnostic log (`:log`, or `SCINTILLA_LOG` in the environment)
- a session file (`:w`, `:wq`) — where the data is and how it is arranged,
  written as the `:` commands that rebuild it; paths and settings, never
  a sample of anybody's data

All three are pictures of a session, not data. None is a spatial file.

If a task seems to need writing spatial data, the answer is an external tool
— `gdal_translate`, `gdalwarp`, `gdaldem`, `cs2cs` — and, at most, a message
from rv naming the command to run. Naming the command is help. Running it is
not our business.

This rule exists because a viewer that edits is two programs, and the second
one needs a undo model, a save model, a conflict model, and a much larger
claim on the user's trust. Refusing all of that is what keeps this one small
enough to be correct.

Related and equally settled: this is not a GIS, not a layer manager, not a
processing pipeline, and not a text editor. Vim and Neovim remain the tools
for text; scintilla is the visualisation counterpart, and the two should
cooperate through a small command-line interface rather than being coupled.

## Current phase: consolidate and simplify

The building phase is over. The work now is to make what exists smaller,
clearer, and harder to get wrong. New features are not the objective and
should be resisted unless a concrete need is demonstrated.

In priority order:

**1. Delete what does not work.** Code that no supported configuration
exercises is not portability, it is unverified weight that still has to be
read, built and reasoned about. The same rule this project already applies to
platform layers — no fake or partial implementations for theoretical
portability — applies to everything else.

**2. Delete what earns nothing.** An option nobody needs, a helper with one
caller whose name restates its body, a second way to do something there is
already a way to do. Each of these is a path that can be wrong.

**3. Rewrite what is verbose.** Long functions that do three things, comments
that restate the code, repeated blocks that want one shared form. Whole files
may be rewritten where that is the honest way to make them simple. Prefer a
rewrite that removes lines to a patch that adds them.

**4. Reduce surface area.** Fewer states, fewer code paths, fewer options,
fewer names crossing a seam. Where two mechanisms do one job, keep the better
and remove the other — do not keep both and document the difference.

**5. Only then, features.** And only with a concrete need.

Every simplification must leave the checks green and the documentation true.
A removal that quietly drops behaviour is a bug, not a simplification: say
what went, in the commit, with the measurement that justified it.

## Where things stand

Written 26 August 2026, at `6857855`, after a day spent almost entirely on
verifying what the day before had built rather than on building anything
new. Nine defects closed, no features. Re-measure rather than trust it;
every number came from a command that can be run again, and two entries
ago this one went stale inside the same afternoon.

### Size

Counted with `cat $(git ls-files DIR) | wc -l`. That is not the method the
entry two back used -- its `docs` figure is not comparable with this one.

    src        32,223 lines in 77 files      tests     26,632
    docs        7,607                        tools      8,977

    app/       12,946   data/     8,239   render/   3,977
    terminal/   2,330   util/     1,813   platform/ 1,047
    geo/          889   ui/         360

`app/` grew by about three hundred lines today, and it is still the
phase's own target. All of that is guards and answers -- a refusal that
does not throw the picture away first, a bare command that says what it
is -- which is an explanation and not an excuse. Shrinking it has not been
started, and a day spent on correctness moved it the wrong way.

The seam is sixteen names, eight each way, against nine when `draw.c` was
split off. `app/internal.h` says of its own list that growth means the
split is in the wrong place, so by this project's own rule that is a
finding. `docs/REVIEW.md` works out where the next division goes.

### What passes

    build\tests.exe                318,265 checks, 0 failures
    tools\check.ps1                all 19 checks pass

373 commits. 340 mutations in 48 files, every one matching its source, and
every file touched today was *run* rather than read. That distinction is
the first of the two patterns below, and it cost six false verdicts to
learn.

### What it reads, and on what

Windows only, and deliberately: `platform/windows/` is the whole of the
platform layer and there is no second one. WezTerm, Windows Terminal and
mintty are the three terminals anything is claimed about.

`.rvr`, TIFF/BigTIFF/GeoTIFF, ERS, Geosoft `.gdb` and `.grd`, delimited text
(CSV/XYZ), and ESRI shapefiles -- every one told apart by what is inside the
file rather than by its name, which was checked by renaming three files to
each other's extensions and watching each be identified by its contents. A
Geosoft grid's coordinate system is read from the `.gi` beside it.

Paths, session files, PNGs and logs all work through non-ASCII names --
opened, written, completed with Tab and reloaded under `Müller_Survey_Ø/
aéroporté_données.rvr`, which is what `platform/windows/` does its UTF-16
conversion for.

A file shorter than it says it is now says so in every format that can
tell: `.rvr` and ERS refuse and name the shortfall, `.gdb` refuses or
reports the blocks it lost, `.shp` and its `.dbf` note it in `:info`. A
short `.csv` opens quietly, because text is line-oriented and nothing in
it declares a row count.

Backends: `sixel`, `iterm`, `sextant`, `quadrant`, `ansi`. Kitty was measured
to draw in none of the three terminals and removed.

### Maturity, honestly

**Settled.** The layering, the raster/tile/cache path, the geospatial core,
the format readers, the text-mosaic encoder, and the documentation-checking
tools.

**Two days old and therefore least proven.** Sessions, buffers, stacked
layers, layer mode, path completion, the switch grammar, the border
switch, the command-line caret, and contours as interpolated curves. Every
one of them was the source of at least one defect closed below, which is
what a day of looking at them was for; none has been through a week of
real use.

**Closed since the last entry**, in the order they were found.

- Two mutations for the command-line caret were reported caught and were
  not. The only test of the caret's measure asked `sc_term_columns`
  directly, and neither mutation touches that function -- they break
  `draw.c`'s *use* of it. `draw_status` now writes into a buffer a test
  owns, and the escapes are read back.
- `complete_path` read uninitialised stack. A first candidate longer than
  the sixty-column budget breaks the loop before writing anything, and the
  `+N more` that follows printed whatever was there -- into the status
  line, the `--print messages` ring and the log alike. The sanitiser
  cannot see an uninitialised read of stack; 318,000 checks passed over
  it.
- `:auto LO HI` remembers its percentiles on purpose and a reload handed
  back 2 and 98. The round trip could not have caught it: a line dropped
  from the writer is dropped identically on both sides and the two texts
  agree perfectly.
- `grid labels` was the last command in the program that flipped rather
  than set -- and because a toggle cannot spell a state, the session file
  said `grid labels` and meant labels off, in a format the manual invites
  people to edit by hand.
- `strtod` and `sscanf` read "nan" and "inf", and every guard after them
  is a comparison, which is false against a NaN whichever way it is asked.
  `:range nan nan` drew a flat slab, exited 0, and was written into the
  session to be taken again on the way back in.
- `:swipe` cleared the other three composites above its parse, so
  `:swipe sideways` threw the difference away and then refused, and
  `:swipe off` threw it away for nothing.
- `--print stats` named two of the four composites. A script was told two
  dataset names and left to assume the first -- which, with `layers hide`,
  is the hidden one.
- `:layers hide` said "layer 1 hidden" over a picture that was
  byte-identical to the one before it, because `shown` is read in exactly
  one place and the plain path never asks.
- `:ds` and `:band` quoted the bounds of a value nobody had typed, where
  the manual says a command that is not a switch answers.

**Known open, in the order they matter.**

1. **A survey whose two coordinate columns both fit inside ninety degrees
   and which has no header stays transposed.** Nothing can tell the two
   apart then. Written down as a limit in `tests/test_vector.c`.
2. **Two character cells in 1,374 lose the line that says where a survey
   stops**, where the edge of the data passes directly above the colour
   ramp.
3. **`sc_render_vector` walks every reading each frame**, about 36 ms per
   million readings and independent of the window. A million-station
   survey pans at half resolution however small the window. A spatial
   index is the fix if one is ever wanted.
4. **Contours cost 6.8 to 6.9 ms of a 1600x1000 frame**, against 8.8 ms
   for the same frame without them, on `data/survey.rvr` at ten pixels per
   sample. Almost all of it is the min-max scan over every pixel, so the
   interval barely matters. `rvbench --contour N` measures it; the figures
   that stood here before -- 27 to 70 ms against 99 -- named a survey that
   is not in the tree and could not be re-run.
5. **A delimited-text file whose columns are genuinely ambiguous cannot be
   corrected.** Every file in `data/` is read correctly and it took forty
   readings on two lines to break it.
6. **The selection is still not in a session.** It cannot be as things
   stand: `:region` takes no coordinates, so there is no command for the
   file to carry.
7. **An overlay's settings are written only while the overlay is on.**
   Set a grid spacing, turn the grid off, and the spacing survives in the
   session you are sitting in but not in the file it writes. The picture
   reloads identically either way -- only the next `:grid` differs. Same
   for the contour interval and the frame.
8. **The caret sits on a double-width character rather than after it.**
   `sc_term_columns` counts characters, and an ideograph is one character
   and two cells. Pinned by the assertion that will fail when somebody
   fixes it, in `test_command_caret`.

**A question rather than a defect.** `:range` and `:auto` asked with no
argument answer with a usage line rather than the value they hold. That is
not the fault `:ds` and `:band` had -- naming the form is not the same as
quoting bounds at somebody who typed nothing -- but the rule in the switch
topic is written generally enough to cover them, and how far it reaches is
a decision about the grammar. Settling it is also what a check for the
rule would need first; the command table already separates `N` from `[N]`,
so the check is easy once the answer is known.

**Not established.** How any of this looks on a terminal that is not one of
the three; how the mosaic backends read to somebody with impaired colour
vision. Whether a mouse click reaches the program through `tools\shot.ps1`
-- it moves the real cursor, which needs the window focused, and raising it
has failed here, so mouse behaviour is verified by feeding SGR reports
through the input parser, which tests the handling and not the terminal's
reporting.

### A pattern worth carrying

Two of them, and the second is the more useful.

**A verdict is only as old as the last time somebody took it.** Six
mutations in one day reported a verdict while measuring nothing: two
vacuous by construction, one that never compiled, one disarmed by an
unrelated fix, and two whose fixtures exercised an earlier check than the
one they named. A fixture that trips an early check can never reach a
later one, and the suite cannot tell you -- only a mutation on the later
check can.

Then six more, found by re-running mutation files rather than reading
them. Four files written by subagents reported "all caught"; running them
said NOT CAUGHT for six mutations across four of them. `mutcheck` holds
each mutation to the source it names, which catches one gone stale, and
nothing in `check.ps1` ever re-runs one -- so it cannot catch a verdict
that was never taken. A mutation file is evidence only as far back as the
last run. Run the file.

The same trap catches a careful author twice in a row. A test written for
`enter_cmdline`'s status clear passed with that line deleted, because the
normal-mode key handler clears the status itself before dispatching any
key. Moved, it passed again for a second reason: `cmd_mode` was already
on at the new site, so the `:` was a character typed into the line and the
clear came from the typing path. Only the third placement -- with the
manual up, where `help_key` never touches the status -- measured the thing
it named. Both wrong versions looked right and were green.

**The comments in this tree are specifications, and a principle is
usually applied in one place and not the others.** Five of the nine
defects above were found by reading something this project had already
written down and then checking whether the code agreed with it
everywhere:

- `raster.c` skips a non-finite sample because "an infinity is not a
  measurement, and one of them ruins the range for every real value
  beside it". The command path had never been told.
- `:cmap` records fixing "a complaint about a name nobody typed". `:ds`
  and `:band` were still making one.
- `:grid labels` records that "a confident 'grid labels on' followed by no
  change on screen is how somebody concludes the setting is broken".
  `:layers hide` was doing exactly that.
- The switch topic states that a bare non-switch command answers. Two did
  not.
- The switch topic states that no form means anything different the second
  time it is typed. `grid labels` still flipped.

So grep for the principle, not for the symptom. The wording of a comment
that explains a past fix is the best available search term for the next
instance of it, and this codebase writes those comments well enough to be
used that way.

A cheap mechanical sweep is worth one pass too, though it is much less
productive: looking at every `return -1` in `app.c` and asking whether
anything on the same path had already assigned state turned up eight
candidates and one real defect. Six were sibling `else if` branches and
one was a re-entrancy guard being released. One in eight is a poor rate
next to reading the comments, but it found something the reading had not.

## Documentation standard

Documentation is not a chore attached to this project. It is most of what
makes the project worth having, and it is held to the same standard as the
code.

**Everything a user can type is documented, with an example.** Every command,
key, and option. `rv --help TOPIC` is the manual; `:h TOPIC` is the same text
in a panel.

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
says what to press; a program driving `rv` wants exit statuses, output shapes,
and as many worked examples as exist. One text serving both serves neither.
So human topics are brief, structured like Vim help, and carry only examples
that are obvious at a glance; agent topics are marked `hidden` in the topic
table, are left out of the index, answer to their name, and are as long as
they need to be. `rv --help agent` is the first of them, and `rv --help`
names it in the shell output only.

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

**Say what is not known.** A claim that is argued rather than measured should
say so. A limit that cannot be tested should be named as a limit. `TESTING.md`
and `REVIEW.md` are meant to be read again later; both are more useful for
recording what was *not* established than for listing what was.

## Design philosophy

1. Prefer simple, explicit structure over frameworks and abstraction.
2. Prefer boring, inspectable code. Clever is a cost paid at every reading.
3. Minimise third-party runtime dependencies.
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
    render/     resampling, colour, framebuffer, overlays
    data/       raster model, .rvr, TIFF/GeoTIFF, ERS, GDB, tile cache
    geo/        geotransform, extent, projections
    terminal/   raw mode, VT input, graphics backends
    platform/   files, threads, timers, console — Windows only
    util/       buffers, base64, PNG, inflate, deflate, LZW, log

Nothing above `platform/` may include `windows.h`. `geo/` depends on nothing
but itself. `ui/` depends on nothing but `util/`. These hold today; check
them rather than assume them.

One inversion is deliberate and documented: `util/log.c` calls `sc_time_ns`
and the `sc_file_*` family, because a log needs a timestamp and needs to open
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
the stream and re-emits it. It forwards unrecognised **OSC** and drops
unrecognised **DCS** and **APC**. That one asymmetry decides everything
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
never once put a pixel on a supported terminal. Removed in `c45e206`, which
was the first job of this phase. The row stays in the table above because
the measurement is the reason there is no such backend, and a reader who
does not know that will propose writing one. If a platform ever arrives
where APC survives it is roughly a hundred and fifteen lines to write again,
and `docs/TESTING.md` has the measurements.

Do not depend on WezTerm-specific behaviour beyond the capability layer. Do
not assume any terminal has pixel graphics; the text backends are the
fallback and must stay good.

### Input

Vim-like interaction, through standard terminal protocols rather than
hard-coded terminal-specific sequences. Handle resize cleanly.

## Rendering

CPU only. No Vulkan, OpenGL, Direct3D or CUDA.

    file -> tile reader -> cache -> resampling -> colour -> framebuffer
         -> terminal protocol -> terminal

A frame is three things — render, encode, write — and they are not close to
equal. Measure all three before optimising any of them; the write is usually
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

## Geospatial core

Deliberately small: coordinate, CRS, extent, transform, projection. Support
the systems that make radiometric viewing useful and expand from real need.
Implement the mathematics directly where practical.

Do not attempt to reproduce PROJ. Interoperating broadly — recognising and
emitting EPSG codes, PROJ strings and WKT — is a different and cheaper thing
than transforming broadly, and a CRS that is recognised but not computable
must say so rather than silently produce wrong coordinates.

## Interaction

Borrow Vim's interaction philosophy without being Vim: keyboard first,
composable commands, marks, jumps, splits, a status line, predictable motion,
and modes only where they earn their place. Modes are editor states — moving,
profiling, recolouring. A dataset's kind is not a mode; it is closer to a
filetype.

`:q` quits. A bare `q` closes a panel or a selection and says so; it does not
quit, because leaving by accident is worse than pressing one more character.

Design for ergonomics rather than copying Vim's bindings.

## Performance

Responsiveness is a requirement, not an optimisation.

- near-instant startup
- input response within one frame
- roughly 60 FPS for cached viewport updates
- visible content immediately, refining progressively
- no visible stall from disk

Measure before optimising, and measure again afterwards. Keep benchmarks in
the repository. Where a target is missed, say so in `REVIEW.md` with the
number rather than rounding it into a pass.

## Concurrency

A UI thread, I/O workers, and computation workers only if measurement demands
them. No elaborate scheduler. All shared-state ownership explicit.

## Testing

Tests are required for the mathematics and the data handling: raster
indexing, coordinate transforms, projection round trips against known
tolerances, window and tile calculation, cache behaviour, colour mapping,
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
pass a focused terminal check when terminal behaviour is involved, update the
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

## Agent behaviour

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
current phase. It is still not licence to rewrite for taste — the test is
whether the result is smaller, plainer, and as well covered.

## Definition of "done" for this phase

The program keeps everything it does today, and:

- no backend, option or code path remains that no supported configuration
  exercises
- `app/` and its seam are meaningfully smaller
- no file is long because nobody has read it lately
- every user-visible thing is documented with an example, and a check keeps
  that true
- the whole of `tools\check.ps1` passes, and each check has been shown to
  fail when the thing it names is broken

The objective is not to accumulate functionality. It is to leave a viewer
small enough that its correctness is obvious.
