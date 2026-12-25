/* kml.c -- the points, lines and polygons of a KML file.
 *
 * From OGC 07-147r2 (KML 2.2), the gx: extension reference for tracks, and
 * PKWARE's APPNOTE for the zip a KMZ is.
 *
 * Geometry is taken wherever it stands, by the name of its element: a Point
 * is a Point inside a Placemark, a MultiGeometry or neither.  Everything
 * about how Google Earth would show it -- styles, regions, cameras, overlays,
 * folders -- is passed over.  A NetworkLink names a file somewhere else and is
 * not followed, because this program does not fetch things; a file with
 * nothing but links in it says so.
 *
 * KML is always longitude, latitude in degrees on WGS 84, so there is no
 * system to work out.
 */
#include "data/kml.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "data/vecbuild.h"
#include "data/xml.h"
#include "platform/platform.h"
#include "util/inflate.h"
#include "util/util.h"

int gty_kml_looks_like(const uint8_t *m, size_t n)
{
    char root[32];

    /* A Document or a Placemark at the top is not valid and is common in
       files written by hand; Google Earth opens them. */
    return gty_xml_root(m, n, root, sizeof root) &&
           (strcmp(root, "kml") == 0 || strcmp(root, "Document") == 0 ||
            strcmp(root, "Folder") == 0 || strcmp(root, "Placemark") == 0);
}

/* ------------------------------------------------------------ the KMZ */

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int le16(const uint8_t *p)
{
    return p[0] | (p[1] << 8);
}

/* The central directory entry of the document: the first .kml in the list,
   which is what the KMZ convention says to open.  The list and not the
   entries themselves, because an entry may leave its own size to be written
   after its data. */
typedef struct {
    int      method, flags;
    uint32_t packed, full, at;
} member;

/* 1 if found, 0 if it is a zip without one, -1 if it is not a sound zip. */
static int find_kml(gty_file *f, int64_t size, member *out)
{
    /* The record that ends a zip is 22 bytes and a comment of up to 65535. */
    enum { TAIL = 22 + 65535 };
    int64_t  n = size < TAIL ? size : TAIL, i, at, left;
    uint8_t *tail, *dir = NULL;
    int      found = -1;

    if (n < 22) return -1;
    tail = gty_xmalloc((size_t)n);
    if (gty_file_pread(f, tail, (size_t)n, size - n) != 0) goto done;
    for (i = n - 22; i >= 0; i--)
        if (memcmp(tail + i, "PK\005\006", 4) == 0) break;
    if (i < 0) goto done;
    left = le32(tail + i + 12);
    at = le32(tail + i + 16);
    /* Four gigabytes of directory is what zip64 puts here to say look
       elsewhere, and it fails this like any other impossible number. */
    if (at + left > size || left > 64 * 1024 * 1024) goto done;
    dir = gty_xmalloc((size_t)left + 1);
    if (left && gty_file_pread(f, dir, (size_t)left, at) != 0) goto done;

    found = 0;
    for (i = 0; i + 46 <= left; ) {
        const uint8_t *e = dir + i;
        int            name = le16(e + 28);
        int64_t        next = i + 46 + name + le16(e + 30) + le16(e + 32);

        if (memcmp(e, "PK\001\002", 4) != 0 || next > left) break;
        if (name > 4 && e[46 + name - 4] == '.' &&
            (e[46 + name - 3] | 32) == 'k' && (e[46 + name - 2] | 32) == 'm' &&
            (e[46 + name - 1] | 32) == 'l') {
            out->flags = le16(e + 8);
            out->method = le16(e + 10);
            out->packed = le32(e + 20);
            out->full = le32(e + 24);
            out->at = le32(e + 42);
            found = 1;
            break;
        }
        i = next;
    }
done:
    free(tail);
    free(dir);
    return found;
}

int gty_kmz_looks_like(const char *path)
{
    gty_file *f = gty_file_open_read(path);
    member    m;
    int       yes;

    if (!f) return 0;
    yes = find_kml(f, gty_file_size(f), &m) == 1;
    gty_file_close(f);
    return yes;
}

