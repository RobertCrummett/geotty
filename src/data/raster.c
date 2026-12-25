#include "data/raster.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/ers.h"
#include "data/flat.h"
#include "data/gdb.h"
#include "data/gdf.h"
#include "data/geojson.h"
#include "data/geotiff.h"
#include "data/gpkg.h"
#include "data/gpx.h"
#include "data/grd.h"
#include "data/hdf5.h"
#include "data/kml.h"
#include "data/las.h"
#include "data/native.h"
#include "data/netcdf.h"
#include "data/shp.h"
#include "data/wkt.h"
#include "data/xyz.h"
#include "platform/platform.h"
#include "util/util.h"

int gty_dt_size(gty_datatype dt)
{
    switch (dt) {
    case GTY_DT_F32: return 4;
    case GTY_DT_F64: return 8;
    default:        return 0;
    }
}

const char *gty_dt_name(gty_datatype dt)
{
    switch (dt) {
    case GTY_DT_F32: return "float32";
    case GTY_DT_F64: return "float64";
    default:        return "unknown";
    }
}

void gty_raster_derive_levels(gty_raster *r, int nlevels)
{
    int i;

    if (nlevels < 1) nlevels = 1;
    if (nlevels > GTY_MAX_LEVELS) nlevels = GTY_MAX_LEVELS;
    r->nlevels = nlevels;
    r->lw[0] = r->width;
    r->lh[0] = r->height;
    for (i = 1; i < nlevels; i++) {
        r->lw[i] = (r->lw[i - 1] + 1) / 2;
        r->lh[i] = (r->lh[i - 1] + 1) / 2;
        if (r->lw[i] < 1) r->lw[i] = 1;
        if (r->lh[i] < 1) r->lh[i] = 1;
    }
}

int gty_raster_auto_levels(int64_t w, int64_t h, int tile_w, int tile_h)
{
    int n = 1;

    while (n < GTY_MAX_LEVELS && (w > tile_w || h > tile_h)) {
        w = (w + 1) / 2;
        h = (h + 1) / 2;
        n++;
    }
    return n;
}

int64_t gty_raster_tiles_x(const gty_raster *r, int level)
{
    return (r->lw[level] + r->tile_w - 1) / r->tile_w;
}

int64_t gty_raster_tiles_y(const gty_raster *r, int level)
{
    return (r->lh[level] + r->tile_h - 1) / r->tile_h;
}

int64_t gty_raster_tile_count(const gty_raster *r, int level)
{
    return gty_raster_tiles_x(r, level) * gty_raster_tiles_y(r, level);
}

int gty_raster_read_tile(gty_raster *r, int level, int64_t tx, int64_t ty, float *dst)
{
    int64_t n = (int64_t)r->tile_w * r->tile_h;

    if (level < 0 || level >= r->nlevels ||
        tx < 0 || ty < 0 ||
        tx >= gty_raster_tiles_x(r, level) || ty >= gty_raster_tiles_y(r, level)) {
        for (int64_t i = 0; i < n; i++) dst[i] = (float)NAN;
        return 0;
    }
    return r->ops->read_tile(r, level, tx, ty, dst);
}

void gty_raster_close(gty_raster *r)
{
    if (!r) return;
    gty_meta_free(r->meta);
    r->meta = NULL;
    if (r->ops && r->ops->close) r->ops->close(r);
}

/* Compared as a float, because the sample is one.
 *
 * Every reader hands samples over as float32 -- a float64 raster included,
 * since that is what the cache and the framebuffer hold -- so the question
 * is always "is this float the nodata float", and asking it in double was
 * asking a question about a number that is not in the file.
 *
 * It matters because a nodata value usually arrives as text.  GDAL writes
 * the GeoTIFF tag as ASCII, and the USGS Sierra gravity grids carry
 * "-3.40282299999999995e+38" -- which strtod turns into -3.402823e+38,
 * while the samples hold the float32 lowest, -3.4028234663852886e+38.  The
 * two differ in the seventh figure, the equality never fired, and
 * data/examples/sierra/geotiffs/cba.tif opened as one flat yellow blob on
 * a purple ground with every real value crushed against the top of a range
 * whose bottom was -3.4e38.  :info reported the nodata correctly the whole
 * time, which is what made it look like a color problem.
 *
 * Rounding the stored value to float instead is what GDAL itself does, and
 * it cannot lose a match the double comparison would have made: if a float
 * sample equals the nodata exactly as a double, then the nodata is exactly
 * a float and rounding it changes nothing. */
