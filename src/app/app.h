/* app.h -- application state and the interactive loop.
 *
 * Everything the user can change lives in one struct; keys and commands are
 * just functions that mutate it and set dirty.  There is no widget tree and
 * no event framework, and for a single-pane viewer there does not need to be.
 */
#ifndef GTY_APP_H
#define GTY_APP_H

#include "data/drill.h"
#include "data/native.h"
#include "geo/frame.h"
#include "geo/proj.h"
#include "data/tilecache.h"
#include "render/render.h"
#include "terminal/gfx.h"
#include "terminal/input.h"
#include "terminal/term.h"
#include "ui/view.h"

#define GTY_NMARKS 128

/* How far back `u` goes.  A viewer's undo is cheap -- a snapshot is a few
   hundred bytes of numbers -- and thirty-two is past the point where anybody
   would rather type the command again than press u thirty-three times. */
#define GTY_NUNDO 32

/* Lines kept at the `:` prompt.  More than anybody scrolls back through by
   hand, and small enough that the array is not worth allocating. */
#define GTY_NHISTORY 64

/* How long a `:` command may be, in bytes, counting the terminator.
 *
 * One number for the prompt, the history and gty_app_command's own working
 * copy, because they were three and they disagreed: the prompt held 128 and
 * the parser 512, so a command between those lengths could be run from
 * --cmd or a session file and could not be typed.  Reported as a paste that
 * came up short -- a path pasted at :e is exactly the case that reaches the
 * end of a 128-byte line, and a Windows survey path is routinely half of
 * it. */
#define GTY_CMDLEN 512

/* `$` in a panel: past the end of any line there could be.  The column is
   remembered as a number and reported through col_on, which clamps it to
   whatever line the cursor is on -- so one sentinel gives vim's behavior,
   where $ stays at the end through j and k rather than at the column the
   end happened to be at. */
#define GTY_HELP_EOL 1000000

/* What gty_app.ternary holds.  One field and not two flags, because the two
   composites are the same three channels through different colors and can
   no more both be on than a swipe and a difference can. */
#define GTY_COMPOSE_TERNARY 1      /* Kovesi's basis: three unrelated counts */
#define GTY_COMPOSE_RGB     2      /* the primaries: three bands of light    */

/* How many status messages are kept for :messages.  A screenful and a bit --
   enough to see what went past while you were looking at the picture, and
   small enough to be a fixed array. */
#define GTY_NMSG 64
#define GTY_MSGLEN 200

/* Points sampled along a line for the profile.  More than any framebuffer
   this draws on is wide, so the plot is never the limit on detail. */
#define GTY_PROFILE_MAX 2048

/* More than anyone flips through by hand, and small enough that the array is
   not worth allocating. */
#define GTY_MAX_DATASETS 16

/* Buffers, in vim's sense: whole workspaces, each the live form of one
   session.  Eight is more surveys-of-interest than a screen of :ls holds
   comfortably, and each parked buffer keeps its rasters open, so the cap is
   also a memory statement. */
#define GTY_MAX_BUFFERS 8

/* More --cmd options than any command line has ever wanted. */
#define GTY_MAX_CMDS 16

typedef struct {
    double cx, cy, scale;
    int    set;
} gty_mark;

typedef struct {
    const char *path;            /* one dataset; or use paths/npaths */
    const char *paths[GTY_MAX_DATASETS];
    int         npaths;
    const char *gfx_name;
    const char *syntax_name;      /* --syntax: what kind of survey it is */
    const char *colors_name;      /* --colors: true, 256 or 16          */
    const char *cmap_name;
    size_t      cache_bytes;
    int         band;            /* which band of a multi-band file  */
    int         band_asked;      /* and that it was asked for: a survey
                                    does not always open on its first    */
    int         have_goto;
    double      goto_x, goto_y;   /* the file's own coordinates */
    const char *render_to;        /* write one frame here and exit    */
    int         render_w, render_h;  /* its size in pixels, not cells */
    int         cell_w, cell_h;   /* override the terminal's answer      */
    int         swipe;            /* start with the swipe on */
    int         diff;             /* start showing the difference */
    int         ternary;          /* start with the three-channel composite */
    int         rgb;              /* the same, in red, green and blue       */
    int         hillshade;        /* start with the shaded relief on */
    double      zoom;             /* raster pixels per screen pixel; 0 = fit */
    int         have_goto_ll;
    double      goto_lon, goto_lat;   /* degrees, if that is how it was given */
    /* Commands to run once the datasets are open, before the first frame.
       Anything typeable at `:` is reachable from a script this way, which is
       what keeps --render able to produce any picture the viewer can show
       without a flag per feature. */
    const char *cmds[GTY_MAX_CMDS];
    int         ncmds;
    /* What to write to standard output once the commands have run. */
    const char *prints[GTY_MAX_CMDS];
    int         nprints;
    int         cols, rows;       /* headless viewport size; 0 = 80x24 */
    int         workers;          /* 0 = default, negative = synchronous */
    /* A session file's own command lines, filled by gty_session_parse and
       run before cmds -- so a --cmd on the command line still gets the
       last word over what the file says.  Sized for the worst honest
       session: sixteen datasets' settings and a keyboard's worth of marks
       at three lines each. */
    const char *session_cmds[512];
    int         nsession_cmds;
    const char *session_path;     /* remembered so :w has a default */
} gty_app_config;

