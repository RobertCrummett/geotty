/* cet.h -- the CET color map tables, as data.
 *
 * Separate from colormap.c so that four hundred lines of numbers do not bury
 * the twenty lines that turn them into color maps.  See cet.c for where they
 * came from and why they are stored whole.
 */
#ifndef GTY_CET_H
#define GTY_CET_H

#include <stdint.h>


/* CET-L1 -- gray, the reference linear map. */
extern const uint8_t GTY_CET_L1[256][3];

/* CET-L4 -- black-red-yellow heat, for counts. */
extern const uint8_t GTY_CET_L4[256][3];

/* CET-R2 -- the rainbow that is safe to use. */
extern const uint8_t GTY_CET_R2[256][3];

/* CET-D1A -- blue-white-red, for a signed field. */
extern const uint8_t GTY_CET_D1A[256][3];

/* CET-L13 -- ternary basis: the red channel. */
extern const uint8_t GTY_CET_L13[256][3];

/* CET-L14 -- ternary basis: the green channel. */
extern const uint8_t GTY_CET_L14[256][3];

/* CET-L15 -- ternary basis: the blue channel. */
extern const uint8_t GTY_CET_L15[256][3];

#endif /* GTY_CET_H */
