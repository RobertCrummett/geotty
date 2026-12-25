/* internal.h -- what app.c and draw.c share, and what the tests reach into.
 *
 * app.c owns the state and everything that changes it; draw.c owns everything
 * that turns that state into pixels and characters.  Neither is a layer above
 * the other and neither is public: this header exists so the two halves of one
 * module can see each other without those names escaping into the program.
 *
 * There are two lists below and they are not the same measure.
 *
 * The first is the seam: names one half calls in the other.  It was nine when
 * the file was split.  If it grows, the split is in the wrong place rather
 * than merely inconvenient.
 *
 * Counted on 27 August 2026: seventeen under "the seam" and four more under
 * "the buffer seam", which is the same kind of crossing between app.c and
 * buffer.c.  Twenty-one names cross something.  By the rule written directly
 * above, the split is in the wrong place -- nine became twenty-one -- and
 * docs/REVIEW.md works out where the next one goes: drawing that app.c asks
 * for is the narrow direction, because drawing does not mutate.
 *
 * The count is every function declaration between one banner and the next,
 * comments removed and the two externs and the struct's fields left out.
 * Said out loud because the note before this one recorded "sixteen, eight
 * each way" and "fourteen", and those do not decompose into today's numbers.
 * Whoever recounts next should say how, or the number is worth no more than
 * the one it replaced.
 *
 * The second list is not a seam at all.  Those functions are used only inside
 * the file that defines them, and are declared here so a test can call them
 * without a terminal to have them in.  They cost nothing at the seam and
 * should not be counted against it -- but each one is a promise that what the
 * test measures is what the program runs, so nothing belongs there that the
 * tests do not actually call.
 *
 * Recounted on 28 August 2026, by the rule above, after the panels were made
 * one pager with a cursor: seventeen, sixteen and four.  The seam did not
 * move.  All four names that arrived -- help_line, help_yank_text,
 * panel_home, draw_status_frame -- are in the second list, so twelve became
 * sixteen and twenty-one stayed twenty-one.  That is the distinction the two
 * lists were separated to make, and this is the first change to test it.
 *
 * Reading the two as one list is how this file came to look wider than it is.
 */
#ifndef GTY_APP_INTERNAL_H
#define GTY_APP_INTERNAL_H

#include "app/app.h"

/* ================================================== the seam
 *
 * app.c, called by draw.c
 */

/* Where the readout is pointing, in the raster coordinates of a given view.
   The view is a parameter because while swiping there are two of them, one
   per side, and the answer has to come from the side the cursor is on. */
void probe_view(const gty_app *a, const gty_view *v, double *rx, double *ry);

/* Copies the live fields back into the current dataset's slot.  Anything that
   draws more than one dataset has to do this first, or the other slot is
   drawn with a stale colormap and range. */
void save_dataset(gty_app *a);

/* Converts a view expressed in one raster's pixels into the same ground
   position in another's.  What makes two files line up. */
void relink(gty_view *v, const gty_raster *from, const gty_raster *to);

/* Which dataset is on the other side of the swipe.  The column its line sits
   at is drawing's own business and lives there. */
int  swipe_other(const gty_app *a);

/* Frames the whole dataset. */
void fit_view(gty_app *a);

/* Reads outstanding and reads to wait for, over every open dataset: a swipe,
   a stack and a blink draw from more caches than the current one. */
int  pending_all(const gty_app *a);
void drain_all(gty_app *a);

/* The selection, ordered, in raster samples. */
void region_box(const gty_app *a, double *x0, double *y0,
                double *x1, double *y1);

/* The values along the selected line, for the profile and for the numbers
   said about it.  Returns how many were written. */
int  line_samples(gty_app *a, float *out, int n);

/* The name of a survey kind: "magnetic", "radiometric".  It was in app.h,
   where it read as part of what the viewer offers the program around it, and
   nothing outside these two files has ever called it. */
const char *gty_kind_name(int kind);

/* -------------------------------------------------- draw.c, called by app.c */

