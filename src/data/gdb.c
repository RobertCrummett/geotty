/* gdb.c -- reading Geosoft Oasis montaj databases, and gridding them.
 *
 * The format is undocumented and this is a reimplementation in C of the
 * read half of pygdb (github.com/jcapriot/pygdb, MIT; see THIRD_PARTY.md),
 * which derived the layout by oracle-diffing controlled fixtures against
 * Geosoft's own API.  Every offset
 * and constant below comes from there; docs/GDB.md says which parts are
 * verified against real files and which are inference.
 *
 * Three things make the format tractable:
 *
 *   - The file is a heap of 1 KiB pages, each beginning cc cc 00 ff.  Pages
 *     holding channel data are told apart from directory pages by the double
 *     1.0 sitting at a fixed offset after the header.
 *   - Every channel-data page carries a symbol id that packs which line and
 *     which channel it belongs to: line * channels_max + channel.  That is
 *     read out of the file rather than inferred from the order blocks appear
 *     in, which in real files is not the order anybody would guess.
 *   - Names live in 128-byte descriptor records, found by anchoring on a
 *     field that always holds 1.0 and validating what surrounds it.
 *
 * What arrives is a table of survey lines, not a picture, so the second half
 * of this file grids it.  See the header for what that does and does not
 * claim to be.
 */

#include "data/gdb.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/platform.h"
#include "util/inflate.h"
#include "util/log.h"
#include "util/util.h"

/* ------------------------------------------------------------- constants */

static const uint8_t PAGE_MAGIC[4]  = { 0xcc, 0xcc, 0x00, 0xff };
static const uint8_t ONE_DOUBLE[8]  = { 0, 0, 0, 0, 0, 0, 0xf0, 0x3f };
static const uint8_t SENTINEL[8]    = { 0x0f, 0x0e, 0xff, 0xfe,
                                        0x12, 0x34, 0x56, 0x78 };
/* A Speed chunk is either LZRW1-compressed or held verbatim.  The two magics
   differ by exactly 0x04040404, which is presumably how the writer marks
   "compressing this was not worth it". */
static const uint8_t SPEED_MAGIC[4]  = { 0xc7, 0xd6, 0xe5, 0xf4 };
static const uint8_t SPEED_STORED[4] = { 0xc3, 0xd2, 0xe1, 0xf0 };

/* Geosoft's GS_* scalar type codes, as they appear in a channel descriptor's
   category field.  Negative codes are not in this table: they are fixed-width
   NUL-terminated string channels whose width in bytes is the magnitude of the
   code.
 *
 * Each type has a dummy value that means "no reading here".  They are part of
 * the format rather than a convention -- Geosoft's own reader surfaces them as
 * no-data -- so an unsigned byte channel really does lose the value 255. */
enum {
    GS_BYTE = 0, GS_USHORT = 1, GS_SHORT = 2, GS_LONG = 3, GS_FLOAT = 4,
    GS_DOUBLE = 5, GS_UBYTE = 6, GS_ULONG = 7, GS_LONG64 = 8, GS_ULONG64 = 9
};

static const struct {
    int         size;
    const char *name;
} GS_TYPE[10] = {
    { 1, "int8"    }, { 2, "uint16" }, { 2, "int16"   }, { 4, "int32"  },
    { 4, "float32" }, { 8, "float64" }, { 1, "uint8"  }, { 4, "uint32" },
    { 8, "int64"   }, { 8, "uint64" }
};

/* Descriptor record geometry.  64 is Geosoft's own DB_SYMB_NAME_SIZE. */
enum {
    DESC_SIZE       = 128,
    DESC_NAME_SIZE  = 64,
    DESC_TYPE_OFF   = 76,    /* int16 DB_CATEGORY_*            */
    DESC_ONE_OFF    = 100,   /* the 1.0 double, our anchor     */
    DESC_ARRAY_OFF  = 110    /* int16 values per row           */
};

/* Line records share the channel record's shape but carry a line category
   here instead, and lack the 1.0 that channel records have at +100. */
enum { LINE_NORMAL = 100, LINE_GROUP = 200 };

/* And what else a descriptor says.  A channel: how to print it, which is the
   only sign that a column of hours is a clock.  A line: when it was flown,
   whether it is a tie, and on which flight. */
enum {
    DESC_FORMAT_OFF = 84,    /* int16: 0 plain, 2 time, 3 date, 4 angle */
    LINE_DATE_OFF   = 84,    /* double, in years: 2022.7096           */
    LINE_KIND_OFF   = 96,    /* int32: 0 normal, 2 tie                */
    LINE_FLIGHT_OFF = 100    /* int32                                 */
};

/* A registry is records of KEY NUL VALUE NUL, the first of them this far into
   its page.  The bounds are for a damaged file: a channel has three or four
   records, and twelve when it carries a coordinate system. */
enum {
    REG_RECORD_SIZE = 256,
    REG_FIRST       = 128,
    REG_MAX_RECORDS = 64,
    REG_MAX_PAGES   = 512
};

/* How wide a string channel we will believe in, so that arbitrary negative
   noise in a type field cannot become a gigantic element size. */
enum { MAX_STRING_WIDTH = 1024 };

/* Sanity ceilings.  A block claiming more rows than this is a false positive
   from the page scan, not a channel. */
enum { MAX_ROWS = 100000000 };

/* ------------------------------------------------------------ byte access */

static uint16_t rd_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static int16_t rd_i16(const uint8_t *p) { return (int16_t)rd_u16(p); }

static uint32_t rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int32_t rd_i32(const uint8_t *p) { return (int32_t)rd_u32(p); }

static uint64_t rd_u64(const uint8_t *p)
{
    return (uint64_t)rd_u32(p) | ((uint64_t)rd_u32(p + 4) << 32);
}

static double rd_f64(const uint8_t *p)
{
    double d;
    uint64_t v = rd_u64(p);
    memcpy(&d, &v, sizeof d);
    return d;
}

static float rd_f32(const uint8_t *p)
{
    float f;
    uint32_t v = rd_u32(p);
    memcpy(&f, &v, sizeof f);
    return f;
}

/* memmem, which is not standard C.  Only ever called with short needles. */
static int64_t find_bytes(const uint8_t *hay, int64_t haylen,
                          const uint8_t *needle, int n, int64_t from)
{
    int64_t i;

    if (n <= 0 || haylen < n) return -1;
    for (i = from; i <= haylen - n; i++)
        if (hay[i] == needle[0] && memcmp(hay + i, needle, (size_t)n) == 0)
            return i;
    return -1;
}

/* ------------------------------------------------- Speed (LZRW1) decoding */

/* The stream is a sequence of groups.  Each group is a 16-bit control word
 * followed by up to 16 items; bit i of the control word, counting from the
 * least significant, says whether item i is a back-reference or a raw byte.
 *
 *   bit set    COPY, two bytes c1 c2:
 *                offset = c2 | ((c1 & 0xf0) << 4)    12 bits, 1..4095
 *                length = (c1 & 0x0f) + 1            1..16
 *              The copy reads from output already produced and may overlap
 *              the current end of it, which is how a run of one repeated
 *              value is encoded.  Hence the byte-at-a-time loop: memcpy or
 *              memmove would both be wrong here.
 *   bit clear  LITERAL, one raw byte.
 *
 * Decoding stops the moment `dstcap` bytes exist.  The last group is usually
 * only partly consumed and the bytes after it are padding, so running out of
 * input is only an error if the output is still short. */
int64_t gty_gdb_speed_decompress(const void *src, size_t srclen, void *dst,
                                size_t dstcap)
{
    const uint8_t *in = src;
    uint8_t       *out = dst;
    size_t         pos = 0, made = 0;

    while (made < dstcap) {
        unsigned control;
        int      i;

        if (pos + 2 > srclen) return -1;
        control = (unsigned)in[pos] | ((unsigned)in[pos + 1] << 8);
        pos += 2;

        for (i = 0; i < 16 && made < dstcap; i++) {
            if (control & (1u << i)) {
                size_t offset, length, start, k;

                if (pos + 2 > srclen) return -1;
                offset = (size_t)in[pos + 1] |
                         (((size_t)in[pos] & 0xf0u) << 4);
                length = ((size_t)in[pos] & 0x0fu) + 1;
                pos += 2;
                if (offset == 0 || offset > made) return -1;
                if (length > dstcap - made) length = dstcap - made;
                start = made - offset;
                for (k = 0; k < length; k++) out[made + k] = out[start + k];
                made += length;
            } else {
                if (pos >= srclen) return -1;
                out[made++] = in[pos++];
            }
        }
    }
    return (int64_t)made;
}

/* ------------------------------------------------------------- the reader */

typedef struct {
    char    name[DESC_NAME_SIZE];
    int     type_code;     /* GS_* code, or negative string width */
    int     array_size;
    int     format;
    int64_t off;           /* where the record was, for the line filter */
} gdb_chan;