/* The document out of a KMZ, NUL-terminated, or NULL with the reason. */
static char *unzip(const char *path, size_t *len, char *err, int errsz)
{
    gty_file   *f = gty_file_open_read(path);
    member      m;
    uint8_t     local[30], *packed = NULL;
    char       *text = NULL;
    const char *why = "damaged";
    int64_t     size, at;

    if (!f) {
        snprintf(err, (size_t)errsz, "cannot open %s", path);
        return NULL;
    }
    size = gty_file_size(f);
    if (find_kml(f, size, &m) != 1) goto fail;
    if (m.flags & 1) { why = "encrypted"; goto fail; }
    if (m.method != 0 && m.method != 8) {
        why = "packed by something other than Deflate";
        goto fail;
    }
    if (m.full > GTY_TEXT_MAX) {
        why = "more than the 512 MB of text this reads whole";
        goto fail;
    }
    /* Deflate cannot do better than 1032 to one, so a small file that says it
       holds a large one is lying and is not worth the allocation. */
    if (m.full == 0 || (int64_t)m.full > (int64_t)m.packed * 1032 + 64 ||
        (m.method == 0 && m.full != m.packed)) goto fail;

    at = m.at;
    if (at + 30 > size || gty_file_pread(f, local, 30, at) != 0 ||
        memcmp(local, "PK\003\004", 4) != 0) goto fail;
    at += 30 + le16(local + 26) + le16(local + 28);
    if (at + (int64_t)m.packed > size) goto fail;
    packed = gty_xmalloc((size_t)m.packed + 1);
    if (gty_file_pread(f, packed, m.packed, at) != 0) goto fail;
    if (m.method == 0) {
        text = (char *)packed;
        packed = NULL;
    } else {
        text = gty_xmalloc((size_t)m.full + 1);
        if (gty_inflate(packed, m.packed, text, m.full, NULL) !=
            (int64_t)m.full) goto fail;
        free(packed);
    }
    gty_file_close(f);
    text[m.full] = 0;
    *len = m.full;
    return text;

fail:
    snprintf(err, (size_t)errsz, "%s: a KMZ whose document is %s", path, why);
    gty_file_close(f);
    free(packed);
    free(text);
    return NULL;
}

/* --------------------------------------------------------- the document */

enum { NOTHING, POINT, PATH };

/* "lon,lat[,height]" separated by blanks, as many as there are.  Google Earth
   allows a blank after a comma, though the specification does not, so a comma
   is what says that another number belongs to this position. */
static void coordinates(gty_vecbuild *b, const char *p, const char *end,
                        int kind)
{
    while (p < end) {
        double v[3] = { NAN, NAN, NAN };
        int    n = 0;

        for (;;) {
            const char *e;
            double      d;

            while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' ||
                               *p == '\n')) p++;
            e = gty_text_scan_number(p, end, &d);
            if (e == p) break;
            if (n < 3) v[n] = d;
            n++;
            p = e;
            while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' ||
                               *p == '\n')) p++;
            if (p >= end || *p != ',') break;
            p++;
        }
        if (n >= 2) {
            if (kind == PATH) gty_vb_vertex(b, v[0], v[1], v[2]);
            else              gty_vb_point(b, v[0], v[1], v[2]);
        } else if (p < end) {
            p++;                         /* not a number: step over it */
        }
    }
}

/* gx:coord is one position with blanks between the numbers. */
static void track_point(gty_vecbuild *b, const char *p, const char *end)
{
    double v[3] = { NAN, NAN, NAN };
    int    n;

    for (n = 0; n < 3; n++) {
        const char *e;

        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' ||
                           *p == '\n')) p++;
        e = gty_text_scan_number(p, end, &v[n]);
        if (e == p) break;
        p = e;
    }
    if (n >= 2) gty_vb_vertex(b, v[0], v[1], v[2]);
}

/* What an element is to the words inside it.  A <name> is a placemark's, the
   document's or a style's by what it stands in and by nothing else. */
enum { W_OTHER, W_DOCUMENT, W_FOLDER, W_MARK, W_LINK, W_OVERLAY, W_AUTHOR,
       W_TIME, W_TRACK, W_DATA };
#define W_DEEP 64