/* What belongs to a file rather than to the window.
 *
 * The current one is kept live in gty_app -- `raster`, `cache`, `cmap` and the
 * rest are the fields everything already reads -- and switching saves those
 * back into their slot and loads the next.  A working set, in other words.
 * The alternative, reaching through a->ds[a->cur] everywhere, would have
 * rewritten two hundred call sites to say the same thing at greater length.
 *
 * The view is deliberately *not* in here.  Two surveys of the same ground are
 * compared by flipping between them, and that only works if the second one
 * arrives showing the same place -- so the view is shared, and translated
 * through the two geotransforms on the way. */
/* Which state the keyboard is in.
 *
 * Vim's sense of the word, and the only sense this program uses it in: a mode
 * changes what the keys mean.  hjkl move you in one, size a box in another
 * and tune the colors in a third, which is the whole reason to have modes
 * at all -- four letters under the fingers, doing the thing that is wanted
 * now.
 *
 * What is deliberately not a mode: the kind of survey being looked at, which
 * is a property of the file and is called :syntax; and the `:` line, which is
 * not a state you navigate from -- it takes every key until Enter or Escape
 * and then hands them all back.
 *
 * One field rather than the two flags this replaces.  `visual` and
 * `line_mode` could be set to combinations that mean nothing -- a line that
 * is not a selection -- and every reader of them had to know which
 * combinations were real. */
typedef enum {
    GTY_MODE_MOVE = 0,   /* hjkl pan, = and - zoom: where you are      */
    GTY_MODE_LOOK,       /* hjkl work the color scale: how it looks   */
    GTY_MODE_REGION,     /* hjkl size a box                            */
    GTY_MODE_LINE,       /* hjkl move the far end of a line            */
    GTY_MODE_LAYER       /* j and k carry the layer through the stack  */
} gty_mode;

/* A box or a line is up.  Both are selections and most callers want to know
   only that; the ones that care which ask for the mode directly. */
#define GTY_SELECTING(a) ((a)->mode == GTY_MODE_REGION || \
                         (a)->mode == GTY_MODE_LINE)

/* How the range is spread over the color ramp.
 *
 * Not a change to the data and not a change to the range: the same values
 * with the same ends, differently distributed over the colors -- which is
 * what `a` already does for the ends alone.  Geosoft calls this the color
 * distribution and the words are its words, because the people who need it
 * already have them. */
typedef enum {
    GTY_DIST_LINEAR = 0,
    GTY_DIST_EQUAL,
    GTY_DIST_LOG
} gty_dist;

/* How the shading is combined with the color.  Both are worth having: gray
   is the shape on its own with nothing else competing for the eye, and blend
   keeps the values readable while giving them a surface. */
enum { GTY_SHADE_OFF = 0, GTY_SHADE_BLEND, GTY_SHADE_GRAY };

/* What kind of survey a dataset is.
 *
 * A mode, in the sense the word is used here: it is the data that decides
 * what the program should assume, not the user's finger position.  Today it
 * chooses how values become colors, which is the difference between a
 * legible magnetic residual and a picture of nothing.  It is also the seam
 * where per-kind keys will attach when there is a reason for them -- a
 * gravity dataset and a radiometric one want different questions asked, and
 * the place to hang the difference is here rather than in the key handler. */
typedef enum {
    GTY_KIND_GENERIC = 0,
    GTY_KIND_RADIOMETRIC,
    GTY_KIND_MAGNETIC,
    GTY_KIND_GRAVITY
} gty_kind;

/* What `u` puts back.
 *
 * Everything here is a number or a pointer to something that outlives the
 * session -- a colormap is a static table -- so taking a snapshot is a memcpy
 * and comparing two is a memcmp.  That comparison is what decides whether
 * anything happened: a key that changed nothing pushes nothing, so `u` after
 * `:h`, or after a command that was refused, still undoes the last thing that
 * did change the picture.  There is no list of which keys are undoable to
 * keep in step with the keys.
 *
 * What is deliberately not here: the datasets themselves.  Opening a file,
 * closing one, and which band of one is selected are structural -- each owns
 * a reader and a cache -- and putting them back is not a memcpy.  `:h undo`
 * says so rather than leaving somebody to discover it.
 *
 * Adding a field to gty_app that the user can change and forgetting to add it
 * here makes `u` quietly incomplete.  test_undo walks the keys and asserts
 * that every one of them either changes nothing or is undone, which is the
 * check that keeps this list honest. */
