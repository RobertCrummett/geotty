/* buffer.c -- whole workspaces, parked and swapped, vim's buffers.
 *
 * A session file is a buffer written down; a buffer is a session alive.
 * Everything here moves the workspace half of gty_app -- datasets, view,
 * overlays, marks, undo, session name -- between the live fields and a
 * parked gty_buffer, which is the same working-set pattern the datasets
 * already use one level down: the live fields are the truth for the
 * current one, the slots hold the rest.
 *
 * Parked buffers keep their rasters open -- reopening a database that took
 * seconds to grid would make switching cost what it costs to start -- but
 * their tile caches are destroyed on the way out and remade on the way
 * back, workers joined first, band-change style.  One cache budget is live
 * at a time, whatever nbufs says, so the bounded-memory promise survives;
 * the price is a coarse first frame after a switch, sharpening exactly as
 * a fresh open does.
 *
 * Failure discipline: a switch tears the live state down, so anything that
 * can refuse -- opening the new buffer's files, replaying its session --
 * happens against a fully parked old buffer, and failure unparks it again.
 * The one unrecoverable moment would be the old buffer's own files
 * vanishing between park and rollback, and then nothing was recoverable
 * anyway. */
#include "app/app.h"
#include "app/internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "data/gpkg.h"
#include "platform/platform.h"
#include "render/colormap.h"
#include "render/render.h"
#include "util/util.h"

/* The workspace half of gty_app, moved field by field.  Adding a field to
   the workspace means adding it here twice and to gty_buffer once; the
   buffer-isolation test catches a field left behind, because it leaks
   between two buffers whose serializations must differ. */
static void park(gty_app *a)
{
    gty_buffer *b = &a->bufs[a->curbuf];
    int i;

    save_dataset(a);
    /* Frozen while parked, so the answer :q wants is taken now, while the
       serializer can still see the live state. */
    b->dirty = gty_session_dirty(a);
    memcpy(b->ds, a->ds, sizeof b->ds);
    b->nds = a->nds;
    b->cur = a->cur;
    b->altds = a->altds;
    b->view = a->view;
    b->colorbar = a->colorbar;
    b->border = a->border;
    b->hist = a->hist;
    b->swipe = a->swipe;
    b->swipe_at = a->swipe_at;
    b->blink = a->blink;
    b->curve = a->curve;
    b->wiggle = a->wiggle;
    b->diff = a->diff;
    b->ternary = a->ternary;
    b->stack = a->stack;
    b->contour = a->contour;
    b->contour_index = a->contour_index;
    b->contour_base = a->contour_base;
    b->contour_interval = a->contour_interval;
    b->grid = a->grid;
    b->grid_label = a->grid_label;
    b->grid_dx = a->grid_dx;
    b->grid_dy = a->grid_dy;
    b->grid_ox = a->grid_ox;
    b->grid_oy = a->grid_oy;
    b->frame = a->frame;
    b->shade = a->shade;
    b->shade_az = a->shade_az;
    b->shade_alt = a->shade_alt;
    b->shade_z = a->shade_z;
    b->clip_lo = a->clip_lo;
    b->clip_hi = a->clip_hi;
    memcpy(b->marks, a->marks, sizeof b->marks);
    b->undo = a->undo;
    b->redo = a->redo;
    b->n_undo = a->n_undo;
    b->n_redo = a->n_redo;
    memcpy(b->session_path, a->session_path, sizeof b->session_path);
    gty_buf_free(&b->session_base);
    b->session_base = a->session_base;
    memset(&a->session_base, 0, sizeof a->session_base);
    b->follow = a->follow;
    b->equal_pending = a->equal_pending;
    memcpy(b->crs, a->crs, sizeof b->crs);

    /* Caches last: destroying joins the workers, after which nothing else
       is touching these rasters, and the slots keep only what a switch
       back can rebuild. */
    for (i = 0; i < b->nds; i++) {
        gty_cache_destroy(b->ds[i].cache);
        b->ds[i].cache = NULL;
    }
    a->cache = NULL;
}

/* The live workspace, back to what a fresh gty_app_open gives it, with the
   same defaults set in the same meanings.  Machinery -- terminal, image,
   scratch, config knobs, the message ring, the command history -- is
   deliberately untouched: those belong to the program, not to a buffer. */
