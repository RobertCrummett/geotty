# CLAUDE.md — rv

## What this is

rv is a self-contained, terminal-native **viewer** for 2D scientific
rasters, aimed first at radiometric geophysical data. `rv` is the program,
the project and the repository; it was called scintilla until 7 September
2026 and that name is gone from the tree, one artefact aside — the eight
magic bytes at the head of a `.rvr` file still read `SCINTRVR`, because
changing them would make every raster already written unreadable, and rv's
first rule is that a file it has opened is left exactly as it was found.
`docs/FORMAT.md` records that as the one place the old name survives.

The first objective is met and was evaluated (`docs/REVIEW.md`). It opens a
raster larger than memory, pans and zooms from the keyboard and the mouse,
inspects values and coordinates, changes the colour scale, survives a resize,
stays responsive while reading, and quits cleanly. It reads `.rvr`,
GeoTIFF/BigTIFF, ERS and Geosoft's `.gdb` and `.grd`, with nothing linked
in to do it.

The project should stay small, understandable, and almost free of third-party
dependencies.

## What this is never

**rv does not edit spatial data.** This is not a preference to be
revisited when a feature would be convenient. It is what the program is.

It never writes to a dataset. It never converts one. It never repairs,
reprojects, resamples-to-disk, georeferences, digitises, or otherwise
produces spatial output of any kind. A raster it has opened is opened for
reading and is left exactly as it was found.

The only things it may write are:

- a PNG of what is on screen (`--render`, `:w FILE.png`)
- a diagnostic log (`:log`, or `RV_LOG` in the environment)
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
not writing. A yank that could reach into the raster and serialise values
would be a different thing and is not what this is.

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
for text; rv is the visualisation counterpart, and the two should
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

### 7 September 2026, later — four commits, and three of them about instruments

The day continued after the rename. Four commits, and the shape of all four
is the same: **the thing that was wrong was the thing doing the measuring.**

**Fifty-two warnings nothing read.** `check.ps1` built with MSVC and gcc and
judged each with `$LASTEXITCODE -eq 0`, so a build that succeeded was a build
with nothing to say. From clean, gcc had 52 things to say and MSVC 8, and the
step printed `ok` over every one. Twenty-nine were one deliberate choice
repeated — `rv_help_topic` ends in `hidden` and `help.h` says every ordinary
topic omits it — which is the shape `-Wno-unused-parameter` is already off
for, and is off beside it now. The cost was never the noise; it was that
nobody could read past it to the twenty-three that meant something. Three
were defects: a `static` function with no callers anywhere in the tree, a
null test on an array member that could not fail, and an `else` without
braces whose comment said it covered the line indented under it — that last
put a sentence written for programs into every `:h` index a person opens.
Both compilers are at zero now and the check reads the warnings, from a clean
build: measured, with the dead function put back, `-Clean` reports it and an
incremental build reports nothing.

**`:swapxy`,** which closes known-open item 1 and is written up above.

**Seventeen mutations for the code that draws every pixel.** `gfx_sixel.c`,
`gfx_iterm.c` and `gfx.c` are 573 lines and had no mutations between them.
Three of their tests turned out to be wrong and none of the code was: a group
that never called `rv_test_group`, so fifty checks were counted under the ansi
backend's name; a palette-overflow case whose image had exactly 256 distinct
colours against a `MAXCOL` of exactly 256, so the reduction it existed to
exercise never ran — and would not have mattered if it had, since the case
decoded the result and compared it with nothing; and a decoder that skipped
Sixel's raster attributes, so emitting them height-before-width round-tripped
perfectly and survived the whole suite.

**The file the mutation runner could not see.** Five faults in `main.c` all
came back NOT CAUGHT, which reads as a finding about the tests. `main.c` is
compiled into `rv.exe` alone — `tests.exe` links `rv_core` and the test files
— so `mutate.py` had not executed a line of the file it was reporting on.
It takes a `VERIFY` naming a second checker now, and refuses outright for a
source it knows the suite cannot reach. Two of the five were then caught at
once and three were real gaps in `exitcheck.ps1`.

**The pattern, stated once because it recurred four times in a day.** Every
one of these instruments was green, had been green for a long time, and was
green because it was not looking. A test suite whose verdict came from
`TERM`; a benchmark that drew the wrong renderer; a build step that read an
exit status; a mutation runner pointed at a file it does not link; a decoder
that skipped the field a mutation changed; a fixture that could not reach the
branch it named. *Check what the instrument is measuring before you believe
what it says about the program* was written down this morning for two cases
and paid for itself four more times before the day was out.

**And a rebuild that did not happen, which cost more than any defect here.**
Restoring `main.c` from a copy taken beforehand restored the backup's
timestamp with it — 14:25:23 against an `rv.exe` of 14:26:30 — so ninja
correctly concluded there was nothing to do, `build.ps1` printed `ok`, and
four runs tested a binary that disagreed with the source on screen.
`exitcheck` failed, passed, then failed three times running. The tell was
read too late: **a check that fails, passes and fails again with no edit
between is not a flaky check, it is two different binaries.**

