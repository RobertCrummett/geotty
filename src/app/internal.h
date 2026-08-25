/* internal.h -- what app.c and draw.c share.
 *
 * app.c owns the state and everything that changes it; draw.c owns everything
 * that turns that state into pixels and characters.  Neither is a layer above
 * the other and neither is public: this header exists so the two halves of one
 * module can see each other without those names escaping into the program.
 *
 * The list is deliberately short.  It was nine names when the file was split,
 * and it is the measure of whether the seam is in the right place -- if it
 * starts growing, the split is wrong rather than merely inconvenient.
 */
#ifndef SC_APP_INTERNAL_H
#define SC_APP_INTERNAL_H

#include "app/app.h"

/* ------------------------------------------------- app.c, used by draw.c */

/* Where the readout is pointing, in the raster coordinates of a given view.
   The view is a parameter because while swiping there are two of them, one
   per side, and the answer has to come from the side the cursor is on. */
void probe_view(const sc_app *a, const sc_view *v, double *rx, double *ry);

/* Copies the live fields back into the current dataset's slot.  Anything that
   draws more than one dataset has to do this first, or the other slot is
   drawn with a stale colormap and range. */
void save_dataset(sc_app *a);

/* Converts a view expressed in one raster's pixels into the same ground
   position in another's.  What makes two files line up. */
void relink(sc_view *v, const sc_raster *from, const sc_raster *to);

/* Grows the per-channel value buffers to `n` floats each.  Shared by the
   difference and the ternary composite; see app.c. */
void ensure_channels(sc_app *a, size_t n);

/* Grows the value and shade buffers the hillshade draws from.  Separate from
   the three above because the shading is not exclusive with the difference,
   which is already using one of them for its result. */
void ensure_shade(sc_app *a, size_t n);

/* Which dataset is on the other side of the swipe, and the column the line
   sits at. */
int  swipe_other(const sc_app *a);
int  swipe_column(const sc_app *a);

/* Frames the whole dataset. */
void fit_view(sc_app *a);

/* Above this, a frame is slow enough that half the detail is the better
   trade; below it nothing is given up.  Well clear of one sixtieth of a
   second, so a frame that merely grazes the budget is left alone rather than
   flipped between two resolutions. */
#define SC_COARSE_MS 24.0

/* Coarse only while the view is actually moving, and moving means another
   frame was drawn a moment ago.
 *
 * Without this a single tap of a pan key drew a soft frame and then a sharp
 * one, so a movement that was over before it started cost both -- and the
 * user saw a flash of softness for nothing.  A key held down repeats every
 * thirty milliseconds or so, well inside this, and a key tapped after a
 * pause is not a movement at all. */
#define SC_BURST_NS 250000000ull

/* And how long the movement has to have stopped before the sharp frame is
   drawn.  Longer than the gap between repeats, and longer than the gap
   between keystrokes somebody is typing quickly, or the sharp frame lands in
   the middle of the movement and is thrown away by the next one -- which
   costs a full frame to display nothing, and is exactly what the first
   version of this did on every keystroke. */
#define SC_SETTLE_NS 200000000ull

/* How many input-free frames may evict something before the viewer stops
   chasing a picture that is not improving.  Small, because every one of them
   is a whole frame spent redrawing the same thing out of different pieces;
   not one, because a single eviction at the edge of a viewport that does fit
   is ordinary and would end refinement early. */
#define SC_CHURN_MAX 8

/* Whether this frame should be drawn at half detail.
 *
 * Pulled out of draw_frame so it can be asked without a terminal.  Every
 * clause of it is a rule that was got wrong once, and a rule that is wrong
 * here is invisible: the picture still appears, it is merely soft when it
 * should be sharp, or sharp and slow when it should be soft.  Nothing about
 * that shows up as a failure, which is why it is worth a test of its own. */
int sc_want_coarse(double fine_ms, int scales_to_cells, int panel,
                   int want_fine, uint64_t now, uint64_t last_frame_ns);

/* Whether the movement has stopped for long enough to redraw it sharp. */
int sc_want_refine(int coarse_frame, int dirty, uint64_t now,
                   uint64_t last_activity_ns);

/* Resizes the framebuffer and settles what the view should show at the new
   size.  Called when the terminal changes shape, and when it first says what
   shape it is.  See the comment on the definition in draw.c. */
/* A round number near a span: one, two or five times a power of ten.
   Shared because a contour interval and a grid spacing want the same
   courtesy -- a first value chosen from what is on screen, so that turning
   either on shows something rather than asking a question. */