int gty_raster_is_nodata(const gty_raster *r, float v)
{
    if (isnan(v)) return 1;
    /* A scaled sample is no longer in the units the nodata value is in, and
       the reader that scaled it made this test first.  Asking again here
       would call a real value missing wherever it happened to land on the
       number: Sentinel-2 stores nodata as 0 and offsets by -0.1, so a
       stored 1000 is a reflectance of exactly 0. */
    if (r->scaled) return 0;
    return r->has_nodata && v == (float)r->nodata;
}

int gty_raster_select_band(gty_raster *r, int band)
{
    if (!r || band < 0 || band >= r->nbands) return -1;
    if (band == r->band) return 0;
    if (!r->ops || !r->ops->select_band) return -1;
    if (r->ops->select_band(r, band) != 0) return -1;
    r->band = band;
    return 0;
}

const char *gty_raster_band_name(const gty_raster *r, int band)
{
    const char *s;

    if (!r || !r->ops || !r->ops->band_name) return NULL;
    if (band < 0 || band >= r->nbands) return NULL;
    s = r->ops->band_name(r, band);
    return (s && *s) ? s : NULL;
}

const char *gty_raster_unit(const gty_raster *r, int band)
{
    return r ? gty_meta_unit_of(r->meta, band) : NULL;
}

/* Enough tiles to characterize a raster without reading it.  On a file with
   overviews the coarsest level is one tile and this never bites; on one
   without, it is the difference between a bounded estimate and reading
   everything. */
#define RANGE_TILES 16

int gty_raster_estimate_range(gty_raster *r, double *vmin, double *vmax)
{
    int      lv = r->nlevels - 1;
    int64_t  ntx = gty_raster_tiles_x(r, lv), nty = gty_raster_tiles_y(r, lv);
    int64_t  total = ntx * nty, step = 1;
    int64_t  n = (int64_t)r->tile_w * r->tile_h, i, k;
    float   *tile;
    double   lo = 0, hi = 0;
    int      any = 0;

    if (lv < 0 || ntx <= 0 || nty <= 0) return -1;
    if (total > RANGE_TILES) step = (total + RANGE_TILES - 1) / RANGE_TILES;

    tile = malloc((size_t)n * sizeof *tile);
    if (!tile) return -1;

    for (k = 0; k < total; k += step) {
        if (gty_raster_read_tile(r, lv, k % ntx, k / ntx, tile) != 0) continue;
        for (i = 0; i < n; i++) {
            float v = tile[i];
            if (gty_raster_is_nodata(r, v)) continue;
            /* An infinity is not a measurement, and one of them ruins the
               range for every real value beside it: the window becomes
               infinitely wide, every sample maps to the same color, and the
               normalized position comes out NaN.  Skipped like nodata --
               which is what it is, arrived at by a division somewhere
               upstream rather than by a decision.  isfinite rather than a
               magnitude test: 3e38 is a perfectly good float32 and belongs in
               the range. */
            if (!isfinite(v)) continue;
            if (!any) { lo = hi = v; any = 1; }
            else if (v < lo) lo = v;
            else if (v > hi) hi = v;
        }
    }
    free(tile);
    if (!any) return -1;
    *vmin = lo;
    *vmax = hi;
    return 0;
}