/* Composes and emits one frame. */
/* app.c: measure the selection against the data the frame was drawn from.
 *
 * Called from gty_app_render, which is the whole point of it being here.  It
 * used to run only when the cursor moved, so the numbers were taken from
 * whatever resolution had landed at that instant and never taken again:
 * sample_rect draws on a coarser tile when the one it wants is not resident,
 * exactly as the renderer does, and nothing said so.  The same box over the
 * same data then reported different statistics under --workers 4 than under
 * --workers 0, while the picture stayed byte-identical -- and the comment in
 * the settle loop below already says why that can happen, for the pixels:
 * "a frame can be complete, report nothing pending, and still be built partly
 * out of substitutes."
 *
 * The seam grows by one name for it, which app/internal.h says is a finding
 * rather than a convenience.  It is the honest place: the statistics describe
 * the frame, so they are taken when the frame is. */
void region_measure(gty_app *a);

void draw_frame(gty_app *a);

/* Resizes the framebuffer and settles what the view should show at the new
   size.  Called when the terminal changes shape, and when it first says what
   shape it is.  See the comment on the definition in draw.c. */
void relayout_view(gty_app *a, int w, int h);

/* Lays the open help topic out for the current window width and counts its
   lines.  Called when a topic is opened and again when the window changes
   width, since what is wrapped depends on it. */
void render_help(gty_app *a);

/* A round number near a span: one, two or five times a power of ten.
   Shared because a contour interval and a grid spacing want the same
   courtesy -- a first value chosen from what is on screen, so that turning
   either on shows something rather than asking a question. */
double gty_nice_step(double span, int want);

/* The contour interval in force: the one that was set, or one chosen from
   the range in view.  app.c reports it; draw.c decides it. */
double contour_interval(const gty_app *a);

/* Whether the shading is drawn at all: a swipe and a ternary image compose
   their pixels from more than one dataset and leave it off. */
int shade_applies(const gty_app *a);

/* Whether the movement has stopped for long enough to redraw it sharp. */
int gty_want_refine(int coarse_frame, int dirty, uint64_t now,
                   uint64_t last_activity_ns);

/* Writes the diagnostics to the log, if there is one.  Called on the way out,
   so a log mailed in with a complaint already carries the state that explains
   it rather than needing the reporter to have thought to look. */
void log_stats(gty_app *a);

/* ================================================== not the seam
 *
 * Used only inside the file that defines them.  Declared here because the
 * thing each one decides is invisible when it is wrong -- the frame still
 * draws, and is merely soft when it should be sharp, or missing a row nobody
 * would think to look for -- so each is worth a test that does not need a
 * terminal to run.
 */

/* app.c: "7/7/6" -- the sizes a run of `total` pixels comes out as when a
   grid cuts it into `parts`, largest first.  What makes this worth a test of
   its own is that the answer is checked against photographs of a real
   terminal rather than against geotty: see
   test_split_matches_a_photographed_terminal. */
/* app.c: the longest status message produced so far, and its length.
   Here so that a test can require every message the suite triggers to fit
   the window it will be read in -- with its arguments expanded, which is
   the half tools\\msgcheck.py cannot see. */
extern char gty_status_longest[];
extern int  gty_status_longest_len;

void split_sizes(char *out, size_t n, int total, int parts);

/* app.c: the smallest N, in the status line's N:1, at which every sample is
   drawn the same height -- 0 if there is none within reach.  Depends on the
   shape of a subpixel and not only on the subdivision, which is the part
   that was got wrong before a photograph caught it. */
int even_zoom(int cell_w, int cell_h, int parts_x, int parts_y);

/* app.c: the backend the automatic choice lands on, given what the terminal
   said and what the environment claims.  The inputs are a device-attributes
   reply, an XTVERSION reply and two environment variables, and every
   combination of those is a machine somebody is sitting at. */
const char *auto_backend(const gty_app *a);

/* draw.c: whether this frame should be drawn at half detail.  Every clause
   of it is a rule that was got wrong once. */