double sc_nice_step(double span, int want);

/* The contour interval in force: the one that was set, or one chosen from
   the range in view.  app.c reports it; draw.c decides it. */
double contour_interval(const sc_app *a);

void relayout_view(sc_app *a, int w, int h);

/* The name of the backend the automatic choice lands on, given what the
   terminal said and what the environment claims.  Exposed because the
   decision is worth testing without a terminal to have it in: the inputs are
   a device-attributes reply, an XTVERSION reply, and two environment
   variables, and every combination of those is a machine somebody is
   sitting at. */
const char *auto_backend(const sc_app *a);

/* The selection, ordered, in raster samples. */
void region_box(const sc_app *a, double *x0, double *y0,
                double *x1, double *y1);

/* The values along the selected line, for the profile and for the numbers
   said about it.  Returns how many were written. */
int  line_samples(sc_app *a, float *out, int n);

/* ------------------------------------------------- draw.c, used by app.c */

/* Lays the open help topic out for the current window width and counts its
   lines.  Called when a topic is opened and again when the window changes
   width, since what is wrapped depends on it. */
void render_help(sc_app *a);

/* Whether the panel now open describes something that is still moving, and
   so has to be rebuilt for every frame rather than wrapped once when it was
   opened.  The manual is fixed text; the diagnostics and the message list are
   not.  A stale diagnostic is worse than no diagnostic -- see the comment in
   draw_help. */
int help_is_live(const sc_app *a);

/* Composes and emits one frame. */
/* Whether the last row belongs to the status line this frame.
 *
 * The manual writes that row itself -- how far through it you are, and how
 * to leave -- so while it is up the status line stays off it.  Two things
 * take it back, because neither is any use anywhere else: the command being
 * typed, since `:` no longer closes the manual, and a message a command left
 * behind.  A refusal the reader cannot see is worse than a footer they
 * cannot see: typing :cmap nosuch and getting silence reads as the command
 * line being broken.
 *
 * A predicate rather than a condition buried in draw_frame because getting
 * it wrong is invisible in the ordinary way -- the frame still draws and the
 * words are still composed, and only the last row is missing them.  Composing
 * the text is what status_text does, and asking that alone passes whether or
 * not the row was ever given up, which is exactly what the first version of
 * this test did. */
int sc_status_wanted(int panel, int cmd_mode, int have_status);

void draw_frame(sc_app *a);

/* What the readout is pointing at.  The status line dresses this up in a
   sentence; a script asking for one number wants it undressed. */
typedef struct {
    const sc_dataset *ds;     /* which dataset answered -- the swipe has two */
    double rx, ry;            /* raster coordinates within it */
    int    level;             /* the pyramid level it was read from */
    int    have_value;
    double value;
    char   valtxt[80];        /* the value, or "--", "nodata" or "..." */
    char   coord[96];         /* the position, in whichever units are showing */
    /* The second reading, when a difference is being shown. */
    int    differencing, have_b;
    double bvalue;
    char   btxt[24];
} sc_readout;

void probe_readout(sc_app *a, int wait, sc_readout *r);

/* The words the status line and the metadata panel are made of, without the
   positioning.  Composed once and drawn, printed or logged by whoever asked;
   see sc_app_print. */
/* `cols` is the window the line has to fit in, and 0 means it does not
   have to fit in one: fields are dropped whole rather than clipped, so
   a narrow terminal never shows half of a coordinate. */
void status_text(sc_app *a, char *out, int outsz, int wait, int cols);
/* What the shading is doing, in the few words the status line has room
   for: the light, the exaggeration in use, and what a ground unit is.
   Empty when the shading is off.  The exaggeration is there because the
   program chooses it unless it is told one, and a chosen number that
   nothing shows is the definition of a picture nobody can check. */
void shade_text(const sc_app *a, char *out, int outsz);
/* Whether it is drawn at all: a swipe and a ternary image compose their
   pixels from more than one dataset and leave it off. */
int  shade_applies(const sc_app *a);
/* `cols` folds the panel to a window; 0 leaves the lines as composed.
   Same rule as status_text, and for the same reason: what has to fit is
   folded, never cut through a number. */
void info_text(sc_app *a, sc_buf *out, int cols);

/* Writes the diagnostics to the log, if there is one.  Called on the way out,
   so a log mailed in with a complaint already carries the state that explains
   it rather than needing the reporter to have thought to look. */
void log_stats(sc_app *a);

#endif /* SC_APP_INTERNAL_H */