typedef struct {
    gty_view view;
    int     cur;
    /* Every open dataset, not just the current one, so that undoing across a
       Tab puts both sides back.  These are the fields save_dataset moves.
     *
       The spread table rides along with the choice it carries out, because
       the slot only holds one table: undoing away from equal-area used to
       restore the *name* equal and leave the identity in the table, a
       status line describing a picture that was not on screen.  256 bytes
       a dataset a step is why the stacks live on the heap. */
    struct {
        const gty_colormap *cmap;
        double vmin, vmax, clip_lo, clip_hi;
        int    invert, readout_latlon, kind, dist, shown;
        uint8_t tf[GTY_CMAP_SIZE];
    } ds[GTY_MAX_DATASETS];

    int      contour, contour_index, grid, grid_label;
    double   contour_base, contour_interval;
    double   grid_dx, grid_dy, grid_ox, grid_oy;
    gty_frame frame;
    int      shade;
    double   shade_az, shade_alt, shade_z;
    int      colorbar, hist, ternary, diff, swipe, stack, border;
    int      blink, curve;
    double   swipe_at, wiggle;
} gty_undo;

typedef struct {
    gty_raster    *raster;
    gty_tilecache *cache;
    gty_kind       kind;
    gty_proj       proj;
    const gty_colormap *cmap;
    double        vmin, vmax;
    int           invert;
    int           readout_latlon;
    double        clip_lo, clip_hi;
    /* The distribution, and the table that carries it out.  The table is
       kept here rather than rebuilt on demand because equal-area is built
       from one frame and must not change as the view moves -- see
       gty_render_tf_equal.  Undo snapshots the table along with the choice:
       it used to remember only the name, on the theory that the table
       built for a distribution was still around to reuse -- but this slot
       is the only place a table lives, and the change being undone had
       already overwritten it, so `u` restored the label and not the
       picture. */
    gty_dist       dist;
    uint8_t       tf[GTY_CMAP_SIZE];

    /* The file as it was when this was read, and as the last poll saw it.
     *
     * Two stamps, not one, because a file being written is a file that keeps
     * changing: reloading the moment it differs would read a header without
     * its data, and again a frame later.  A reload happens when a poll sees
     * the same thing the poll before it saw and that thing is not what is
     * loaded -- which is to say, when the writing has stopped.  Half a second
     * of quiet, which is immediate to a person and an age to a writer.
     *
     * The limit of that: two writes of the same length inside one timestamp
     * granule are indistinguishable from quiet, and a reload starts a poll
     * early.  Nothing is lost when it does -- every reader checks that the
     * file is as long as its own header says, so a half-written one is
     * refused, the picture already on screen is kept, and the next change to
     * the file tries again.  The settle is there to stop that happening twice
     * a second during a long export, not to make it impossible.
     *
     * A stamp that could not be read at all means the file is gone; the
     * picture stays, because the handle outlives the directory entry. */
    uint64_t      loaded_size, loaded_time;
    uint64_t      seen_size, seen_time;
    int           gone_said;

    /* Drawn when the layers are stacked.  Nothing else reads it: alone,
       swiped, differenced or in a ternary, a dataset takes part by
       position, not by this. */
    int           shown;
} gty_dataset;

/* The session file as it was when it was last read or written, for noticing
   that somebody else has written it since.  The stamps are the pair
   gty_dataset keeps, for the reason given there.
 *
   The view is what the file asked for at that moment, so that a file edited
   in its layers and not in its position can be told from one that says to go
   somewhere: the first leaves you where you are looking.  `fit` apart from
   the numbers, because a fitted scale belongs to the window and the window
   may have been resized since. */
typedef struct {
    uint64_t loaded_size, loaded_time;
    uint64_t seen_size, seen_time;
    gty_view  view;
    int      fit;
} gty_follow;

/* A buffer, in vim's sense: one whole workspace, parked.  A session file is
 * a buffer written down; a buffer is a session alive.
 *
 * These are the fields of gty_app that belong to an arrangement rather than
 * to the machine -- the datasets, the view, the overlays, the marks, the
 * undo stacks, the session name -- copied out on a switch and copied back
 * in.  Parked buffers keep their rasters open, which is what makes a switch
 * instant even for a database that took seconds to grid, but their tile
 * caches are destroyed and remade: one cache budget is live at a time, so
 * the memory bound the cache promises survives however many buffers exist.
 * The cost is a coarse first frame on the way back, sharpening the way a
 * fresh open does.
 *
 * `crs` is the buffer's coordinate system, fixed by the first dataset that
 * declares one.  Every view translation and every comparison here -- swipe,
 * difference, ternary -- assumes one shared ground, so a dataset in another
 * system is refused with directions to a new buffer rather than compared
 * into quiet nonsense.  A dataset with no system at all is admitted
 * anywhere: it has nothing to disagree with, and two unreferenced grids of
 * one shape still compare by their samples, as they always have. */
typedef struct {
    int        used;
    gty_dataset ds[GTY_MAX_DATASETS];
    int        nds, cur, altds;
    gty_view    view;
    int        colorbar, hist, swipe, diff, ternary, stack, border;
    int        blink, curve;
    double     swipe_at, wiggle;
    int        contour, contour_index;
    double     contour_base, contour_interval;
    int        grid, grid_label;
    double     grid_dx, grid_dy, grid_ox, grid_oy;
    gty_frame   frame;
    int        shade;
    double     shade_az, shade_alt, shade_z;
    double     clip_lo, clip_hi;
    gty_mark    marks[GTY_NMARKS];
    gty_undo   *undo, *redo;
    int        n_undo, n_redo;
    char       session_path[1024];
    gty_buf     session_base;
    gty_follow  follow;
    int        equal_pending;
    char       crs[64];
    /* Frozen at park time: a parked buffer cannot change, so whether it
       differs from its written session is decided on the way out. */
    int        dirty;
} gty_buffer;