int gty_want_coarse(double fine_ms, int scales_to_cells, int panel,
                   int want_fine, uint64_t now, uint64_t last_frame_ns);

/* draw.c: whether the last row belongs to the status line this frame.
 *
 * The manual writes that row itself -- how far through it you are, and how to
 * leave -- so while it is up the status line stays off it.  Two things take
 * it back, because neither is any use anywhere else: the command being typed,
 * since `:` no longer closes the manual, and a message a command left behind.
 * A refusal the reader cannot see is worse than a footer they cannot see:
 * typing :cmap nosuch and getting silence reads as the command line being
 * broken.
 *
 * Composing the text is what status_text does, and asking that alone passes
 * whether or not the row was ever given up, which is exactly what the first
 * version of this test did. */
int gty_status_wanted(int panel, int cmd_mode, int have_status);

/* draw.c: that same line written out, escapes and all, into a buffer the
   caller owns rather than the terminal's.
 *
 * Here for the caret, and only for the caret.  status_text composes the
 * text, and a test that asks it alone passes whether or not the cursor was
 * ever put where the typing is -- the same trap gty_status_wanted above was
 * declared for, sprung a second time on the same row.  Two mutations proved
 * it: dropping the gty_term_move so the caret stays wherever the frame
 * happened to end, and measuring the column with strlen so an accented path
 * puts it one place right of the character it belongs after.  Both left
 * three hundred thousand checks green.
 *
 * What the buffer must be asked is where the cursor was *put*, not merely
 * that it was shown, because showing it is the half that already worked. */
void draw_status(gty_app *a, gty_buf *out);
/* The panel's cursor, which app.c owns and draw.c reads.  help_line
   and help_yank_text are here for the tests as well: what a yank
   takes is worth asserting without a terminal to look at. */
const char *help_line(const gty_app *a, int i, int *len);
void help_yank_text(const gty_app *a, gty_buf *out);
void panel_home(gty_app *a);
void draw_status_frame(gty_app *a);

/* draw.c: whether the panel now open describes something that is still
   moving, and so has to be rebuilt for every frame rather than wrapped once
   when it was opened.  The manual is fixed text; the diagnostics and the
   message list are not.  A stale diagnostic is worse than no diagnostic --
   see the comment in draw_help. */
int help_is_live(const gty_app *a);

/* draw.c: what the readout is pointing at.  The status line dresses this up
   in a sentence; a script asking for one number wants it undressed. */
typedef struct {
    const gty_dataset *ds;     /* which dataset answered -- the swipe has two */
    double rx, ry;            /* the center of the sample that answered,
                                 in its raster coordinates -- not where the
                                 cursor was inside that sample: see
                                 probe_readout for why the difference is
                                 large enough to matter */
    int    level;             /* the pyramid level it was read from */
    int    have_value;
    double value;
    char   valtxt[80];        /* the value, or "--", "nodata" or "..." */
    char   unit[32];          /* what the value is in, or "" */
    char   coord[96];         /* the position, in whichever units are showing */
    /* The second reading, when a difference is being shown. */
    int    differencing, have_b;
    double bvalue;
    char   btxt[24];
    /* Which line the reading was on, for a vector dataset that has lines, or
       -1.  A survey is navigated by line number as much as by position: "the
       anomaly on line 10230" is how it gets written down. */
    int32_t line;
    /* What the file's text columns say of the feature there, or NULL.  The
       dataset's own copy: good until it is closed. */
    const char *said;
} gty_readout;

/* How near the cursor a reading has to be to be the one reported, in screen
   pixels.  Three: far enough that a single-pixel mark can be pointed at with
   a mouse, near enough that the answer is the line under the cursor rather
   than the next one over. */
#define GTY_VEC_REACH 3.0

void probe_readout(gty_app *a, int wait, gty_readout *r);

/* draw.c: the words the status line is made of, without the positioning.
   `cols` is the window the line has to fit in, and 0 means it does not have
   to fit in one: fields are dropped whole rather than clipped, so a narrow
   terminal never shows half of a coordinate. */
