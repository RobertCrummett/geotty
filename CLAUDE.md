# CLAUDE.md — scintilla

## Project

scintilla is a self-contained, terminal-native scientific raster viewer initially
focused on 2D radiometric geophysical data.

The long-term vision is a Vim-inspired scientific workspace in which spatial
datasets, plots, tables, terminals, and text editors can coexist naturally.
Do not attempt to implement the entire vision at once. The initial product is
a fast, keyboard-first 2D raster viewer.

The project should be small, understandable, portable, and minimally
dependent on third-party libraries.

## Current Platform Scope

### Primary target: Windows 11

Windows 11 is the only platform to implement initially.

The platform abstraction must be designed so that Linux and macOS can be added
later, but **do not implement Linux or macOS platform layers until the Windows
implementation is complete and working**.

Do not add `#ifdef` branches or placeholder Linux/macOS implementations merely
for theoretical portability. Keep platform-specific code behind a clean
interface.

The intended first terminal target is **WezTerm on Windows**.

WezTerm supports Kitty graphics, Sixel, Kitty keyboard protocol, mouse
reporting, and Windows ConPTY, making it a strong development target. Do not
make the application depend on WezTerm-specific behavior beyond the terminal
capability layer. The application should eventually detect capabilities and
select an appropriate graphics/input backend.

## Design Philosophy

1. Prefer simple, explicit architecture over frameworks.
2. Minimize third-party runtime dependencies.
3. Implement core mechanisms ourselves when they are reasonably small and
   educational.
4. Use external mature tools such as GDAL and PROJ as optional command-line
   companions, not mandatory runtime dependencies.
5. Do not turn scintilla into a GIS clone.
6. Do not turn Vim into a GIS. scintilla is a separate application that should
   interact naturally with editors and shells.
7. Keyboard interaction is primary; mouse interaction is optional but should
   be good.
8. Never block the interactive UI on disk I/O or expensive computation.
9. Large datasets must remain usable without loading the entire dataset into
   RAM.
10. Design interfaces for future GPU acceleration without requiring GPU
    rendering in the first implementation.
11. Prefer boring, inspectable code over clever abstractions.
12. Keep the executable fast to start.

## Initial Product Scope

The first useful release should support:

- 2D scalar rasters
- float32 and float64 values
- arbitrary raster dimensions
- large files through windowed/tiled access
- bounded memory usage
- pan and zoom
- keyboard-first navigation
- optional mouse navigation
- scalar-to-color rendering
- configurable color maps
- minimum/maximum and contrast control
- nodata/masking
- pixel/value inspection
- geographic coordinate readout
- raster metadata display
- responsive terminal rendering
- simple commands and keybindings
- graceful terminal resize
- a text/ANSI fallback when pixel graphics are unavailable

Initially support a deliberately simple native raster representation. Add
GeoTIFF/BigTIFF after the core viewer is proven.

Do not initially implement:

- 3D rendering
- 4D visualization
- vector editing
- remote datasets
- web map tiles
- terrain/globe rendering
- sophisticated GIS layer management
- GPU computation
- Python embedding
- plugin systems
- collaborative editing
- complex reprojection pipelines
- full PROJ compatibility
- full GDAL compatibility

These may become later projects.

## Architecture

Maintain these conceptual layers:

    Application
        commands, buffers, views, state

    UI
        panes, viewport, status line, interaction

    Data Model
        Dataset, Raster, metadata, CRS, geotransform

    Data Engine
        windows, tiles, cache, asynchronous I/O

    Renderer
        resampling, color mapping, compositing

    Geospatial Core
        coordinates, transforms, initial projections

    Terminal Layer
        input, output, graphics protocols, mouse, resize

    Platform Layer
        Windows APIs, filesystem, threads, timers, process handling

The upper layers should not directly depend on Windows APIs.

### Suggested source organization

    src/
        main.c

        app/
        ui/
        data/
        render/
        geo/
        terminal/
        platform/
            windows/

        util/

Names may evolve, but keep responsibilities similarly separated.

## Language

Use C for the core application unless a concrete engineering reason makes
another choice compelling.

Reasons:

- minimal runtime assumptions
- excellent C ABI/interoperability
- direct access to Windows/POSIX facilities
- easy control over memory and I/O
- straightforward terminal protocol implementation
- easy future integration with scientific C libraries
- small and inspectable dependency surface

Do not introduce C++ merely for convenience.

Do not introduce a large UI framework.