typedef struct {
    gty_dataset    ds[GTY_MAX_DATASETS];
    int           nds;            /* how many were opened */
    int           cur;            /* which one is live below */
    /* The dataset shown before this one, which `:ds#` goes back to -- vim's
       alternate, one level down.  Buffers have had it since they existed and
       `:ls` prints a `#` for it; datasets had the same two-way flip to make
       and nothing to make it with, so comparing two channels of a survey
       meant naming one of them every time.
     *
       Equal to `cur` when there is no alternate: at startup, and after a
       close or an open renumbers the set, since a position is not a dataset
       once the positions have moved. */
    int           altds;

    gty_raster    *raster;
    /* The dataset's coordinate system, if it is one we know.  Used only to
       translate a position for the readout; the raster itself is never
       reprojected. */
    gty_proj       proj;
    int           readout_latlon;
    /* A full-screen panel, drawn instead of the image.
     *
       One panel, not two.  The metadata screen used to be its own kind,
       dismissed by any key and unable to scroll at all: draw_info stopped
       at the last row and dropped the rest with nothing said, so on a short
       window the extent and the coordinate system simply were not there.
       It is a kind of pager now, like every other list, which fixes that and
       leaves one set of keys to learn. */
    enum { GTY_PANEL_NONE = 0, GTY_PANEL_HELP } panel;
    /* The panel holds rendered text rather than a topic pointer: it is
       scrollable, and what scrolls is lines, not table rows. */
    gty_buf        help;
    int           help_top;      /* first visible line */
    int           help_lines;    /* how many there are, after wrapping */
    const void   *help_which;    /* the topic being shown; NULL = the index */
    int           help_width;    /* the width it was wrapped to */
    /* What the panel is showing, which decides how to redraw it after a
       resize -- the text has to be generated again at the new width. */
    enum { GTY_HELP_INDEX = 0, GTY_HELP_TOPIC, GTY_HELP_MESSAGES,
           GTY_HELP_STATS, GTY_HELP_BUFFERS, GTY_HELP_LAYERS,
           GTY_HELP_SEARCH, GTY_HELP_MARKS, GTY_HELP_INFO } help_kind;
    char help_find[32];        /* the word GTY_HELP_SEARCH is showing      */

    /* The cursor in the panel, and the selection it drags behind it.
     *
       Reported from use: "the help docs ought to be navigatable with the
       cursor, so the user can copy and paste text ... The Inspect command,
       likewise."  A panel is the one place in geotty holding text somebody wants
       to take away -- an extent, a projection, a command they are about to
       type -- and mouse reporting is on, so the terminal's own drag-select
       needs a modifier and cannot reach what has scrolled past.
     *
       Line and column are indices into the wrapped text, which is what is on
       the screen; a yank therefore takes what was read, wrapped where it
       looked wrapped.  `help_sel` is the anchor's line, or -1 when nothing
       is selected -- one field rather than a flag beside a position, so the
       two cannot disagree. */
    int  help_cur, help_col;
    int  help_sel, help_sel_col;
    int  help_linewise;        /* V rather than v: whole lines            */

    /* Where Enter was pressed, so Ctrl-O can go back there.
     *
       A manual whose topics end in "See also  :h motion  :h count" and
       gives no way to go to one is a manual that is read from the top or
       not at all.  Enter follows the reference under the cursor; this is
       the way back, to the same line, which is what makes following one
       cheap enough to do on a guess.  What is kept is what the panel was
       showing and where the cursor stood -- the text is rendered again,
       because the window may have changed width in between.
     *
       Eight deep.  A trail longer than that is not being retraced, and
       the oldest step is the one dropped. */
    struct {
        int         kind;
        const void *which;
        char        find[32];
        int         cur, col, top;
    } help_trail[8];
    int  nhelp_trail;

    /* What / last looked for, so n and N can look again.
     *
       Kept across topics and across closing the panel, which a trail is
       not: a word is something you are looking for, not somewhere you have
       been, and following a reference to the next topic is exactly when n
       is wanted there.  Thirty-two bytes because it is quoted back on the
       status line, and a longer one is refused at the prompt rather than
       cut -- half a pattern is a different pattern. */
    char help_pat[32];

    /* Every status message, kept.  The status line shows one at a time and
       loses it on the next keystroke; a message you did not read is the one
       you most needed.  `nmsg` counts everything ever written, so the ring is
       indexed modulo its size and the count survives wrapping. */
    char          msg[GTY_NMSG][GTY_MSGLEN];
    int           nmsg;
    int           colorbar;       /* the color scale is drawn      */
    int           hist;           /* the distribution is drawn too  */
    /* Swipe: the current dataset on the left of a movable line, the next one
       on the right, sharing one view.  0 when off, otherwise the column the
       line sits at. */
    int           swipe;
    double        swipe_at;       /* fraction of the width, 0..1 */
    gty_image      scratch;        /* one pane's worth, reused per frame */
    /* Blink: the current dataset and the next one taking turns, `blink`
       milliseconds each, 0 when off.  `blink_side` is which of them the
       next frame shows and is not a setting: `cur` does not move, so the
       keys, the undo stack and a written session all go on meaning the
       dataset the user picked.  See blink_show in draw.c. */
    int           blink, blink_side;
    uint64_t      blink_ns;       /* when it last changed sides */
    /* The curve through every band at the readout, and what was read for
       it: `curve_n` values, of the dataset showing `curve_band`.  Measured
       by curve_measure and drawn from here, because a frame drawn at half
       size cannot ask where the readout is -- see THE RULE in draw.c. */
    int           curve;
    gty_drill    *drill;
    float        *curve_v;
    int           curve_n, curve_cap, curve_band;
    /* Survey lines drawn as traces: the percentage of the window's height
       that the color range covers, 0 when off. */
    double        wiggle;
    /* Difference: the current dataset minus the next one, at the same
       position on the ground.  Held as values rather than colors because
       subtracting colors would be meaningless -- `dbuf` is the difference
       and `dtmp` is the subtrahend on its way there, one float per
       framebuffer pixel. */
    int           diff;
    float        *dbuf, *dtmp;
    /* Which framebuffer pixels either side actually covers.  Without it the
       colorer cannot tell "no raster here" from "raster here, no reading",
       and the margin around a difference is drawn as though the surveys
       reached that far and were empty. */
    uint8_t      *dcov;
    size_t        dcap;
    /* Ternary: three datasets drawn as one picture, each through its own
       perceptually matched ramp -- how a radiometric survey is read, since
       potassium, thorium and uranium are three counts of the same ground and
       the question is which dominates where.
     *
     * The first two channels borrow dbuf and dtmp and the third has tbuf,
     * because this and the difference cannot both be on: they are two
     * answers to the same question and one picture can only be one of
     * them. */
    int           ternary;
    float        *tbuf;
    /* Stacked layers: every shown dataset drawn bottom to top, each
       through its own colors, each contributing only where it has a
       reading.  Exclusive with swipe, diff and ternary, like they are
       with each other; the draw order is the ds[] order, which :layers
       up and friends permute. */
    int           stack;
    /* Contours, a coordinate grid, and the frame the grid is drawn on.
     *
     * The frame is here rather than inside the grid because it is not the
     * grid that wants it.  Survey data is routinely worked in a local system
     * -- a mine grid with its own origin, a set of lines flown on a bearing
     * -- and the question that system answers is "where is this", which the
     * readout asks as much as the grid does.  Giving the grid a private
     * coordinate system would have meant a second one for the readout later,
     * and two ways of saying where the origin is.  One frame, used by both.
     *
     * A contour interval of zero means one has not been chosen, and one is
     * picked from the range in view the first time the contours are drawn.
     * Kept as zero rather than filled in, so that changing the range still
     * gets a sensible interval while a chosen one is never overridden. */
    int      contour;
    double   contour_base;
    double   contour_interval;
    int      contour_index;       /* every Nth line heavier; 0 for none */

    int      grid;
    double   grid_dx, grid_dy;    /* dy <= 0 means the same as dx */
    double   grid_ox, grid_oy;    /* a line runs through here, frame units */
    int      grid_label;

    /* Whether the refusal has already been said.  A message that reappears
       sixty times a second cannot be read, and buries whatever else the
       status line had to say; these are cleared whenever the setting they
       are about changes, so a new interval gets a new answer. */
    /* The white line around the edge of the data and around its holes.
       On by default: a hole with no line round it looks like ground that
       was measured as nothing, which is the opposite of what it means.
       Off is for a figure where the survey's shape is already obvious and
       the line is one more thing in the way. */
    int      border;
    /* This frame is the half-size one drawn while the view moves.  Set
       around the render and read by the overlays that care how big a
       framebuffer pixel is on the screen -- see THE RULE in draw.c for
       what else changes for the length of a coarse render. */
    int      frame_coarse;
    int      contour_said, grid_said;

    gty_frame frame;

    /* Hillshade: the picture lit from a low sun, so that shape is read as
     * shape rather than as color.
     *
     * `shade_z` is the vertical exaggeration in value units per ground unit,
     * and 0 means "choose one from the data" -- which is the only honest
     * default for a raster whose values are not a height.  The number
     * actually used is kept beside it because a chosen exaggeration has to be
     * visible, and the level it was chosen at because the answer belongs to
     * the resolution it was measured on. */
    int           shade;          /* GTY_SHADE_OFF, _BLEND or _GRAY */
    double        shade_az, shade_alt;
    double        shade_z;        /* 0 = from the data */
    double        shade_z_used;
    int           shade_z_level;  /* pyramid level shade_z_used came from */
    float        *vbuf, *shbuf;   /* values and light, one per frame pixel */
    size_t        shcap;
    double        clip_lo, clip_hi;  /* percentiles `a` stretches to */
    int           cfg_cell_w, cfg_cell_h;  /* from --cell or :cell, else 0 */
    /* The backend cell width the current scale was computed against, so
       that changing backend can hold the ground under a character cell.
       relayout_view is the only thing that reads or writes it. */
    int           fb_cell_w;

    gty_tilecache *cache;
    size_t        cache_bytes;   /* remembered, so a band change can remake it */
    int           workers;
    gty_view       view;
    gty_term       term;
    gty_gfx       *gfx;
    gty_image      img;
    gty_buf        out;
    gty_input      input;

    const gty_colormap *cmap;
    double vmin, vmax;
    int    invert;
    gty_dist dist;
    uint8_t tf[GTY_CMAP_SIZE];

    int quit;
    int dirty;
    /* Only the bottom row changed, and the picture above it is still the
       picture.  Typing a `:` command is the whole reason this exists: every
       keystroke used to mark the frame dirty, which re-rendered the raster
       and re-transmitted it to the terminal to change one character.
     *
       Measured in WezTerm on a 1760x989 viewport of 22103_k_a1.grd, one
       full frame per keystroke -- 53 to 101 ms and 2,269 KB written -- and
       the coarse-while-moving rule fired as well, so the picture softened
       and re-sharpened while a command was being typed.
     *
       `dirty` wins where both are set: a command that changed the picture
       needs the picture.  See draw_status_frame. */
    int status_dirty;

    /* Region mode: an anchor and a cursor, both in raster samples of the
       current dataset, and the box between them.
     *
       This is the one mode beyond the command line that pays for itself.  A
       key can say "stretch the contrast to what is on screen"; only a
       selection can say "to what is inside this anomaly", and once a region
       exists, zooming to it and reporting statistics over it are free. */
    gty_mode mode;                /* what the keys mean; see gty_mode */
    double anchor_x, anchor_y;   /* where it was entered */
    double cur_x, cur_y;         /* where the cursor is now */
    gty_stats vstats;             /* over the box, recomputed as it changes */

    /* Vim-style pending input. */
    int  count;          /* numeric prefix, 0 when absent */
    /* What `.` replays: the last action, its modifiers and its count. */
    int  rep_ch, rep_mods, rep_count;
    int  pending_op;     /* 'g', 'm' or '\'' awaiting a second key */
    int  cmd_mode;       /* 1 typing a : command, 2 a / search    */
    int  normal_depth;   /* :normal running keys, to stop a loop  */
    char cmdline[GTY_CMDLEN];
    int  cmdlen;

    /* What has been typed at the `:` prompt, newest last.
     *
     * In memory only, and gone when geotty exits.  A history file would be the
     * third thing this program writes, and the rule about what it may write
     * is one of the few that has never bent: a picture of a session and a
     * log of one, nothing else.  Somebody who wants a command to survive the
     * session has a shell history already, because that is where --cmd is
     * typed.
     *
     * `hist_at` is where the walk has got to, and equals `nhist` when no
     * walk is in progress -- one past the end, meaning "what is being typed
     * now".  `hist_seed` is what had been typed when the walk started, so
     * that walking back down past the newest entry returns it rather than an
     * empty line, and so that Up filters on it the way vim does. */
    /* Undo, and the redo that undoing fills.  Both are stacks and the redo
       one is emptied by anything that is not an undo, which is what stops a
       redo putting back a state the user has since moved away from.
     *
       `undo_skip` marks an event whose change must not be noted: an undo
       itself, so the capture around every event does not record it and
       make `u` a toggle -- and a structural change (:open, :close, :band,
       a layer reorder), whose before-state pairs settings with positions
       that no longer mean the same, and which empties the stacks for
       exactly that reason.  The wrapper used to note those anyway, pushing
       the stale snapshot straight back onto the stack it had just seen
       emptied.
     *
       On the heap, not in the struct: with the spread tables aboard a
       snapshot is 16 x 256 bytes of table alone, and sixty-four of them
       inline put an gty_app on the stack -- which is where every test puts
       one -- within sight of the megabyte Windows gives a thread. */
    gty_undo *undo;
    int      n_undo;
    gty_undo *redo;
    int      n_redo;
    int     undo_skip;
    /* A drag is one undo, not one per mouse report: the state the drag
       started from, kept until the button comes up. */
    gty_undo drag_from;
    int     drag_saved;

    char hist_line[GTY_NHISTORY][GTY_CMDLEN];
    int  hist_n;
    int  hist_at;
    char hist_seed[GTY_CMDLEN];

    gty_mark marks[GTY_NMARKS];

    /* The buffers, on the heap for the same stack-size reason the undo
       stacks are.  The current buffer's slot is stale while it is live --
       the working fields above are the truth -- and the others hold
       everything a switch puts back.  `altbuf` is the one B flips to,
       vim's alternate. */
    gty_buffer *bufs;
    int        nbufs, curbuf, altbuf;
    /* The live buffer's coordinate system; see gty_buffer.crs. */
    char       crs[64];
    /* Set while a session's lines are replaying -- startup or a buffer
       opening.  The buffer commands refuse under it: a session line that
       opened another buffer would clobber the very replay running it. */
    int        buf_busy;

    /* The session on disk, if one has been written or loaded, and the text
       that was written -- which is what :q measures change against.  One
       serializer answers both questions, so what the file does not carry,
       quitting does not guard.  See session.c. */
    char      session_path[1024];
    gty_buf    session_base;
    gty_follow follow;
    /* :spread equal asked before any frame exists -- a session loading, a
       --cmd in an interactive start -- is honored at the first frame
       instead of quietly staying linear. */
    int    equal_pending;
    /* The ! on the command being dispatched: :q! is quit with it set. */
    int    cmd_bang;
    /* A command typed with a `?` on the end asks rather than sets, the way
       vim's `:set number?` does.  Set for the length of one command; the
       switch helper reads it and answers with the value instead of taking
       a new one, and records that it did so, because the dispatcher has to
       tell a switch that reported from a command that has no switch in it
       at all -- `:zoom?` is a fair question and `:normal?` is not. */
    int    cmd_query, cmd_query_seen, cmd_query_value;

    char status[256];    /* transient message, cleared on the next key */

    /* Inspection: the viewport center unless the mouse is over the image. */
    double probe_sx, probe_sy;
    int    probe_from_mouse;
    /* Where a :goto off the data came to rest.  A script asking there is told
       `--` rather than the value at the edge, until the view moves. */
    int    missed;
    double missed_cx, missed_cy;

    /* Mouse drag. */
    int drag_active, drag_col, drag_row;

    double frame_ms;

    /* And where those milliseconds went.  A frame is three things in a row
       -- coloring the samples into a framebuffer, encoding that into
       whatever the terminal speaks, and writing the bytes -- and they are
       not close to equal.  A total on its own says a frame was slow and
       leaves the reader to guess which third to look at, which is the guess
       that gets made wrong: the CPU work is visible in a profiler and the
       write is not, so the write is what gets overlooked.  `bytes` is what
       explains the write, since a terminal is a pipe and a pipe costs by
       the byte. */
    double frame_render_ms, frame_encode_ms, frame_write_ms;
    size_t frame_bytes;

    /* Trading detail for speed while the view is moving.
     *
     * A pixel backend sends the whole picture every frame, so the frame costs
     * what the framebuffer is large -- and on a terminal reporting a 22x43
     * cell that is 2640x1419 and about five megabytes, three fifths of it
     * spent writing.  Fifteen frames a second, where the aim is sixty.
     *
     * Halving both sides is a quarter of the pixels through every stage: a
     * quarter of the coloring, a quarter to encode, a quarter to write, and
     * a coarser pyramid level read to fill it.  The terminal scales it back
     * up to the same cells, so the picture is softer and not smaller, and
     * one full-resolution frame follows as soon as the keys stop.
     *
     * Only when it is needed, and needed is measured rather than assumed:
     * `fine_ms` is the last full frame, and nothing is given up until that
     * exceeds the threshold.  A small window, a text backend or a fast
     * machine never reaches it and never loses a pixel.  The threshold is
     * read from the last *full* frame and not the last frame, or a coarse
     * frame's own quickness would argue against drawing another one and the
     * two would alternate. */
    uint64_t last_frame_ns;  /* when the last frame finished        */
    /* When anything last changed what should be on screen.  Keys, and also
       tiles landing: a picture sharpening as data arrives is as much a
       movement as one being panned, and timing the settle from keys alone
       meant that before the first keystroke -- when this was still zero --
       every coarse frame was judged settled the instant it was drawn, and
       refined.  Which is the alternation this was written to stop, arriving
       by another road. */
    uint64_t last_activity_ns;
    /* When the files on screen were last compared with the files on disk. */
    uint64_t watch_ns;
    double fine_ms;      /* the last full-resolution frame          */
    int    coarse_frame; /* the last frame was coarse: one is owed  */
    int    want_fine;    /* draw this one full, whatever fine_ms is */
    int    said_coarse;  /* logged the change, so it is said once   */

    /* Set when a picture was written before it stopped changing.  It happens
       when the cache is too small to hold what the view needs at once: every
       tile drawn evicts one still wanted, so the frame is built from
       whichever substitutes survived, and rendering again gives a different
       answer rather than the same one.  Nothing can be done about it from
       here -- but a script whose output changes run to run deserves to be
       told why rather than left to discover it. */
    int    render_unsettled;

    /* Chasing a picture that will never arrive.
     *
     * A tile landing makes the last frame out of date, so it is redrawn.
     * When the cache cannot hold what the view needs, drawing that frame
     * evicts tiles it is about to want again, they are read again, they land
     * again, and the viewer redraws for ever: measured at 281 frames in
     * thirteen seconds with nothing touched, against four and then silence
     * at the default cache.  Nobody is looking at a sharper picture -- it is
     * the same picture, assembled out of different substitutes each time --
     * and the machine is at full tilt with the fan on for no reason.
     *
     * Evictions are what tell the two apart.  A viewport still loading takes
     * misses and evicts nothing, because the cache has room; a viewport too
     * big for the cache evicts on every frame.  So: frames drawn with no
     * input, each of which evicted something, counted -- and after a few in
     * a row the chase is called off and said out loud.  Cleared by input,
     * because the next view may well fit. */
    int64_t last_evictions;
    int     churn;         /* input-free frames that evicted something */
    int     churn_said;

    /* The framebuffer the terminal is asking for, which is no longer the size
       of a->img: a coarse frame is smaller than the window wants.  The view
       is laid out against this one, so everything the user is told -- the
       scale, the readout, where the mouse is -- is the full-resolution
       answer whatever the last frame happened to be drawn at. */
    int fb_w, fb_h;

    /* The last few frame times, so the diagnostics can say whether a slow
       frame was the shape of things or one bad one.  A mean hides exactly
       the case worth seeing. */
    double frame_hist[32];
    int    frame_n;
    int    term_active;
    int    gfx_explicit;  /* the backend was named, so do not override it */
    gty_term_caps caps;    /* what the terminal answered at startup       */
    int    pending;      /* tiles still loading, as of the last frame */
    int64_t read_failures;  /* how many failures had been reported already */
    /* Bytes of a frame that never left this process.  An image protocol
       fails silently when part of its payload is dropped -- the terminal sees
       a truncated escape and discards the whole thing -- so a torn or missing
       picture would otherwise look like a bug in the drawing. */
    uint64_t write_dropped;
} gty_app;

