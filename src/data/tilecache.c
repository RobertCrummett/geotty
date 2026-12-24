#include "data/tilecache.h"

#include <math.h>
#include <string.h>

#include "platform/platform.h"
#include "util/util.h"

/* Slots hold the tile payloads; a small open-addressed table maps keys to
   slots, and the slots themselves are threaded into an LRU list.  No
   allocation happens after construction.
 *
 * Locking: one mutex covers the table, the LRU list, the queue and every
 * slot's bookkeeping.  A worker only ever touches a slot's payload while that
 * slot is LOADING, and a LOADING slot is never evicted or handed out, so the
 * payload itself needs no lock. */

#define EMPTY (-1)

enum { SLOT_FREE = 0, SLOT_LOADING, SLOT_READY };

typedef struct {
    int     level;
    int64_t tx, ty;
    int     prev, next;     /* LRU list, most recent at head */
    int     bucket;         /* index into the hash table, for cheap removal */
    int     state;
} entry;

struct gty_tilecache {
    gty_raster *r;
    int        capacity;
    int64_t    tile_len;    /* floats per tile */
    entry     *ents;
    float     *pool;
    int       *table;       /* bucket -> slot, or EMPTY */
    int        mask;
    int        head, tail;  /* LRU */
    int        used;        /* slots ever brought into service */

    /* The one slot the caller is holding a pointer to.  Never evicted. */
    int held;

    /* Request queue: slot indices, already keyed and marked LOADING. */
    int *queue;
    int  qhead, qtail, qcount;

    int          nworkers;
    gty_thread  **workers;
    gty_mutex     mu;
    gty_cond      work_cv;   /* workers wait here for requests    */
    gty_cond      done_cv;   /* readers wait here for completions */
    int          stop;
    int          loading;
    int          arrivals;