typedef struct {
    char   name[DESC_NAME_SIZE];
    double date;
    int    kind, flight;
} gdb_line;

/* A registry that somebody owns: the database, or one channel of it. */
typedef struct {
    int64_t off;           /* of the first record      */
    int     slot;          /* of the symbol that names it */
    int     n;
} gdb_reg;

enum { SCHEME_RAW = 0, SCHEME_ZLIB = 1, SCHEME_SPEED = 2 };

typedef struct {
    int64_t payload_off;
    int64_t payload_len;    /* bytes on disk                       */
    int64_t unc_size;       /* bytes after decompression           */
    int64_t rows;
    int     type_code;
    int     array_size;
    int     scheme;
    int     line, chan;     /* resolved from the page's symbol id  */
} gdb_block;

typedef struct {
    gty_file  *f;
    int64_t   size;
    int       comp_type;    /* 0 none, 1 speed, 2 size             */
    int       lines_max, chans_max, page_size;
    int       chan_first;   /* the number of channel 0 among all symbols */

    gdb_chan *chans;  int nchans,  chans_cap;
    gdb_line *lines;  int nlines,  lines_cap;
    gdb_block *blocks; int nblocks, blocks_cap;
    gdb_reg  *regs;   int nregs;

    /* Blocks sorted by line, and where each run of one line begins.  A
       survey has thousands of lines and hundreds of thousands of blocks, so
       finding a line's channels by scanning them all would be quadratic.
       The runs come from the blocks rather than from the line descriptor
       table: every block states its own line, and a file whose line names
       did not parse still has all of its data. */
    int      *run_at;       /* index of the first block of run i  */
    int       nruns;

    int       xchan, ychan;      /* channel indices, -1 if not found */
    int      *bands;  int nbands; /* channel index per band          */

    /* Channels that would not decode.  Without this a block that failed to
       decompress is indistinguishable from a channel full of no-data, and
       the message blames the survey for the reader's problem. */
    int       unreadable;

    char      csname[64];
    gty_proj   proj;
    int       has_proj;

    /* The gridded band currently in memory, and the pyramid over it. */
    float    *levels[GTY_MAX_LEVELS];
    int       gridded_band;
    double    cell;
} gdb;

/* ---------------------------------------------------- descriptor validity */

static int name_is_identifier(const uint8_t *p, int n)
{
    int i;

    if (n < 1) return 0;
    if (!((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z') ||
          p[0] == '_'))
        return 0;
    for (i = 1; i < n; i++)
        if (!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'A' && p[i] <= 'Z') ||
              (p[i] >= 'a' && p[i] <= 'z') || p[i] == '_'))
            return 0;
    return 1;
}

/* The name field is a fixed 64 bytes: the name, then NUL to the end.  Real
   descriptors are zero-filled and float data that happens to spell something
   printable is not, which is what makes this the check that rejects the false
   positives the 1.0 anchor finds. */
static int name_field_ok(const uint8_t *rec, char *out)
{
    int n = 0;

    while (n < DESC_NAME_SIZE && rec[n]) n++;
    if (n == 0 || n >= DESC_NAME_SIZE) return 0;
    if (!name_is_identifier(rec, n)) return 0;
    for (; n < DESC_NAME_SIZE; n++)
        if (rec[n]) return 0;
    memcpy(out, rec, DESC_NAME_SIZE);
    out[DESC_NAME_SIZE - 1] = 0;
    return 1;
}

/* A line name may hold digits, dots and dashes that a channel name may not --
   L100.5 and Dflight_7 are both real. */
static int line_name_ok(const uint8_t *rec, char *out)
{
    int n = 0, i;

    while (n < DESC_NAME_SIZE && rec[n]) n++;
    if (n == 0 || n > 40) return 0;
    for (i = 0; i < n; i++) {
        uint8_t c = rec[i];
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
              (c >= 'a' && c <= 'z') || c == '_' || c == '.' || c == '-'))
            return 0;
    }
    for (i = n; i < DESC_NAME_SIZE; i++)
        if (rec[i]) return 0;
    memcpy(out, rec, DESC_NAME_SIZE);
    out[DESC_NAME_SIZE - 1] = 0;
    return 1;
}

static int channel_type_ok(int code)
{
    if (code >= 0 && code <= 9) return 1;
    return code < 0 && code >= -MAX_STRING_WIDTH;
}

/* -------------------------------------------------------------- the scan */

/* One pass over the file finds everything: the data blocks, the channel
 * table, the line table and the parameter registry.  It is one pass rather
 * than four because on a multi-gigabyte survey each pass is a read of the
 * whole file, and because none of the four needs the results of another
 * *during* the scan -- only afterward, to filter by record alignment.
 *
 * The window carries a tail overlap so that a record beginning near the end
 * of one window is still complete in memory.  A candidate is only accepted
 * when its record *start* falls in the window proper, so nothing is found
 * twice and nothing straddling a boundary is missed. */
enum { SCAN_WIN = 1 << 20, SCAN_OVER = 512 };

typedef struct { int64_t off; char key[64]; char val[300]; } reg_entry;

static void push_chan(gdb *g, const gdb_chan *c)
{
    if (g->nchans == g->chans_cap) {
        g->chans_cap = g->chans_cap ? g->chans_cap * 2 : 32;
        g->chans = gty_xrealloc(g->chans, (size_t)g->chans_cap * sizeof *g->chans);
    }
    g->chans[g->nchans++] = *c;
}

static void push_line(gdb *g, const gdb_line *l)
{
    if (g->nlines == g->lines_cap) {
        g->lines_cap = g->lines_cap ? g->lines_cap * 2 : 32;
        g->lines = gty_xrealloc(g->lines, (size_t)g->lines_cap * sizeof *g->lines);
    }
    g->lines[g->nlines++] = *l;
}

static void push_block(gdb *g, const gdb_block *b)
{
    if (g->nblocks == g->blocks_cap) {
        g->blocks_cap = g->blocks_cap ? g->blocks_cap * 2 : 64;
        g->blocks = gty_xrealloc(g->blocks,
                                (size_t)g->blocks_cap * sizeof *g->blocks);
    }
    g->blocks[g->nblocks++] = *b;
}

/* A page that opens a registry, as against one that holds a channel. */
static int scan_registry(gdb *g, const uint8_t *buf, int64_t buflen,
                         int64_t base, int64_t at)
{
    const uint8_t *p = buf + at;
    gdb_reg        r;
    int64_t        slot;

    if (at + REG_FIRST > buflen || memcmp(p + 96, "REG ", 4) != 0 ||
        memcmp(p + 112, "VV  ", 4) != 0 ||
        rd_i32(p + 120) != -REG_RECORD_SIZE)
        return 0;
    slot  = rd_i32(p + 12) - (int64_t)g->lines_max * g->chans_max;
    r.n   = rd_i32(p + 124);
    r.off = base + at + REG_FIRST;
    if (slot < 0 || slot >= g->chan_first || r.n < 1 ||
        r.n > REG_MAX_RECORDS || g->nregs >= REG_MAX_PAGES)
        return 1;
    r.slot = (int)slot;
    if (!g->regs) g->regs = gty_xmalloc(REG_MAX_PAGES * sizeof *g->regs);
    g->regs[g->nregs++] = r;
    return 1;
}

/* A candidate channel-data page.  `base` is the file offset of the window
   buffer so absolute offsets can be recorded. */