/* What a file that is not one of ours appears to be, and what to do about it.
 *
 * Worth the table because of what people actually have on disk in this line of
 * work: a NetCDF grid, a photograph, a downloaded archive, or -- the one that
 * wastes an afternoon -- an HTML error page saved under the name of the
 * dataset it failed to fetch.  "not a raster" sends somebody to look at their
 * command line.  "it looks like HTML" sends them to look at the file, which is
 * where the answer is.
 *
 * The advice differs by as much as the diagnosis does.  An archive wants
 * unpacking, not converting, and telling somebody to run gdal_translate on
 * their .zip is worse than saying nothing: it is confident and wrong. */
enum { ADV_GDAL, ADV_UNPACK, ADV_NONE, ADV_BADSHP,
       ADV_UTF16, ADV_REENCODED };

static const char *looks_like(const uint8_t *m, int *advice)
{
    static const struct {
        const char *magic;
        int         n;
        const char *what;
        int         advice;
    } K[] = {
        { "\x89PNG\r\n\x1a\n",  8, "a PNG",                    ADV_GDAL },
        { "\xff\xd8\xff",       3, "a JPEG",                   ADV_GDAL },
        { "GIF8",               4, "a GIF",                    ADV_GDAL },
        { "%PDF",               4, "a PDF",                    ADV_NONE },
        { "PK\x03\x04",         4, "a zip archive",            ADV_UNPACK },
        { "\x1f\x8b",           2, "gzip-compressed",          ADV_UNPACK },
        { "BZh",                3, "bzip2-compressed",         ADV_UNPACK },
        { "\xfd" "7zXZ",        6, "xz-compressed",            ADV_UNPACK },
        { "\x28\xb5\x2f\xfd",   4, "zstd-compressed",          ADV_UNPACK },
        { "7z\xbc\xaf",         4, "a 7-zip archive",          ADV_UNPACK },
        { "GRIB",               4, "GRIB",                     ADV_GDAL },
        { "SIMPLE",             6, "FITS",                     ADV_GDAL },
        { "<?xml",              5, "XML",                      ADV_NONE },
        { "<!DOC",              5, "HTML -- a failed download, perhaps",
                                                               ADV_NONE },
        { "<html",              5, "HTML -- a failed download, perhaps",
                                                               ADV_NONE },
        { "MZ",                 2, "a Windows program",        ADV_NONE },
        { "\x7f" "ELF",         4, "an ELF binary",            ADV_NONE },
        /* A shapefile reaching this table is one that failed the full check
           in gty_shp_looks_like -- the dispatcher tries that first, and
           anything sound is already open.  So the row is not "vector data,
           sorry": it is the narrower and more useful fact that the file
           starts like a shapefile and does not continue like one, which is
           what a truncated download looks like. */
        { "\x00\x00\x27\x0a",   4, "an ESRI shapefile",      ADV_BADSHP },
        /* Not a format at all -- an encoding, and one this program does not
           read.  It earns two rows because of where it comes from: `>` in
           Windows PowerShell writes UTF-16LE, and Excel's "Unicode Text
           (*.txt)" writes UTF-16 tab-separated.  Both are ordinary ways to
           get a survey out of a spreadsheet, and both used to arrive here
           as "it starts ff fe" with an offer of gdal_translate, which is
           the wrong tool for a file that is already a table.  The remedy
           is to save it again. */
        /* A TIFF with a UTF-8 byte-order mark in front of it, which no
           program writes and one shell manufactures: Windows PowerShell 5
           decodes what one native program pipes to the next as text and
           encodes it again, so `gdal_translate ... /vsistdout/ | geotty -`
           arrives as this.  Measured, on this machine, with exactly that
           line: the stream began ef bb bf 49.  Nothing is wrong with the
           file or with either program, and "it starts ef bb bf 49" with an
           offer of gdal_translate sends somebody back to the converter
           that just worked.  Ahead of the UTF-16 rows only for reading
           order; the magics do not overlap. */
        { "\xef\xbb\xbfII",       5, "a TIFF",               ADV_REENCODED },
        { "\xef\xbb\xbfMM",       5, "a TIFF",               ADV_REENCODED },
        { "\xff\xfe",             2, "text in UTF-16",          ADV_UTF16 },
        { "\xfe\xff",             2, "text in UTF-16",          ADV_UTF16 },
    };
    size_t i;

    *advice = ADV_GDAL;
    for (i = 0; i < sizeof K / sizeof K[0]; i++) {
        if (memcmp(m, K[i].magic, (size_t)K[i].n) == 0) {
            *advice = K[i].advice;
            return K[i].what;
        }
    }

    /* Nothing recognized.  Printable ASCII in the first eight bytes is worth
       saying anyway: most text formats are somebody's own, and knowing it is
       text is most of the way to knowing what to do with it. */
    for (i = 0; i < 8; i++) {
        if (!((m[i] >= 0x20 && m[i] < 0x7f) || m[i] == '\t' ||
              m[i] == '\r' || m[i] == '\n'))
            return NULL;
    }
    return "text";
}