#### Size, at the end of that day

Counted with `cat $(git ls-files DIR) | wc -l` in bash, at `HEAD`.

    src        40,075 lines in 78 files     tests     34,497
    docs        9,123 lines in 11 files     tools     14,511

    app/       16,977   data/     8,719   render/   4,245
    geo/        3,745   terminal/ 2,345   util/     1,878
    platform/   1,148   ui/         360

Against the rename commit: `src` +195, `tests` +638, `tools` +615, `docs`
+353. Almost none of it is program — 276 lines added to `src` against 81
deleted, across ten files, and `:swapxy` is most of that. The rest is the
checks and the write-ups the four findings came with, which is the right
ratio for a day spent on instruments.

`app/` is up 122 and remains the phase's own target, unshrunk — the sixth
entry running to say so, and the first to say why the obvious lever is the
wrong one. **A `command.c` split was measured rather than assumed: the block
is lines 1067–4237 of `app.c`, 3,171 lines and 43% of the file, and it would
need 44 names across the seam — 35 in, 9 out.** `REVIEW.md` records fourteen
from when commands were 230 lines; the original judgement holds and the
number is three times worse than the note says. Two blocks *are* narrow — the
panel cursor at 4 names, completion at 10 — but neither makes `app/` smaller;
they move lines and add names. **"app/ meaningfully smaller" has to be earned
by deletion, not splitting**, and a clone detector over the file finds one
six-line duplicate, so there is no mechanical win either. The next honest
move is reading the 3,171-line command block for options that earn nothing.
One is already named: `rv_proj_set_oblique` in `geo/proj.c` has no callers
anywhere — the OMERC and SOMERC paths set the fields directly, from PROJ
strings and WKT.

#### What passed, at the end of that day

    build\tests.exe                492,091 checks, 0 failures
    tools\check.ps1                all 23 checks pass
    tools\mutcheck.py              646 mutations in 108 files
    both compilers                 0 warnings

493 commits. The suite is 210 checks larger and the mutation corpus 38
larger, in four new files: the Sixel encoder, the iterm wrapper, the backend
factory, the TIFF container, and `main.c` — which is the one that needed the
runner taught to see it. `exitcheck.ps1` is 83 checks against 79.

Every new mutation was run rather than read. Four survived their first run
and each named something real: a session line written for every survey rather
than a swapped one, a raster-attribute field the decoder skipped, a base64
length nothing asserted, and a cursor bracket — the thing that decides whether
an image appears at all — that no test had ever looked for.

### 7 September 2026 — a review of the whole tree, and the name going

Two commits. The first is six defects found by reading the code and running
it against things nobody had run it against; the second renames the project.
Nothing new was added that a user can reach except two refusals and a line
of benchmark output.

**The name.** It was scintilla and the program was `rv`; it is rv now, and
the repository, the CMake project, the static library, the environment
variables, the session file's first line, the C symbol prefix and every
sentence of prose went with it. 8,390 `sc_` and 1,638 `SC_` identifiers
became `rv_` and `RV_` across 176 files; `SCINTILLA_LOG` became `RV_LOG`,
`SCINTILLA_FRAME_LOG_MS` became `RV_FRAME_LOG_MS`, and neither old name is
accepted — a hard rename, decided rather than defaulted. A session now
begins `# rv session` and one written yesterday will not load.

**One artefact is left and is named where it lives.** The eight magic bytes
at the head of a `.rvr` still read `SCINTRVR`. Changing them would make
every raster already written unreadable by the program that wrote it, and
that trade is not one a viewer gets to make: the first rule in this file is
that a raster it opens is left exactly as it was found, and refusing to open
one it wrote last week is the same disrespect wearing a different hat.
`docs/FORMAT.md` records it as the one place the old name survives.

**What the rename found, which is the argument for doing it in one pass.**
Three hand-counted string lengths broke and were replaced by lengths taken
off the literal: `19` in `data/raster.c` for the session magic, and `19`
twice in the completion tests for a directory prefix. Each was right when
written and each was the kind of right that stops being right the moment the
words change. `examplecheck.py` began trying to run three sentences of
prose, because it identified an example as "a line starting with `rv `" and
until now no sentence did — it requires the indent as well now, measured
rather than assumed: examples sit at column 6 in the manual and 4 in the
README, prose at 2 and 0. And `rv_fatal` — the out-of-memory path — printed
`scintilla:` where every other error in the program prints `rv:`, which was
a user-visible inconsistency all along and not a rename problem at all.

**Six defects, before that.** Each is in the commit message with its
numbers; the shapes are worth having here.

- **A hole in the buffer list was not a free slot.** `nbufs` is a high-water
  mark and `:bd` only trims a trailing run of it, so closing the third of
  eight left seven open and refused the next `:e` with "8 buffers are open,
  which is the limit  (:ls lists, :bd closes one)" — a count wrong by one
  and an instruction the user had just followed.