static void scan_page(gdb *g, const uint8_t *buf, int64_t buflen,
                      int64_t base, int64_t at)
{
    gdb_block b;
    int64_t   unc, comp;
    int32_t   symbol;
    int64_t   one, after;

    if (at + 80 > buflen) return;
    if (scan_registry(g, buf, buflen, base, at)) return;

    unc    = rd_i32(buf + at + 24);
    comp   = rd_i32(buf + at + 28);
    symbol = rd_i32(buf + at + 12);

    memset(&b, 0, sizeof b);
    b.line = b.chan = -1;
    b.array_size = 1;

    /* A compressed block puts the 1.0 at a fixed +40 and follows the row
       count with a sentinel; an uncompressed one has the 1.0 somewhere in the
       next forty bytes and no sentinel.  A nonzero compressed size is a hint
       only -- an uncompressed block spanning several pages records its byte
       size there too -- so the compressed shape is tried first and rejected
       cleanly by the sentinel when it does not hold. */
    if (comp > 0 && at + 40 + 8 <= buflen &&
        memcmp(buf + at + 40, ONE_DOUBLE, 8) == 0) {
        after = at + 48;
        if (after + 24 <= buflen &&
            memcmp(buf + after + 8, SENTINEL, 8) == 0) {
            int32_t rows = rd_i32(buf + after);
            int32_t type = rd_i32(buf + after + 4);
            int32_t sub  = rd_i32(buf + after + 20);
            int64_t data = after + 24;   /* == at + 72 */

            /* Past the sentinel this page is a channel block and nothing
               else: a nonzero compressed size, the 1.0 at its fixed place,
               and eight bytes of sentinel behind the row count is not a
               coincidence any other page produces.  So a rejection from
               here on is a block that will not be read rather than a page
               that was never one, and it is counted.
             *
               Without the count the block is simply never registered, the
               line looks as though it never carried that channel, and the
               refusal written when nothing decodes says "every row of both
               is Geosoft's no-data value" -- which blames the survey for
               the reader's problem, and is the exact thing the comment on
               `unreadable` says it exists to prevent.  It prevented it for
               a payload that would not decompress and not for a header
               that would not parse.  Found by breaking a Speed chunk's
               magic: zlib said "would not decode" and Speed said the
               survey was empty. */
            if (rows <= 0 || rows > MAX_ROWS) { g->unreadable++; return; }
            if (!channel_type_ok(type))       { g->unreadable++; return; }
            if (sub != 1) {
                /* Speed: a chain of self-describing chunks starts here, and
                   the first one's magic is what confirms it. */
                if (data + 12 > buflen) { g->unreadable++; return; }
                if (memcmp(buf + data + 8, SPEED_MAGIC, 4) != 0 &&
                    memcmp(buf + data + 8, SPEED_STORED, 4) != 0) {
                    g->unreadable++;
                    return;
                }
                b.scheme = SCHEME_SPEED;
            } else {
                b.scheme = SCHEME_ZLIB;
            }
            b.payload_off = base + data;
            b.payload_len = comp;
            b.unc_size    = unc;
            b.rows        = rows;
            b.type_code   = type;
            goto found;
        }
    }

    /* Uncompressed. */
    one = find_bytes(buf, GTY_MIN(buflen, at + 72), ONE_DOUBLE, 8, at + 32);
    if (one < 0 || one >= at + 72) return;
    after = one + 8;
    if (after + 16 > buflen) return;
    {
        int32_t rows = rd_i32(buf + after);
        int32_t type = rd_i32(buf + after + 4);
        int     esz;

        if (rows <= 0 || rows > MAX_ROWS) return;
        if (!channel_type_ok(type)) return;
        esz = type < 0 ? -type : GS_TYPE[type].size;
        b.scheme      = SCHEME_RAW;
        b.payload_off = base + after + 8;
        b.payload_len = (int64_t)rows * esz;
        b.unc_size    = b.payload_len;
        b.rows        = rows;
        b.type_code   = type;
    }

found:
    if (symbol >= 0 && g->chans_max > 0) {
        b.line = symbol / g->chans_max;
        b.chan = symbol % g->chans_max;
    }
    push_block(g, &b);
}

/* One window of the file, as the four scans below see it: `n` bytes read at
   `pos`, of which the first `proper` are this window's own.  The rest is
   overlap with the next window, there so that a record straddling the
   boundary is found whole -- and claimed by the window it starts in, which
   is what `proper` is for.
 *
   The four were one function of a hundred and seventy-eight lines.  They
   share the window and nothing else: each knows a different record shape,
   and two of them cannot decide what they have found until the whole file
   has been walked. */
typedef struct {
    const uint8_t *buf;
    int64_t        n, proper, pos;
} win;

/* Line and registry candidates are collected everywhere and filtered
   afterward, so both scans need somewhere to put far more than they keep. */
typedef struct { int64_t off; gdb_line l; } line_cand;
typedef struct { line_cand *v; int n, cap; } line_cands;
typedef struct { reg_entry *v; int n, cap; } reg_cands;

static void scan_pages(gdb *g, const win *w)
{
    int64_t at = 0;

    for (;;) {
        at = find_bytes(w->buf, w->n, PAGE_MAGIC, 4, at);
        if (at < 0 || at >= w->proper) break;
        scan_page(g, w->buf, w->n, w->pos, at);
        at++;
    }
}

/* Channel descriptors, anchored on the 1.0 they all carry at +100. */
static void scan_chans(gdb *g, const win *w)
{
    int64_t at = 0;

    for (;;) {
        gdb_chan c;
        int64_t  start;
        int      type, asz;

        at = find_bytes(w->buf, w->n, ONE_DOUBLE, 8, at);
        if (at < 0) break;
        start = at - DESC_ONE_OFF;
        at++;
        if (start < 0 || start >= w->proper) continue;
        if (start + DESC_SIZE > w->n) continue;

        memset(&c, 0, sizeof c);
        if (!name_field_ok(w->buf + start, c.name)) continue;
        type = rd_i16(w->buf + start + DESC_TYPE_OFF);
        if (!channel_type_ok(type)) continue;
        asz = rd_i16(w->buf + start + DESC_ARRAY_OFF);
        if (asz < 1 || asz > 32767) asz = 1;
        c.type_code  = type;
        c.array_size = asz;
        c.format     = rd_i16(w->buf + start + DESC_FORMAT_OFF);
        c.off        = w->pos + start;
        push_chan(g, &c);
    }
}

/* Line descriptors: the same record shape without the 1.0, carrying a line
   category instead of a channel one. */
static void scan_lines(const win *w, line_cands *out)
{
    int64_t at;

    for (at = 0; at < w->proper && at + DESC_SIZE <= w->n; at++) {
        uint8_t c0 = w->buf[at];
        int     cat;

        if (!((c0 >= '0' && c0 <= '9') || (c0 >= 'A' && c0 <= 'Z') ||
              (c0 >= 'a' && c0 <= 'z') || c0 == '_'))
            continue;
        if (memcmp(w->buf + at + DESC_ONE_OFF, ONE_DOUBLE, 8) == 0) continue;
        cat = rd_i16(w->buf + at + DESC_TYPE_OFF);
        if (cat != LINE_NORMAL && cat != LINE_GROUP) continue;
        if (out->n == out->cap) {
            out->cap = out->cap ? out->cap * 2 : 32;
            out->v = gty_xrealloc(out->v, (size_t)out->cap * sizeof *out->v);
        }
        if (!line_name_ok(w->buf + at, out->v[out->n].l.name)) continue;
        out->v[out->n].l.date   = rd_f64(w->buf + at + LINE_DATE_OFF);
        out->v[out->n].l.kind   = rd_i32(w->buf + at + LINE_KIND_OFF);
        out->v[out->n].l.flight = rd_i32(w->buf + at + LINE_FLIGHT_OFF);
        out->v[out->n].off = w->pos + at;
        out->n++;
    }
}

/* Parameter registry entries: KEY NUL VALUE NUL inside a 256-byte record.
   Collected loosely and filtered by alignment afterward, because the same
   shape occurs inside ordinary strings. */
static void scan_regs(const win *w, reg_cands *out)
{
    int64_t at;

    for (at = 0; at < w->proper; at++) {
        int64_t k = 0, v;
        uint8_t c0 = w->buf[at];

        if (!((c0 >= 'A' && c0 <= 'Z') || c0 == '_')) continue;
        if (at > 0 && w->buf[at - 1] != 0) continue;
        while (at + k < w->n && k < 63) {
            uint8_t c = w->buf[at + k];
            if (c == 0) break;
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '_' || c == '.'))
                { k = -1; break; }
            k++;
        }
        if (k < 2 || at + k >= w->n || w->buf[at + k] != 0) continue;
        v = 0;
        while (at + k + 1 + v < w->n && v < 299) {
            uint8_t c = w->buf[at + k + 1 + v];
            if (c == 0) break;
            if (c < 0x20 || c > 0x7e) { v = -1; break; }
            v++;
        }
        if (v < 1 || at + k + 1 + v >= w->n || w->buf[at + k + 1 + v] != 0)
            continue;
        if (out->n == out->cap) {
            out->cap = out->cap ? out->cap * 2 : 32;
            out->v = gty_xrealloc(out->v, (size_t)out->cap * sizeof *out->v);
        }
        out->v[out->n].off = w->pos + at;
        memcpy(out->v[out->n].key, w->buf + at, (size_t)k);
        out->v[out->n].key[k] = 0;
        memcpy(out->v[out->n].val, w->buf + at + k + 1, (size_t)v);
        out->v[out->n].val[v] = 0;
        out->n++;
    }
}

/* The line table shares the channel table's 128-byte alignment, and that is
   what separates a real line record from the same shape occurring by chance
   inside data: a raw scan finds both, the alignment finds only the first.
 *
   This used to claim, here, that across the corpus it rejects every false
   positive.  Measured on the only real survey this project has -- 635 MB of
   GeoDAWN, 605 scan windows -- it rejects nothing at all: 280 line
   candidates, 280 kept.  So the claim is unsupported by the evidence to
   hand, and what is actually known is that the filter has never had to do
   anything.  It is kept because the shape it defends against is one the
   format permits and one line record invented out of ordinary text is a
   whole survey line that does not exist; it is not kept because it has been
   seen to work.  docs/TESTING.md has the numbers. */
