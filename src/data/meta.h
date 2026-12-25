/* meta.h -- what a file says about itself, kept as it said it.
 *
 * A title, who flew it, when, in what units, processed how: every format has
 * somewhere to put these and no two have the same place.  So a reader hands
 * each one over as a key and a value, in the file's own words, and nothing
 * here or above interprets them.  :info lists them and `--print meta` writes
 * them a line each.
 *
 * What a reader already turned into something -- the size, the projection, a
 * nodata value -- need not be repeated.  What it read and could not use
 * should be: this is where a person finds out that a column was text.
 */
#ifndef GTY_META_H
#define GTY_META_H

#include <stddef.h>

typedef struct gty_meta gty_meta;

/* Bounded, because a file decides how much there is.  A value past the limit
   is cut and says so; an entry past it is counted. */
#define GTY_META_MAXVALUE   1000
#define GTY_META_MAXENTRIES 2000

/* Each makes the list on first use, so a reader needs no setting up.  An
   empty key or value adds nothing.  Runs of blanks and line breaks become one
   blank and markup is taken out, so an entry is always one line. */
void gty_meta_add(gty_meta **m, const char *key, const char *value);
void gty_meta_addn(gty_meta **m, const char *key, const char *value, size_t n);
void gty_meta_addf(gty_meta **m, const char *key, const char *fmt, ...);

/* The unit of a band's values, from 0.  "", "1", "none", "unknown" and the
   like are not units and are dropped. */
void        gty_meta_unit(gty_meta **m, int band, const char *unit);
const char *gty_meta_unit_of(const gty_meta *m, int band);   /* or NULL */

/* Every leaf of an XML document, keyed by where it stood.  ISO 19139 wraps
   each name in a type (`title/CharacterString`, `citation/CI_Citation`), and
   those are left out of the key.  Reads GDAL's <Item name=""> and <MDI key="">
   as the pairs they are. */
void gty_meta_xml(gty_meta **m, const char *text, size_t n);

/* The same from a file, if it is there and is XML.  Returns 1 if it was. */
int  gty_meta_xml_file(gty_meta **m, const char *path);

int         gty_meta_count(const gty_meta *m);
int         gty_meta_dropped(const gty_meta *m);
const char *gty_meta_key(const gty_meta *m, int i);
const char *gty_meta_value(const gty_meta *m, int i);

/* Appends all of `from` and frees it. */
void gty_meta_join(gty_meta **m, gty_meta *from);
void gty_meta_free(gty_meta *m);

#endif /* GTY_META_H */