static void reset_workspace(gty_app *a)
{
    memset(a->ds, 0, sizeof a->ds);
    a->nds = 0;
    a->cur = 0;
    a->raster = NULL;
    a->cache = NULL;
    memset(&a->view, 0, sizeof a->view);
    a->colorbar = 1;
    a->hist = 0;
    a->swipe = 0;
    a->swipe_at = 0.0;
    a->blink = 0;
    a->curve = 0;
    a->wiggle = 0.0;
    a->diff = 0;
    a->ternary = 0;
    a->stack = 0;
    a->border = 1;
    a->contour = 0;
    a->contour_index = 0;
    a->contour_base = 0.0;
    a->contour_interval = 0.0;
    a->grid = 0;
    a->grid_label = 1;
    a->grid_dx = a->grid_dy = a->grid_ox = a->grid_oy = 0.0;
    gty_frame_none(&a->frame);
    a->shade = 0;
    a->shade_az = 315.0;
    a->shade_alt = 45.0;
    a->shade_z = 0.0;
    a->clip_lo = 2.0;
    a->clip_hi = 98.0;
    memset(a->marks, 0, sizeof a->marks);
    a->undo = NULL;
    a->redo = NULL;
    a->n_undo = a->n_redo = 0;
    a->session_path[0] = 0;
    gty_buf_free(&a->session_base);
    memset(&a->follow, 0, sizeof a->follow);
    a->equal_pending = 0;
    a->crs[0] = 0;
    /* A new buffer starts as geotty starts.  Without this the live colormap
       alias carried the previous buffer's choice into init_slot, which
       takes "the colormap in force" on purpose for datasets joining an
       arrangement -- a new arrangement has no force yet. */
    a->cmap = gty_colormap_by_name("viridis");
    a->invert = 0;
    a->dist = GTY_DIST_LINEAR;
    gty_render_tf_identity(a->tf);
}

/* What a switch must not carry across: half-typed input, a selection whose
   anchors are in another buffer's samples, memoized measurements. */
static void reset_transients(gty_app *a)
{
    a->mode = GTY_MODE_MOVE;
    a->pending_op = 0;
    a->count = 0;
    /* Skip, not clear: arriving in a workspace is not a change to it.
       A switch runs inside a key event, and the wrapper's note would
       otherwise push the buffer left behind onto the stack of the one
       arrived in -- `u` would then dress these datasets in that one's
       colors. */
    a->undo_skip = 1;
    a->drag_saved = 0;
    a->probe_from_mouse = 0;
    a->blink_side = 0;
    a->shade_z_used = 0.0;
}

static void unpark(gty_app *a, int to)
{
    gty_buffer *b = &a->bufs[to];
    int i;

    memcpy(a->ds, b->ds, sizeof a->ds);
    a->nds = b->nds;
    a->cur = b->cur;
    a->altds = b->altds;
    a->view = b->view;
    a->colorbar = b->colorbar;
    a->border = b->border;
    a->hist = b->hist;
    a->swipe = b->swipe;
    a->swipe_at = b->swipe_at;
    a->blink = b->blink;
    a->curve = b->curve;
    a->wiggle = b->wiggle;
    a->diff = b->diff;
    a->ternary = b->ternary;
    a->stack = b->stack;
    a->contour = b->contour;
    a->contour_index = b->contour_index;
    a->contour_base = b->contour_base;
    a->contour_interval = b->contour_interval;
    a->grid = b->grid;
    a->grid_label = b->grid_label;
    a->grid_dx = b->grid_dx;
    a->grid_dy = b->grid_dy;
    a->grid_ox = b->grid_ox;
    a->grid_oy = b->grid_oy;
    a->frame = b->frame;
    a->shade = b->shade;
    a->shade_az = b->shade_az;
    a->shade_alt = b->shade_alt;
    a->shade_z = b->shade_z;
    a->clip_lo = b->clip_lo;
    a->clip_hi = b->clip_hi;
    memcpy(a->marks, b->marks, sizeof a->marks);
    a->undo = b->undo;
    a->redo = b->redo;
    a->n_undo = b->n_undo;
    a->n_redo = b->n_redo;
    memcpy(a->session_path, b->session_path, sizeof a->session_path);
    gty_buf_free(&a->session_base);
    a->session_base = b->session_base;
    memset(&b->session_base, 0, sizeof b->session_base);
    a->follow = b->follow;
    a->equal_pending = b->equal_pending;
    memcpy(a->crs, b->crs, sizeof a->crs);

    for (i = 0; i < a->nds; i++)
        a->ds[i].cache = gty_cache_create(a->ds[i].raster, a->cache_bytes,
                                         a->workers);
    load_dataset(a);
    reset_transients(a);
    a->curbuf = to;
    /* Parked before startup finished taking baselines -- a --cmd opened a
       second buffer over this one -- so its arrival state is fixed now, at
       first unpark, and :q measures change against it from here on. */
    if (a->session_base.len == 0) gty_session_baseline(a);
    a->dirty = 1;
}

