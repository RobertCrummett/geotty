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
  number of decoded tiles and evicts the least recently used one.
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

`sc_cache_get` returns a pointer into the cache's own storage. It stays valid
until a later call evicts it, and a freshly fetched tile is the most recently
used one, so it cannot be the next victim. The renderer therefore holds
exactly one tile pointer, refetching when the scan crosses a tile boundary.
This keeps the cache free of pinning, reference counts and lifetimes.

The renderer scans in row-major order, so it revisits the tiles across a row
once per scanline. That is fine while the cache holds more tiles than a row
spans, which it does by a wide margin at the default budget. If that ever
stops being true, the fix is tile-major traversal, not a bigger cache.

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

One UI thread and one console reader thread. There is no I/O worker yet:
tile reads happen synchronously on a cache miss. The interface was chosen so
that adding one does not change any caller — `sc_cache_get` becomes a
non-blocking lookup with a coarser-level fallback, and the renderer's
progressive refinement falls out of that.

## What is deliberately absent

No widget tree, no event framework, no plugin system, no abstraction over
the renderer beyond a single function. A single-pane viewer does not need
them, and adding them before a second pane exists would be guessing at the
requirements.

## Current limitations

- Single band, single dataset, single pane.
- Synchronous tile reads: a cold cache can stall a frame (measurably, tens of
  milliseconds on first touch; see `rvbench`).
- No reprojection. The CRS is carried and displayed, not interpreted.
- File paths are ANSI, not wide characters.
- Windows only, by design, until the Windows layer is complete.
