#include "data/tilecache.h"

#include <math.h>
#include <string.h>

#include "util/util.h"

/* Slots hold the tile payloads; a small open-addressed table maps keys to
   slots, and the slots themselves are threaded into an LRU list.  No
   allocation happens after construction. */

#define EMPTY (-1)

typedef struct {
    int     level;
    int64_t tx, ty;
    int     prev, next;     /* LRU list, most recent at head */
    int     slot_of_bucket; /* index into the hash table, for cheap removal */
    int     in_use;
} entry;

struct sc_tilecache {
    sc_raster *r;
    int        capacity;
    int64_t    tile_len;    /* floats per tile */
    entry     *ents;
    float     *pool;
    int       *table;       /* bucket -> slot, or EMPTY */
    int        mask;
    int        head, tail;  /* LRU */
    int        resident;
    sc_cache_stats stats;
};

static uint64_t key_hash(int level, int64_t tx, int64_t ty)
{
    uint64_t h = 1469598103934665603ull;
    uint64_t parts[3] = { (uint64_t)level, (uint64_t)tx, (uint64_t)ty };

    for (int i = 0; i < 3; i++) {
        h ^= parts[i];
        h *= 1099511628211ull;
        h ^= h >> 29;
    }
    return h;
}

static void lru_unlink(sc_tilecache *c, int s)
{
    entry *e = &c->ents[s];
    if (e->prev != EMPTY) c->ents[e->prev].next = e->next;
    else                  c->head = e->next;
    if (e->next != EMPTY) c->ents[e->next].prev = e->prev;
    else                  c->tail = e->prev;
    e->prev = e->next = EMPTY;
}

static void lru_push_front(sc_tilecache *c, int s)
{
    entry *e = &c->ents[s];
    e->prev = EMPTY;
    e->next = c->head;
    if (c->head != EMPTY) c->ents[c->head].prev = s;
    c->head = s;
    if (c->tail == EMPTY) c->tail = s;
}

/* Returns the bucket holding this key, or the first free bucket for it. */
static int find_bucket(sc_tilecache *c, int level, int64_t tx, int64_t ty)
{
    int b = (int)(key_hash(level, tx, ty) & (uint64_t)c->mask);

    for (;;) {
        int s = c->table[b];
        if (s == EMPTY) return b;
        if (c->ents[s].level == level && c->ents[s].tx == tx &&
            c->ents[s].ty == ty)
            return b;
        b = (b + 1) & c->mask;
    }
}

/* Linear probing needs the tail of a cluster shifted back when an entry in
   the middle is removed.  Standard Robin-Hood-free deletion. */
static void bucket_remove(sc_tilecache *c, int b)
{
    int hole = b;

    c->table[hole] = EMPTY;
    for (int i = (hole + 1) & c->mask; c->table[i] != EMPTY; i = (i + 1) & c->mask) {
        entry *e = &c->ents[c->table[i]];
        int home = (int)(key_hash(e->level, e->tx, e->ty) & (uint64_t)c->mask);
        /* Move it back if the hole is between its home slot and where it is. */
        int shift = ((i - home) & c->mask) >= ((i - hole) & c->mask);
        if (shift) {
            c->table[hole] = c->table[i];
            c->ents[c->table[hole]].slot_of_bucket = hole;
            c->table[i] = EMPTY;
            hole = i;
        }
    }
}

sc_tilecache *sc_cache_create(sc_raster *r, size_t budget_bytes)
{
    sc_tilecache *c = sc_xcalloc(1, sizeof *c);
    size_t tile_bytes;
    int tsize;

    c->r = r;
    c->tile_len = (int64_t)r->tile_w * r->tile_h;
    tile_bytes = (size_t)c->tile_len * sizeof(float);

    c->capacity = (int)(budget_bytes / tile_bytes);

    /* No point reserving room for more tiles than the dataset has: a small
       raster should not cost the full budget. */
    {
        int64_t total = 0;
        for (int L = 0; L < r->nlevels; L++) total += sc_raster_tile_count(r, L);
        if (total < c->capacity) c->capacity = (int)total;
    }
    if (c->capacity < 8) c->capacity = 8;

    /* Keep the table at most half full so linear probing stays short. */
    tsize = 1;
    while (tsize < c->capacity * 2) tsize *= 2;
    c->mask = tsize - 1;

    c->ents  = sc_xcalloc((size_t)c->capacity, sizeof *c->ents);
    c->pool  = sc_xmalloc((size_t)c->capacity * tile_bytes);
    c->table = sc_xmalloc((size_t)tsize * sizeof *c->table);
    for (int i = 0; i < tsize; i++) c->table[i] = EMPTY;
    for (int i = 0; i < c->capacity; i++) {
        c->ents[i].prev = c->ents[i].next = EMPTY;
        c->ents[i].slot_of_bucket = EMPTY;
    }
    c->head = c->tail = EMPTY;
    c->stats.capacity = c->capacity;
    return c;
}

void sc_cache_destroy(sc_tilecache *c)
{
    if (!c) return;
    free(c->ents);
    free(c->pool);
    free(c->table);
    free(c);
}

const float *sc_cache_get(sc_tilecache *c, int level, int64_t tx, int64_t ty)
{
    int b = find_bucket(c, level, tx, ty);
    int s = c->table[b];
    float *data;

    if (s != EMPTY) {
        c->stats.hits++;
        lru_unlink(c, s);
        lru_push_front(c, s);
        return c->pool + (int64_t)s * c->tile_len;
    }

    c->stats.misses++;

    if (c->resident < c->capacity) {
        s = c->resident++;
    } else {
        /* Evict the least recently used tile. */
        s = c->tail;
        bucket_remove(c, c->ents[s].slot_of_bucket);
        lru_unlink(c, s);
        c->stats.evictions++;
        /* Removal may have shifted entries, so re-find the target bucket. */
        b = find_bucket(c, level, tx, ty);
    }

    data = c->pool + (int64_t)s * c->tile_len;
    if (sc_raster_read_tile(c->r, level, tx, ty, data) != 0)
        for (int64_t i = 0; i < c->tile_len; i++) data[i] = (float)NAN;

    c->ents[s].level = level;
    c->ents[s].tx = tx;
    c->ents[s].ty = ty;
    c->ents[s].in_use = 1;
    c->ents[s].slot_of_bucket = b;
    c->table[b] = s;
    lru_push_front(c, s);

    c->stats.resident = c->resident;
    c->stats.bytes = (size_t)c->resident * (size_t)c->tile_len * sizeof(float);
    return data;
}

void sc_cache_get_stats(const sc_tilecache *c, sc_cache_stats *out)
{
    *out = c->stats;
    out->resident = c->resident;
    out->capacity = c->capacity;
    out->bytes = (size_t)c->resident * (size_t)c->tile_len * sizeof(float);
}

void sc_cache_reset_stats(sc_tilecache *c)
{
    c->stats.hits = c->stats.misses = c->stats.evictions = 0;
}