## Dependency Policy

The project should depend on as few third-party projects as reasonably
possible.

### Preferred built-in/system facilities

Use:

- C standard library
- Windows APIs on Windows
- standard terminal escape sequences
- direct file I/O
- memory mapping where appropriate
- native threading/synchronization
- native high-resolution timers

### Optional external programs

GDAL and PROJ should be treated as external command-line tools.

scintilla should eventually be able to coexist with commands such as:

    gdal_translate
    gdalwarp
    gdaldem
    proj
    cs2cs

but should not require those programs to launch or display a basic raster.

### Third-party libraries

Before adding a library:

1. Determine whether the required functionality is genuinely substantial.
2. Estimate the implementation cost of a small internal replacement.
3. Prefer a small, stable dependency over a huge framework.
4. Document why the dependency exists.
5. Avoid dependencies that dictate the application's architecture.

Do not add a dependency simply because it makes the first prototype faster.

## Terminal Layer

The terminal layer must be independent of the UI and renderer.

It should abstract:

- raw keyboard input
- modifier keys
- mouse input
- terminal size
- cursor position
- alternate screen
- ANSI/CSI output
- clipboard where available
- graphics protocols
- terminal capability detection

### Initial graphics target

Target WezTerm on Windows first.

Use the Kitty graphics protocol as the initial pixel-rendering backend.

The architecture should permit future backends such as:

- Sixel
- other terminal graphics protocols
- ANSI/character fallback

Do not assume every terminal supports pixel graphics.

### Input

Keyboard input must eventually support Vim-like interaction.

The application should not hard-code WezTerm-specific key sequences where
standard terminal protocols can provide the information.

Handle terminal resize cleanly.

## Rendering Strategy

### CPU first

The first renderer must be CPU-based.

Initial pipeline:

    file
      -> tile/window reader
      -> CPU cache
      -> resampling
      -> color mapping
      -> RGBA framebuffer
      -> Kitty graphics protocol
      -> terminal

Do NOT begin by implementing Vulkan, OpenGL, Direct3D, CUDA, or another GPU
pipeline.

The renderer must nevertheless have a clean interface so a GPU renderer can
replace the CPU renderer later.

A future architecture may contain:

    CpuRenderer
    GpuRenderer

with equivalent high-level rendering semantics.

GPU acceleration becomes relevant later for:

- complex shaders
- large-scale dynamic resampling
- hillshade
- contours
- raster math
- reprojection
- 3D
- 4D
- interactive image processing

## Large Dataset Requirements

Large-file behavior is a core requirement, not an optimization to add later.

Never assume a raster fits into RAM.

The viewer should operate conceptually as:

    dataset
      -> required viewport
      -> required resolution
      -> tiles/windows
      -> asynchronous reads
      -> cache
      -> renderer

Requirements:

- bounded memory
- asynchronous disk I/O
- tile/window caching
- cache eviction
- prefetching where useful
- progressive refinement
- no UI blocking on disk
- no unnecessary full-raster copies

If the source file is poorly tiled, acknowledge the limitations of the storage
layout rather than pretending random access is free.

## Native Raster Format

Before supporting complicated formats, create a simple native test format.

A minimal format may contain:

    dimensions
    datatype
    origin
    pixel spacing
    nodata
    CRS identifier
    raster values

A simple sidecar metadata representation is acceptable for early development.

The native format exists to isolate viewer engineering from file-format
complexity.

## GeoTIFF

GeoTIFF/BigTIFF is the first major external raster format to support after
the native format.

Do not let GeoTIFF support determine the architecture.

The data model should expose something like:

    Raster
        width
        height
        bands
        datatype
        nodata
        geotransform
        CRS
        read_window(...)

File-format readers adapt their source format to this model.

## Geospatial Core

The initial geospatial implementation should be deliberately small.

Provide abstractions for:

    Coordinate
    CRS
    Extent
    Transform
    Projection

Initially support only the coordinate systems required to make radiometric
viewing useful.

Likely first projections:

- longitude/latitude
- Web Mercator
- UTM / Transverse Mercator

Do not attempt to reproduce all of PROJ.

Implement projection mathematics ourselves when practical, and expand based
on actual project requirements.

## UI / Vim Influence

scintilla should borrow the *interaction philosophy* of Vim without trying to
be Vim.

Important concepts:

- modes only where they improve interaction
- keyboard-first navigation
- commands
- key mappings
- marks
- jumps
- splits
- views
- status line
- predictable motion
- composable commands