/* Opens the dataset and builds the view.  Touches no terminal, so tests can
   drive the whole interaction layer headlessly. */
int  gty_app_open(gty_app *a, const gty_app_config *cfg, char *err, int errsz);

/* Draws the current view into the framebuffer and emits nothing -- the frame
   on screen and the frame written to a file come from here, so they cannot
   drift apart.  Exposed for the tests, which check what is drawn without
   needing a terminal to draw it on. */
void gty_app_render(gty_app *a);

/* Renders the current view and writes it as a PNG.  Needs no terminal, which
   is what makes geotty usable from a script.  Returns 0 on success. */
int  gty_app_write_png(gty_app *a, const char *path, char *err, int errsz);

/* Puts the terminal into raw mode and sizes the view to the window. */
/* Says once, when a dataset is opened, that it will be slow to look at: no
   pyramid and big enough for that to cost, or a .ovr sidecar that is not a
   pyramid of it.  The first names the command that fixes it.

   Called from gty_app_attach_terminal, where it used to live outright, and
   from main.c for a run that attaches no terminal -- which is every
   --render and every --print.  A program got the slowness and none of the
   sentence: the Arizona ternary is 4629x4658 in one-row strips with no
   pyramid, and a fit view of it reads all 361 tiles, 90.2 MB resident in
   0.69 s, with nothing said. */
