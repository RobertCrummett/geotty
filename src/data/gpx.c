/* gpx.c -- what a GPS receiver wrote down.
 *
 * From the GPX 1.1 schema (topografix.com/GPX/1/1); 1.0 differs in nothing
 * read here.  A waypoint is a point.  A route is a line through its points,
 * and a track is a line for each of its segments, because a new segment is
 * how a receiver says that it lost the sky.
 *
 * Everything inside a point that is a number is a field: <ele> by the schema,
 * <speed> and <hdop> where a receiver wrote them, and whatever an extension
 * adds -- a sounder's depth, a sensor's temperature -- without this having to
 * know the extension.  The name is the element's own, less its prefix.  The
 * same goes for a route or a track, whose numbers are given to every point
 * along it; ogr2ogr puts a line's attributes there.
 *
 * Coordinates are degrees on WGS 84, which the schema fixes. */
#include "data/gpx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "data/vecbuild.h"
#include "data/xml.h"
#include "util/util.h"

int gty_gpx_looks_like(const uint8_t *m, size_t n)
{
    char root[32];

    return gty_xml_root(m, n, root, sizeof root) && strcmp(root, "gpx") == 0;
}

/* A point element of any of the three kinds. */
static int is_point(const gty_xml *x)
{
    return gty_xml_is(x, "wpt") || gty_xml_is(x, "rtept") ||
           gty_xml_is(x, "trkpt");
}

/* The elements the schema says are words.  A station called 1001 has a name
   and not a reading. */
static int is_words(const gty_xml *x)
{
    static const char *const W[] = { "name", "cmt", "desc", "src", "sym",
                                     "type", "text" };
    size_t i;

    for (i = 0; i < sizeof W / sizeof W[0]; i++)
        if (gty_xml_is(x, W[i])) return 1;
    return 0;
}

static int degrees(const gty_xml *x, const char *name, double *out)
{
    char s[64];

    return gty_xml_attr(x, name, s, sizeof s) &&
           gty_text_number(s, strlen(s), out);
}

/* The words of a point that is part of a line.  A line says one thing, so
   what it keeps of its points is when it began and ended and what they are
   called: a route is read by its turns. */
typedef struct {
    char since[40], until[40], names[150];
} along_it;

static void tell_line(gty_vecbuild *b, along_it *a)
{
    char s[100];

    if (a->since[0]) {
        snprintf(s, sizeof s, "%s to %s", a->since, a->until);
        gty_vb_say(b, "time", s, strlen(s));
    }
    gty_vb_say(b, "points", a->names, strlen(a->names));
    memset(a, 0, sizeof *a);
}

/* An attribute of an element that says something about the file, or about the
   feature being read. */
static void attribute(gty_vecbuild *b, const gty_xml *x, const char *name,
                      const char *key, int of_file)
{
    char s[400];

    if (!gty_xml_attr(x, name, s, sizeof s)) return;
    if (of_file) gty_meta_add(&b->meta, key, s);
    else         gty_vb_say(b, key, s, strlen(s));
}

gty_raster *gty_gpx_open(const char *path, char *err, int errsz)
{
    gty_vecbuild b;
    gty_xml      x;
    const char  *text;
    char        *buf, note[64] = "", leaf[64] = "", value[1100] = "";
    char         up[4][32];     /* what is open, outermost first */
    along_it     line;
    size_t       len;
    int          tok, d = 0;
    int          inside = 0;    /* a point, or -1 for one that is nowhere */
    int          loose = 0;     /* and it is a waypoint */
    int          along = 0;     /* a route or a track */

    buf = gty_text_slurp(path, &text, &len, err, errsz);
    if (!buf) return NULL;

    memset(&b, 0, sizeof b);
    memset(&line, 0, sizeof line);
    gty_xml_init(&x, text, len);
    while ((tok = gty_xml_next(&x)) != GTY_XML_END) {
        if (tok == GTY_XML_TEXT) {
            if (leaf[0]) gty_xml_text(&x, value, sizeof value);
        } else if (tok == GTY_XML_OPEN) {
            leaf[0] = value[0] = 0;
            if (d < 4) gty_utf8_copy(up[d], sizeof up[d], x.s, x.n);
            d++;
            if (is_point(&x)) {
                double lat = 0.0, lon = 0.0;

                loose = gty_xml_is(&x, "wpt");
                inside = degrees(&x, "lat", &lat) && degrees(&x, "lon", &lon)
                         ? 1 : -1;
                if (inside < 0) continue;
                if (gty_xml_is(&x, "wpt")) gty_vb_point(&b, lon, lat, NAN);
                else                       gty_vb_vertex(&b, lon, lat, NAN);
            }
            else if (gty_xml_is(&x, "rte") || gty_xml_is(&x, "trk") ||
                     gty_xml_is(&x, "trkseg")) {
                along = 1;
                gty_vb_path(&b);
            }
            else if (gty_xml_is(&x, "gpx"))
                attribute(&b, &x, "creator", "creator", 1);
            else if (gty_xml_is(&x, "link") && (!inside || loose))
                attribute(&b, &x, "href", "link", !inside && !along);
            else if (gty_xml_is(&x, "copyright"))
                attribute(&b, &x, "author", "copyright", 1);
            else gty_utf8_copy(leaf, sizeof leaf, x.s, x.n);
        } else {
            double num;

            if (d > 0) d--;

            /* Only an element with nothing inside it but text gets here with
               its name still in `leaf`. */
            if (leaf[0] && inside >= 0 && !is_words(&x) && (inside || along) &&
                gty_text_number(value, strlen(value), &num)) {
                int f = gty_vb_field(&b, leaf);

                if (inside) gty_vb_set_last(&b, f, num);
                else        gty_vb_set(&b, f, num);
            } else if (leaf[0] && inside > 0 && !loose) {
                if (strcmp(leaf, "time") == 0) {
                    if (!line.since[0])
                        gty_text_clean(line.since, sizeof line.since, value,
                                       strlen(value));
                    gty_text_clean(line.until, sizeof line.until, value,
                                   strlen(value));
                } else if (strcmp(leaf, "name") == 0) {
                    gty_text_list(line.names, sizeof line.names, value);
                }
            } else if (leaf[0] && (inside > 0 || (along && !inside))) {
                gty_vb_say(&b, leaf, value, strlen(value));
            } else if (leaf[0] && !inside && d > 0) {
                /* 1.0 has these at the top and 1.1 inside <metadata>.  The
                   author's name is not the file's. */
                const char *in = d <= 4 ? up[d - 1] : "";
                char        key[100];
                int         top = !in[0] || strcmp(in, "gpx") == 0 ||
                                  strcmp(in, "metadata") == 0;

                snprintf(key, sizeof key, "%s%s%s", top ? "" : in,
                         top ? "" : "/", leaf);
                gty_meta_add(&b.meta, key, value);
            }
            leaf[0] = 0;
            if (is_point(&x)) inside = 0;
            if (gty_xml_is(&x, "wpt") || gty_xml_is(&x, "rte") ||
                gty_xml_is(&x, "trk")) {
                tell_line(&b, &line);
                gty_vb_end_record(&b);
                along = 0;
            }
        }
    }
    if (x.cut)
        snprintf(note, sizeof note, "cut short at byte %lld",
                 (long long)(x.start - text));
    free(buf);
    return gty_vb_finish(&b, path, "GPX", "ele", "EPSG:4326", note,
                         err, errsz);
}