Potential early mappings:

    h j k l     pan
    H J K L     faster pan
    + -         zoom
    gg          full extent
    G           dataset extent
    /           search
    m{key}      mark
    '{key}      jump to mark
    q           quit

These are examples, not rigid requirements. The interaction should be
designed and tested for ergonomics rather than blindly copying Vim.

## Buffers and External Editors

Do not implement a text editor.

Vim/Neovim remains the excellent tool for:

- source code
- manuscripts
- documentation
- configuration
- scripts

scintilla is the visualization counterpart.

Eventually the two programs should communicate through a small, explicit
protocol or command-line interface.

For example:

    rv survey.tif
    rv --goto 514232 4879123

The long-term goal is for a terminal workspace to make switching between
Neovim, scintilla, shells, and processing programs feel like moving between
different kinds of buffers.

Do not tightly couple scintilla to Neovim.

## Performance Targets

Treat responsiveness as a first-class requirement.

Initial aspirational targets:

- near-instant startup for normal datasets
- input response under one frame
- approximately 60 FPS for cached viewport updates
- visible content should appear immediately
- high-resolution data should progressively refine
- no visible UI stalls caused by disk access

Measure before optimizing.

Keep benchmarks in the repository.

## Concurrency

Initially use a simple architecture.

Conceptually:

    UI/main thread
        |
        +-- I/O worker(s)
        |
        +-- computation worker(s), if necessary

Do not create an elaborate task scheduler until measurements demonstrate the
need.

All shared-state ownership must be explicit.

## Testing

Tests are required for core mathematical and data functionality.

At minimum test:

- raster indexing
- coordinate transforms
- projection forward/inverse consistency
- window calculations
- tile calculations
- cache behavior
- color mapping
- zoom/pan mathematics
- nodata handling
- file boundary conditions
- large dimensions
- resize handling

Include synthetic datasets with known values.

Projection tests should compare forward followed by inverse transformation
against known tolerances.

## Development Process for a Long-Running Agent

Work incrementally.

Every substantial change should:

1. Build.
2. Run automated tests.
3. Run a focused manual test when terminal behavior is involved.
4. Check for regressions.
5. Update documentation if behavior or architecture changed.
6. Commit coherent milestones.

Do not spend long periods making speculative infrastructure.

At every point, keep the program buildable.

Prefer vertical slices over building entire subsystems in isolation.

Good milestones:

    M0: buildable Windows skeleton
    M1: terminal raw mode and input
    M2: Kitty image output
    M3: static native raster display
    M4: interactive pan/zoom
    M5: tile cache and bounded memory
    M6: asynchronous I/O
    M7: color mapping and inspection
    M8: geospatial coordinates
    M9: simple projections
    M10: GeoTIFF
    M11: polished Vim-like interaction

Each milestone should leave behind a usable program.

## Windows-First Rule

This rule is absolute for the initial development phase:

**Do not implement Linux or macOS platform code until the Windows platform
layer is complete.**

It is acceptable to design portable interfaces.

It is not acceptable to maintain fake or partial Linux/macOS implementations
just to make the architecture appear portable.

When Windows is complete, add Linux as the next platform, then macOS.

## Agent Behavior

The agent should behave like a long-running senior systems programmer.

Before implementing a substantial subsystem:

- inspect the existing code
- understand current interfaces
- identify the smallest useful increment
- check whether an existing implementation already solves the problem
- avoid unnecessary dependencies

Do not rewrite working code merely because another design looks cleaner.

Do not expand scope without a concrete reason.

Do not silently introduce third-party frameworks.

When uncertain between a simple implementation and a generalized framework,
choose the simple implementation unless future requirements clearly justify
the abstraction.

Maintain a concise architecture document as the implementation evolves.

## Definition of "Done" for the Initial Project

The first major objective is reached when the following works on Windows 11
inside WezTerm:

    rv survey.rvr

opens a large 2D scalar raster and allows the user to:

- immediately see the dataset
- pan with the keyboard
- zoom with the keyboard
- optionally use the mouse
- inspect values and coordinates
- change the color scale
- navigate a raster substantially larger than RAM
- resize the terminal without crashing or corrupting state
- maintain responsive interaction while data is being read
- quit cleanly

At that point, stop and evaluate the architecture before adding features.

The objective is not to accumulate functionality.

The objective is to establish an excellent foundation for a terminal-native
scientific viewer.