void warn_about_the_dataset(gty_app *a);

int  gty_app_attach_terminal(gty_app *a, char *err, int errsz);

/* The interactive loop.  Requires an attached terminal. */
void gty_app_run(gty_app *a);

/* Compares every open dataset with the file it was read from, and reloads one
   that has changed and stopped changing.  Called from the loop twice a second;
   exposed so a test can drive it without one. */
void gty_app_check_files(gty_app *a);

void gty_app_close(gty_app *a);

/* Feeds raw terminal bytes through the input parser and acts on them.  The
   run loop uses this, and so do the tests. */
void gty_app_handle_input(gty_app *a, const void *bytes, int n);

/* Called when no input has arrived for a moment; resolves a bare ESC. */
void gty_app_idle(gty_app *a);

/* Anything the viewer would show as words, appended to `out` as plain text.
   This is what lets a program driving this one read as well as write.
   Returns 0 if `what` named something.

   The names are not listed here.  They were, as four of the ten, and that
   partial list was one of four copies of this enumeration -- with main.c's
   refusal, the manual's --print line and the README's -- which between them
   named seven, eight and ten.  `--print buffers` and `--print layers` worked
   and no document said so.  The dispatch in draw.c is the list; check.ps1
   holds the other three to it. */
int  gty_app_print(gty_app *a, const char *what, gty_buf *out);