int gty_buffer_switch(gty_app *a, int to)
{
    if (to < 0 || to >= a->nbufs || !a->bufs[to].used) return -1;
    if (to == a->curbuf) return 0;
    park(a);
    a->altbuf = a->curbuf;
    unpark(a, to);
    return 0;
}

/* The projection a dataset is in, however its file said so.
 *
 * Two ways, because files say it two ways.  A reader that parsed real
 * parameters -- GeoTIFF keys, a .prj's WKT, the binary doubles in a Geosoft
 * .gi -- leaves them in the raster; a file that only names a system leaves
 * a string, and a string that names an EPSG code can still be resolved.
 * Neither is enough alone: the first misses .gty, which names its system
 * and parses nothing, and the second misses the shapefile this was written
 * for, whose ESRI name gty_proj_from_crs cannot make a projection of. */
static int crs_proj(const gty_raster *r, gty_proj *out)
{
    if (r->has_proj) { *out = r->proj; return 1; }
    return gty_proj_from_crs(out, r->crs) == 0 && out->kind != GTY_PROJ_NONE;
}

int gty_buffer_admit_crs(gty_app *a, const gty_raster *r)
{
    const char *crs = r ? r->crs : NULL;
    gty_proj     mine, theirs;
    int         i;

    if (!crs || !crs[0]) return 0;        /* nothing to disagree with */
    if (!a->crs[0]) {
        snprintf(a->crs, sizeof a->crs, "%s", crs);
        return 0;
    }
    if (strcmp(a->crs, crs) == 0) return 0;

    /* The same ground spelled two ways is one system.
     *
       data/vector/area1_flight_path.prj says WGS_1984_UTM_Zone_11N -- ESRI
       WKT, underscores for spaces -- and the Geosoft grid of the same
       survey says "WGS 84 / UTM zone 11N".  Both parse to UTM 11N on WGS
       84, and comparing the labels refused to put a survey's flight lines
       over its own magnetics.  The .prj even carries AUTHORITY["EPSG",
       32611]; the string was simply never asked what it meant.

       Compared by what they compute, so this cannot admit two systems that
       merely look alike: a Lo belt and a UTM zone with the same central
       meridian differ in axis direction and are still refused.

       Two systems neither of which is recognized fall back to the strings,
       which is the only evidence left -- and are refused unless they match
       exactly, because "not recognized" is not a reason to assume they
       agree. */
    /* What the readers parsed, not the label they parsed it from.  A plain
       name like "WGS 84 / UTM zone 11N" is not a description and
       gty_proj_from_crs cannot make a projection of it -- the parameters are
       in the file, in GeoTIFF keys or a .prj's WKT or the binary doubles of
       a Geosoft .gi, and each reader has already turned them into an
       gty_proj.  Asking the string again asks the one thing that does not
       know, which is how the first attempt at this fix refused the same two
       files it was written for.

       Against the dataset that set the label rather than against ds[0]: a
       file with no system at all is admitted without setting one, so the
       first dataset open is not always the one this buffer is named for. */
    if (!crs_proj(r, &theirs)) return -1;
    for (i = 0; i < a->nds; i++) {
        const gty_raster *o = a->ds[i].raster;

        if (o && strcmp(o->crs, a->crs) == 0 && crs_proj(o, &mine))
            return gty_proj_same(&mine, &theirs) ? 0 : -1;
    }
    return -1;
}