static int holds(const gty_xml *x, int parent)
{
    static const struct { const char *name; int is; } H[] = {
        { "Document", W_DOCUMENT },      { "Folder", W_FOLDER },
        { "Placemark", W_MARK },         { "NetworkLink", W_LINK },
        { "GroundOverlay", W_OVERLAY },  { "ScreenOverlay", W_OVERLAY },
        { "PhotoOverlay", W_OVERLAY },   { "author", W_AUTHOR },
        { "Track", W_TRACK },            { "Data", W_DATA },
        { "SimpleField", W_DATA }
    };
    size_t i;

    for (i = 0; i < sizeof H / sizeof H[0]; i++)
        if (gty_xml_is(x, H[i].name)) return H[i].is;
    if (parent == W_MARK && (gty_xml_is(x, "TimeStamp") ||
                             gty_xml_is(x, "TimeSpan"))) return W_TIME;
    if (parent == W_LINK && (gty_xml_is(x, "Link") || gty_xml_is(x, "Url")))
        return W_LINK;
    return W_OTHER;
}

static int is_words(const gty_xml *x)
{
    static const char *const W[] = {
        "name", "description", "Snippet", "snippet", "address", "phoneNumber",
        "when", "begin", "end", "href", "uri", "email", "displayName"
    };
    size_t i;

    for (i = 0; i < sizeof W / sizeof W[0]; i++)
        if (gty_xml_is(x, W[i])) return 1;
    return 0;
}

/* The words of the element just closed, to whatever they are about. */
static void tell(gty_vecbuild *b, const gty_xml *x, int parent,
                 const char *field, const char *said)
{
    static const char *const OF[] = {
        0, "", "Folder/", 0, "NetworkLink/", "Overlay/", "author/", 0, 0, 0
    };
    char key[96], clean[GTY_META_MAXVALUE + 100];

    if (parent == W_MARK || parent == W_TIME) {
        gty_utf8_copy(key, sizeof key, x->s, x->n);
        gty_vb_say(b, key, said, strlen(said));
        return;
    }
    gty_text_clean(clean, sizeof clean, said, strlen(said));
    if (parent == W_DATA) {
        if (!field[0] || !gty_xml_is(x, "displayName")) return;
        snprintf(key, sizeof key, "%s/displayName", field);
        gty_meta_add(&b->meta, key, clean);
    } else if (OF[parent]) {
        snprintf(key, sizeof key, "%s%.*s", OF[parent],
                 (int)GTY_MIN(x->n, 60), x->s);
        gty_meta_add(&b->meta, key, clean);
    }
}

