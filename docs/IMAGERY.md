# Satellite and aerial imagery

What is commonly published, where it is, what each product turned out to be
when it was downloaded and opened, and what that changed in geotty. `:h imagery`
is the short form of this for somebody at a keyboard.

Everything here was measured on 15 November 2026 against files fetched that
day. Nothing below is recalled from documentation unless it says so.


## What was downloaded

All of it is free. The first four need no account.

| product | from | file | as published |
|---|---|---|---|
| Sentinel-2 L2A, one band | Earth Search on AWS | `B04.tif`, 227 MB | 10980 x 10980 uint16, deflate, differenced, 1024 tiles, 5 levels |
| Sentinel-2 L2A, true color | Earth Search on AWS | `TCI.tif`, 352 MB | 10980 x 10980, three uint8 bands in one file, deflate |
| Landsat 9 C2 L2, one band | Planetary Computer | `..._SR_B4.TIF`, 95 MB | 7741 x 7861 uint16, deflate, 256 tiles, 7 levels |
| NAIP aerial, 2024 | Planetary Computer | `m_3711846_sw_11_060_20240921.tif`, 462 MB | 10070 x 12360, four uint8 bands, BigTIFF, deflate, 6 levels |
| OpenAerialMap, six most recent | `api.openaerialmap.org` | headers only, then one whole, 14 MB | three uint8 bands, **JPEG**, YCbCr, with a mask |

Scene `S2B_11SLB_20250917_0_L2A` (0.1% cloud), `LC09_L2SP_041034_20251029`,
and the NAIP quarter-quad named above, all over the Owens Valley in California
so that they overlap the Copernicus tile already in `data/examples`.

### Getting them again

Sentinel-2 is a search and then plain URLs:

    curl -s -X POST https://earth-search.aws.element84.com/v1/search \
      -H "Content-Type: application/json" \
      -d '{"collections":["sentinel-2-l2a"],"limit":1,
           "query":{"grid:code":{"eq":"MGRS-11SLB"},"eo:cloud_cover":{"lt":2}}}'

The answer lists an `href` for each band under `assets` -- `red`, `green`,
`blue`, `nir`, `visual` -- and each is an ordinary download.

The Planetary Computer is the same search at
`https://planetarycomputer.microsoft.com/api/stac/v1/search` with collection
`landsat-c2-l2` or `naip`, and one more step: each `href` has to be signed,
which is an anonymous request that hands the URL back with a read token on it.

    https://planetarycomputer.microsoft.com/api/sas/v1/sign?href=URL

Landsat is also in an AWS bucket, but that one charges the requester and so
needs an account; USGS EarthExplorer needs a free one.


## What geotty did with them

**Four of the five opened as published.** No conversion, no option: the
whole of Sentinel-2 and Landsat, NAIP, and the elevation model. The fifth
does now -- see OpenAerialMap, below.

**None of them was a picture.** A band opened as one band through a colormap,
and the true-color file opened as "3 bands, showing 1". The only thing that
composed three channels was `:ternary`, through a basis balanced for three
unrelated counts, after opening the file three times by hand. So:

    geotty --rgb B04.tif B03.tif B02.tif    then press a
    geotty --rgb TCI.tif

`:rgb` is the ternary composite in plain red, green and blue, and with one
file of three or more bands it does the opening. Bytes are drawn 0 to 255 as
they are. Timed with `--render` at 600 x 600: 0.45 s for three 10980-square
bands, 1.1 s for the true-color file.

**The NAIP photograph took 24 seconds to draw whole.** geotty had kept two of
its six pyramid levels. GDAL's COG driver rounds an odd dimension *down* when
it halves -- 5035, then 2517 -- and geotty derives the sizes rounding up and
matched them exactly, so the chain stopped at the second level and the picture
was averaged from 31 million samples. A level short by one sample is used now:
0.47 s. The last column of such a level is not in the file and reads as
missing; `geotiff.c` has the argument for why that is the right price. This
was not on the list of things expected to matter, and it is the one that would
have been noticed first.

