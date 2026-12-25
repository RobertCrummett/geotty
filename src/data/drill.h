/* drill.h -- every band's value at one place.
 *
 * The rest of the program reads one band of a file and many places in it.
 * This reads one place and all the bands, which is the question a time
 * series, a depth section or a spectrum is opened to answer.
 */
#ifndef GTY_DRILL_H
#define GTY_DRILL_H

#include <stdint.h>

#include "data/raster.h"

typedef struct gty_drill gty_drill;

/* `threaded` 0 reads on the calling thread, inside gty_drill_ask. */
gty_drill *gty_drill_create(int threaded);
void       gty_drill_destroy(gty_drill *d);

/* Asks for the column of values at sample (x, y) of a pyramid level.  The
   raster is only described: its path, size and band count are copied, and the
   reading is done through a second handle of the drill's own, because which
   band a raster returns is a property of the handle and the tile cache is
   using that one.  `size` and `time` are the file's stamp, so that a file
   written again is opened again.  Asking for what is already being read, or
   has been, does nothing. */
void gty_drill_ask(gty_drill *d, const gty_raster *r, uint64_t size,
                   uint64_t time, int level, int64_t x, int64_t y);

/* Copies out what has been read, NaN where nothing has been or the band has
   nothing there.  Returns how many bands were written, at most `max`. */
int  gty_drill_read(gty_drill *d, float *out, int max);

/* Whether there is more to draw than when this was last asked: at once when
   the column is finished, and ten times a second while it is not. */
int  gty_drill_news(gty_drill *d);

/* Blocks until what was asked for has been read. */
void gty_drill_wait(gty_drill *d);

#endif /* GTY_DRILL_H */