/* Formats are told apart by their first bytes.  Extensions are a hint, not a
   fact -- a GeoTIFF may be called .tif, .tiff, .gtiff or nothing at all, and a
   file with the wrong extension should still open.

   A kilobyte is read rather than eight bytes, because not every format
   announces itself in the first word: an ER Mapper header is text, and the
   line that identifies it is the first line rather than the first byte. */
void gty_raster_beside(gty_raster *r, const char *path)
{
    if (r->nbeside < GTY_NBESIDE)
        snprintf(r->beside[r->nbeside++], sizeof r->beside[0], "%s", path);
}

int gty_raster_stamp(const gty_raster *r, uint64_t *size, uint64_t *mtime)
{
    char file[sizeof r->path];
    int  i;

    snprintf(file, sizeof file, "%s", r->path);
    if (r->path_len) file[r->path_len] = 0;
    if (gty_file_stamp(file, size, mtime) != 0) return -1;
    for (i = 0; i < r->nbeside; i++) {
        uint64_t sz = 0, tm = 0;

        /* Multiplied rather than added, so that two files exchanging sizes
           or times is a change and not a sum that comes out the same. */
        if (gty_file_stamp(r->beside[i], &sz, &tm) != 0) sz = tm = 0;
        *size  = *size * 1000003u + sz;
        *mtime = *mtime * 1000003u + tm;
    }
    return 0;
}

/* The header of a bare file of samples, when one is beside it.
 *
 * survey.bil and survey.img are numbers from the first byte, so what they are
 * is decided by survey.hdr or survey.img.hdr being there and reading as one
 * of the two kinds of header.  Returns 0 when neither does.
 *
 * Numbers can also begin like anything: an even gray of 50 is a table of
 * digits, and 255 254 is the mark UTF-16 starts with.  So a file with an
 * extension samples are given goes by its header whatever its first bytes
 * resemble, and any other -- survey.zip, survey.txt, survey.prj -- only when
 * `seems`, which is what they do resemble, is nothing. */
enum { HDR_NONE, HDR_ENVI, HDR_ESRI };

static int header_beside(const char *path, const char *seems,
                         char *out, size_t outsz)
{
    static const char *const EXT[] = { ".bil", ".bip", ".bsq", ".flt", ".img",
                                       ".dem", ".dat", ".raw", ".bin",
                                       ".envi" };
    const char *dot = strrchr(gty_path_basename(path), '.');
    int         i, trusted = 0;
    char        name[2][1024];

    if (strcmp(path, "-") == 0) return HDR_NONE;
    if (snprintf(name[0], sizeof name[0], "%s.hdr", path) >=
        (int)sizeof name[0])
        return HDR_NONE;
    gty_flat_ext(path, ".hdr", name[1], sizeof name[1]);
    for (i = 0; dot && i < GTY_COUNT(EXT); i++)
        trusted |= gty_flat_is(dot, strlen(dot), EXT[i]);
    for (i = 0; i < 2; i++) {
        char junk[64], *text;
        int  kind = HDR_NONE;

        if (i == 1 && ((seems && !trusted) || strcmp(name[1], path) == 0))
            break;
        text = gty_flat_head(name[i], 1024, junk, sizeof junk);
        if (!text) continue;
        if (gty_envi_looks_like(text, strlen(text)))      kind = HDR_ENVI;
        else if (gty_esri_looks_like(text, strlen(text))) kind = HDR_ESRI;
        free(text);
        if (kind) {
            snprintf(out, outsz, "%s", name[i]);
            return kind;
        }
    }
    return HDR_NONE;
}