**The numbers were counts.** A Sentinel-2 reflectance is stored x 0.0001 -
0.1 and a Landsat one x 0.0000275 - 0.2. Neither file says so: both
publish the pair in the catalog entry beside the file, and the TIFFs carry
no scale at all (tag 42112 holds only the resampling method in Sentinel's and
is absent from Landsat's). So for these two products there is nothing in the
file to honor, and the readout is still a count.

What geotty does now is honor the pair where a file *does* carry it, in GDAL's
tag, which is what `gdal_translate -a_scale -a_offset` writes and what it
writes by itself when converting packed netCDF or HDF. Checked on a window of
the real band: a stored 2568 reads 0.1568. Nodata is tested on the count,
first -- Sentinel's nodata is 0, so a stored 1000 is a real reflectance of
exactly zero and would otherwise be a hole.

**OpenAerialMap did not open.** Six of the six most recent uploads are JPEG
inside TIFF (compression 7, YCbCr), and geotty refused them and named the
`gdal_translate` that makes a readable copy. That is one common source out of
five, and it is the one a drone survey comes from, so the decoder was
written: `src/util/jpeg.c`, baseline JPEG as a TIFF holds it and nothing
more.

The same files keep a transparency mask as a second directory at full size,
between the image and its overviews, and the overview search stopped at it --
a decoder alone would have found one level of six. The mask is stepped over
now.

The smallest of the six, 10901 x 11158 in 14 MB: 0.19 s to draw whole and
0.22 s at full resolution, with `--rgb`. Against GDAL's decode of the same
1024-square window, as two renders compared pixel by pixel: mean difference
0.62, 0.30 and 0.66 counts on red, green and blue, ten at worst, at ten
pixels in 360,000. That residue is the chroma, which libjpeg smooths and geotty
replicates.

ZSTD, LERC and WebP were looked for and not found in any of these. The first
two are read now all the same; WebP is refused by name.


### How the JPEG decoder was checked

Against libjpeg on streams libjpeg wrote, to one count
(`tests/jpeg_fixtures.h`); by 25 deliberate faults, every one of which the
suite catches; by every prefix of three streams; under AddressSanitizer; and
by `tools\fuzz.py` with two JPEG GeoTIFFs among its seeds -- 8,550 runs over
19 seeds, no crash, no hang, 103 distinct refusals from the TIFF reader.

Photographed: the drone survey in WezTerm, in pixels, three times alike; and
the Sentinel-2 true-color file in Alacritty, in quadrants. A first WezTerm
photograph showed the picture a third of the size it should be. That was the
camera: it was taken while the fuzzer and a mutation run had the machine
busy, between the two layouts geotty makes as the terminal reports its size, and
the log of a later run shows both. Three repeats on a quiet machine filled
the window.


## What is not GeoTIFF

NetCDF and HDF5 are read (`docs/FORMATS.md`), though no VIIRS, GOES or
Sentinel-3 product has been tried. The rest go by way of a converter and a pipe
(`:h shell`), not attempted here beyond the commands:

| what | where it turns up | |
|---|---|---|
| JPEG 2000 | Sentinel-2 straight from Copernicus, as `.SAFE` | `gdal_translate -of GTiff B04.jp2 /vsistdout/ \| geotty -` |
| HDF4, HDF-EOS | MODIS | the same, naming the subdataset |
| GRIB | weather models | the same |

These rows are recalled, not measured: none of those files was fetched.
`gdal_translate` carries the scale and offset across into the GeoTIFF it
writes, and geotty then applies them.

A pipe is held in memory and refused past 1024 MB, so a whole scene goes by
way of a file instead.


## Not established

- Whether the per-channel stretch `a` gives is a fair true color. It
  stretches each band to its own percentiles, which removes a color cast and
  can also remove a real one. The ready-made true-color file is the
  reference and the two were compared by eye, once.
- Anything about a scene crossing the antimeridian, or in a polar system.
- Sentinel-1 and other radar. Not downloaded.