    gty_cache_stats stats;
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

static void lru_unlink(gty_tilecache *c, int s)
{
    entry *e = &c->ents[s];
    if (e->prev != EMPTY) c->ents[e->prev].next = e->next;
    else                  c->head = e->next;
    if (e->next != EMPTY) c->ents[e->next].prev = e->prev;
    else                  c->tail = e->prev;
    e->prev = e->next = EMPTY;
}

static void lru_push_front(gty_tilecache *c, int s)
{
    entry *e = &c->ents[s];
    e->prev = EMPTY;
    e->next = c->head;
    if (c->head != EMPTY) c->ents[c->head].prev = s;
    c->head = s;
    if (c->tail == EMPTY) c->tail = s;
}

static void lru_touch(gty_tilecache *c, int s)
{
    lru_unlink(c, s);
    lru_push_front(c, s);
}

/* Returns the bucket holding this key, or the first free bucket for it. */
static int find_bucket(gty_tilecache *c, int level, int64_t tx, int64_t ty)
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
   the middle is removed. */
static void bucket_remove(gty_tilecache *c, int b)
{
    int hole = b;

    c->table[hole] = EMPTY;
    for (int i = (hole + 1) & c->mask; c->table[i] != EMPTY; i = (i + 1) & c->mask) {
        entry *e = &c->ents[c->table[i]];
        int home = (int)(key_hash(e->level, e->tx, e->ty) & (uint64_t)c->mask);
        /* Move it back if the hole is between its home slot and where it is. */
        if (((i - home) & c->mask) >= ((i - hole) & c->mask)) {
            c->table[hole] = c->table[i];
            c->ents[c->table[hole]].bucket = hole;
            c->table[i] = EMPTY;
            hole = i;
        }
    }
}

/* Claims a slot for a new tile, evicting if necessary.  Returns -1 when every
   slot is either loading or held.  Caller holds the lock.
 *
   `s != c->held` is the guard that keeps gty_cache_get's returned pointer
   valid: refilling that slot while the renderer reads from it is the one
   cache fault that shows as wrong samples rather than a slow frame.  The LRU
   hides it nearly always -- the tile just handed out is the most recent, so
   it is the last thing this loop would reach.

   It bites only when every other slot is LOADING, which needs worker threads
   and more outstanding reads than slots.  **No test reaches it**: capacity is
   floored at eight, synchronous mode never leaves a slot LOADING across a
   call, and the asynchronous case is a race rather than a sequence.  Deleting
   the term changes no check in the suite.  It stays because the cost of being
   wrong is silent, and it is named here as untested rather than left looking
   covered. */
static int reserve_slot(gty_tilecache *c)
{
    int s;

    if (c->used < c->capacity) return c->used++;

    for (s = c->tail; s != EMPTY; s = c->ents[s].prev) {
        if (c->ents[s].state == SLOT_READY && s != c->held) {
            /* No state written here: every caller follows this with
               begin_load, which sets SLOT_LOADING.  The SLOT_FREE that used
               to be here was overwritten three lines later and read by
               nothing -- changing it to SLOT_READY altered no check in the
               suite, which is how it was found. */
            bucket_remove(c, c->ents[s].bucket);
            lru_unlink(c, s);
            c->stats.evictions++;
            return s;
        }
    }
    return -1;
}

/* Installs the key in slot s and marks it loading.  Caller holds the lock. */
static void begin_load(gty_tilecache *c, int s, int level, int64_t tx, int64_t ty)
{
    int b = find_bucket(c, level, tx, ty);   /* re-find: eviction shifts buckets */

    c->ents[s].level  = level;
    c->ents[s].tx     = tx;
    c->ents[s].ty     = ty;
    c->ents[s].state  = SLOT_LOADING;
    c->ents[s].bucket = b;
    c->table[b] = s;
    lru_push_front(c, s);
    c->loading++;
}

static void finish_load(gty_tilecache *c, int s)
{
    c->ents[s].state = SLOT_READY;
    c->loading--;
    c->arrivals++;
    gty_cond_broadcast(&c->done_cv);
}

/* Performs the read for slot s.  Caller must not hold the lock; the slot is
   LOADING, so nothing else will touch its payload.  Returns -1 if the read
   failed, for the caller to record once it has the lock again -- this runs on
   a worker thread, so it must not touch the stats itself. */
static int do_read(gty_tilecache *c, int s)
{
    float *data = c->pool + (int64_t)s * c->tile_len;

    if (gty_raster_read_tile(c->r, c->ents[s].level, c->ents[s].tx,
                            c->ents[s].ty, data) == 0)
        return 0;

    for (int64_t i = 0; i < c->tile_len; i++) data[i] = (float)NAN;
    return -1;
}

static void queue_push(gty_tilecache *c, int s)
{
    c->queue[c->qhead] = s;
    c->qhead = (c->qhead + 1) % c->capacity;
    c->qcount++;
}

static int queue_pop(gty_tilecache *c)
{
    int s = c->queue[c->qtail];
    c->qtail = (c->qtail + 1) % c->capacity;
    c->qcount--;
    return s;
}

static void worker_main(void *arg)
{
    gty_tilecache *c = arg;

    gty_mutex_lock(&c->mu);
    for (;;) {
        int s;
        while (c->qcount == 0 && !c->stop) gty_cond_wait(&c->work_cv, &c->mu);
        if (c->stop) break;

        s = queue_pop(c);
        gty_mutex_unlock(&c->mu);
        {
            int bad = do_read(c, s);
            gty_mutex_lock(&c->mu);
            if (bad) c->stats.failed++;
        }
        finish_load(c, s);
    }
    gty_mutex_unlock(&c->mu);
}

/* --------------------------------------------------------------- lifetime */

gty_tilecache *gty_cache_create(gty_raster *r, size_t budget_bytes, int workers)
{
    gty_tilecache *c = gty_xcalloc(1, sizeof *c);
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
        for (int L = 0; L < r->nlevels; L++) total += gty_raster_tile_count(r, L);
        if (total < c->capacity) c->capacity = (int)total;
    }
    /* Never fewer than eight slots, and this is a correctness floor rather
       than a performance one.  reserve_slot's comment says what it holds
       off: a slot refilled while the renderer is reading from it is "the
       one cache fault that shows as wrong samples rather than a slow
       frame", and it needs more outstanding reads than there are slots to
       happen at all.  Eight against two reader threads keeps that out of
       reach, and is why no test can reach the term that guards it.

       So a budget smaller than eight tiles is rounded up rather than
       honored: --cache 1 on a 256x256 float32 tile asks for 1 MB and gets
       2, which :info's tile line reports as "2.0 MB of 1 MB" and the
       options topic says to expect. */
    if (c->capacity < 8) c->capacity = 8;