gty_raster *gty_kml_open(const char *path, char *err, int errsz)
{
    gty_vecbuild b;
    gty_xml      x;
    const char  *text = NULL;
    char        *buf, note[64] = "";
    char         name[64] = "", value[256] = "";
    char         said[2000] = "", since[40] = "", until[40] = "";
    uint8_t      in[W_DEEP];
    int          d = 0, parent, hear = 0, in_mark = 0;
    size_t       len;
    int          kind = NOTHING, in_coords = 0, in_coord = 0, in_value = 0;
    int          tok, zipped, links = 0;
    uint8_t      magic[4] = { 0 };
    gty_file    *f = gty_file_open_read(path);

    zipped = f && gty_file_size(f) >= 4 && gty_file_pread(f, magic, 4, 0) == 0
             && memcmp(magic, "PK\003\004", 4) == 0;
    if (f) gty_file_close(f);

    if (zipped) buf = unzip(path, &len, err, errsz);
    else        buf = gty_text_slurp(path, &text, &len, err, errsz);
    if (!buf) return NULL;
    if (zipped) text = buf;

    memset(&b, 0, sizeof b);
    gty_xml_init(&x, text, len);
    while ((tok = gty_xml_next(&x)) != GTY_XML_END) {
        if (tok == GTY_XML_TEXT) {
            /* CDATA is copied as it is.  A description is a web page and there
               may be a hundred thousand: a letter at a time was a fifth of
               the time a 440 MB one took to open. */
            if (hear && x.raw && !said[0])
                gty_utf8_copy(said, sizeof said, x.s, x.n);
            else if (hear) gty_xml_text(&x, said, sizeof said);
            if (in_coords && kind != NOTHING)
                coordinates(&b, x.s, x.s + x.n, kind);
            else if (in_coord)
                track_point(&b, x.s, x.s + x.n);
            else if (in_value)
                gty_xml_text(&x, value, sizeof value);
        } else if (tok == GTY_XML_OPEN) {
            parent = d > 0 && d <= W_DEEP ? in[d - 1] : W_OTHER;
            if (d < W_DEEP) in[d] = (uint8_t)holds(&x, parent);
            d++;
            hear = is_words(&x);
            said[0] = 0;
            if (gty_xml_is(&x, "Placemark")) in_mark = 1;
            if (gty_xml_is(&x, "Point")) kind = POINT;
            else if (gty_xml_is(&x, "LineString") ||
                     gty_xml_is(&x, "LinearRing") ||
                     gty_xml_is(&x, "Track")) {
                kind = PATH;
                gty_vb_path(&b);
            }
            else if (gty_xml_is(&x, "coordinates")) in_coords = 1;
            else if (gty_xml_is(&x, "coord")) in_coord = 1;
            /* The two ways a placemark carries data: <Data name="x"> with a
               <value> in it, and <SimpleData name="x">.  Neither says what
               it holds where it stands, so a value that is a number is one. */
            else if (gty_xml_is(&x, "Data") || gty_xml_is(&x, "SimpleField"))
                gty_xml_attr(&x, "name", name, sizeof name);
            else if (gty_xml_is(&x, "SimpleData")) {
                gty_xml_attr(&x, "name", name, sizeof name);
                in_value = 1;
                value[0] = 0;
            }
            else if (gty_xml_is(&x, "value") && name[0]) {
                in_value = 1;
                value[0] = 0;
            }
            else if (gty_xml_is(&x, "NetworkLink")) links++;
        } else {
            if (d > 0) d--;
            parent = d > 0 && d <= W_DEEP ? in[d - 1] : W_OTHER;
            if (hear && parent == W_TRACK) {
                /* A time to a point, and a line has one thing to say. */
                if (!since[0]) gty_utf8_copy_str(since, sizeof since, said);
                gty_utf8_copy_str(until, sizeof until, said);
            } else if (hear) {
                tell(&b, &x, parent, name, said);
            }
            hear = 0;
            if (gty_xml_is(&x, "Track") && since[0]) {
                snprintf(said, sizeof said, "%s to %s", since, until);
                gty_vb_say(&b, "when", said, strlen(said));
                since[0] = 0;
            }
            if (gty_xml_is(&x, "coordinates")) in_coords = 0;
            else if (gty_xml_is(&x, "coord")) in_coord = 0;
            else if (gty_xml_is(&x, "Point") || gty_xml_is(&x, "LineString") ||
                     gty_xml_is(&x, "LinearRing") || gty_xml_is(&x, "Track"))
                kind = NOTHING;
            else if (in_value && (gty_xml_is(&x, "value") ||
                                  gty_xml_is(&x, "SimpleData"))) {
                /* The document has data of its own, and it is not the first
                   placemark's. */
                if (name[0] && in_mark)
                    gty_vb_value(&b, name, value, strlen(value));
                else if (name[0])
                    gty_meta_add(&b.meta, name, value);
                in_value = 0;
                name[0] = 0;
            }
            else if (gty_xml_is(&x, "Data") || gty_xml_is(&x, "SimpleField"))
                name[0] = 0;
            else if (gty_xml_is(&x, "Placemark")) {
                gty_vb_end_record(&b);
                in_mark = 0;
            }
        }
    }
    gty_vb_end_record(&b);
    if (x.cut)
        snprintf(note, sizeof note, "cut short at byte %lld",
                 (long long)(x.start - text));
    else if (links)
        snprintf(note, sizeof note, "%d network link%s not followed", links,
                 links == 1 ? "" : "s");
    free(buf);
    return gty_vb_finish(&b, path, zipped ? "KMZ" : "KML", "altitude",
                         "EPSG:4326", note, err, errsz);
}