void status_text(gty_app *a, char *out, int outsz, int wait, int cols);

/* draw.c: the same for the metadata panel.  `cols` folds it to a window; 0
   leaves the lines as composed.  Same rule, and for the same reason: what has
   to fit is folded, never cut through a number. */
void info_text(gty_app *a, gty_buf *out, int cols);

/* draw.c: vim's :ls, into a buffer the caller owns.  Shared by the panel and
   by --print buffers, so the two cannot say different things. */
void buffers_text(gty_app *a, gty_buf *out);

/* draw.c: the layer list, likewise.  Which layers are hidden is the part a
   program had no way to ask for -- the status line names the active dataset
   and no other. */
void layers_text(gty_app *a, gty_buf *out);

/* app.c: what the loop asks between frames.  Here because the loop itself
   needs a terminal: whether any dataset's tiles have landed, and whether it
   is the other dataset's turn to blink. */
int  arrivals_all(gty_app *a, int64_t *evictions);
void blink_turn(gty_app *a, uint64_t now);

/* draw.c: what a length on the ground is measured in, and the swap that puts
   the other dataset on for one frame. */
int  ground_unit(const gty_raster *r);
int  blink_show(gty_app *a, gty_view *held);
void blink_hide(gty_app *a, int from, const gty_view *held);

/* ================================================== tuning constants */

/* Above this, a frame is slow enough that half the detail is the better
   trade; below it nothing is given up.  Well clear of one sixtieth of a
   second, so a frame that merely grazes the budget is left alone rather than
   flipped between two resolutions. */
#define GTY_COARSE_MS 24.0

/* Coarse only while the view is actually moving, and moving means another
   frame was drawn a moment ago.
 *
 * Without this a single tap of a pan key drew a soft frame and then a sharp
 * one, so a movement that was over before it started cost both -- and the
 * user saw a flash of softness for nothing.  A key held down repeats every
 * thirty milliseconds or so, well inside this, and a key tapped after a
 * pause is not a movement at all. */
#define GTY_BURST_NS 250000000ull

/* And how long the movement has to have stopped before the sharp frame is
   drawn.  Longer than the gap between repeats, and longer than the gap
   between keystrokes somebody is typing quickly, or the sharp frame lands in
   the middle of the movement and is thrown away by the next one -- which
   costs a full frame to display nothing, and is exactly what the first
   version of this did on every keystroke. */
#define GTY_SETTLE_NS 200000000ull

/* How many input-free frames may evict something before the viewer stops
   chasing a picture that is not improving.  Small, because every one of them
   is a whole frame spent redrawing the same thing out of different pieces;
   not one, because a single eviction at the edge of a viewport that does fit
   is ordinary and would end refinement early. */
#define GTY_CHURN_MAX 8

/* ================================================== the buffer seam
 *
 * A third list, and a third measure: names app.c shares with buffer.c,
 * which parks and unparks whole workspaces and has to build a fresh one
 * the way startup does.  Not part of the app/draw seam above -- buffer.c
 * is on app.c's side of that line -- and counted separately for the same
 * reason the test-only list is. */

/* Loads the current dataset's slot into the live working fields. */
void load_dataset(gty_app *a);

/* Opens every dataset the config names, in order, into a fresh workspace.
   Startup's own first step, reused by a buffer opening. */
int  open_datasets(gty_app *a, const gty_app_config *cfg, char *err, int errsz);

/* Gives slot i the settings a freshly opened dataset should have, and
   remembers the file's size and time for the reload watcher. */
void init_slot(gty_app *a, int i);
void stamp_slot(gty_app *a, int i);

/* The live buffer rebuilt from its session file, in place.  Returns 0, or -1
   with a reason and everything as it was.  `lost` is set when there was work
   here the file did not have. */
int  gty_buffer_replay(gty_app *a, int *lost, char *err, int errsz);

/* Remembers the session file as it is now.  Called once it has been read. */
void gty_session_stamp(gty_app *a);

#endif /* GTY_APP_INTERNAL_H */