- **A selection could be given a size a double cannot hold.** `:region
  1e308 1e308 -1e308 -1e308` is four finite doubles, so `parse_double` is
  right to take them; the box is 2e308 samples wide, which is not a double.
  The status line came out at 117 columns with a sixty-three digit number
  and `inf x inf km` in it. `region_move` has always clamped the cursor
  `hjkl` drives; corners typed rather than driven were the one way in that
  checked nothing.
- **The suite's verdict came from the shell it was started in.** 133 checks
  name a colour escape byte for byte and nothing set the depth, so it came
  from `TERM`: empty in PowerShell, `xterm-256color` in Git Bash and in
  mintty. `build.ps1 -Test` said 0 failures and `./build/tests.exe` in the
  same tree said 133, in groups with nothing wrong in them, on one of the
  three terminals this project supports.
- **Moving the checkout broke the build with CMake's words**, four lines
  about a cache file and nothing about what to do. `build.ps1` reads
  `CMAKE_HOME_DIRECTORY` out of the cache and reconfigures when it moved.
- **`check.ps1` diagnosed a missing `data\` five different ways**, one of
  them "0 colormaps, 0 in the manual" — the right verdict from no evidence,
  pointing at the manual, which is not where the problem is.
- **`rvbench` measured the wrong renderer for a survey and said nothing.**
  It drew only `rv_render`, which walks the framebuffer; the viewer follows
  that with `rv_render_vector`, which walks the readings. A million-reading
  survey benchmarked at 1.39 ms a frame, a thousand times too fast to be the
  pass that transforms every one of them. The `--pan` comment one screen
  above in the same file already warns that a benchmark which quietly starts
  measuring nothing is worse than one that refuses.

**And then the thing it could not measure was measurable, and got faster.**
`rv_render_vector` cost 15.2 ms a frame per million readings and costs 9.8.
Each reading went through the raster's inverse geotransform and then the
view; both are affine, so the pair is one affine map built once a frame, and
the two divisions per reading go with it. Whole frame at 1600x1000: 16.6 ms
to 11.2. The four survey fixtures render byte-identical PNGs across the
change, and `test_vector_positions` now asserts the drawn pixel against the
two-step mapping written out separately, at three zooms and under a screen
pixel that is not square — that last pass exists because the mutation which
divides the y row by the x scale survived without it, every fixture having
had an aspect of 1 where the wrong scale is the right one.

**And five documents said things that were not so.** The README still
offered `kitty` as a backend — `--gfx kitty|sixel|iterm|...`, in prose eight
lines below the two places the audit of 28 August took it out of, and
`--gfx kitty` exits 2. `readmecheck.py` reported no disagreements because
its rule wanted the word `BACKEND` on the line and that line has a
pipe-separated list instead; it reads both shapes now, and was shown to fail
by putting `kitty` back. `ROADMAP.md` quoted `app/app.c` at 1,300 lines,
which was true at the evaluation and is 7,300 now. `REVIEW.md` said 246 test
groups when a run prints 245 — `grep -c rv_test_group tests/*.c` counts the
definition along with the calls, which is how it was taken; it is corrected
in a **Since:** block rather than in place, because that file says of itself
that a review edited to stay true stops being evidence. `TESTING.md`'s two
backend tables listed `kitty` with nothing to say it had gone. And the
README's binaries table named six of the seven executables the section two
screens above it counts as seven.

**What was looked for and not found.** 240 mutated and truncated `.rvr`,
`.shp` and `.csv` files through `--print info`: no crash, no hang, every one
refused or opened. The address sanitiser over the whole suite: clean. The
standalone build's imports, against the README's claim: exactly
`KERNEL32.dll`, `SHELL32.dll` and `USER32.dll`, and `USER32` for exactly
`OpenClipboard`, `EmptyClipboard`, `SetClipboardData` and `CloseClipboard`,
which is what the README says.

### 28 August 2026 — the first day of use, and the documents it caught out

The owner started using rv on real work and sent five reports. Two of them
named things that already existed, which was the more useful half of the day:
the answer was documentation, not code. All five are now built or answered.

**Already there, and not findable.** `:cmap NAME` has always set a colormap
by name and `:c cet-r2` is the short form, because `cmap` declares `least` 1.
`:layers` has always been the list of datasets in a buffer, and `--print
layers` the same list for a script. Neither was in `:h datasets`, and the
first had no Tab completion of its argument, which is what made it feel
absent. Both are documented now and Tab reaches both.

**Built, in six commits.**

- Typing in the command line cost a full frame per keystroke — 53 to 101 ms
  and 2,269 KB re-transmitted, with the coarse-while-moving rule firing so
  the picture *softened while you typed*. It draws one row now.
- A paste over 256 bytes silently lost its head. Fed in chunks now.
- `:ds2`, `:ds#`, `:bu#` did not parse. A number or a `#` may abut its verb.
- Both panels became one pager with a cursor, a selection and `y` to the
  Windows clipboard. That merge deleted `draw_info` and fixed, as a side
  effect, a panel that *could not scroll at all* — it stopped at
  `row < a->term.rows` and dropped the rest saying nothing, so on a short
  window the coordinate system was simply not there.
- Tab completes the argument as well as the verb, through one table of who
  supplies the words; `complete_path` became one branch of it.
- A name of several words is lit all the way: `WGS 84 / UTM zone 11N` was
  colouring `WGS` and `UTM` and leaving `84`, `zone` and `11N` plain. Two
  wider rules were implemented, rendered and rejected with the numbers kept
  beside the code — 26 words recoloured including `and`, `or`, `on`, `to`;
  and 55 including whole coordinates. The rule that landed gained 10 words,
  lost 0, and left the text byte-identical.

**Then the documents were checked, and were the least true part of the tree.**

`tools\check.ps1` had twenty checks and every one of them pointed at the
manual or the code. The README had exactly one: `examplecheck.py` runs the
command lines it prints. Everything else in it — the command table, the
option list, the backends — was prose nothing read, and it had drifted
**nineteen ways**:

- `kitty` still offered as a backend, in two places, four hundred commits
  after that backend was measured drawing in none of the three supported
  terminals and deleted;
- six abbreviations longer than the program had since made them — `:cm[ap]`,
  `:go[to]`, `:tern[ary]`, `:fi[t]`, `:nor[mal]`, `:mes[sages]`, all since
  shortened;
- ten of the fifty-five commands named nowhere at all, among them every
  buffer command, `:layers`, `:ls`, `:wq`, `:contour`, `:grid`; and
  `--version` with them.

`tools\readmecheck.py` is the check that keeps it true, and it reads the
names out of `rv --help commands` and `rv --help options` rather than
keeping a list — a list beside the README would go stale exactly the way the
README did. Each of its five rules was shown to fail by breaking the thing
it names, and it refuses to give a verdict at all when it parses fewer than
forty commands, which is what pointing it at `mkraster.exe` does.

Three more documents were wrong in ways nothing could have caught:

- **The README claimed the standalone build depends on two DLLs.** It is
  three. `USER32.dll` arrived this session for four calls —
  `OpenClipboard`, `EmptyClipboard`, `SetClipboardData`, `CloseClipboard` —
  which is `y`. The claim that *matters* survives: all three ship with
  Windows, so it still runs with no Visual C++ redistributable.
- **`:h inspect` still said "Any key closes it"** of the metadata panel,
  contradicting the section directly above it in the same topic. Written by
  the panel merge and not noticed by it.
- **`.gitignore` said a leftover `rv-tests-NNNN/` "is empty and
  harmless".** It is neither: the suite removes its fixtures as it goes and
  the directory last, so a killed run leaves whatever it was holding —
  measured at 352 KB, and 1.4 MB when the stress suite was the one
  interrupted. Five had accumulated.
- **`--print` had its list of values written out four times and no two
  agreed.** `draw.c` dispatches ten names; `main.c`'s refusal named ten in
  another order; the manual's `--print` line named eight; the README's
  seven; and `app.h`'s comment four, as though that were the set. So
  `--print buffers` and `--print layers` worked and the only place saying so
  was a refusal you had to provoke — while the entry recording them as
  closed said "two lists a program could not read at all", which was still
  true of anybody reading the documentation. Found by mistyping `--print
  info,status` and reading the answer. Fixed in one direction: `draw.c` is
  the list, `check.ps1` holds the other three to it, and `app.h` stops
  keeping a copy.

**And it is now something to put on a PATH.** `dist\` existed and was
described in `.gitignore` as the directory holding the viewer and nothing
else, but nothing put anything in it — it was refreshed by hand, which is a
directory that ships last week's program and says nothing about it.
`build.ps1 -Standalone` copies the viewer there now and prints the line to
add.

Two things measured while checking that, both worth knowing:

- **PowerShell has `rv` already.** It is a read-only built-in alias for
  `Remove-Variable`, and an alias resolves before PATH, so `rv survey.tif`
  in a fresh PowerShell reports no variable called `survey.tif`. Nothing is
  wrong with the install; the name is taken. `rv.exe` works, and
  `Remove-Item Alias:rv -Force` in `$PROFILE` fixes it for good. `cmd` and
  Git Bash need none of this. This is in the README under *Putting it on a
  PATH* because it is the first thing that will happen to anybody.
- **There was already a stale `C:\tools\rv.exe` on this machine's
  PATH**, dated 27 August and 844,800 bytes against today's 856,064 —
  yesterday's program, answering `rv` from an earlier hand-copy. `rv
  --version` is the question to ask after moving one, and `where rv` lists
  every copy.

#### Size, as of that day

Counted with `cat $(git ls-files DIR) | wc -l` in bash, at `HEAD`.

    src        39,723 lines in 78 files     tests     33,563
    docs        8,637 lines in 11 files     tools     13,423

    app/       16,771   data/     8,627   render/   4,198
    geo/        3,745   terminal/ 2,345   util/     1,878
    platform/   1,148   ui/         360

**The entry before this one reported `src` at 35,150 and it was not that.**
Counted the same way at the same commit it is 38,931, and at `58f58c2` — the
commit the entry *before that* named — 38,717. Neither the `.c` files alone
(33,438) nor any other slicing tried reproduces 35,150, so the number was
wrong by about 3,800 and its method is not recoverable. Two entries running
have now drawn conclusions from it about how fast `app/` is growing. Take
the numbers above and re-measure rather than differencing against anything
older; that is the whole of what this section is for.

Measured honestly, `src` grew 792 lines today across nine files, all of it
`app/`, `terminal/` and `platform/`, against 171 deleted. `app/` remains the
phase's own target and has still not been shrunk — the fourth entry running
to say so.

#### What passed, as of that day

    build\tests.exe                491,533 checks, 0 failures
    tools\check.ps1                all 22 checks pass
    tools\mutcheck.py              604 mutations in 97 files

487 commits. Two of the twenty-two are new and both point where nothing
pointed before. `readmecheck.py` is the first check in this tree aimed at
the README rather than at the manual or the code. The other holds
`--print`'s ten values to draw.c's dispatch, after that enumeration was
found written out four times — ten, ten, eight and seven, plus a comment in
`app.h` naming four — so `--print buffers` and `--print layers` worked and
the only place that said so was a refusal you had to provoke.

The mutation corpus grew by thirty-eight today and every new one was *run*
rather than read — the rule the entry before this one paid six false
verdicts to learn, and it held. It was paid once more: a check that had
just caught a missing word in the README looked green on the same defect in
the manual, and the check was right. The `sed` meant to delete the word had
not matched, so the file was unchanged.

### The entry before, for comparison

Written 27 August 2026, at `58f58c2`, after a day of seventy-eight commits
driven by two loops: a cron asking for workflow tests on real data, and a
self-paced one asking for a better interface and a better manual. Almost
every commit is a defect closed. Re-measure rather than trust this — the
entry before it went stale within a day, and two of its eight open items
had quietly closed by the time anybody looked.

### Size

Counted with `cat $(git ls-files DIR) | wc -l` in bash, at `HEAD`.

    src        39,880 lines in 78 files     tests     33,859
    docs        8,770 lines in 11 files     tools     13,896

    app/       16,855   data/     8,637   render/   4,254
    geo/        3,745   terminal/ 2,345   util/     1,878
    platform/   1,148   ui/         360

The entry before this reported `src` at 39,723 and `app/` at 16,771. The
second was true at `851e5ff` and stale by two commits when it was written;
the first was never true at any of the three — 39,730 at `851e5ff` and
39,736 at the two after it. Small, and the same fault this section exists to
warn about, so it is written down rather than quietly overwritten. The
rename itself changed no count: a substitution moves no lines.

`src` grew 144 lines against `ce4b674`, `tests` 296, all of it the comments
and the checks the six defects came with. `app/` is up 78 and remains the
phase's own target, unshrunk — the fifth entry running to say so. The seam between `app.c` and
`draw.c` is unchanged at seventeen names, with sixteen on the test-only list
and four more to `buffer.c`, counted by the rule `app/internal.h` states.

### What passes

    build\tests.exe                491,881 checks, 0 failures
    tools\check.ps1                all 23 checks pass
    tools\mutcheck.py              608 mutations in 100 files

488 commits. The twenty-third check is new: the fixtures under `data\` that
five of the others open and none of them generates, named once, ahead of all
five.

The suite is 348 checks larger, and four of that difference is a
subtraction worth explaining rather than a loss: two groups that fold the
metadata panel into a narrow window check one line at a time, and `rv raster
v1, tiles 256x256` is seven characters shorter than what it replaced, so it
folds into fewer lines. Found by instrumenting both builds with a per-group
count and diffing them, which is the only way that question has an answer
rather than a story.

The three builds agree on the number, which they did not at first. The new
position test reads `floor(sx)` of a value the renderer computes by a
reassociation of the same arithmetic, so a reading landing within an ulp of
a pixel boundary floored differently under MSVC /O2 and under the address
sanitiser -- 491,870 against 491,880, nothing wrong in either. Readings on a
boundary are excluded by construction now, and counted, rather than forgiven
by a tolerance of a pixel: a tolerance of a pixel would forgive a
composition wrong by a constant, which is the only thing this test is for.

`examplecheck.py` runs 127 examples where it ran 131. The four it stopped
running are `rv --help TOPIC`, `KEY` and `WORD` — metavariables, which
exercise the word-search fallback and nothing else — and `rv --help agent`,
which three groups in `test_interaction.c` already call. Nothing that
demonstrates a feature was dropped.

Every new check was run against the code it names. Three new mutation files,
four mutations: three caught immediately, and the fourth documented as
surviving until the test that catches it was written, after which it is
caught too.

### What it reads, and on what

Unchanged in kind: Windows only, `platform/windows/` the whole platform
layer, WezTerm and Windows Terminal and mintty the three terminals anything
is claimed about. `.rvr`, TIFF/BigTIFF/GeoTIFF, ERS, Geosoft `.gdb` and
`.grd`, delimited text, ESRI shapefiles — each told apart by what is inside
the file.

No reader changed on 7 September. 240 mutated and truncated `.rvr`, `.shp`
and `.csv` files were fed through `--print info` and every one was refused
or opened — no crash, no hang, no wrong exit status. That is a floor, not a
proof: the formats with no fixture generator in the tree (TIFF, ERS, `.gdb`,
`.grd`) were not fuzzed, because there is nothing here that writes one.

**Two readers were corrected on 28 August** and both had been lying quietly.

A GeoTIFF whose nodata is written as ASCII — which is how GDAL writes it —
had its sentinel compared as a double against a float sample. The USGS
Sierra Bouguer grid opened as one flat blob over a range starting at
-3.4e38. Compared as a float, which is what the sample is, it opens as a
gravity map.

A USGS gdcnv grid, whose "no reading" marker is 1e38, was read as delimited
text and gridded on its markers: 1001x1001, a pixel 1e35 metres across, a
picture, and exit 0. Refused by name now, with the column and the value in
the sentence.

### Maturity, honestly

**Settled.** The layering, the raster/tile/cache path, the format readers,
the text-mosaic encoder, the documentation-checking tools, and now the
geospatial core — rv's UTM and Lambert conformal conic were checked against
a Snyder inverse written for the purpose, on five files, two ellipsoids and
two projection families, and agree to every digit the extent prints.

**Ten days old and least proven.** Sessions, buffers, stacked layers, the
switch grammar, contours as curves, and everything the coordinate-system
work added. Buffers gained a defect and a test on 7 September, which is one
more day of being poked at and still not a week of use.

**Ten days old and proven only by its own tests.** The panel cursor and the
clipboard, argument completion, the one-row status redraw, and the abutting
argument. The clipboard is still the one to watch: it is the only thing in
the program that writes anywhere a user did not name a file, its rule is
*what is copied is what is drawn*, and the tests assert the text a yank
takes without a terminal to look at. Whether the right characters arrive in
the right application has been checked once, by hand, through a real
terminal, and not again since — one observation, not a body of evidence.

**One day old.** The composed world-to-screen map in `render/vecdraw.c`,
and the two refusals `:region` and `:line` gained. The map is the one to
watch of those: it is arithmetic that cannot fail loudly, only by a
constant offset, and what stands behind it is one test asserting the drawn
pixel against the two-step form and two mutations that break it.

**Hours old.** `:swapxy`, and the session line that records it. What stands
behind it is stronger than its age suggests — the swapped survey and its
header-bearing sibling render byte-identical PNGs, which is a comparison the
command cannot fake — but it has been used on exactly one file, the africa
pair being the only thing in reach with the ambiguity it is for.

**Better proven than it was, and worth saying which.** The two pixel
backends are unchanged code with seventeen mutations behind them where they
had none, and the same for the TIFF container with seven. That is not new
confidence in new code; it is the first evidence that the old code's tests
measure anything. Three of those tests turned out not to, and the code was
right all along in every case.

**Closed on 7 September**, six, and five of the six share a shape the
entry before this one also found: a rule stated in one place and not
applied in the next.

- The buffer limit asked a high-water mark rather than counting what is
  open, so a hole in the list refused an `:e` that had a slot waiting.
- `:region` took corners that overflow a double, where the interactive path
  has always clamped them. *An infinity is not a measurement* had no site
  on the one way in that takes numbers by hand.
- The test suite's own verdict came from `TERM`, which is a verdict taken
  from the environment rather than from the code — the fault this project
  says it cares about most, in the instrument it leans on hardest.
- `build.ps1` handed CMake's four lines about a stale cache to anybody who
  moved the checkout.
- `check.ps1` reported a missing `data\` five different ways, one of them a
  correct verdict from no evidence pointing at the wrong file.
- `rvbench` measured the wrong renderer when handed a survey, in the same
  file that already warns against exactly that.

**Closed on 28 August**, nineteen of them, and the shape is the
same in almost all: a principle this project had already written down,
applied in one place and not the others.

- A northing label beside the colour bar's number came out as `71` against
  `-155.3` — half a coordinate, which reads as a different coordinate.
- `ternary on | auto 2 98` stretched one channel of three and drew the
  Eagle radiometrics blue and pink. `:auto` and `:full` do all three now
  and remember the percentiles per channel; a box over a ternary does too.
- The hillshade stepped on a lattice of whole pixels while the data steps
  on the sample lattice, so the two beat and laid a dark mesh over every
  shaded frame ever rendered. `docs/ARCHITECTURE.md` had recorded that
  artefact as inherent and not worth correcting; the paragraph is quoted
  there now under a heading saying it was wrong.
- Correcting it cost four times the frame it corrected until the taps
  became a table: 94 ms against a 23 ms baseline, back to 23.4 ms.
- A composite took the relief and the contours off the picture and said
  only "layers stacked, 3 of them".
- `rv 22103_tmi_a1.grd area1_flight_path.shp` — one survey's grid and its
  own flight lines — was refused with "one system per buffer", because the
  two files spell UTM 11N differently.
- A difference of nothing reported "auto range -1 .. 1", which reads as a
  disagreement of one unit rather than as agreement.
- `--print buffers` and `--print layers`: two lists a program could not
  read at all, and which layer is hidden was the part nothing could ask.
- One `u` put back two things, because a `--cmd` was not an undo step.
- A line with no length yet said "0 samples ... n=2" — the first status
  line anybody sees after pressing V.
- Help search: eighteen of thirty topics with `agent` second and the
  command underneath them; five processing words a geophysicist types that
  found nothing at all; "and 1 command" printed after "in no topic".

**Known open**, and the note says which were re-measured.

1. ~~**A survey whose two coordinate columns both fit inside ninety degrees
   and which has no header stays transposed.**~~ **Closed 7 September, by
   `:swapxy`** — and closed the only way it could be. No data-driven rule
   can settle it, which is still true and is why the fix is not a rule: both
   columns are inside ±90, so both are possible latitudes, and the person
   looking at the picture is the only thing that can decide. What was
   missing was not a rule but a way to say so.

   `:swapxy` exchanges the two columns of the survey already open, re-derives
   the extent and the raster face from them, and re-frames. It writes
   nothing — the arrays are the ones already in memory, read the other way
   round. Measured on `data/south_africa`: `africa.ast` opens at origin
   -34.9960 32.7467 and its headed sibling `africa.xyz` at 11.9083 -17.3333,
   and after `:swapxy` the two agree to every digit either prints — and
   render byte-identical PNGs, which is the stronger claim and the one worth
   having: a geotransform can agree while the readings inside it are placed
   differently. That comparison is the test, because "swapxy changed
   something" is passed by three of the four mutations written against it.

   The warning that named no remedy now names one, and stops once it has
   been taken. A session records it. On a grid it refuses: a grid's axes are
   in its geotransform and are not a guess.
2. **Two character cells in 1,374 lose the line that says where a survey
   stops**, where the data's edge passes above the colour ramp. Not
   re-measured since 28 August. The grid *label* in that position was fixed
   then and the outline was not; `rv_render_colorbar_rows` is the tool if
   somebody wants it.
3. **`rv_render_vector` still walks every reading each frame**, at 9.8 ms
   per million rather than 15.2. Measured 7 September at 1600x1000, with
   `rvbench` timing the pass on its own line for the first time — the entry
   before this one said "about 36 ms per million" and there was nothing in
   the tree that could produce that number, so treat it as unsourced. The
   cost is now the walk itself and the colour lookup; halving it again
   means an index, which is a data structure this has not earned.
   `rv_render_vector_at` walks the same readings once per status line and
   got the same third off for the same reason.
4. **Contours cost 6.8 to 6.9 ms of a 1600x1000 frame.** Not re-measured
   since 28 August.
5. **A delimited-text file's columns cannot be chosen by hand.** Narrowed
   rather than closed, and worth restating because item 1 used to point
   here. The *ambiguity* item 1 named is settled: `:swapxy` covers the one
   case no rule can — two coordinate columns, neither identifiable, which of
   the pair is east. What is still absent is naming a column outright:
   picking the third of five as the value, or telling it a column it read as
   a fiducial is a coordinate. No file here has needed that, and one bit
   turned out to be the whole of what item 1 cost. A file whose columns are
   *markers* is refused by name, which is a different and narrower thing.
6. **The caret sits on a double-width character rather than after it.** Not
   re-measured; still pinned by the assertion that will fail when somebody
   fixes it.
7. **`--cmd` is one undo step per option, not per command.** `--cmd "a|b|c"`
   undoes as one. Defensible — a pipeline is one line — and not written in
   the manual.
8. **Four of the seven readers have never been fed a damaged file by
   anything but the stress suite's own two.** `.rvr`, `.shp` and `.csv`
   were fuzzed on 7 September, 240 files, clean. TIFF, ERS, `.gdb` and
   `.grd` were not, because nothing in the tree writes one to corrupt and
   `gdal_translate` is not on this machine's PATH. New, and named rather
   than left as an impression that the readers were all covered.

**Closed from that list on 28 August, both re-measured then.** A selection
is in a session: `region X0 Y0 X1 Y1` is written and replayed. And an
overlay's settings are written whether or not the overlay is on — `grid
5000` then `grid off` writes both lines.

**Not established.** How any of this looks on a terminal that is not one of
the three; how the mosaic backends read to somebody with impaired colour
vision; whether a mouse click reaches the program through a real terminal —
mouse behaviour is verified by feeding SGR through the input parser, which
tests the handling and not the terminal's reporting. Of the coordinate
systems, only UTM and the conic have been checked against outside
arithmetic; the oblique Mercators, Krovak, the polar aspects and every
datum shift have not.

### A pattern worth carrying

*A verdict is only as old as the last time somebody took it*, and *grep for
the principle, not the symptom*, both held again on 7 September and need no
restating. Three more earned their place.

**A rename is a search for hand-counted constants, and it is worth doing in
one pass for that reason alone.** Renaming this project moved three string
lengths that had been counted by hand and were correct — `19` for the
session magic in `data/raster.c`, `19` twice for a directory prefix in the
completion tests — and each failed loudly the moment the words behind it
changed. It also turned three sentences of prose into things
`examplecheck.py` tried to execute, because that tool identified an example
as "a line starting with `rv `" and until that day no sentence did. None of
those was a bug in the rename. Each was a latent assumption that only a
global substitution was ever going to disturb, and they came out together
because it was done in one pass rather than a file at a time.

**Check what the instrument is measuring before you believe what it says
about the program.** Two of the six defects were the instruments
themselves: a test suite whose colour assertions came from `TERM`, so its
answer depended on which shell started it; and a benchmark that drew the
gridded wrapper instead of the vector renderer, and reported 1.39 ms a
frame for a pass that costs 15.2. Both had been green for a long time.
Neither is a program defect and both were more expensive than one, because
a green instrument is the thing nobody re-examines. The corollary is the
practical one: when a number is implausibly good, that is a measurement to
distrust exactly as much as an implausibly bad one.

**Three of these were found by running the program in a shell nobody had
run it in.** The suite's `TERM` dependence, the stale CMake cache, and the
five ways `check.ps1` diagnosed missing fixtures all appeared on the first
attempt to use this tree from a Git Bash prompt in a freshly-moved
directory with no `data\` in it — that is, from the position anybody
arriving at the repository is in. None of them needed a debugger. They
needed somebody who had not already got the machine set up.

**Grep for the principle, not the symptom**, from the entry before, was the
method for eleven of that day's nineteen defects, each found by taking a
sentence this project had already written and asking where else it applies. "A confident message over an
unchanged picture" found the composites. "An infinity is not a measurement"
found the nodata comparison. The keys block's own `matched ? "and " : ""`
found the commands block's missing guard. The comments in this tree are
searchable specifications, and searching them is more productive than
reading the code.

**The harness lies more often than the program does.** Six times on 28
August a measurement said "defect" and was wrong, and each cost more than
the defect would have. It was paid twice more on 7 September, in the same
currency: a `2>&1` on a native command turned `mkdata.ps1`'s progress on
stderr into a terminating error under `$ErrorActionPreference = "Stop"`, so
a working script looked broken; and the first reading of the test suite's
133 colour failures was "the rename broke the backends", which they had
nothing to do with.

The eight, in order:

- `Select-Object -SkipLast 1` turned a correct one-line refusal into
  silence, and `:crs nonsense` looked like it exited 1 without a word;
- `crs latlon` before `goto` made every position clamp to an edge, and five
  projections looked 500 m to 7 km out;
- comparing readout positions across a drag, when the probe stays where the
  drag released it, made a working undo look broken;
- comparing a whole `--cmd "a|b|c"` pipeline against a per-command undo;
- a `git stash` that stashed nothing, so an A/B measured one build twice;
- a baseline taken from a half-reverted edit rather than from a commit,
  which understated a 4x regression as a 2x one;
- a `2>&1` on a native command, which in Windows PowerShell wraps each
  stderr line in an ErrorRecord and terminates under `Stop`;
- a suite whose failures were read as caused by the change in front of them
  rather than by the shell they were run from.

One rule catches all eight: **before believing a disagreement, ask whether
its size is the size of the error you are hypothesising.** Seven kilometres
is not a projection being slightly wrong. Silence is not a refusal. And a
baseline has to be a commit, not an edit.

**A document nothing reads is a document that is wrong.** Not "may go
stale" — wrong, now, and by more than anybody would guess. This project
holds that documentation is checked rather than asserted and had built six
checkers to hold the manual to it. The README had one, and drifted nineteen
ways under it. The `.gitignore` had none, and asserted that a directory was
empty while five of them held 2.8 MB. `internal.h` says of its own count
that growth means the split is wrong, and had not been recounted since the
names were added. `docs/REVIEW.md` said 266,000 checks against the
491,533 of that day.

Every one of those is a claim a person wrote in good faith and no machine
ever read again. The measure of the standard is not how carefully the prose
was written; it is how many sentences in the tree could be false right now
without anything turning red. Where a claim is mechanical — a name, a
count, a list — write the checker with it or do not make the claim.

The counterpart, and the reason `readmecheck.py` checks no prose: **do not
write a checker that has to guess.** Four spaces and a colon is the shape
of a README command-table row and also of every example line in the file,
so the rule that would have caught `:swipe` written without its bracket
would have reported six correct lines as wrong. That trade was refused, and
the refusal is written in the tool beside the rules that were kept, because
the next person will have the same idea.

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

One inversion is deliberate and documented: `util/log.c` calls `rv_time_ns`
and the `rv_file_*` family, because a log needs a timestamp and needs to open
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