/* Tears down a half-built live workspace: the failure path of an open,
   where some datasets may exist and no baseline does. */
static void discard_live(gty_app *a)
{
    int i;

    for (i = 0; i < a->nds; i++) {
        gty_cache_destroy(a->ds[i].cache);
        gty_raster_close(a->ds[i].raster);
    }
    free(a->undo);
    free(a->redo);
    reset_workspace(a);
}

/* Reads `path` into `cfg`: a session's datasets and commands, or the one
   dataset it names.  Returns 1 for a session, 0 for a dataset, -1 with a
   reason.  `cfg` points into `text`, which must outlive it. */
static int read_named(const char *path, gty_app_config *cfg,
                      char *text, int textsz, char *err, int errsz)
{
    gty_file *f;
    char     probe[24] = {0};
    int      is_session;
    int64_t  size = 0;

    memset(cfg, 0, sizeof *cfg);
    f = gty_file_open_read(path);
    if (!f) {
        char why[160];
        /* A layer inside a file is not itself a file, and is a dataset. */
        if (gty_gpkg_split(path)) {
            cfg->paths[cfg->npaths++] = path;
            return 0;
        }
        gty_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", path, why);
        return -1;
    }
    (void)gty_file_pread(f, probe, sizeof probe, 0);
    is_session = gty_session_looks_like(probe, sizeof probe);
    if (is_session) {
        size = gty_file_size(f);
        if (size <= 0 || size >= (int64_t)textsz ||
            gty_file_pread(f, text, (size_t)size, 0) != 0) {
            gty_file_close(f);
            snprintf(err, (size_t)errsz, "cannot read the session %s", path);
            return -1;
        }
        text[size] = 0;
    }
    gty_file_close(f);

    if (!is_session) {
        cfg->paths[cfg->npaths++] = path;
        return 0;
    }
    cfg->session_path = path;
    return gty_session_parse(text, cfg, err, errsz) != 0 ? -1 : 1;
}

/* Builds a workspace from `cfg` where the live one was, which the caller has
   parked in slot `from`.  On failure that one is live again. */
static int build(gty_app *a, const gty_app_config *cfg, int from,
                 char *err, int errsz)
{
    /* The window the old buffer was looking through.  reset_workspace
       memsets the view, and nothing else here puts one back -- see below. */
    const gty_view *old = &a->bufs[from].view;
    int            i;

    reset_workspace(a);
    a->undo = gty_xcalloc(GTY_NUNDO, sizeof *a->undo);
    a->redo = gty_xcalloc(GTY_NUNDO, sizeof *a->redo);

    /* open_datasets admits each dataset's CRS into the fresh buffer, so a
       session whose files disagree with each other fails here with the
       same words the command line uses. */
    if (open_datasets(a, cfg, err, errsz) != 0) goto fail;
    for (i = 0; i < a->nds; i++) {
        init_slot(a, i);
        stamp_slot(a, i);
    }

    /* A window to look through, and a view fitted to it.
     *
       reset_workspace memsets the view and gty_app_open is the only other
       place that ever built one, so a buffer opened here had scale 0 and a
       center of 0,0 until something drew a frame.  Interactively something
       does, one frame later, and the buffer looks right -- which is why
       this survived: draw_frame sizes the framebuffer from the terminal
       and gty_view_resize follows it.

       The one-shot paths never get that frame.  `geotty A --cmd "edit B"
       --render fig.png --size 900x650` wrote a one-pixel PNG, because the
       framebuffer is sized from the view and the view was nothing; and
       `--cmd "edit B|auto 2 98"` answered "auto: nothing visible", because
       the window it measures had no area.  Both exited 0.

       The size comes from the buffer being left rather than from the
       terminal, so it is right in a --render, where there is no terminal to
       ask, and unchanged in a session, where every buffer shares one
       window.  The aspect goes with it: fit depends on the shape of a
       screen pixel, and a text backend's is nothing like square. */
    if (old->w > 0 && old->h > 0) {
        gty_view_init(&a->view, old->w, old->h);
        if (old->par > 0.0) gty_view_set_par(&a->view, old->par);
        fit_view(a);
    }

    /* Before the lines and not after: one of them may put a selection up,
       and clearing afterward took away what the file had just asked for --
       and left :q offering to save the difference. */
    reset_transients(a);
    a->buf_busy = 1;
    for (i = 0; i < cfg->nsession_cmds; i++)
        if (gty_app_command(a, cfg->session_cmds[i]) != 0) {
            snprintf(err, (size_t)errsz, "session line \"%.60s\": %s",
                     cfg->session_cmds[i],
                     a->status[0] ? a->status : "not understood");
            a->buf_busy = 0;
            goto fail;
        }
    a->buf_busy = 0;
    if (cfg->session_path)
        snprintf(a->session_path, sizeof a->session_path, "%s",
                 cfg->session_path);
    gty_session_baseline(a);
    gty_session_stamp(a);
    a->undo_skip = 1;                 /* arriving is not a change to undo */
    a->dirty = 1;
    return 0;

fail:
    discard_live(a);
    unpark(a, from);
    return -1;
}