static void keep_aligned_lines(gdb *g, const line_cands *c)
{
    unsigned char used[DESC_SIZE];
    int           i;

    if (g->nchans < 1) return;
    memset(used, 0, sizeof used);
    for (i = 0; i < g->nchans; i++)
        used[g->chans[i].off % DESC_SIZE] = 1;
    for (i = 0; i < c->n; i++)
        if (used[c->v[i].off % DESC_SIZE]) push_line(g, &c->v[i].l);
}

/* Registry entries likewise: keep the dominant 256-byte residue.  Returns
   how many survived, compacted to the front.
 *
   Unlike the line filter above, this one does work: on the GeoDAWN survey it
   throws away 63 of 116 candidates.  What is not known is what those 63 were
   -- discarding them changes neither the picture nor anything `--print info`
   reports, so the evidence says only that they were not needed, not that
   they were wrong. */
static int keep_dominant_regs(reg_entry *v, int n)
{
    int  best = 0, bestn = 0, keep = 0, i, r;
    int *counts;

    if (n < 1) return 0;
    counts = gty_xcalloc(REG_RECORD_SIZE, sizeof *counts);
    for (i = 0; i < n; i++) counts[v[i].off % REG_RECORD_SIZE]++;
    for (r = 0; r < REG_RECORD_SIZE; r++)
        if (counts[r] > bestn) { bestn = counts[r]; best = r; }
    free(counts);
    for (i = 0; i < n; i++)
        if (v[i].off % REG_RECORD_SIZE == best) v[keep++] = v[i];
    return keep;
}

/* One pass over the file, a window at a time, looking for four things at
   once.  There is no index to any of them: what a .gdb calls a header names
   neither the channel table nor the line table, so everything below is found
   by its shape.  docs/GDB.md has the shapes. */
static int scan_file(gdb *g, reg_entry **regs_out, int *nregs_out,
                     char *err, int errsz)
{
    uint8_t   *buf = gty_xmalloc(SCAN_WIN + SCAN_OVER);
    line_cands lines;
    reg_cands  regs;
    int64_t    pos = 0;
    int        rc = 0;

    memset(&lines, 0, sizeof lines);
    memset(&regs, 0, sizeof regs);

    while (pos < g->size) {
        win w;

        w.buf    = buf;
        w.n      = GTY_MIN((int64_t)SCAN_WIN + SCAN_OVER, g->size - pos);
        w.proper = GTY_MIN((int64_t)SCAN_WIN, g->size - pos);
        w.pos    = pos;

        if (gty_file_pread(g->f, buf, (size_t)w.n, (uint64_t)pos) != 0) {
            snprintf(err, (size_t)errsz, "read failed at byte %lld",
                     (long long)pos);
            rc = -1;
            goto done;
        }
        scan_pages(g, &w);
        scan_chans(g, &w);
        scan_lines(&w, &lines);
        scan_regs(&w, &regs);
        pos += w.proper;
    }

    keep_aligned_lines(g, &lines);
    regs.n = keep_dominant_regs(regs.v, regs.n);

done:
    free(buf);
    free(lines.v);
    *regs_out = regs.v;
    *nregs_out = regs.n;
    return rc;
}

/* ------------------------------------------------------ reading a channel */

/* A block's values as doubles, with every dummy turned into NaN.
 *
 * One channel of one line at a time: that is the unit the format stores and
 * the unit this reads, which is what keeps a multi-gigabyte survey from
 * needing a multi-gigabyte buffer. */
static double *read_block(gdb *g, const gdb_block *b, int64_t *n_out)
{
    int      esz = b->type_code < 0 ? -b->type_code : GS_TYPE[b->type_code].size;
    int64_t  rows = b->rows, need, i;
    uint8_t *raw = NULL;
    double  *out;

    if (b->array_size > 1) rows = b->rows;   /* one value per row is taken */
    need = rows * esz;
    if (need <= 0) return NULL;

    if (b->scheme == SCHEME_RAW) {
        if (b->payload_off + need > g->size) return NULL;
        raw = malloc((size_t)need);
        if (!raw) return NULL;
        if (gty_file_pread(g->f, raw, (size_t)need,
                          (uint64_t)b->payload_off) != 0) {
            free(raw);
            return NULL;
        }
    } else {
        int64_t  unc = b->unc_size > need ? b->unc_size : need;
        uint8_t *comp;

        if (b->payload_len <= 0 || b->payload_off + b->payload_len > g->size)
            return NULL;
        comp = malloc((size_t)b->payload_len);
        raw  = malloc((size_t)unc);
        if (!comp || !raw) { free(comp); free(raw); return NULL; }
        if (gty_file_pread(g->f, comp, (size_t)b->payload_len,
                          (uint64_t)b->payload_off) != 0) {
            free(comp); free(raw);
            return NULL;
        }
        if (b->scheme == SCHEME_ZLIB) {
            /* The padded form: the block is longer than the stream in it,
               so the checksum is not at the end of the buffer. */
            if (gty_inflate_zlib(comp, (size_t)b->payload_len, raw,
                                       (size_t)unc) < need) {
                free(comp); free(raw);
                return NULL;
            }
        } else {
            /* Speed stores a chain of chunks, each capped at 16368 bytes of
               output, laid end to end.  The chunk header counts its own
               twelve bytes, so the next chunk begins chunk_size later. */
            int64_t made = 0, at = 0;

            while (made < unc) {
                int64_t cu, cs;
                int     stored;

                if (at + 12 > b->payload_len) break;
                cu = rd_i32(comp + at);
                cs = rd_i32(comp + at + 4);
                stored = memcmp(comp + at + 8, SPEED_STORED, 4) == 0;
                if (!stored && memcmp(comp + at + 8, SPEED_MAGIC, 4) != 0)
                    break;
                if (cs <= 12 || cu <= 0 || at + cs > b->payload_len) break;
                if (cu > unc - made) cu = unc - made;
                if (stored) {
                    if (cs - 12 < cu) break;
                    memcpy(raw + made, comp + at + 12, (size_t)cu);
                } else if (gty_gdb_speed_decompress(comp + at + 12,
                                                   (size_t)(cs - 12),
                                                   raw + made,
                                                   (size_t)cu) != cu) {
                    break;
                }
                made += cu;
                at += cs;
            }
            if (made < need) { free(comp); free(raw); return NULL; }
        }
        free(comp);
    }

    out = malloc((size_t)rows * sizeof *out);
    if (!out) { free(raw); return NULL; }

    for (i = 0; i < rows; i++) {
        const uint8_t *p = raw + i * esz;
        double         v;

        if (b->type_code < 0) {
            /* A string channel: the value is the decimal it spells, when it
               spells one.  Real surveys store coordinates as numbers, but a
               width-6 string holding "123456" is a shape Geosoft writes and
               the alternative is refusing the file. */
            char buf[MAX_STRING_WIDTH + 1];
            char *end;
            int   w = GTY_MIN(esz, MAX_STRING_WIDTH);

            memcpy(buf, p, (size_t)w);
            buf[w] = 0;
            v = strtod(buf, &end);
            if (end == buf) v = NAN;
            out[i] = v;
            continue;
        }

        switch (b->type_code) {
        case GS_BYTE:    v = (double)(int8_t)p[0];
                         if ((int8_t)p[0] == -127) v = NAN;
                         break;
        case GS_UBYTE:   v = (double)p[0];
                         if (p[0] == 255) v = NAN;
                         break;
        case GS_SHORT:   v = (double)rd_i16(p);
                         if (rd_i16(p) == -32767) v = NAN;
                         break;
        case GS_USHORT:  v = (double)rd_u16(p);
                         if (rd_u16(p) == 65535) v = NAN;
                         break;
        case GS_LONG:    v = (double)rd_i32(p);
                         if (rd_i32(p) == -2147483647) v = NAN;
                         break;
        case GS_ULONG:   v = (double)rd_u32(p);
                         if (rd_u32(p) == 0xffffffffu) v = NAN;
                         break;
        case GS_LONG64:  v = (double)(int64_t)rd_u64(p);
                         if (rd_u64(p) == 0x8000000000000000ull) v = NAN;
                         break;
        case GS_ULONG64: v = (double)rd_u64(p);
                         if (rd_u64(p) == 0xffffffffffffffffull) v = NAN;
                         break;
        case GS_FLOAT:   v = (double)rd_f32(p); break;
        case GS_DOUBLE:  v = rd_f64(p); break;
        default:         v = NAN; break;
        }
        /* The floating dummy is -1e32.  Tested with a tolerance rather than
           for equality: a float32 dummy widened to double is -1.00000002e32,
           not the same number, and no real measurement is anywhere near
           either. */
        if ((b->type_code == GS_FLOAT || b->type_code == GS_DOUBLE) &&
            v <= -1e31)
            v = NAN;
        out[i] = v;
    }

    free(raw);
    *n_out = rows;
    return out;
}

