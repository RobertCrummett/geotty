# What geotty rests on

Nothing is linked in. These are the pieces of other people's work that the
source contains or was written from.

## pygdb

`src/data/gdb.c` is a C reimplementation of the read half of
[pygdb](https://github.com/jcapriot/pygdb), an independent reverse-engineering
of Geosoft's `.gdb` format. The layout, the constants and the Speed
decompression are its findings; `docs/GDB.md` says how sure each is.

    MIT License

    Copyright (c) 2026 Joseph Capriotti

    Permission is hereby granted, free of charge, to any person obtaining a copy
    of this software and associated documentation files (the "Software"), to deal
    in the Software without restriction, including without limitation the rights
    to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
    copies of the Software, and to permit persons to whom the Software is
    furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all
    copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
    SOFTWARE.

## CET color maps

`src/render/cet.c`, and the ternary basis colors in `src/render/`, are Peter
Kovesi's, from *Good Colour Maps: How to Design Them* (arXiv:1509.03700),
released under a Creative Commons BY license. The tables are unmodified and
come by way of [colorcet](https://github.com/holoviz/colorcet).

## Other color maps

`viridis`, `magma`, `turbo` and `coolwarm` in `src/render/colormap.c` are a few
anchor points sampled from the published maps: viridis and magma from
Matplotlib, turbo from Google, and the cool-to-warm map from Kenneth Moreland.

## Coordinate systems

The table in `src/geo/epsg.h` is written by `tools/projtable.py` from the
descriptions [PROJ](https://proj.org) prints, which come from the EPSG
Geodetic Parameter Dataset, maintained by IOGP. The projection code is ours.

## LERC and Zstandard

`src/util/lerc.c` was written from the published description of Esri's
[LERC](https://github.com/Esri/lerc) (Apache 2.0) and checked against that
library; `src/util/zstd.c` was written from RFC 8878 and checked against the
[reference implementation](https://github.com/facebook/zstd). Neither library is
included. The small encoded samples in `tests/codec_fixtures.h` were written by
them, as those in `tests/hdf5_fixtures.h` were by the HDF5 library.

## Names

Geosoft and Oasis montaj belong to Seequent, ER Mapper to Hexagon, and Esri's
names to Esri. geotty is not affiliated with any of them; it reads their files.