    /* Keep the table at most half full so linear probing stays short. */
    tsize = 1;
    while (tsize < c->capacity * 2) tsize *= 2;
    c->mask = tsize - 1;

    c->ents  = gty_xcalloc((size_t)c->capacity, sizeof *c->ents);
    c->pool  = gty_xmalloc((size_t)c->capacity * tile_bytes);
    c->table = gty_xmalloc((size_t)tsize * sizeof *c->table);
    c->queue = gty_xmalloc((size_t)c->capacity * sizeof *c->queue);
    for (int i = 0; i < tsize; i++) c->table[i] = EMPTY;
    for (int i = 0; i < c->capacity; i++) {
        c->ents[i].prev = c->ents[i].next = EMPTY;
        c->ents[i].bucket = EMPTY;
        c->ents[i].state = SLOT_FREE;
    }
    c->head = c->tail = EMPTY;
    c->held = EMPTY;
    c->stats.capacity = c->capacity;

    gty_mutex_init(&c->mu);
    gty_cond_init(&c->work_cv);
    gty_cond_init(&c->done_cv);

    if (workers > GTY_MAX_WORKERS) workers = GTY_MAX_WORKERS;
    if (workers > 0) {
        c->nworkers = workers;
        c->workers = gty_xcalloc((size_t)workers, sizeof *c->workers);
        for (int i = 0; i < workers; i++)
            c->workers[i] = gty_thread_start(worker_main, c);
    }
    return c;
}

void gty_cache_destroy(gty_tilecache *c)
{
    if (!c) return;

    if (c->nworkers) {
        gty_mutex_lock(&c->mu);
        c->stop = 1;
        gty_cond_broadcast(&c->work_cv);
        gty_mutex_unlock(&c->mu);
        for (int i = 0; i < c->nworkers; i++) gty_thread_join(c->workers[i]);
        free(c->workers);
    }
    gty_cond_destroy(&c->work_cv);
    gty_cond_destroy(&c->done_cv);
    gty_mutex_destroy(&c->mu);

    free(c->ents);
    free(c->pool);
    free(c->table);
    free(c->queue);
    free(c);
}

/* ---------------------------------------------------------------- lookups */

const float *gty_cache_try(gty_tilecache *c, int level, int64_t tx, int64_t ty)
{
    int b, s;
    const float *result = NULL;

    gty_mutex_lock(&c->mu);

    b = find_bucket(c, level, tx, ty);
    s = c->table[b];
    if (s != EMPTY) {
        if (c->ents[s].state == SLOT_READY) {
            c->stats.hits++;
            lru_touch(c, s);
            c->held = s;
            result = c->pool + (int64_t)s * c->tile_len;
        }
        /* Still loading: the caller draws something coarser this frame. */
        gty_mutex_unlock(&c->mu);
        return result;
    }

    c->stats.misses++;
    s = reserve_slot(c);
    if (s < 0) {                       /* every slot busy; try again next frame */
        gty_mutex_unlock(&c->mu);
        return NULL;
    }
    begin_load(c, s, level, tx, ty);

    if (c->nworkers == 0) {
        /* Synchronous mode is single threaded, so reading under the lock
           costs nothing and keeps the state machine obvious. */
        if (do_read(c, s) != 0) c->stats.failed++;
        finish_load(c, s);
        c->held = s;
        result = c->pool + (int64_t)s * c->tile_len;
    } else {
        queue_push(c, s);
        gty_cond_signal(&c->work_cv);
    }
    gty_mutex_unlock(&c->mu);
    return result;
}

