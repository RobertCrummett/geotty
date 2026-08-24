/* tilecache.h -- bounded LRU cache of decoded tiles.
 *
 * This is the only thing standing between the renderer and the file, and the
 * only reason a dataset larger than RAM stays viewable: the cache holds a
 * fixed number of tiles and evicts the least recently used one to make room.
 */
#ifndef SC_TILECACHE_H
#define SC_TILECACHE_H

#include <stddef.h>

#include "data/raster.h"

typedef struct sc_tilecache sc_tilecache;

typedef struct {
    int64_t hits, misses, evictions;
    int     capacity, resident;
    size_t  bytes;
} sc_cache_stats;

/* Creates a cache holding at most budget_bytes of tile data (rounded down to
   whole tiles, minimum 8). */
sc_tilecache *sc_cache_create(sc_raster *r, size_t budget_bytes);
void          sc_cache_destroy(sc_tilecache *c);

/* Returns the tile data, reading it on a miss.  The pointer stays valid until
   the next sc_cache_get that evicts it, which for the renderer means: use it
   before asking for another tile.  Never returns NULL; on a read error the
   tile is filled with NaN. */
const float *sc_cache_get(sc_tilecache *c, int level, int64_t tx, int64_t ty);

void sc_cache_get_stats(const sc_tilecache *c, sc_cache_stats *out);
void sc_cache_reset_stats(sc_tilecache *c);

#endif /* SC_TILECACHE_H */