/* ------------------------------------------------------------- the header */

static int parse_header(gdb *g, char *err, int errsz)
{
    uint8_t h[128];

    if (g->size < 124) {
        snprintf(err, (size_t)errsz, "too short to be a Geosoft database");
        return -1;
    }
    if (gty_file_pread(g->f, h, sizeof h, 0) != 0) {
        snprintf(err, (size_t)errsz, "cannot read the header");
        return -1;
    }
    if (memcmp(h, GTY_GDB_MAGIC, 4) != 0) {
        snprintf(err, (size_t)errsz, "not a Geosoft database");
        return -1;
    }
    g->chan_first = rd_i32(h + 76);
    g->lines_max = rd_i32(h + 88);
    g->chans_max = rd_i32(h + 92);
    g->page_size = rd_i32(h + 100);
    g->comp_type = rd_i32(h + 120);
    if (g->chans_max <= 0) {
        /* Without the channel capacity a block's symbol id cannot be split
           into a line and a channel, and nothing can be associated with
           anything.  Better to say that than to grid the wrong column. */
        snprintf(err, (size_t)errsz,
                 "the header declares no channel capacity, so which line and "
                 "channel each block belongs to cannot be read");
        return -1;
    }
    return 0;
}

static const char *compression_name(int t)
{
    switch (t) {
    case 0:  return "uncompressed";
    case 1:  return "Speed";
    case 2:  return "Size";
    default: return "unknown compression";
    }
}

/* --------------------------------------------------- coordinate systems */

/* `"WGS 84",6378137,0.0818191908426215,0` and friends: a quoted name then
   numbers.  Returns how many numbers were read. */
static int parse_reg_numbers(const char *s, double *out, int max)
{
    int n = 0;

    if (*s == '"') {
        s++;
        while (*s && *s != '"') s++;
        if (*s == '"') s++;
    }
    while (*s && n < max) {
        char *end;
        double v;
        if (*s == ',' || *s == ' ') { s++; continue; }
        v = strtod(s, &end);
        if (end == s) break;
        out[n++] = v;
        s = end;
    }
    return n;
}

static void quoted_name(const char *s, char *out, int outsz)
{
    int n = 0;

    if (*s == '"') s++;
    while (*s && *s != '"' && n < outsz - 1) out[n++] = *s++;
    out[n] = 0;
}

/* The registry holds the coordinate system as a run of _PJ_* entries, one run
 * per coordinate channel pair -- typically a geographic one and a projected
 * one.  The projected one is what Geosoft itself reports, so it wins.
 *
 * The channels named by _PJ_X and _PJ_Y are the authority on which columns
 * hold position, and DB_CHAN_X and DB_CHAN_Y, which are the pair Oasis montaj
 * was last showing, stand in for them.  Guessing from names is the fallback,
 * not the rule. */
typedef struct {
    char   name[64], ell[128], prj[192], xch[64], ych[64];
    double unit;                    /* meters to one of the file's units */
} gdb_cs;

static void parse_coordinate_system(gdb *g, const reg_entry *regs, int nregs,
                                    char *xname, char *yname)
{
    gdb_cs  cur, best;
    int     i, have = 0, have_best = 0;
    char    ell[128], prj[192];

    xname[0] = yname[0] = 0;
    memset(&cur, 0, sizeof cur);
    memset(&best, 0, sizeof best);

    /* Entries arrive in file order, one run per system, each run opened by
       its _PJ_NAME.  A projected system wins over a geographic one because
       that is the one Geosoft itself reports for a file that has both. */
    for (i = 0; i <= nregs; i++) {
        const char *k = i < nregs ? regs[i].key : "_PJ_NAME";
        const char *v = i < nregs ? regs[i].val : "";

        if (strcmp(k, "_PJ_NAME") == 0) {
            if (have && cur.name[0] && (!have_best || (cur.prj[0] && !best.prj[0]))) {
                best = cur;
                have_best = 1;
            }
            memset(&cur, 0, sizeof cur);
            quoted_name(v, cur.name, sizeof cur.name);
            have = 1;
        } else if (strcmp(k, "_PJ_ELLIPSOID") == 0)
            snprintf(cur.ell, sizeof cur.ell, "%s", v);
        else if (strcmp(k, "_PJ_PROJECTION") == 0)
            snprintf(cur.prj, sizeof cur.prj, "%s", v);
        else if (strcmp(k, "_PJ_UNITS") == 0) {
            const char *c = strrchr(v, ',');

            cur.unit = c ? atof(c + 1) : 0.0;
        } else if (strcmp(k, "DB_CHAN_X") == 0)
            snprintf(xname, 64, "%s", v);
        else if (strcmp(k, "DB_CHAN_Y") == 0)
            snprintf(yname, 64, "%s", v);
        else if (strcmp(k, "_PJ_X") == 0)
            snprintf(cur.xch, sizeof cur.xch, "%s", v);
        else if (strcmp(k, "_PJ_Y") == 0)
            snprintf(cur.ych, sizeof cur.ych, "%s", v);
    }

    if (!have_best) return;
    snprintf(g->csname, sizeof g->csname, "%s", best.name);
    if (best.xch[0]) snprintf(xname, 64, "%s", best.xch);
    if (best.ych[0]) snprintf(yname, 64, "%s", best.ych);
    snprintf(ell, sizeof ell, "%s", best.ell);
    snprintf(prj, sizeof prj, "%s", best.prj);

    /* Build a projection where the file describes one this program knows.
       Anything else keeps the name -- which is still worth showing -- and no
       transform, so positions read out in the file's own units and nothing
       claims to be degrees that is not. */
    {
        double e[4], p[8];
        int    ne = parse_reg_numbers(ell, e, 4);
        int    np = parse_reg_numbers(prj, p, 8);
        char   pname[64];
        double a = ne > 0 ? e[0] : 6378137.0;
        double f = 0.0;

        if (ne > 1 && e[1] > 0 && e[1] < 1) {
            /* The second number is the first eccentricity, not the
               flattening: e = 0.0818191908426215 is WGS 84. */
            double ecc2 = e[1] * e[1];
            f = 1.0 - sqrt(1.0 - ecc2);
        }
        quoted_name(prj, pname, sizeof pname);

        /* A survey in feet keeps its name and gets no transform: which unit
           its false origin is in is not known, and taking feet for meters
           put it a third of the way to where it is. */
        if (best.prj[0] && best.unit != 0.0 && fabs(best.unit - 1.0) > 1e-9) {
            gty_log("gdb: positions in units of %g m, which are not placed",
                   best.unit);
        } else if (np >= 5 && strstr(pname, "Transverse Mercator")) {
            /* lat0, lon0, k0, false easting, false northing. */
            if (gty_proj_set(&g->proj, GTY_PROJ_TM, a, f, p[1], p[0], 0, 0,
                            p[2], p[3], p[4], g->csname) == 0)
                g->has_proj = 1;
        } else if (!prj[0]) {
            if (gty_proj_set(&g->proj, GTY_PROJ_LATLON, a, f, 0, 0, 0, 0,
                            1, 0, 0, g->csname) == 0)
                g->has_proj = 1;
        }
    }
}

/* ------------------------------------------------------- choosing columns */

static int chan_named(const gdb *g, const char *want)
{
    int i;

    for (i = 0; i < g->nchans; i++) {
#ifdef _WIN32
        if (_stricmp(g->chans[i].name, want) == 0) return i;
#else
        if (strcasecmp(g->chans[i].name, want) == 0) return i;
#endif
    }
    return -1;
}

static int chan_any_of(const gdb *g, const char *const *names, int n)
{
    int i, k;

    for (i = 0; i < n; i++) {
        k = chan_named(g, names[i]);
        if (k >= 0) return k;
    }
    return -1;
}

static void choose_columns(gdb *g, const char *xname, const char *yname)
{
    static const char *XS[] = { "x", "easting", "east", "longitude", "long",
                                "lon", "e" };
    static const char *YS[] = { "y", "northing", "north", "latitude", "lat",
                                "n" };
    int i;

    g->xchan = xname[0] ? chan_named(g, xname) : -1;
    g->ychan = yname[0] ? chan_named(g, yname) : -1;
    if (g->xchan < 0) g->xchan = chan_any_of(g, XS, GTY_COUNT(XS));
    if (g->ychan < 0) g->ychan = chan_any_of(g, YS, GTY_COUNT(YS));

    /* Everything else that holds numbers is a band.  Array channels are left
       out: a 256-window spectrum has no single value to grid, and picking one
       silently would be a decision the file does not support. */
    g->bands = gty_xmalloc((size_t)(g->nchans > 0 ? g->nchans : 1) *
                          sizeof *g->bands);
    g->nbands = 0;
    for (i = 0; i < g->nchans; i++) {
        if (i == g->xchan || i == g->ychan) continue;
        if (g->chans[i].type_code < 0) continue;
        if (g->chans[i].array_size > 1) continue;
        g->bands[g->nbands++] = i;
    }
}