void gty_cache_prefetch(gty_tilecache *c, int level, int64_t tx, int64_t ty)
{
    int b, s;

    if (level < 0 || level >= c->r->nlevels) return;
    if (tx < 0 || ty < 0) return;
    if (tx >= gty_raster_tiles_x(c->r, level) ||
        ty >= gty_raster_tiles_y(c->r, level))
        return;

    gty_mutex_lock(&c->mu);
    b = find_bucket(c, level, tx, ty);
    s = c->table[b];
    /* Only speculate when it is free to do so: never evict a tile that
       something has actually asked for in order to guess at another. */
    if (s == EMPTY && c->nworkers > 0 && c->used < c->capacity &&
        c->qcount < c->capacity) {
        s = reserve_slot(c);
        if (s >= 0) {
            begin_load(c, s, level, tx, ty);
            /* Prefetched tiles enter at the cold end: a guess must not push
               out something the renderer is using. */
            lru_unlink(c, s);
            c->ents[s].prev = c->tail;
            c->ents[s].next = EMPTY;
            if (c->tail != EMPTY) c->ents[c->tail].next = s;
            c->tail = s;
            if (c->head == EMPTY) c->head = s;

            queue_push(c, s);
            gty_cond_signal(&c->work_cv);
        }
    }
    gty_mutex_unlock(&c->mu);
}

const float *gty_cache_get(gty_tilecache *c, int level, int64_t tx, int64_t ty)
{
    const float *result;

    gty_mutex_lock(&c->mu);
    for (;;) {
        int b = find_bucket(c, level, tx, ty);
        int s = c->table[b];

        if (s != EMPTY) {
            if (c->ents[s].state == SLOT_READY) {
                c->stats.hits++;
                lru_touch(c, s);
                c->held = s;
                result = c->pool + (int64_t)s * c->tile_len;
                break;
            }
            /* A worker has it; wait, then look again -- the slot could have
               been recycled for something else by the time we wake. */
            gty_cond_wait(&c->done_cv, &c->mu);
            continue;
        }

        c->stats.misses++;
        s = reserve_slot(c);
        if (s < 0) {
            gty_cond_wait(&c->done_cv, &c->mu);
            continue;
        }
        begin_load(c, s, level, tx, ty);

        if (c->nworkers == 0) {
            if (do_read(c, s) != 0) c->stats.failed++;
            finish_load(c, s);
            c->held = s;
            result = c->pool + (int64_t)s * c->tile_len;
            break;
        }
        queue_push(c, s);
        gty_cond_signal(&c->work_cv);
        gty_cond_wait(&c->done_cv, &c->mu);
    }
    gty_mutex_unlock(&c->mu);
    return result;
}

/* ------------------------------------------------------------ bookkeeping */

int gty_cache_take_arrivals(gty_tilecache *c)
{
    int n;
    gty_mutex_lock(&c->mu);
    n = c->arrivals;
    c->arrivals = 0;
    gty_mutex_unlock(&c->mu);
    return n;
}

int gty_cache_pending(gty_tilecache *c)
{
    int n;
    gty_mutex_lock(&c->mu);
    n = c->loading;
    gty_mutex_unlock(&c->mu);
    return n;
}

void gty_cache_drain(gty_tilecache *c)
{
    gty_mutex_lock(&c->mu);
    while (c->loading > 0) gty_cond_wait(&c->done_cv, &c->mu);
    gty_mutex_unlock(&c->mu);
}

void gty_cache_get_stats(gty_tilecache *c, gty_cache_stats *out)
{
    gty_mutex_lock(&c->mu);
    *out = c->stats;
    out->resident = c->used;
    out->capacity = c->capacity;
    out->loading = c->loading;
    out->bytes = (size_t)c->used * (size_t)c->tile_len * sizeof(float);
    gty_mutex_unlock(&c->mu);
}

void gty_cache_reset_stats(gty_tilecache *c)
{
    gty_mutex_lock(&c->mu);
    c->stats.hits = c->stats.misses = c->stats.evictions = 0;
    c->stats.failed = 0;
    gty_mutex_unlock(&c->mu);
}
