/* xml.h -- just enough XML to read KML and GPX.
 *
 * A scanner, not a parser: it hands over tags and text in the order they
 * come, and what is open inside what is the caller's to remember -- which in
 * both of these formats is two or three flags.  No tree is built, nothing is
 * allocated, and there is no recursion for a file to exhaust.
 *
 * What it knows: tags, attributes, comments, CDATA, processing instructions,
 * and a DOCTYPE, which it steps over.  Namespace prefixes are dropped, so
 * gx:Track is Track.  Entities declared in a DOCTYPE are not expanded, here
 * or anywhere: that is how three lines of XML become a gigabyte.  From the
 * XML 1.0 recommendation, fifth edition. */
#ifndef GTY_XML_H
#define GTY_XML_H

#include <stddef.h>

enum {
    GTY_XML_END = 0,    /* no more, and it finished properly or it did not  */
    GTY_XML_OPEN,       /* <name ...>, and the first half of <name/>        */
    GTY_XML_CLOSE,      /* </name>, and the second half of <name/>          */
    GTY_XML_TEXT        /* what is between tags, a piece at a time          */
};

typedef struct {
    const char *p, *end;
    const char *start;          /* of the token, for saying where          */
    const char *s;              /* the name, or the text                   */
    size_t      n;
    const char *attrs, *attrs_end;
    int         empty;          /* a CLOSE is owed for a <name/>           */
    int         raw;            /* the text is CDATA: no entities in it    */
    int         cut;            /* it ended in the middle of something     */
    int         depth;
} gty_xml;

void gty_xml_init(gty_xml *x, const char *text, size_t n);
int  gty_xml_next(gty_xml *x);

/* Is the element just met called this? */
int  gty_xml_is(const gty_xml *x, const char *name);

/* An attribute of the element just opened, its entities decoded, as much as
   fits.  Returns 0 if it is not there. */
int  gty_xml_attr(const gty_xml *x, const char *name, char *out, size_t outsz);

/* Adds the text just met to a string, decoded, as much as fits. */
void gty_xml_text(const gty_xml *x, char *out, size_t outsz);

/* The name of the outermost element, if it is within the bytes given. */
int  gty_xml_root(const void *head, size_t n, char *out, size_t outsz);

#endif /* GTY_XML_H */
