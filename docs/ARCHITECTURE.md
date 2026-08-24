# Architecture

scintilla is a terminal-native viewer for 2D scalar rasters. This document
describes what exists today, not what is planned.

## Layers

Dependencies point downward only. Nothing above `platform/` includes
`windows.h`.

    app/        state, keybindings, commands, the interactive loop
    ui/         viewport mathematics
    render/     resampling, colour mapping, framebuffer
    data/       raster model, .rvr reader/writer, tile cache
    geo/        geotransform, extent, CRS identifier
    terminal/   raw-mode state, VT input decoding, graphics backends
    platform/   files, threads, timers, console      <- the only OS dependency
    util/       buffers, allocation, base64

`util/` is used by everything; `platform/` is used by `terminal/`, `data/`
and `app/`.

## The frame

One pass, no incremental state:

    file  ->  tile cache  ->  renderer  ->  RGB framebuffer  ->  gfx backend  ->  terminal

- The **view** (`ui/view.h`) is three numbers: a centre in raster pixel
  coordinates and a scale in raster pixels per screen pixel. Every navigation
  command is a change to those three numbers, which is why pan and zoom can
  be tested without a raster, a renderer or a terminal.
- The **renderer** picks the coarsest pyramid level that still has at least
  one sample per screen pixel, then samples it nearest-neighbour. The pyramid
  has already done the averaging, so nothing more is needed at the zoom levels
  a viewer actually uses.
- The **tile cache** is the only thing between the renderer and the file, and
  the only reason a dataset larger than RAM stays usable. It holds a fixed
  number of decoded tiles, evicts the least recently used one, and serves
  misses on worker threads so a frame never waits on the disk.
- The **gfx backend** turns the framebuffer into escape sequences. Kitty
  graphics is the primary path; half-block characters are the fallback.

A frame is built entirely into one `sc_buf` and written with a single call,
so a frame never tears.

## Why nearest-neighbour with a pyramid

Zoomed out, the pyramid level already represents an average of the samples
that fall under each screen pixel, so interpolating between them adds cost
without adding information. Zoomed in, nearest-neighbour is what a scientific
viewer should do: it shows the data, not a smoothed guess at it. Interpolated
magnification can be added later as an explicit option.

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


## Capability detection

The terminal is asked what it supports before the first frame: the Kitty
graphics support query, the text-area pixel size, and DA1 as a backstop.
Replies arrive in order, so a DA1 reply is proof that the graphics query was
seen and declined rather than merely slow. Without that backstop there is no
way to distinguish a terminal that has no pixel graphics from one that simply
has not answered yet, and the difference decides which backend to use.

This matters more on Windows than elsewhere. A console program does not talk
to the terminal directly: ConPTY sits in between, and it does not necessarily
forward APC sequences, which is what the Kitty protocol is made of. A terminal
can therefore support the protocol perfectly and still never see it. The probe
reports the same result either way, and that result is the correct one — do
not use Kitty graphics here.

A backend that was not named on the command line is then chosen from the
answer. An explicit `--gfx` is an instruction, not a preference, and is never
overridden: someone debugging the Kitty path needs to be able to select it on
a terminal that has just denied supporting it.

`termcheck` deliberately does not switch backends, since hiding the problem is
the opposite of its purpose. It also stops suppressing the terminal's replies
to ordinary draws — the viewer sends `q=2` because it does not want a reply
per frame, but that also silences the reason an image was rejected.

## Terminal input

Input is read on a dedicated thread into a ring buffer. The UI thread waits
on that buffer with a timeout, so it can also poll for a window resize
without ever risking a blocking `ReadFile` on a console handle.

The VT decoder (`terminal/input.c`) handles ordinary keys, the common CSI
function keys, SGR mouse reports and the reply to the text-area pixel-size
query. It ignores everything else rather than guessing. A bare ESC is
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
the renderer beyond a single function. A single-pane viewer does not need
them, and adding them before a second pane exists would be guessing at the
requirements.

## Current limitations

- Single band, single dataset, single pane.
- Prefetching is one ring of tiles around the viewport, and only when it is
  free: a guess never evicts a tile that something actually asked for.
- No reprojection. The CRS is carried and displayed, not interpreted.
- File paths are ANSI, not wide characters.
- Windows only, by design, until the Windows layer is complete.
