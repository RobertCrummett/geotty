/* colormap.h -- scalar-to-colour lookup tables.
 *
 * Maps are stored as 256 RGB entries.  Most are built at startup by
 * interpolating a handful of anchor colours, which keeps the table data small
 * and readable while giving smooth ramps.  The CET maps are the exception:
 * they are perceptually uniform, that uniformity is the whole reason to have
 * them, and it does not survive being resampled onto anchors -- so those are
 * carried whole in cet.c. */
#ifndef RV_COLORMAP_H
#define RV_COLORMAP_H

#include <stdint.h>

#define RV_CMAP_SIZE 256

typedef struct {
    const char *name;
    uint8_t     rgb[RV_CMAP_SIZE][3];
} rv_colormap;

/* Number of built-in maps. */
int rv_colormap_count(void);

/* Built-in map by index (wraps out-of-range indices). */
const rv_colormap *rv_colormap_at(int index);

/* Built-in map by name, or NULL. */
const rv_colormap *rv_colormap_by_name(const char *name);

/* Index of a map, for cycling with the keyboard. */
int rv_colormap_index(const rv_colormap *cm);

/* The three ramps a ternary image is composed from: channel 0, 1 and 2 are
   Kovesi's CET-L13, L14 and L15.
 *
 * Not part of the list above, and deliberately: they are a basis, not a
 * choice.  Each one alone is a dim ramp from black to a single colour, which
 * is the wrong thing to hand somebody pressing `c` to find a better view of
 * one raster, and putting them in the cycle would make three of the nine
 * stops useless.  Ternary mode asks for them by channel instead. */
const rv_colormap *rv_colormap_ternary(int channel);

#endif /* RV_COLORMAP_H */