int gty_buffer_open(gty_app *a, const char *path, char *err, int errsz)
{
    static char   text[64 * 1024];
    gty_app_config cfg;
    int           is_session, slot, i, from = a->curbuf;

    is_session = read_named(path, &cfg, text, (int)sizeof text, err, errsz);
    if (is_session < 0) return -1;
    if (is_session) {
        /* Already open in some buffer?  Then this is a switch, the way
           vim's :e of a visible file is, and nothing is loaded twice. */
        for (i = 0; i < a->nbufs; i++) {
            const char *have = i == a->curbuf ? a->session_path
                                              : a->bufs[i].session_path;
            if (a->bufs[i].used && strcmp(have, path) == 0)
                return gty_buffer_switch(a, i);
        }
    }

    /* A free slot, not a high-water mark.
     *
       nbufs is the highest slot ever used plus one, and :bd only trims it
       when the buffer closed was the last one -- so closing the third of
       eight left seven open, a hole at slot 3, and nbufs still 8.  Asking
       nbufs refused the next :e with "8 buffers are open, which is the
       limit" when seven were, and the slot the message told you to make by
       closing one was already there.  Counting what is used answers both
       halves: whether there is room, and how many are really open.

       Asked here rather than on the way in, so the two answers that cost
       no slot come first: a path that does not open says so, and a session
       already in a buffer switches to it.  Neither needs room. */
    for (slot = 0; slot < GTY_MAX_BUFFERS && a->bufs[slot].used; slot++) {}
    if (slot >= GTY_MAX_BUFFERS) {
        int open = 0;
        for (i = 0; i < GTY_MAX_BUFFERS; i++) if (a->bufs[i].used) open++;
        snprintf(err, (size_t)errsz, "%d buffers are open, which is the "
                 "limit  (:ls lists, :bd closes one)", open);
        return -1;
    }

    park(a);
    if (build(a, &cfg, from, err, errsz) != 0) return -1;

    a->bufs[slot].used = 1;
    if (slot >= a->nbufs) a->nbufs = slot + 1;
    a->altbuf = from;
    a->curbuf = slot;
    return 0;
}

/* Whether anything here but the position differs from the session file.  The
   position is put where the file has it for the length of the question. */
static int more_than_moved(gty_app *a)
{
    gty_view keep = a->view;
    int     yes;

    if (a->follow.fit) {
        fit_view(a);
    } else {
        a->view.cx = a->follow.view.cx;
        a->view.cy = a->follow.view.cy;
        a->view.scale = a->follow.view.scale;
    }
    yes = gty_session_dirty(a);
    a->view = keep;
    return yes;
}

static int same_place(const gty_view *a, const gty_view *b)
{
    /* The rounding of a trip through the text, which is far below a sample,
       and not a tolerance anybody could mean something by. */
    return fabs(a->cx - b->cx) < 1e-6 && fabs(a->cy - b->cy) < 1e-6 &&
           fabs(a->scale - b->scale) <= 1e-9 * fabs(b->scale);
}