/* Which reader it was, as `:h` names it, so that :info can say where the
   manual talks about this file.  tools/wordcheck.py asks for each. */
static gty_raster *as(const char *kind, gty_raster *r)
{
    if (r) r->kind = kind;
    return r;
}

static gty_raster *open_by_content(const char *path, char *err, int errsz)
{
    uint8_t  magic[2056];                /* as far in as an HDF5 file may begin */
    char     hdr[1024];
    gty_file *f;
    int64_t  size;
    size_t   n, whole;
    const char *seems;
    int      got, algorithm = 0, advice, hgt;

    f = gty_file_open_read(path);
    if (!f) {
        char why[160];
        if (gty_gpkg_split(path)) return as("geopackage", gty_gpkg_open(path, err, errsz));
        gty_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", path, why);
        return NULL;
    }
    size = gty_file_size(f);
    whole = (size > 0 && (uint64_t)size < sizeof magic) ? (size_t)size
                                                        : sizeof magic;
    got = size >= 8 && gty_file_pread(f, magic, whole, 0) == 0;
    n = GTY_MIN(whole, 1024);
    gty_file_close(f);
    if (!got) {
        snprintf(err, (size_t)errsz, "%s: too short to be a raster", path);
        return NULL;
    }

    /* Before the readers, not in the what-is-this table below: a session
       is plain text with numbers in it, and the delimited-text reader
       would otherwise claim it and complain about its columns.  The magic
       is spelled here as well as in app/session.c because data/ cannot
       reach up the layers; the session round-trip test holds the two
       spellings together.

       Its length comes from the string rather than being counted by hand.
       It was written 19, counted off the words it matched -- right at the
       time, and the kind of right that stops being right the moment the
       words change, as they did when this project was renamed. */
    {
        static const char SESSION[] = "# geotty session";
        const size_t m = sizeof SESSION - 1;

        if (n >= m && memcmp(magic, SESSION, m) == 0) {
            snprintf(err, (size_t)errsz,
                     "%s: a geotty session -- it opens from the command "
                     "line, alone: geotty %s   (:h session)", path, path);
            return NULL;
        }
    }

    if (memcmp(magic, GTY_NATIVE_MAGIC, 8) == 0)
        return as("gty", gty_native_open(path, err, errsz));
    if ((magic[0] == 'I' && magic[1] == 'I') ||
        (magic[0] == 'M' && magic[1] == 'M')) {
        /* Two bytes are thin evidence against a file of samples: an 8-bit
           image whose corner is a flat 73 or 77 begins this way too.  So a
           version that is not a TIFF's sends it on when a header explains
           it, and only then -- the TIFF reader words the refusal better. */
        int v = magic[0] == 'I' ? magic[2] | magic[3] << 8
                                : magic[3] | magic[2] << 8;

        if (v == 42 || v == 43 || !header_beside(path, NULL, hdr, sizeof hdr))
            return as("tiff", gty_geotiff_open(path, err, errsz));
    }
    /* The byte after the three letters is the version, and a text file that
       happens to start with them has a letter there. */
    if (memcmp(magic, "CDF", 3) == 0 && magic[3] < 9)
        return as("netcdf", gty_netcdf_open(path, err, errsz));
    if (gty_hdf5_looks_like(magic, whole))
        return as("hdf5", gty_hdf5_open(path, err, errsz));
    if (memcmp(magic, GTY_GDB_MAGIC, 4) == 0)
        return as("gdb", gty_gdb_open(path, err, errsz));
    if (gty_grd_looks_like(magic, n))
        return as("grd", gty_grd_open(path, err, errsz));
    if (gty_ers_looks_like(magic, n, &algorithm))
        return as("ers", gty_ers_open(path, err, errsz));
    if (gty_envi_looks_like(magic, n))
        return as("envi", gty_envi_open(path, NULL, err, errsz));
    if (gty_surfer_looks_like(magic, n))
        return as("surfer", gty_surfer_open(path, err, errsz));
    /* Before delimited text, which an ASCII grid would also pass for. */
    if (gty_esri_looks_like(magic, n))
        return as("esri", gty_esri_open(path, NULL, err, errsz));
    /* Vector data, which is a different kind of thing and not a bad raster.
       Both are read here rather than refused with advice: a survey directory
       holds the grids and the flight lines side by side, and telling somebody
       to grid their flight lines before looking at them is telling them to
       interpolate away the thing they opened the file to see. */
    if (gty_shp_looks_like(magic, n))
        return as("shapefile", gty_shp_open(path, err, errsz));
    if (gty_las_looks_like(magic, n))
        return as("las", gty_las_open(path, err, errsz));
    /* The other .las, which is full of numbers and would go to the text
       reader as a table with no coordinates in it. */
    if (gty_las_is_well_log(magic, n)) {
        snprintf(err, (size_t)errsz,
                 "%s: a well log (Log ASCII Standard), not a LAS point cloud "
                 "-- the two share an extension.  It is curves against depth "
                 "in one hole, with nothing in it to draw on a map", path);
        return NULL;
    }
    if (gty_geojson_looks_like(magic, n))
        return as("geojson", gty_geojson_open(path, err, errsz));
    if (gty_kml_looks_like(magic, n) ||
        (memcmp(magic, "PK\x03\x04", 4) == 0 && gty_kmz_looks_like(path)))
        return as("kml", gty_kml_open(path, err, errsz));
    if (gty_gpx_looks_like(magic, n))
        return as("gpx", gty_gpx_open(path, err, errsz));
    if (gty_gpkg_looks_like(magic, n))
        return as("geopackage", gty_gpkg_open(path, err, errsz));
    if (algorithm) {
        /* The .ers extension carries two unrelated things, and this is the
           other one.  "Not a raster" would be true and useless: the file is
           exactly what it claims to be and is not what was wanted. */
        snprintf(err, (size_t)errsz,
                 "%s: an ER Mapper algorithm rather than a raster -- .ers "
                 "names both.  The dataset it processes is a different file",
                 path);
        return NULL;
    }

    /* A definition of survey columns, or the data that has one beside it.
       Ahead of plain text, which the data half also looks like and which
       would have to guess at what the definition says. */
    if (gty_gdf_looks_like(magic, n) || gty_gdf_is_data(path, magic, n))
        return as("gdf", gty_gdf_open(path, err, errsz));
    /* Files of bare samples, which are known by their name or by the header
       beside them and by nothing in themselves. */
    seems = looks_like(magic, &advice);
    hgt = gty_hgt_looks_like(path, size);
    if (hgt == 2 || (hgt && !seems))
        return as("hgt", gty_hgt_open(path, err, errsz));
    switch (header_beside(path, seems, hdr, sizeof hdr)) {
    case HDR_ENVI: return as("envi", gty_envi_open(hdr, path, err, errsz));
    case HDR_ESRI: return as("esri", gty_esri_open(hdr, path, err, errsz));
    }

    /* Delimited text, last of all: it is identified by looking like a table
       of numbers rather than by a magic number, so every format that does
       announce itself gets first refusal.  A column of geometry is asked
       about before columns of coordinates, because a table may have both and
       only one of them says what it is. */
    if (gty_wkt_looks_like(magic, n))
        return as("wkt", gty_wkt_open(path, err, errsz));
    if (gty_xyz_looks_like(magic, n))
        return as("csv", gty_xyz_open(path, err, errsz));

    /* The data half of an ERS pair has no extension and no magic number, so
       it arrives here looking like nothing at all -- when the whole dataset
       is in fact present and only the argument is wrong. */
    if (gty_ers_header_beside(path, hdr, (int)sizeof hdr) == 0) {
        snprintf(err, (size_t)errsz,
                 "%s: this is the data half of an ER Mapper pair -- open "
                 "%s instead, which is the header that says what these "
                 "bytes are", path, gty_path_basename(hdr));
        return NULL;
    }

    {
        char        head[64];
        /* What the command should be run on.  Standard input has no name
           to hand to another program, and "gdal_translate - out.tif" is
           advice nobody can follow -- the file is whatever was upstream. */
        const char *in = strcmp(path, "-") == 0 ? "FILE" : path;

        /* Say what it is, or failing that what it starts with -- four bytes
           somebody can look up is better than a refusal with no evidence in
           it. */
        if (seems)
            snprintf(head, sizeof head, "it looks like %s", seems);
        else
            snprintf(head, sizeof head, "it starts %02x %02x %02x %02x",
                     magic[0], magic[1], magic[2], magic[3]);

        /* The command is spelled out with this file's name in it, the way the
           overview advice is, because a suggestion you have to assemble is a
           suggestion you have to think about. */
        if (advice == ADV_GDAL)
            snprintf(err, (size_t)errsz,
                     "%s: not a raster this program reads -- %s.  "
                     "gdal_translate -of GTiff %s out.tif converts most "
                     "things", path, head, in);
        else if (advice == ADV_UNPACK)
            snprintf(err, (size_t)errsz,
                     "%s: not a raster this program reads -- %s, so unpack "
                     "it first", path, head);
        else if (advice == ADV_BADSHP)
            snprintf(err, (size_t)errsz,
                     "%s: %s that stops before its header ends, or is not "
                     "version 1000 -- geotty reads whole shapefiles, so this one "
                     "arrived damaged", path, seems);
        else if (advice == ADV_UTF16)
            snprintf(err, (size_t)errsz,
                     "%s: %s, which this does not read -- save it as UTF-8 "
                     "and it reads as a table", path, seems);
        else if (advice == ADV_REENCODED)
            snprintf(err, (size_t)errsz,
                     "%s: %s that a shell re-encoded as text on its way "
                     "down the pipe -- Windows PowerShell 5 does that to "
                     "bytes.  PowerShell 7.4, cmd and Git Bash do not, and "
                     "neither does a file", path, seems);
        else
            snprintf(err, (size_t)errsz,
                     "%s: not a raster this program reads -- %s",
                     path, head);
    }
    return NULL;
}