/* ------------------------------------------------- in the file's own words */

/* A year and the part of it gone by, as a day.  Zero where there is none. */
static int day_of(double date, char *out, size_t outsz)
{
    static const int M[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int y, d, m, leap;

    out[0] = 0;
    if (!(date >= 1900.0 && date < 2200.0)) return 0;
    y = (int)date;
    leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    d = (int)((date - y) * (365 + leap) + 0.5);
    for (m = 0; m < 11 && d >= M[m] + (m == 1 && leap); m++)
        d -= M[m] + (m == 1 && leap);
    snprintf(out, outsz, "%04d-%02d-%02d", y, m + 1, d + 1);
    return 1;
}

static void describe_lines(const gdb *g, gty_meta **m)
{
    const gdb_line *first = NULL, *last = NULL;
    char   a[16], b[16];
    double from = 1e9, to = 0.0;
    int    i, tie = 0, lo = 0, hi = 0;

    if (g->nlines < 1) return;
    for (i = 0; i < g->nlines; i++) {
        const gdb_line *l = &g->lines[i];

        if (!first) first = l;
        last = l;
        tie += l->kind == 2;
        if (l->date >= 1900.0 && l->date < 2200.0) {
            from = GTY_MIN(from, l->date);
            to   = GTY_MAX(to, l->date);
        }
        if (l->flight > 0) {
            if (!lo || l->flight < lo) lo = l->flight;
            if (l->flight > hi) hi = l->flight;
        }
    }
    gty_meta_addf(m, "lines", "%d, %s to %s, %d of them tie lines", g->nlines,
                  first->name, last->name, tie);
    if (day_of(from, a, sizeof a) && day_of(to, b, sizeof b))
        gty_meta_addf(m, "flown", "%s to %s", a, b);
    if (hi) gty_meta_addf(m, "flights", "%d to %d", lo, hi);
}

/* The channels that are not bands, and how the rest are meant to be read. */
static void describe_channels(const gdb *g, gty_meta **m)
{
    int  i;
    char key[96];

    for (i = 0; i < g->nchans; i++) {
        const gdb_chan *c = &g->chans[i];

        snprintf(key, sizeof key, "%s/type", c->name);
        if (c->type_code < 0)
            gty_meta_addf(m, key, "text, %d wide, which is not drawn",
                          -c->type_code - 1);
        else if (c->array_size > 1)
            gty_meta_addf(m, key, "%d values to a reading, which are not "
                          "drawn", c->array_size);
        snprintf(key, sizeof key, "%s/format", c->name);
        if (c->format >= 2 && c->format <= 4)
            gty_meta_add(m, key, c->format == 2 ? "time"
                               : c->format == 3 ? "date" : "angle");
    }
}

/* The registries: UNITS, LABEL, CLASS and the FORMULA a channel was made by,
 * one registry to a channel, and one for the whole database.
 *
 * Whose is whose takes two steps.  A registry's page carries a symbol number
 * past the last of the line-and-channel ones; the symbol's descriptor, in the
 * same table as the channels' and as far before them as its number is less, is
 * called "__14152"; and 14152 is a channel, counted from the header's number
 * for the first.  Anything that does not come out as one is left alone: a
 * unit on the wrong channel is worse than none. */
static void describe_registries(const gdb *g, gty_meta **m)
{
    uint8_t rec[REG_RECORD_SIZE + 1];
    int     i, k, b;

    if (g->nchans < 1) return;
    rec[REG_RECORD_SIZE] = 0;
    for (i = 0; i < g->nregs; i++) {
        const gdb_reg *r = &g->regs[i];
        const gdb_chan *c = NULL;
        int64_t at = g->chans[0].off -
                     (int64_t)(g->chan_first - r->slot) * DESC_SIZE;
        int64_t n;
        char    who[DESC_NAME_SIZE], *end;

        if (at < 0 ||
            gty_file_pread(g->f, who, sizeof who, (uint64_t)at) != 0) continue;
        who[sizeof who - 1] = 0;
        if (who[0] != '_' || who[1] != '_') continue;
        if (strcmp(who, "__dbreg") != 0) {
            n = strtol(who + 2, &end, 10) - (int64_t)g->chan_first;
            if (end == who + 2 || *end || n < 0 || n >= g->nchans) continue;
            c = &g->chans[n];
        }
        for (b = 0; c && b < g->nbands; b++)
            if (&g->chans[g->bands[b]] == c) break;
        for (k = 0; k < r->n; k++) {
            const char *key = (const char *)rec, *val;
            char        full[192];

            if (gty_file_pread(g->f, rec, REG_RECORD_SIZE,
                               (uint64_t)r->off +
                               (uint64_t)k * REG_RECORD_SIZE) != 0) break;
            if (!isupper(rec[0]) && rec[0] != '_') break;
            val = key + strlen(key) + 1;
            if (val >= key + REG_RECORD_SIZE) continue;
            if (c && b < g->nbands && strcmp(key, "UNITS") == 0) {
                gty_meta_unit(m, b, val);
                continue;
            }
            /* The same system is written into both of its columns, and is
               the survey's rather than theirs. */
            if (c && strncmp(key, "_PJ_", 4) != 0)
                snprintf(full, sizeof full, "%s/%s", c->name, key);
            else
                snprintf(full, sizeof full, "%s", key);
            gty_meta_add(m, full, val);
        }
    }
}

/* ------------------------------------------------------------- the grid */

/* How big a grid to build.  Bounded because this one is held in memory: a
 * survey is gridded once and looked at, rather than paged like a raster file
 * that already has the geometry. */
enum { GRID_MAX_SIDE = 2048, GRID_TILE = 256 };

/* How far a cell will reach for a value when no point fell in it.  Survey
 * lines are dense along their length and far apart across it, so without this
 * a gridded survey is a comb of stripes.  Four cells is enough to close the
 * gap between lines at the resolutions this picks, and small enough that the
 * edge of the survey does not grow a halo. */
enum { FILL_RADIUS = 4 };

static int cmp_block(const void *a, const void *b)
{
    const gdb_block *x = a, *y = b;

    if (x->line != y->line) return x->line < y->line ? -1 : 1;
    if (x->chan != y->chan) return x->chan < y->chan ? -1 : 1;
    return 0;
}

/* The block holding one channel of one line, within a run of blocks that all
   share a line. */
static const gdb_block *block_in_run(const gdb *g, int run, int chan)
{
    int i, end = (run + 1 < g->nruns) ? g->run_at[run + 1] : g->nblocks;

    for (i = g->run_at[run]; i < end; i++)
        if (g->blocks[i].chan == chan) return &g->blocks[i];
    return NULL;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;

    return x < y ? -1 : x > y ? 1 : 0;
}

typedef struct {
    double xmin, xmax, ymin, ymax;
    double spacing;
    int64_t points;
} gdb_extent;

/* First pass: where the survey is, and how finely it was sampled.
 *
 * The spacing is the median distance between consecutive points along a line,
 * which is a real measured property of the survey rather than a number picked
 * to make the picture look right.  Sampled rather than exhaustive, because
 * the median of ten thousand gaps is the median. */
static int measure(gdb *g, gdb_extent *e, char *err, int errsz)
{
    double *gaps = NULL;
    int     ngaps = 0, gaps_cap = 0;
    int     line;

    memset(e, 0, sizeof *e);
    e->xmin = e->ymin = 1e308;
    e->xmax = e->ymax = -1e308;

    for (line = 0; line < g->nruns; line++) {
        const gdb_block *bx = block_in_run(g, line, g->xchan);
        const gdb_block *by = block_in_run(g, line, g->ychan);
        double  *xs, *ys;
        int64_t  nx = 0, ny = 0, n, i, step;

        if (!bx || !by) continue;
        xs = read_block(g, bx, &nx);
        ys = read_block(g, by, &ny);
        if (!xs || !ys) {
            g->unreadable++;
            free(xs); free(ys);
            continue;
        }
        n = GTY_MIN(nx, ny);

        for (i = 0; i < n; i++) {
            if (isnan(xs[i]) || isnan(ys[i])) continue;
            if (xs[i] < e->xmin) e->xmin = xs[i];
            if (xs[i] > e->xmax) e->xmax = xs[i];
            if (ys[i] < e->ymin) e->ymin = ys[i];
            if (ys[i] > e->ymax) e->ymax = ys[i];
            e->points++;
        }

        step = n > 4096 ? n / 4096 : 1;
        for (i = step; i < n; i += step) {
            double dx, dy, d;
            if (isnan(xs[i]) || isnan(ys[i]) ||
                isnan(xs[i - step]) || isnan(ys[i - step]))
                continue;
            dx = xs[i] - xs[i - step];
            dy = ys[i] - ys[i - step];
            d = sqrt(dx * dx + dy * dy) / (double)step;
            if (!(d > 0)) continue;
            if (ngaps == gaps_cap) {
                gaps_cap = gaps_cap ? gaps_cap * 2 : 1024;
                gaps = gty_xrealloc(gaps, (size_t)gaps_cap * sizeof *gaps);
            }
            gaps[ngaps++] = d;
        }
        free(xs);
        free(ys);
    }

    if (e->points < 1) {
        if (g->unreadable)
            snprintf(err, (size_t)errsz,
                     "%d of the %d %s channel blocks would not decode, so "
                     "there are no positions to grid -- the file may be "
                     "damaged, or this reader may not understand how it was "
                     "written",
                     g->unreadable, g->nruns,
                     compression_name(g->comp_type));
        else
            snprintf(err, (size_t)errsz,
                     "the %s and %s channels hold no positions at all -- "
                     "every row of both is Geosoft's no-data value",
                     g->chans[g->xchan].name, g->chans[g->ychan].name);
        free(gaps);
        return -1;
    }
    if (e->xmax <= e->xmin && e->ymax <= e->ymin) {
        snprintf(err, (size_t)errsz,
                 "%s at the same place, (%.6g, %.6g) in %s and %s, so there "
                 "is no ground for a grid to cover",
                 e->points == 1 ? "the only reading is"
                                : "every reading is",
                 e->xmin, e->ymin,
                 g->chans[g->xchan].name, g->chans[g->ychan].name);
        free(gaps);
        return -1;
    }

    if (ngaps > 0) {
        qsort(gaps, (size_t)ngaps, sizeof *gaps, cmp_double);
        e->spacing = gaps[ngaps / 2];
    }
    free(gaps);
    return 0;
}

static void free_levels(gdb *g)
{
    int i;

    for (i = 0; i < GTY_MAX_LEVELS; i++) {
        free(g->levels[i]);
        g->levels[i] = NULL;
    }
}

/* Second pass: every point of one channel into the cell it falls in, averaged
 * where several land together.  Then a bounded nearest fill, then the
 * pyramid.
 *
 * Averaging rather than taking the last point: where two lines cross, the two
 * readings are both measurements of the same place, and one of them is not
 * more true than the other. */
static int build_grid(gdb *g, gty_raster *r, int band, char *err, int errsz)
{
    int64_t  w = r->width, h = r->height, n = w * h, i;
    float   *acc;
    int32_t *cnt;
    int      chan = g->bands[band];
    int      line, lvl;
    int64_t  used = 0;

    free_levels(g);
    acc = malloc((size_t)n * sizeof *acc);
    cnt = calloc((size_t)n, sizeof *cnt);
    if (!acc || !cnt) {
        free(acc); free(cnt);
        snprintf(err, (size_t)errsz, "not enough memory for a %lldx%lld grid",
                 (long long)w, (long long)h);
        return -1;
    }
    for (i = 0; i < n; i++) acc[i] = 0.0f;

    for (line = 0; line < g->nruns; line++) {
        const gdb_block *bx = block_in_run(g, line, g->xchan);
        const gdb_block *by = block_in_run(g, line, g->ychan);
        const gdb_block *bv = block_in_run(g, line, chan);
        double  *xs, *ys, *vs;
        int64_t  nx = 0, ny = 0, nv = 0, k, m;

        if (!bx || !by || !bv) continue;
        xs = read_block(g, bx, &nx);
        ys = read_block(g, by, &ny);
        vs = read_block(g, bv, &nv);
        if (!xs || !ys || !vs) {
            g->unreadable++;
            free(xs); free(ys); free(vs);
            continue;
        }
        m = GTY_MIN(nx, GTY_MIN(ny, nv));

        for (k = 0; k < m; k++) {
            double  cx, cy;
            int64_t gx, gy, at;

            if (isnan(xs[k]) || isnan(ys[k]) || isnan(vs[k])) continue;
            /* The geotransform puts the first row at the top, so the row
               index runs the opposite way to northing. */
            cx = (xs[k] - r->gt.a[0]) / r->gt.a[1];
            cy = (ys[k] - r->gt.a[3]) / r->gt.a[5];
            gx = (int64_t)floor(cx);
            gy = (int64_t)floor(cy);
            if (gx < 0 || gy < 0 || gx >= w || gy >= h) continue;
            at = gy * w + gx;
            acc[at] += (float)vs[k];
            cnt[at]++;
        }
        free(xs); free(ys); free(vs);
    }

    for (i = 0; i < n; i++) {
        if (cnt[i] > 0) { acc[i] /= (float)cnt[i]; used++; }
        else acc[i] = (float)NAN;
    }

    /* Reach into the gaps between lines, one ring at a time so that the value
       a cell ends up with is the nearest one and not merely a near one. */
    {
        int ring;

        for (ring = 0; ring < FILL_RADIUS; ring++) {
            int64_t y, x;
            int     any = 0;

            for (y = 0; y < h; y++) {
                for (x = 0; x < w; x++) {
                    int64_t at = y * w + x;
                    double  sum = 0;
                    int     k = 0, dy, dx;

                    if (cnt[at] != 0) continue;
                    for (dy = -1; dy <= 1; dy++)
                        for (dx = -1; dx <= 1; dx++) {
                            int64_t yy = y + dy, xx = x + dx, o;
                            if (yy < 0 || xx < 0 || yy >= h || xx >= w)
                                continue;
                            o = yy * w + xx;
                            if (cnt[o] <= 0) continue;
                            sum += acc[o];
                            k++;
                        }
                    if (k) { acc[at] = (float)(sum / k); cnt[at] = -1; any = 1; }
                }
            }
            if (!any) break;
            for (y = 0; y < n; y++) if (cnt[y] < 0) cnt[y] = 1;
        }
    }
    free(cnt);

    /* The pyramid, built once because the grid is already in memory: level L
       is level L-1 halved, averaging only the samples that exist so that one
       missing corner does not erase the other three. */
    g->levels[0] = acc;
    for (lvl = 1; lvl < r->nlevels; lvl++) {
        int64_t lw = r->lw[lvl], lh = r->lh[lvl], pw = r->lw[lvl - 1];
        int64_t ph = r->lh[lvl - 1], y, x;
        float  *dst = malloc((size_t)(lw * lh) * sizeof *dst);
        const float *src = g->levels[lvl - 1];

        if (!dst) {
            snprintf(err, (size_t)errsz, "not enough memory for the overviews");
            return -1;
        }
        for (y = 0; y < lh; y++)
            for (x = 0; x < lw; x++) {
                double sum = 0;
                int    k = 0, dy, dx;

                for (dy = 0; dy < 2; dy++)
                    for (dx = 0; dx < 2; dx++) {
                        int64_t sy = y * 2 + dy, sx = x * 2 + dx;
                        float   v;
                        if (sy >= ph || sx >= pw) continue;
                        v = src[sy * pw + sx];
                        if (isnan(v)) continue;
                        sum += v;
                        k++;
                    }
                dst[y * lw + x] = k ? (float)(sum / k) : (float)NAN;
            }
        g->levels[lvl] = dst;
    }

    g->gridded_band = band;
    /* Counting from one, because that is what the reader of this log typed
       and what every line they saw said back.  app.c gives the rule where
       :band applies it -- "bands are numbered from one on the command line
       and in this command, because that is what every other tool does" --
       and the log had the raster's own index instead: a survey whose status
       line read "band 24 of 24, final_mag" was logged as band 23. */
    gty_log("gdb: gridded band %d (%s) into %lldx%lld, %lld cells carry data",
           band + 1, g->chans[chan].name, (long long)w, (long long)h,
           (long long)used);
    return 0;
}

/* -------------------------------------------------------------- raster ops */

static int gdb_read_tile(gty_raster *r, int level, int64_t tx, int64_t ty,
                         float *dst)
{
    gdb    *g = r->impl;
    int64_t lw = r->lw[level], lh = r->lh[level];
    int64_t x0 = tx * r->tile_w, y0 = ty * r->tile_h, y, x;
    const float *src = g->levels[level];

    for (y = 0; y < r->tile_h; y++)
        for (x = 0; x < r->tile_w; x++) {
            int64_t sy = y0 + y, sx = x0 + x;
            dst[y * r->tile_w + x] =
                (src && sy < lh && sx < lw) ? src[sy * lw + sx] : (float)NAN;
        }
    return 0;
}

static int gdb_select_band(gty_raster *r, int band)
{
    gdb *g = r->impl;
    char err[160];

    if (band < 0 || band >= g->nbands) return -1;
    if (build_grid(g, r, band, err, (int)sizeof err) != 0) {
        gty_log("gdb: cannot grid band %d: %s", band + 1, err);
        return -1;
    }
    snprintf(r->dtname, sizeof r->dtname, "%s",
             GS_TYPE[g->chans[g->bands[band]].type_code].name);
    return 0;
}

static void gdb_close(gty_raster *r)
{
    gdb *g = r->impl;

    if (!g) return;
    free_levels(g);
    if (g->f) gty_file_close(g->f);
    free(g->chans);
    free(g->lines);
    free(g->blocks);
    free(g->regs);
    free(g->run_at);
    free(g->bands);
    free(g);
    free(r);
}

/* The channel's own name.  This is the whole reason a database is worth
   opening as several bands rather than one: "mag" and "radar_alt" are the
   question somebody has, and "band 2 of 9" is not. */
static const char *gdb_band_name(const gty_raster *r, int band)
{
    const gdb *g = r->impl;

    if (!g || band < 0 || band >= g->nbands) return NULL;
    return g->chans[g->bands[band]].name;
}

static const gty_raster_ops GDB_OPS = { gdb_read_tile, gdb_close,
                                       gdb_select_band, gdb_band_name };

/* ------------------------------------------------------------------ open */

static void basename_into(char *out, int outsz, const char *path)
{
    const char *p = path, *last = path;

    for (; *p; p++)
        if (*p == '/' || *p == '\\') last = p + 1;
    snprintf(out, (size_t)outsz, "%s", last);
}

/* The names of the channels a file does have, for a message about the one it
   does not.  Bounded, because a file may have hundreds. */
static void list_channels(const gdb *g, char *out, int outsz)
{
    int i, k = 0;

    out[0] = 0;
    for (i = 0; i < g->nchans && k < outsz - 20; i++)
        k += snprintf(out + k, (size_t)(outsz - k), "%s%s",
                      i ? ", " : "", g->chans[i].name);
    if (i < g->nchans)
        snprintf(out + k, (size_t)(outsz - k), ", and %d more",
                 g->nchans - i);
}

gty_raster *gty_gdb_open(const char *path, char *err, int errsz)
{
    gdb        *g;
    gty_raster  *r;
    reg_entry  *regs = NULL;
    int         nregs = 0;
    char        xname[64], yname[64];
    gdb_extent  e;
    double      cell;
    int64_t     w, h;
    int         i, line;

    g = gty_xcalloc(1, sizeof *g);
    g->xchan = g->ychan = -1;
    g->gridded_band = -1;

    g->f = gty_file_open_read(path);
    if (!g->f) {
        char why[160];
        gty_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", path, why);
        free(g);
        return NULL;
    }
    g->size = gty_file_size(g->f);

    if (parse_header(g, err, errsz) != 0) goto fail;
    if (scan_file(g, &regs, &nregs, err, errsz) != 0) goto fail;

    if (g->nblocks == 0) {
        snprintf(err, (size_t)errsz,
                 "%s: a Geosoft database with no channel data in it", path);
        goto fail;
    }

    /* Sorted by line, then cut into runs, so a line's channels are found
       without walking every block in the file for each one. */
    qsort(g->blocks, (size_t)g->nblocks, sizeof *g->blocks, cmp_block);
    g->run_at = gty_xmalloc((size_t)g->nblocks * sizeof *g->run_at);
    for (i = 0; i < g->nblocks; i++)
        if (i == 0 || g->blocks[i].line != g->blocks[i - 1].line)
            g->run_at[g->nruns++] = i;

    parse_coordinate_system(g, regs, nregs, xname, yname);
    choose_columns(g, xname, yname);

    if (g->xchan < 0 || g->ychan < 0) {
        char list[256];
        list_channels(g, list, (int)sizeof list);
        snprintf(err, (size_t)errsz,
                 "%s: no position channels -- it holds %s, and none of those "
                 "is named as x/y by the file or looks like a coordinate.  "
                 "A database has to say where its readings were taken before "
                 "they can be drawn", path, list[0] ? list : "no channels");
        goto fail;
    }
    if (g->nbands == 0) {
        snprintf(err, (size_t)errsz,
                 "%s: %s and %s are the only numeric channels, so there is "
                 "nothing to draw but the flight path",
                 path, g->chans[g->xchan].name, g->chans[g->ychan].name);
        goto fail;
    }

    if (measure(g, &e, err, errsz) != 0) goto fail;

    /* The cell is the survey's own sample spacing, unless that would make a
       grid too big to hold, in which case it is whatever fits.  Never finer
       than the data: a grid with more cells than readings is a picture of the
       interpolator rather than of the survey. */
    {
        double ww = e.xmax - e.xmin, hh = e.ymax - e.ymin;
        double longside = GTY_MAX(ww, hh);

        cell = e.spacing > 0 ? e.spacing : longside / 512.0;
        if (!(cell > 0)) cell = 1.0;
        if (longside / cell > GRID_MAX_SIDE - 1)
            cell = longside / (GRID_MAX_SIDE - 1);
        w = (int64_t)floor(ww / cell) + 1;
        h = (int64_t)floor(hh / cell) + 1;
        w = GTY_CLAMP(w, 1, GRID_MAX_SIDE);
        h = GTY_CLAMP(h, 1, GRID_MAX_SIDE);
    }

    r = gty_xcalloc(1, sizeof *r);
    r->width  = w;
    r->height = h;
    r->tile_w = r->tile_h = GRID_TILE;
    gty_raster_derive_levels(r, gty_raster_auto_levels(w, h, r->tile_w,
                                                     r->tile_h));
    r->dt = GTY_DT_F32;
    r->has_nodata = 0;      /* a cell nobody flew over is NaN */
    r->nbands = g->nbands;
    r->band = 0;
    r->impl = g;
    r->ops = &GDB_OPS;
    g->cell = cell;

    /* North up, origin at the top-left corner of the first cell.  Half a cell
       out from the extreme point, because a point sits in the middle of the
       cell it falls in rather than on its corner. */
    r->gt.a[0] = e.xmin - cell * 0.5;
    r->gt.a[1] = cell;
    r->gt.a[2] = 0;
    r->gt.a[3] = e.ymax + cell * 0.5;
    r->gt.a[4] = 0;
    r->gt.a[5] = -cell;

    if (g->csname[0]) snprintf(r->crs, sizeof r->crs, "%s", g->csname);
    if (g->has_proj) { r->proj = g->proj; r->has_proj = 1; }

    /* The whole path as well as the basename: the name is for the status
       line and the path is what opens the file a second time, which is what
       reloading a rewritten file needs. */
    basename_into(r->name, (int)sizeof r->name, path);
    snprintf(r->path, sizeof r->path, "%s", path);
    snprintf(r->dtname, sizeof r->dtname, "%s",
             GS_TYPE[g->chans[g->bands[0]].type_code].name);

    /* Count the lines that actually carry data, which is what somebody
       reading :info wants -- the table may declare more. */
    {
        int carrying = 0;
        for (line = 0; line < g->nruns; line++)
            if (block_in_run(g, line, g->xchan)) carrying++;
        snprintf(r->detail, sizeof r->detail,
                 "gdb, %s, %d lines x %d channels, cell %.4g",
                 compression_name(g->comp_type), carrying, g->nchans, cell);
    }

    if (build_grid(g, r, 0, err, errsz) != 0) {
        gty_raster_close(r);
        free(regs);
        return NULL;
    }
    describe_lines(g, &r->meta);
    describe_channels(g, &r->meta);
    describe_registries(g, &r->meta);

    gty_log("gdb: %s, %s, %d channels, %d lines, %lld points over "
           "%.6g x %.6g, spacing %.6g, cell %.6g",
           r->name, compression_name(g->comp_type), g->nchans, g->nlines,
           (long long)e.points, e.xmax - e.xmin, e.ymax - e.ymin,
           e.spacing, cell);

    /* Blocks that would not decode, when enough survived to draw.
     *
     * The count was already kept, and was read in one place: the refusal
     * written when *nothing* decoded.  A file where some of it decoded
     * opened without a word, short by however many lines were lost -- and
     * a survey with lines missing looks exactly like a survey that was
     * never flown there.  That is the thing the comment on this counter
     * warns about, handled for the total case and not for the partial one,
     * which is the case a damaged file actually presents.
     *
     * A log line rather than a refusal: what decoded is worth looking at,
     * and a viewer that refuses a file it can mostly read is worse than
     * one that says what it could not. */
    if (g->unreadable)
        gty_log("gdb: %d of %d line blocks would not decode -- the survey is "
               "drawn without them, so gaps here are this reader's and not "
               "the flight's",
               g->unreadable, g->nruns);

    free(regs);
    return r;

fail:
    free(regs);
    if (g->f) gty_file_close(g->f);
    free(g->chans);
    free(g->lines);
    free(g->blocks);
    free(g->regs);
    free(g->run_at);
    free(g->bands);
    free(g);
    return NULL;
}
