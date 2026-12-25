/* drill.c -- every band's value at one place, read on a thread of its own.
 *
 * One tile a band, so a file of four hundred time steps is four hundred tile
 * reads to answer one position of the mouse.  That is a second or more on a
 * compressed file and so cannot happen between frames; and the mouse will
 * have moved before it finishes, so a new question abandons the old one at
 * the next band rather than after the last.
 *
 * The bands are read in order and drawn as they land.  Coarse to fine --
 * every sixteenth band, then every eighth -- would show the shape sooner, and
 * was left out: the formats that keep a time step to a chunk keep neighboring
 * steps side by side, and in order is the order the disk is quick in.
 */
#include "data/drill.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "platform/platform.h"
#include "util/util.h"

typedef struct {
    char     path[sizeof ((gty_raster *)0)->path];
    uint64_t size, time;
    int      nbands, level;
    int64_t  x, y;
} question;

struct gty_drill {
    gty_mutex   mu;
    gty_cond    cv;
    gty_thread *thread;
    int         quit;

    question    want;
    unsigned    asked, answered;   /* questions counted; equal when idle */
    float      *v;                 /* want.nbands of them */
    int         cap, done;

    int         told;              /* `done` as gty_drill_news last said it */
    unsigned    told_q;
    uint64_t    told_ns;

    /* The worker's own, and never touched with the lock held. */
    gty_raster *r;
    question    open;
    float      *tile;
};

static int same_file(const question *a, const question *b)
{
    return a->size == b->size && a->time == b->time &&
           strcmp(a->path, b->path) == 0;
}

static int same_question(const question *a, const question *b)
{
    return same_file(a, b) && a->nbands == b->nbands && a->level == b->level &&
           a->x == b->x && a->y == b->y;
}

static void open_file(gty_drill *d, const question *q)
{
    char err[256];

    if (d->r && same_file(&d->open, q)) return;
    if (d->r) gty_raster_close(d->r);
    free(d->tile);
    d->tile = NULL;
    d->r = gty_raster_open(q->path, err, sizeof err);
    d->open = *q;
    if (d->r)
        d->tile = gty_xmalloc((size_t)d->r->tile_w * d->r->tile_h *
                              sizeof *d->tile);
}

static float read_one(gty_drill *d, const question *q, int band)
{
    gty_raster *r = d->r;
    float       v;

    /* A file may have changed shape between the question and the opening.  A
       level or a place it no longer has reads as NaN, which raster.h promises
       of every reader; a band it no longer has is the one to ask about. */
    if (!r || band >= r->nbands) return (float)NAN;
    if (r->nbands > 1 && gty_raster_select_band(r, band) != 0)
        return (float)NAN;
    if (gty_raster_read_tile(r, q->level, q->x / r->tile_w, q->y / r->tile_h,
                             d->tile) != 0)
        return (float)NAN;
    v = d->tile[(q->y % r->tile_h) * r->tile_w + q->x % r->tile_w];
    return gty_raster_is_nodata(r, v) ? (float)NAN : v;
}

/* Answers the question standing, called and returning with the lock held. */
static void answer(gty_drill *d)
{
    question q = d->want;
    unsigned n = d->asked;
    int      b;

    gty_mutex_unlock(&d->mu);
    open_file(d, &q);
    gty_mutex_lock(&d->mu);

    for (b = 0; b < q.nbands && d->asked == n && !d->quit; b++) {
        float v;

        gty_mutex_unlock(&d->mu);
        v = read_one(d, &q, b);
        gty_mutex_lock(&d->mu);
        if (d->asked == n) { d->v[b] = v; d->done = b + 1; }
    }
    if (d->asked == n) {
        d->answered = n;
        gty_cond_broadcast(&d->cv);
    }
}

static void worker(void *arg)
{
    gty_drill *d = arg;

    gty_mutex_lock(&d->mu);
    while (!d->quit) {
        if (d->answered == d->asked) gty_cond_wait(&d->cv, &d->mu);
        else                         answer(d);
    }
    gty_mutex_unlock(&d->mu);
}

gty_drill *gty_drill_create(int threaded)
{
    gty_drill *d = gty_xmalloc(sizeof *d);

    memset(d, 0, sizeof *d);
    gty_mutex_init(&d->mu);
    gty_cond_init(&d->cv);
    if (threaded) d->thread = gty_thread_start(worker, d);
    return d;
}

void gty_drill_destroy(gty_drill *d)
{
    if (!d) return;
    gty_mutex_lock(&d->mu);
    d->quit = 1;
    gty_cond_broadcast(&d->cv);
    gty_mutex_unlock(&d->mu);
    if (d->thread) gty_thread_join(d->thread);
    if (d->r) gty_raster_close(d->r);
    gty_cond_destroy(&d->cv);
    gty_mutex_destroy(&d->mu);
    free(d->tile);
    free(d->v);
    free(d);
}

void gty_drill_ask(gty_drill *d, const gty_raster *r, uint64_t size,
                   uint64_t time, int level, int64_t x, int64_t y)
{
    question q;
    int      i;

    memset(&q, 0, sizeof q);
    memcpy(q.path, r->path, sizeof q.path);
    q.size = size;
    q.time = time;
    q.nbands = r->nbands;
    q.level = level;
    q.x = x;
    q.y = y;

    gty_mutex_lock(&d->mu);
    if (!d->asked || !same_question(&q, &d->want)) {
        if (q.nbands > d->cap) {
            free(d->v);
            d->v = gty_xmalloc((size_t)q.nbands * sizeof *d->v);
            d->cap = q.nbands;
        }
        for (i = 0; i < q.nbands; i++) d->v[i] = (float)NAN;
        d->want = q;
        d->done = 0;
        d->asked++;
        if (d->thread) gty_cond_broadcast(&d->cv);
        else           answer(d);
    }
    gty_mutex_unlock(&d->mu);
}

int gty_drill_read(gty_drill *d, float *out, int max)
{
    int n;

    gty_mutex_lock(&d->mu);
    n = d->want.nbands < max ? d->want.nbands : max;
    if (n > 0) memcpy(out, d->v, (size_t)n * sizeof *out);
    gty_mutex_unlock(&d->mu);
    return n;
}

int gty_drill_news(gty_drill *d)
{
    uint64_t now = gty_time_ns();
    int      news, over;

    gty_mutex_lock(&d->mu);
    over = d->answered == d->asked;
    news = (d->told_q != d->asked || d->told != d->done) &&
           (over || (d->done && now - d->told_ns >= 100000000ull));
    if (news) {
        d->told_q = d->asked;
        d->told = d->done;
        d->told_ns = now;
    }
    gty_mutex_unlock(&d->mu);
    return news;
}

void gty_drill_wait(gty_drill *d)
{
    gty_mutex_lock(&d->mu);
    while (d->answered != d->asked) gty_cond_wait(&d->cv, &d->mu);
    gty_mutex_unlock(&d->mu);
}
