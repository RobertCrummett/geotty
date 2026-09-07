/* tilecache.h -- bounded LRU cache of decoded tiles, with optional workers.
 *
 * This is the only thing standing between the renderer and the file, and the
 * only reason a dataset larger than RAM stays viewable: the cache holds a
 * fixed number of tiles and evicts the least recently used one to make room.
 *
 * With worker threads, a miss does not stall the caller.  rv_cache_try
 * schedules the read and returns NULL; the renderer draws a coarser pyramid
 * level in the meantime and the frame refines as tiles land.  With zero
 * workers every read happens inline, which is what the tools and tests want.
 */
#ifndef RV_TILECACHE_H
#define RV_TILECACHE_H

#include <stddef.h>

#include "data/raster.h"

/* The most reader threads worth having.  A tile read is a disk read, and
   disks stop rewarding concurrency long before this; two was the fastest
   measured here.  The number exists so that `--workers 999` costs a message
   rather than 999 threads. */
#define RV_MAX_WORKERS 32

typedef struct rv_tilecache rv_tilecache;

typedef struct {
    int64_t hits, misses, evictions;
    /* Tiles whose read failed and were filled with nodata instead.  Counted
       because the substitution is invisible otherwise: a tile that could not
       be read looks exactly like a tile with no data in it, and the viewer
       would be making a claim about the ground out of a failed disk read.
       A truncated file is refused at open, so this is what is left -- a share
       that goes away, a disk error, a file replaced underneath us. */
    int64_t failed;
    int     capacity, resident, loading;
    size_t  bytes;
} rv_cache_stats;

/* Creates a cache holding at most budget_bytes of tile data, never more tiles
   than the dataset has, and never fewer than 8.  `workers` reader threads
   service misses; 0 means every read happens on the calling thread. */
rv_tilecache *rv_cache_create(rv_raster *r, size_t budget_bytes, int workers);
void          rv_cache_destroy(rv_tilecache *c);

/* Returns the tile, reading it if necessary.  Never returns NULL; a failed
   read yields a tile of NaN. */
const float *rv_cache_get(rv_tilecache *c, int level, int64_t tx, int64_t ty);

/* Returns the tile if it is already resident, otherwise schedules a read and
   returns NULL.  Never blocks on I/O.
 *
 * The returned pointer stays valid until the next successful call: a tile
 * just handed out is protected from eviction, so the caller may hold exactly
 * one at a time.  That is all the renderer needs, and it keeps the cache free
 * of pinning and reference counts. */
const float *rv_cache_try(rv_tilecache *c, int level, int64_t tx, int64_t ty);

/* Schedules a read without wanting the result yet.  Used to pull in tiles
   just outside the viewport so panning does not wait for them. */
void rv_cache_prefetch(rv_tilecache *c, int level, int64_t tx, int64_t ty);

/* Tiles that finished loading since the last call, and resets the counter.
   Non-zero means the last frame is now out of date. */
int rv_cache_take_arrivals(rv_tilecache *c);

/* Reads still outstanding. */
int rv_cache_pending(rv_tilecache *c);

/* Blocks until every outstanding read has finished.  For tests and tools. */
void rv_cache_drain(rv_tilecache *c);

void rv_cache_get_stats(rv_tilecache *c, rv_cache_stats *out);
void rv_cache_reset_stats(rv_tilecache *c);

#endif /* RV_TILECACHE_H */
