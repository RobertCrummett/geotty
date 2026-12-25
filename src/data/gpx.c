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

gty_raster *gty_gpx_open(const char *path, char *err, int errsz)
{
    gty_vecbuild b;
    gty_xml      x;
    const char  *text;
    char        *buf, note[64] = "", leaf[64] = "", value[64] = "";
    size_t       len;
    int          tok;
    int          inside = 0;    /* a point */
    int          along = 0;     /* a route or a track */

    buf = gty_text_slurp(path, &text, &len, err, errsz);
    if (!buf) return NULL;

    memset(&b, 0, sizeof b);
    gty_xml_init(&x, text, len);
    while ((tok = gty_xml_next(&x)) != GTY_XML_END) {
        if (tok == GTY_XML_TEXT) {
            if (leaf[0]) gty_xml_text(&x, value, sizeof value);
        } else if (tok == GTY_XML_OPEN) {
            leaf[0] = value[0] = 0;
            if (is_point(&x)) {
                double lat = 0.0, lon = 0.0;

                inside = degrees(&x, "lat", &lat) && degrees(&x, "lon", &lon);
                if (!inside) continue;
                if (gty_xml_is(&x, "wpt")) gty_vb_point(&b, lon, lat, NAN);
                else                       gty_vb_vertex(&b, lon, lat, NAN);
            }
            else if (gty_xml_is(&x, "rte") || gty_xml_is(&x, "trk") ||
                     gty_xml_is(&x, "trkseg")) {
                along = 1;
                gty_vb_path(&b);
            }
            else if ((inside || along) && !is_words(&x))
                gty_utf8_copy(leaf, sizeof leaf, x.s, x.n);
        } else {
            double d;

            /* Only an element with nothing inside it but text gets here with
               its name still in `leaf`. */
            if (leaf[0] && gty_text_number(value, strlen(value), &d)) {
                int f = gty_vb_field(&b, leaf);

                if (inside) gty_vb_set_last(&b, f, d);
                else        gty_vb_set(&b, f, d);
            }
            leaf[0] = 0;
            if (is_point(&x)) inside = 0;
            if (gty_xml_is(&x, "wpt") || gty_xml_is(&x, "rte") ||
                gty_xml_is(&x, "trk")) {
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