/* The description beside a file, which is where an agency puts everything it
 * was asked to say: FGDC and ISO 19139 as FILE.xml, ESRI's and Geosoft's under
 * the same name, and GDAL's FILE.aux.xml.  And NAME.xml for NAME.tif, which is
 * how the USGS ships them. */
static void beside(gty_raster *r)
{
    static const char *const EXT[] = { ".xml", ".aux.xml" };
    char   file[sizeof r->path], x[3][sizeof r->path + 16];
    char  *dot, *base;
    int    i;

    if (strcmp(r->path, "-") == 0) return;
    snprintf(file, sizeof file, "%s", r->path);
    if (r->path_len) file[r->path_len] = 0;
    for (i = 0; i < 2; i++) {
        snprintf(x[i], sizeof x[i], "%s%s", file, EXT[i]);
    }
    base = (char *)gty_path_basename(file);
    dot = strrchr(base, '.');
    x[2][0] = 0;
    if (dot && dot != base) {
        *dot = 0;
        snprintf(x[2], sizeof x[2], "%s.xml", file);
    }
    for (i = 0; i < 3; i++) {
        gty_meta *said = NULL;

        if (!x[i][0] || !gty_meta_xml_file(&said, x[i])) continue;
        gty_meta_add(&r->meta, "described in", gty_path_basename(x[i]));
        gty_meta_join(&r->meta, said);
    }
}

gty_raster *gty_raster_open(const char *path, char *err, int errsz)
{
    gty_raster *r = open_by_content(path, err, errsz);

    if (r) beside(r);
    return r;
}