/* Applies a : command, returns 0 if it was understood. */
int  gty_app_command(gty_app *a, const char *line);

/* Buffers: whole workspaces, switched between; see gty_buffer and buffer.c.
   Switching parks the live state and unparks the target; opening makes a
   new buffer from a dataset or a session file.  Both return 0, or -1 with
   the reason on the status line (switch) or in err (open). */
int  gty_buffer_switch(gty_app *a, int to);
int  gty_buffer_open(gty_app *a, const char *path, char *err, int errsz);
int  gty_buffer_close(gty_app *a);
/* Whether any buffer, live or parked, differs from its written session --
   what :q interrogates.  Returns the first dirty buffer's index, or -1. */
int  gty_buffer_dirty_any(gty_app *a);
/* Frees every parked buffer's datasets and stacks; the live one is the
   caller's, torn down by gty_app_close as it always was. */
void gty_buffer_free_parked(gty_app *a);
/* Admit `crs` into the live buffer, adopting it if the buffer has none.
   Returns 0, or -1 when it disagrees with the buffer's own. */
int  gty_buffer_admit_crs(gty_app *a, const gty_raster *r);

/* The session: the paths and the arrangement, written as the : commands
   that rebuild them.  See session.c for the design and its two honest
   approximations. */
void gty_session_text(gty_app *a, gty_buf *out);
void gty_session_baseline(gty_app *a);
int  gty_session_dirty(gty_app *a);
int  gty_session_write(gty_app *a, const char *path, char *err, int errsz);
int  gty_session_parse(char *text, gty_app_config *cfg, char *err, int errsz);
int  gty_session_looks_like(const void *bytes, size_t n);

#endif /* GTY_APP_H */