/* Everything is opened again rather than compared with what is open.  A
 * session is a list of commands and not a description, so what changed
 * between two of them is only knowable by running both; replaying is the one
 * reading of the file that cannot disagree with `geotty FILE`.  The cost is the
 * readers', and is what opening the session cost.
 *
 * The old workspace is parked in its own slot meanwhile, so a line that will
 * not run puts back exactly what was on screen. */
int gty_buffer_replay(gty_app *a, int *lost, char *err, int errsz)
{
    static char   text[64 * 1024];
    char          path[1024];
    gty_app_config cfg;
    gty_buffer    *b = &a->bufs[a->curbuf];
    gty_view       mine, asked;
    int           i, rc, was_fit, asked_fit, is_fit;

    memcpy(path, a->session_path, sizeof path);
    rc = read_named(path, &cfg, text, (int)sizeof text, err, errsz);
    if (rc == 0)
        snprintf(err, (size_t)errsz, "%s is no longer a session", path);
    if (rc != 1) return -1;

    *lost     = more_than_moved(a);
    mine      = a->view;
    was_fit   = gty_view_is_fit(&mine, a->raster->width, a->raster->height);
    asked     = a->follow.view;
    asked_fit = a->follow.fit;

    park(a);
    if (build(a, &cfg, a->curbuf, err, errsz) != 0) return -1;

    /* Somewhere the file did not ask to leave.  Compared on the ground, by
       carrying both old views into the new first raster, so that a layer put
       in front of the others does not count as having moved. */
    relink(&mine, b->ds[b->cur].raster, a->raster);
    relink(&asked, b->ds[b->cur].raster, a->raster);
    is_fit = a->follow.fit;
    if (!was_fit && (asked_fit ? is_fit : same_place(&asked, &a->view)) &&
        mine.cx >= 0.0 && mine.cx <= (double)a->raster->width &&
        mine.cy >= 0.0 && mine.cy <= (double)a->raster->height) {
        a->view.cx = mine.cx;
        a->view.cy = mine.cy;
        a->view.scale = mine.scale;
        gty_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
        gty_view_clamp(&a->view, a->raster->width, a->raster->height);
    }

    for (i = 0; i < b->nds; i++) gty_raster_close(b->ds[i].raster);
    free(b->undo);
    free(b->redo);
    gty_buf_free(&b->session_base);
    b->nds = 0;
    b->undo = b->redo = NULL;
    a->dirty = 1;
    return 0;
}

int gty_buffer_close(gty_app *a)
{
    int i, to = -1;

    /* The last buffer is the program: :q leaves, this does not. */
    for (i = 0; i < a->nbufs; i++)
        if (a->bufs[i].used && i != a->curbuf) { to = i; break; }
    if (to < 0) return -1;
    if (a->altbuf != a->curbuf && a->bufs[a->altbuf].used) to = a->altbuf;

    /* The live workspace dies with its buffer; nothing to park. */
    for (i = 0; i < a->nds; i++) {
        gty_cache_destroy(a->ds[i].cache);
        gty_raster_close(a->ds[i].raster);
    }
    free(a->undo);
    free(a->redo);
    a->bufs[a->curbuf].used = 0;
    reset_workspace(a);

    unpark(a, to);
    a->altbuf = a->curbuf;
    while (a->nbufs > 1 && !a->bufs[a->nbufs - 1].used) a->nbufs--;
    return 0;
}

int gty_buffer_dirty_any(gty_app *a)
{
    int i;

    if (gty_session_dirty(a)) return a->curbuf;
    for (i = 0; i < a->nbufs; i++)
        if (a->bufs[i].used && i != a->curbuf && a->bufs[i].dirty)
            return i;
    return -1;
}

void gty_buffer_free_parked(gty_app *a)
{
    int i, k;

    if (!a->bufs) return;
    for (i = 0; i < a->nbufs; i++) {
        gty_buffer *b = &a->bufs[i];

        if (!b->used || i == a->curbuf) continue;
        for (k = 0; k < b->nds; k++) {
            gty_cache_destroy(b->ds[k].cache);   /* NULL when parked */
            gty_raster_close(b->ds[k].raster);
        }
        free(b->undo);
        free(b->redo);
        gty_buf_free(&b->session_base);
        b->used = 0;
    }
}
