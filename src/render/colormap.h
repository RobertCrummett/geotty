/* colormap.h -- scalar-to-colour lookup tables.
 *
 * Maps are stored as 256 RGB entries, built at startup by interpolating a
 * handful of anchor colours.  That keeps the table data small and readable
 * while giving smooth ramps. */
#ifndef SC_COLORMAP_H
#define SC_COLORMAP_H

#include <stdint.h>

#define SC_CMAP_SIZE 256

typedef struct {
    const char *name;
    uint8_t     rgb[SC_CMAP_SIZE][3];
} sc_colormap;

/* Number of built-in maps. */
int sc_colormap_count(void);

/* Built-in map by index (wraps out-of-range indices). */
const sc_colormap *sc_colormap_at(int index);

/* Built-in map by name, or NULL. */
const sc_colormap *sc_colormap_by_name(const char *name);

/* Index of a map, for cycling with the keyboard. */
int sc_colormap_index(const sc_colormap *cm);

#endif /* SC_COLORMAP_H */
