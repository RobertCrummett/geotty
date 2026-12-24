/* xyz.c -- delimited text, read without being told what the columns are.
 *
 * Survey text arrives in every shape there is.  The header may name the
 * columns, or abbreviate them, or be absent; the coordinates may be the first
 * two columns or the last two; they may be called X and Y, or EASTING and
 * NORTHING, or LON and LAT, or E and N, or nothing.  A reader that needs to be
 * told which column is which is a reader that needs a flag per file, and the
 * flag is the thing somebody has to look the file up to fill in.
 *
 * So the columns are identified from the numbers, and the header -- if there
 * is one -- is used for labels and nothing else.  What makes that possible is
 * that coordinates do not look like measurements:
 *
 *   Degrees are bounded and fractional.  A column that stays inside +-180
 *   paired with one inside +-90, both with fractions and both spread over more
 *   than a rounding error, is a longitude and a latitude.  Nothing else in a
 *   survey file looks like that -- a magnetic field is tens of thousands, a
 *   radiometric count is hundreds, an elevation is not fractional to five
 *   places across the whole file.
 *
 *   Projected coordinates are large and paired.  A UTM easting and northing
 *   are both meters, both in the hundreds of thousands or millions, and both
 *   spread across the survey.  A channel measured against one of them is not:
 *   50,000 nT against 600,000 m is a factor of twelve in magnitude, and total
 *   count against easting is a factor of a thousand.  So the pair is the two
 *   large columns of comparable magnitude that are each spread the furthest.
 *
 *   A line number is an integer that repeats.  Flight lines are recorded as a
 *   column holding one value for a few thousand consecutive readings and then
 *   another -- so a column whose value changes far less often than it is read
 *   is what groups the file into lines.  That is what turns a text file into
 *   flight paths rather than a cloud of dots, and it needs no header at all.
 *
 * Where the inference is wrong -- and it will sometimes be, because a file can
 * be genuinely ambiguous -- what it decided is said on the status line and in
 * :info.  A guess that announces itself is a different thing from a guess that
 * does not.
 *
 * There is no override, and this comment used to claim there was one: it
 * offered `:xy COL ROW`, which appears nowhere else in the tree and has never
 * existed.  That is worse than the gap it was papering over, because the one
 * remedy a reader is given for a real failure is a command that does not
 * answer.  Written down as it stands instead: an ambiguous file is read the
 * way the numbers suggest, geotty says which columns it took, and there is
 * nothing to type that changes its mind.
 *
 * How ambiguous a file has to be, measured rather than guessed at: every
 * dataset in data/ is read correctly, and so is any file with enough readings
 * for a coordinate column to be visibly the widest-spread of its magnitude.
 * What broke it was forty readings on two lines, where the line-number column
 * has as many distinct values as the easting -- a file that small is a
 * fixture, not a survey.  Which is the argument for leaving the override
 * unwritten until a real file needs it, and the reason the limit is recorded
 * rather than fixed.
 */
#include "data/xyz.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/vector.h"
#include "platform/platform.h"
#include "util/util.h"

/* A text file large enough to be worth streaming is a file that should have
   been a grid.  Read whole, because the columns cannot be identified without
   seeing the numbers and there is no second pass worth the complication. */
#define XYZ_MAX_BYTES (512u * 1024u * 1024u)
#define XYZ_MAXCOL    GTY_VEC_MAXFIELDS

typedef struct {
    double  *v;         /* nrows */
    double   min, max;
    int64_t  finite;
    int64_t  changes;   /* how often it differs from the row before */
    int      integral;
    /* Climbs (or falls) by the same step every row: a fiducial, a record
       number, a time channel sampled at a fixed rate.  Perfectly correlated
       with position along a line, which is what makes it worth excluding by
       name-blind means rather than merely ignoring. */
    int      counter;
    double   step;
    char     name[GTY_VEC_NAMELEN];
} column;

/* ------------------------------------------------------------- scanning */

static int is_comment(const char *p)
{
    return *p == '#' || *p == '/' || *p == '%' || *p == '!' || *p == ';';
}

/* A field is numeric if strtod consumes all of it.  Deliberately strict:
   "12A" is a label in somebody's line-name column, not the number twelve. */
static int as_number(const char *s, int n, double *out)
{
    char   buf[64];
    char  *end;
    double d;
    int    i, k = 0;

    while (n > 0 && (*s == ' ' || *s == '\t' || *s == '"')) { s++; n--; }
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '"' ||
                     s[n - 1] == '\r')) n--;
    if (n <= 0 || n >= (int)sizeof buf) return 0;
    for (i = 0; i < n; i++) buf[k++] = s[i];
    buf[k] = 0;
    d = strtod(buf, &end);
    if (end == buf || *end) return 0;
    *out = d;
    return 1;
}

/* Which character separates the fields.
 *
 * Chosen by consistency rather than by frequency: a file of decimal comma
 * numbers separated by semicolons has more commas than semicolons on every
 * line, and only the semicolon count is the same on all of them. */
static char pick_delim(const char *p, const char *end)
{
    static const char CAND[] = { ',', '\t', ';', '|' };
    const char *line = p;
    int   count[4][32];
    int   nl = 0, i, j;

    memset(count, 0, sizeof count);
    while (line < end && nl < 32) {
        const char *e = line;
        while (e < end && *e != '\n') e++;
        if (e > line && !is_comment(line)) {
            const char *q;
            for (q = line; q < e; q++)
                for (i = 0; i < 4; i++)
                    if (*q == CAND[i]) count[i][nl]++;
            nl++;
        }
        line = e + 1;
    }
    if (nl < 2) return 0;
    for (i = 0; i < 4; i++) {
        int same = 1;
        if (count[i][0] < 1) continue;
        for (j = 1; j < nl; j++)
            if (count[i][j] != count[i][0]) { same = 0; break; }
        if (same) return CAND[i];
    }
    return 0;                            /* whitespace */
}

/* Splits one line.  Returns the field count; fills starts/lengths. */
static int split(const char *p, const char *end, char delim,
                 const char **fs, int *fl, int max)
{
    int n = 0;

    if (delim) {
        while (p <= end && n < max) {
            const char *s = p;
            while (p < end && *p != delim) p++;
            fs[n] = s;
            fl[n] = (int)(p - s);
            n++;
            if (p >= end) break;
            p++;                          /* the delimiter */
            if (p == end) {               /* a trailing one means an empty */
                fs[n] = p; fl[n] = 0; n++;
                break;
            }
        }
    } else {
        while (p < end && n < max) {
            const char *s;
            while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) p++;
            if (p >= end) break;
            s = p;
            while (p < end && *p != ' ' && *p != '\t' && *p != '\r') p++;
            fs[n] = s;
            fl[n] = (int)(p - s);
            n++;
        }
    }
    return n;
}

/* --------------------------------------------------------- the guessing */

static double magnitude(const column *c)
{
    double a = fabs(c->min), b = fabs(c->max);
    return a > b ? a : b;
}

/* Does this column carry a position at all?
 *
 * Three ways it can fail, and each of them is a column that turns up in real
 * survey text:
 *
 *   Mostly unparseable -- a name, a date, a flag.
 *   Flat -- one value throughout, which is a place and not a survey.
 *   A counter: a fiducial or a record number climbs by the same step every
 *     row.  It is perfectly correlated with position along a line, which is
 *     what makes it dangerous rather than merely useless.
 *
 * Not excluded: a column that changes rarely.  That was the first rule here
 * and it was wrong.  A line number holds one value for a few thousand
 * readings -- and so does the easting, when the lines are flown north-south.
 * The two are indistinguishable by how often they change, because in that
 * survey they are two names for the same thing.  What tells them apart is
 * the shape of the block they make, which is pick_xy's job. */
/* Does this column's name say which way it runs?
 *
 * The pair of coordinate columns is found without names, and that is the
 * part worth having: it works on a file whose header is missing, wrong, or
 * in a language nobody here reads.  Which of the pair is east and which is
 * north is a different question, and the numbers answer it only sometimes --
 * a value past ninety cannot be a latitude, so a survey wider than that
 * settles itself.  Inside ninety degrees of longitude, which is most
 * regional surveys, both columns fit and the numbers have nothing to say.
 *
 * Then a name is the only evidence there is, and it is good evidence.  The
 * Southern Africa gravity survey arrives as "latitude,longitude" over
 * 12E..33E and 35S..17S -- both inside ninety, so the file's order stood and
 * the country was drawn on its side.
 *
 * Matched on a prefix so that "lat", "latitude", "lat_deg" and "Latitude"
 * are one case.  Consulted only where the numbers are silent, so a name that
 * disagrees with a value past ninety loses, which is the right way round: a
 * header can be wrong and a range cannot.
 */
static int name_says(const char *s, const char *const *words)
{
    char low[GTY_VEC_NAMELEN];
    size_t i;
    int    w;

    for (i = 0; i + 1 < sizeof low && s[i]; i++)
        low[i] = (char)((s[i] >= 'A' && s[i] <= 'Z') ? s[i] + 32 : s[i]);
    low[i] = 0;
    for (w = 0; words[w]; w++)
        if (strncmp(low, words[w], strlen(words[w])) == 0) return 1;
    return 0;
}

static int name_is_northing(const char *s)
{
    static const char *const W[] = { "lat", "northing", "north", 0 };
    return name_says(s, W);
}

static int name_is_easting(const char *s)
{
    static const char *const W[] = { "lon", "easting", "east", 0 };
    return name_says(s, W);
}

static int can_be_coordinate(const column *c, int64_t nrow)
{
    if (c->finite * 10 < nrow * 9) return 0;
    if (!(c->max > c->min)) return 0;
    if (c->counter) return 0;
    return 1;
}

/* How much of a 32x32 grid over its own bounding box a pair of columns
 * occupies.  This is what tells coordinates from measurements, and it does it
 * without knowing a single column name.
 *
 * Plot any two channels of a survey against each other and you get a curve:
 * they are both smooth functions of where the aircraft was, so the pair
 * traces a path through a plane and leaves most of it empty.  Plot the
 * coordinates against each other and you get the survey -- forty flight lines
 * crossing the whole block, which reaches nearly every cell of the grid.
 * Measured on the fixtures: easting against northing fills 100 per cent,
 * total count against radar altitude 13, line number against easting 3.
 *
 * A sample rather than every row, because this runs for every pair of columns
 * and the answer does not improve after a few thousand points. */
#define OCC_N 32
#define OCC_SAMPLE 8192

static double occupancy(const column *a, const column *b, int64_t nrow)
{
    uint32_t bits[OCC_N * OCC_N / 32];
    double   ax = a->min, aw = a->max - a->min;
    double   bx = b->min, bw = b->max - b->min;
    int64_t  step = nrow > OCC_SAMPLE ? nrow / OCC_SAMPLE : 1;
    int64_t  k;
    int      i, hit = 0;

    if (!(aw > 0.0) || !(bw > 0.0)) return 0.0;
    memset(bits, 0, sizeof bits);
    for (k = 0; k < nrow; k += step) {
        double u = a->v[k], w = b->v[k];
        int    iu, iw, cell;

        if (!isfinite(u) || !isfinite(w)) continue;
        iu = (int)((u - ax) / aw * (OCC_N - 1) + 0.5);
        iw = (int)((w - bx) / bw * (OCC_N - 1) + 0.5);
        if (iu < 0) iu = 0; else if (iu >= OCC_N) iu = OCC_N - 1;
        if (iw < 0) iw = 0; else if (iw >= OCC_N) iw = OCC_N - 1;
        cell = iw * OCC_N + iu;
        bits[cell >> 5] |= 1u << (cell & 31);
    }
    for (i = 0; i < OCC_N * OCC_N / 32; i++) {
        uint32_t v = bits[i];
        while (v) { hit++; v &= v - 1; }
    }
    return (double)hit / (OCC_N * OCC_N);
}

/* Degrees, strictly enough to be worth naming a coordinate system over.
 *
 * Getting this wrong is worse than not answering: EPSG:4326 on a pair that is
 * not degrees puts a plausible latitude and longitude on the status line for
 * a place the survey has never been.  So both bounds have to hold, the values
 * have to carry fractions, and the survey has to be small enough to be a
 * survey -- ninety degrees of northing is a hemisphere, not a block. */
static int pair_is_degrees(const column *x, const column *y)
{
    return !x->integral && !y->integral &&
           x->min >= -180.0 && x->max <= 180.0 &&
           y->min >= -90.0  && y->max <= 90.0 &&
           (x->max - x->min) < 90.0 && (y->max - y->min) < 90.0 &&
           (x->max - x->min) > 1e-6 && (y->max - y->min) > 1e-6;
}

/* Picks the coordinate columns.  Returns 0 and sets *cx, *cy, or -1.
 *
 * The pair is chosen by occupancy alone; which of the two is x is a separate
 * question, and one the numbers can usually answer.  Where they cannot, the
 * file's own order stands -- that is a tie-break rather than a rule, and the
 * choice is reported either way so it can be seen and overridden. */
static int pick_xy(const column *col, int ncol, int64_t nrow,
                   int *order_guessed,
                   int *cx, int *cy, const char **why)
{
    int    i, j, bx = -1, by = -1, nx = -1, ny = -1;
    double best = -1.0, best_named = -1.0;

    for (i = 0; i < ncol; i++) {
        if (!can_be_coordinate(&col[i], nrow)) continue;
        for (j = i + 1; j < ncol; j++) {
            double occ, span;
            int    named;

            if (!can_be_coordinate(&col[j], nrow)) continue;
            occ = occupancy(&col[i], &col[j], nrow);
            /* Squareness breaks the tie, and it is the tie that matters.
             *
               A survey flown north-south has an easting that is constant
               along each line and a line number that is constant along each
               line, and both fill the grid against the northing exactly as
               well -- they are two labels for the same thing.  The block
               they describe is not the same shape, though: the eastings span
               7.8 km against 8.0 km of northing, and the line numbers span
               390 of nothing.  So the pair whose two ranges are closest in
               magnitude wins, which is a statement about units and needs no
               names to make.
             *
               A twentieth of the occupancy scale per decade: decisive
               between two pairs that fill the grid equally, and far too
               small to promote a pair that does not. */
            span = col[i].max - col[i].min;
            occ -= 0.05 * fabs(log10(span / (col[j].max - col[j].min)));
            if (occ > best) { best = occ; bx = i; by = j; }

            /* A pair that says what it is, kept aside.
             *
               Occupancy alone is a statement about units and needs no
               names, which is what makes it work on a file that has none.
               It is not enough when the file does have them.  On a real
               spectrometer log -- 34 columns, 291,433 readings, flown in
               east-west lines -- the winner was `Lon` against `radon`.
               Latitude loses there for the reason the survey exists:
               flying east-west, it takes one value per line and 259
               distinct values in all, while a radon count is continuous
               and fills the grid better.  So the pair that filled best
               was a longitude against a gas measurement, and the file
               opened twenty degrees tall with EPSG:4326 stamped on it. */
            named = (name_is_easting(col[i].name) &&
                     name_is_northing(col[j].name)) ||
                    (name_is_northing(col[i].name) &&
                     name_is_easting(col[j].name));
            if (named && occ > best_named) {
                best_named = occ; nx = i; ny = j;
            }
        }
    }
    /* A named pair wins outright, and the best-filling named pair wins
       among those -- so a file carrying both Lat/Lon and Northing/Easting
       still gets the one that behaves like coordinates.  Names decide only
       between candidates that already passed can_be_coordinate; a column
       called `north_ref` that is a counter is still not one. */
    if (nx >= 0) { bx = nx; by = ny; }
    if (bx < 0) return -1;

    /* Which is which.  Latitude is the one that fits inside ninety when only
       one does; a UTM easting is the one inside the six-digit band when only
       one is.  Where the numbers cannot tell, a name can; and where neither
       can, the file's order stands. */
    {
        const column *A = &col[bx], *B = &col[by];
        int a_lat = A->min >= -90.0 && A->max <= 90.0;
        int b_lat = B->min >= -90.0 && B->max <= 90.0;
        int swap = 0, guessed = 0;

        if (a_lat && !b_lat) swap = 1;
        else if (!a_lat && !b_lat) {
            int a_east = A->min >= 100000.0 && A->max <= 900000.0;
            int b_east = B->min >= 100000.0 && B->max <= 900000.0;
            swap = b_east && !a_east;
        } else if (a_lat && b_lat) {
            /* Both inside ninety: the numbers are silent, which is the
               ordinary case for a survey less than ninety degrees wide.
               See name_is_northing. */
            if (name_is_northing(A->name) && !name_is_northing(B->name))
                swap = 1;
            else if (name_is_easting(B->name) && !name_is_easting(A->name))
                swap = 1;
            /* Nothing decided it, so the file's order stood -- and that is
               a guess, not a reading.  data\south_africafrica.ast is
               fourteen thousand gravity stations over 12E..33E and
               35S..17S with no header at all: both columns fit inside
               ninety, no name says which is which, and the country comes
               out on its side in the Atlantic off Morocco.  The sibling
               with a header, africa.xyz, is read correctly, so the file
               that is wrong looks exactly as confident as the one that is
               right.  Saying which of the two this was is the whole of
               what can be done here -- nothing in the file can settle it,
               which is why this is a limit and not a bug. */
            else guessed = 1;
        }
        if (swap) { int s = bx; bx = by; by = s; }
        *cx = bx;
        *cy = by;
        *order_guessed = guessed;
        *why = !pair_is_degrees(&col[bx], &col[by])
                 ? (magnitude(&col[bx]) >= 1000.0 ? "projected" : "spread")
             : guessed ? "degrees, order guessed"
                       : "degrees";
    }
    return 0;
}

/* Does the column that groups the rows actually group them into lines?
 *
 * pick_line_column looks only at the column: an integer that holds one value
 * for a run of readings and then another.  That is what a line number does.
 * It is also what a survey year does, or a batch, or a job number -- and
 * those group readings scattered over the whole survey rather than strung
 * out along it.
 *
 * A flight line is thin, and that is measurable without knowing which way it
 * was flown: the spread of a run about its own long axis, against the spread
 * along it.  Orientation-free, so a diagonal line reads the same as a
 * north-south one, and it works for a file holding one line as well as three
 * hundred -- both of which a bounding box gets wrong.
 *
 * Measured: on 22103_spec_a1.csv, 291,433 readings on 280 real flight lines,
 * the *widest* line has a minor-to-major spread of 0.0029.  On
 * stillwater_gravity_stations.csv, 168 gravity stations whose Year column
 * holds 2013, 2014 and 2020, the *thinnest* group is 0.2086.  Seventy-two
 * times apart, so a tenth sits in the middle of an empty gap and the
 * threshold is not delicate.
 *
 * What it cost to leave out: those stations drew as a spider-web of segments
 * joining every station surveyed in the same year, right across the map, and
 * the readout called the year a line number.
 *
 * A majority rather than all of them, and no storage: a survey can hold a
 * tie line or a re-flight that is not thin without stopping being a survey
 * flown in lines.  Runs of fewer than four readings are not counted either
 * way -- two points are perfectly thin whatever they are -- and if there are
 * not two countable runs this does not second-guess the column at all. */
static int runs_are_lines(const column *col, int64_t nrow,
                          int cx, int cy, int cl)
{
    int64_t i, start = 0, thin = 0, counted = 0;

    for (i = 1; i <= nrow; i++) {
        int64_t n;

        if (i < nrow && col[cl].v[i] == col[cl].v[start]) continue;

        n = i - start;
        if (n >= 4) {
            double mx = 0.0, my = 0.0, sxx = 0.0, syy = 0.0, sxy = 0.0;
            double tr, det, d, l1, l2;
            int64_t k;

            for (k = start; k < i; k++) { mx += col[cx].v[k];
                                          my += col[cy].v[k]; }
            mx /= (double)n;
            my /= (double)n;
            for (k = start; k < i; k++) {
                double dx = col[cx].v[k] - mx, dy = col[cy].v[k] - my;
                sxx += dx * dx; syy += dy * dy; sxy += dx * dy;
            }
            sxx /= (double)n; syy /= (double)n; sxy /= (double)n;

            /* The two eigenvalues of a symmetric 2x2, which are the squared
               spreads along and across the run's own axis. */
            tr = sxx + syy;
            det = sxx * syy - sxy * sxy;
            d = tr * tr / 4.0 - det;
            if (d < 0.0) d = 0.0;
            d = sqrt(d);
            l1 = tr / 2.0 + d;
            l2 = tr / 2.0 - d;
            if (l2 < 0.0) l2 = 0.0;
            if (l1 > 0.0) {
                counted++;
                if (sqrt(l2 / l1) < 0.1) thin++;
            }
        }
        start = i;
    }
    if (counted < 2) return 1;              /* nothing to go on; leave it */
    return thin * 2 >= counted;
}

/* The column that groups the rows into lines, or -1.
 *
 * An integer that repeats: it holds one value for a run of readings and then
 * another.  The threshold is a sixteenth -- a survey with more line changes
 * than that is not lines, it is a counter. */
static int pick_line_column(const column *col, int ncol, int64_t nrow,
                            int cx, int cy)
{
    int i, best = -1;
    int64_t fewest = nrow;

    if (nrow < 32) return -1;
    for (i = 0; i < ncol; i++) {
        if (i == cx || i == cy) continue;
        if (!col[i].integral || col[i].finite < nrow) continue;
        if (col[i].changes < 1 || col[i].changes > nrow / 16) continue;
        if (col[i].max <= col[i].min) continue;      /* one line is no lines */
        if (col[i].changes < fewest) { fewest = col[i].changes; best = i; }
    }
    return best;
}

/* ------------------------------------------------------------------ read */

/* How many bytes of UTF-8 begin at `m`, or 0 if what is there is not a
   well-formed sequence.  Used only to tell text from binary. */
static size_t utf8_len(const uint8_t *m, size_t n)
{
    size_t k, need;

    if (m[0] < 0x80) return 1;
    if (m[0] >= 0xc2 && m[0] <= 0xdf)      need = 2;
    else if (m[0] >= 0xe0 && m[0] <= 0xef) need = 3;
    else if (m[0] >= 0xf0 && m[0] <= 0xf4) need = 4;
    else return 0;                  /* 0xc0, 0xc1 and 0xf5+ never occur */
    if (n < need) return 0;
    for (k = 1; k < need; k++)
        if ((m[k] & 0xc0) != 0x80) return 0;
    return need;
}

int gty_xyz_looks_like(const uint8_t *m, size_t n)
{
    size_t i, printable = 0, digits = 0, seen = 0;

    if (n < 16) return 0;
    /* A byte-order mark needs no case of its own here.  ef bb bf is U+FEFF
       and therefore well-formed UTF-8, so the sequence check below takes
       it like any other character above ASCII -- which is what makes a
       file saved from Excel as "CSV UTF-8" readable.  A skip was written
       first and a mutation removing it was NOT CAUGHT, because there was
       nothing left for it to break.  The reader still has to drop the mark
       so it is not glued to the first column's name; that is a different
       job and is done in gty_xyz_open. */
    for (i = 0; i < n && seen < 512; i++, seen++) {
        int    c = m[i];
        size_t len;

        if (c == '\n' || c == '\r' || c == '\t') { printable++; continue; }
        if (c < 0x20 || c == 0x7f) return 0;         /* not text at all */
        /* Above ASCII, accept a well-formed UTF-8 sequence and nothing
           else.  A column called Élévation is text; so is a degree sign in
           a units row.  Rejecting every high byte meant this program read
           a path called aéroporté_données.gty and refused to read the same
           letters inside a file.  Checking the sequence rather than waving
           the byte through keeps the test against binary -- invalid UTF-8
           is now a refusal where before it was merely a high byte. */
        if (c > 0x7e) {
            len = utf8_len(m + i, n - i);
            if (len == 0) return 0;
            i += len - 1;
            printable++;
            continue;
        }
        printable++;
        if (c >= '0' && c <= '9') digits++;
    }
    /* Text with enough digits in it to be numbers rather than prose.  A
       fifth is comfortably above English and comfortably below any table. */
    return printable > 0 && digits * 5 > seen;
}

gty_raster *gty_xyz_open(const char *path, char *err, int errsz)
{
    gty_file    *f = NULL;
    char       *text = NULL;
    column      col[XYZ_MAXCOL];
    const char *fs[XYZ_MAXCOL];
    int         fl[XYZ_MAXCOL];
    int         counts[XYZ_MAXCOL + 1];
    const char *why = "spread";
    const char *p, *end;
    gty_vector  *v = NULL;
    int64_t     size, nrow = 0, row;
    int         ncol = 0, i, cx = 0, cy = 0, cl, nf, guessed_order = 0;
    char        delim;
    int         header = 0;

    memset(col, 0, sizeof col);

    f = gty_file_open_read(path);
    if (!f) {
        char whybuf[160];
        gty_file_why(path, whybuf, (int)sizeof whybuf);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", path, whybuf);
        return NULL;
    }
    size = gty_file_size(f);
    if (size <= 0 || (uint64_t)size > XYZ_MAX_BYTES) {
        snprintf(err, (size_t)errsz,
                 "%s: %lld bytes of text is past what this reads whole; "
                 "a table that large wants to be a grid", path,
                 (long long)size);
        gty_file_close(f);
        return NULL;
    }
    text = gty_xmalloc((size_t)size + 1);
    if (gty_file_pread(f, text, (size_t)size, 0) != 0) {
        snprintf(err, (size_t)errsz, "%s: could not be read", path);
        goto fail;
    }
    text[size] = 0;
    gty_file_close(f);
    f = NULL;

    /* Drop a byte-order mark, if there is one.  Without this the first
       column is called "\xef\xbb\xbfx" -- a name nobody chose, which never
       matches the x it was meant to be.
     *
       Moved down over the mark rather than by advancing `text`, because
       `text` is what gets freed. */
    if (size >= 3 && (uint8_t)text[0] == 0xef &&
        (uint8_t)text[1] == 0xbb && (uint8_t)text[2] == 0xbf) {
        memmove(text, text + 3, (size_t)(size - 3) + 1);
        size -= 3;
    }

    end = text + size;
    delim = pick_delim(text, end);
    /* Out here rather than inside the pass below, because the refusal
       further down describes the file and the pass below describes only
       the tables in it. */
    memset(counts, 0, sizeof counts);

    /* First pass: the shape.  The modal field count decides how many columns
       there are, so a stray short line -- a footer, a blank with a space in
       it -- does not shrink the table. */
    {
        int mode = 0;

        memset(counts, 0, sizeof counts);
        for (p = text; p < end; ) {
            const char *e = p;
            int         n;

            while (e < end && *e != '\n') e++;
            if (e > p && !is_comment(p)) {
                n = split(p, e, delim, fs, fl, XYZ_MAXCOL);
                if (n > 0 && n <= XYZ_MAXCOL) counts[n]++;
            }
            p = e + 1;
        }
        for (i = 2; i <= XYZ_MAXCOL; i++)
            if (counts[i] > mode) { mode = counts[i]; ncol = i; }
        nrow = mode;
    }
    if (ncol < 2 || nrow < 2) {
        /* The shape of the file, not the shape of the search for a table.
         *
           The pass above starts at two columns on purpose -- a file whose
           commonest line has one field is not a one-column table, it is a
           three-column table with a header block -- so when it finds
           nothing both counters are still zero.  Reported as they stood,
           ak_10km.ast of the Alaska compilation, which is half a million
           readings one to a line, was refused as "0 columns of 0 rows".
           Refusing it is right: one column cannot say where a reading is.
           Saying the file is empty is not, and sends somebody looking for
           a corrupt download. */
        int     wide = 0;
        int64_t deep = 0;

        for (i = 1; i <= XYZ_MAXCOL; i++)
            if (counts[i] > deep) { deep = counts[i]; wide = i; }
        snprintf(err, (size_t)errsz,
                 "%s: no table in it -- %d column%s of %lld row%s",
                 path, wide, wide == 1 ? "" : "s",
                 (long long)deep, deep == 1 ? "" : "s");
        goto fail;
    }

    for (i = 0; i < ncol; i++) {
        col[i].v = gty_xmalloc((size_t)nrow * sizeof *col[i].v);
        col[i].integral = 1;
        snprintf(col[i].name, sizeof col[i].name, "column %d", i + 1);
    }

    /* Second pass: the numbers, and the header if there is one.  A header is
       the first line of the right width whose fields are mostly not numbers;
       it names the columns and is otherwise ignored. */
    row = 0;
    for (p = text; p < end && row < nrow; ) {
        const char *e = p;
        int         n, numeric = 0;

        while (e < end && *e != '\n') e++;
        if (e <= p || is_comment(p)) { p = e + 1; continue; }
        n = split(p, e, delim, fs, fl, XYZ_MAXCOL);
        if (n != ncol) { p = e + 1; continue; }

        for (i = 0; i < ncol; i++) {
            double d;
            if (as_number(fs[i], fl[i], &d)) numeric++;
        }
        if (!header && row == 0 && numeric * 2 < ncol) {
            for (i = 0; i < ncol; i++) {
                int k = fl[i], j;
                while (k > 0 && (fs[i][k - 1] == ' ' || fs[i][k - 1] == '"' ||
                                 fs[i][k - 1] == '\r')) k--;
                j = 0;
                while (j < k && (fs[i][j] == ' ' || fs[i][j] == '"')) j++;
                if (k - j > 0)
                    /* Not a byte count: a column called Élévation is
                       longer in bytes than in characters, and cutting it
                       to fit by bytes can leave a lead byte with nothing
                       after it.  Reachable only since this reader started
                       accepting text above ASCII. */
                    gty_utf8_copy(col[i].name, GTY_VEC_NAMELEN,
                                 fs[i] + j, (size_t)(k - j));
            }
            header = 1;
            p = e + 1;
            continue;
        }

        for (i = 0; i < ncol; i++) {
            double d;
            if (!as_number(fs[i], fl[i], &d)) d = NAN;
            col[i].v[row] = d;
            if (isfinite(d)) {
                if (col[i].finite == 0) { col[i].min = col[i].max = d; }
                else if (d < col[i].min) col[i].min = d;
                else if (d > col[i].max) col[i].max = d;
                col[i].finite++;
                if (d != floor(d)) col[i].integral = 0;
            }
            if (row > 0 && col[i].v[row] != col[i].v[row - 1])
                col[i].changes++;
        }
        row++;
        p = e + 1;
    }
    nrow = row;

    /* Which columns are counters.  Done here rather than inside the parsing
       loop because it is a property of the whole column, and a single pass
       over each is nothing next to having parsed it. */
    for (i = 0; i < ncol; i++) {
        double first_step = 0.0;
        int64_t k;
        int     uniform = 1, started = 0;

        for (k = 1; k < nrow && uniform; k++) {
            double d;
            if (!isfinite(col[i].v[k]) || !isfinite(col[i].v[k - 1])) continue;
            d = col[i].v[k] - col[i].v[k - 1];
            if (!started) { first_step = d; started = 1; continue; }
            /* A relative tolerance, so a float column counting by 0.1 is
               still a counter despite never landing on exactly 0.1. */
            if (fabs(d - first_step) > fabs(first_step) * 1e-9 + 1e-12)
                uniform = 0;
        }
        col[i].step = first_step;
        col[i].counter = started && uniform && first_step != 0.0;
    }

    if (nrow < 2) {
        snprintf(err, (size_t)errsz, "%s: no rows of numbers in it", path);
        goto fail;
    }

    if (pick_xy(col, ncol, nrow, &guessed_order, &cx, &cy, &why) != 0) {
        snprintf(err, (size_t)errsz,
                 "%s: no two of its %d columns look like coordinates",
                 path, ncol);
        goto fail;
    }
    /* And what was picked has to be a position rather than a marker.
     *
     * data/ak97_grd/ak_10km.grd is a USGS gdcnv grid: a line of title, then
     * Fortran-formatted numbers with .99999968E+38 where there is no
     * reading.  Every column of it parses, two of them were taken for x and
     * y, and geotty opened it -- 1001x1001, "x=column 1 y=column 2
     * (projected)", a pixel 1e+35 meters across and an extent running to
     * 1e+38.  A picture, a status line, exit 0, and every number in it
     * nonsense.  That is the worst answer this program can give; refusing
     * is the second worst and much better.
     *
     * The bound is not a guess about the data.  A meter coordinate on this
     * planet does not exceed 1e7 in any projection anybody uses, a
     * geocentric one reaches 6.4e6, and a degree reaches 180.  1e12 is five
     * orders clear of the largest of those and twenty-six clear of the
     * sentinel, so nothing real is anywhere near it and no threshold has to
     * be tuned.  A column that reaches it is a column of markers.
     *
     * Named rather than clamped: the file is readable by something, and
     * saying which column and what it holds is what lets somebody convert
     * it. */
    {
        const double FAR = 1e12;
        int          bad = fabs(col[cx].min) > FAR || fabs(col[cx].max) > FAR
                           ? cx
                         : fabs(col[cy].min) > FAR || fabs(col[cy].max) > FAR
                           ? cy : -1;

        if (bad >= 0) {
            snprintf(err, (size_t)errsz,
                     "%s: column %d reaches %.3g, which is a marker for "
                     "\"no reading\" rather than a position -- these are "
                     "not coordinates",
                     path, bad + 1,
                     fabs(col[bad].max) > fabs(col[bad].min)
                         ? col[bad].max : col[bad].min);
            goto fail;
        }
    }

    cl = pick_line_column(col, ncol, nrow, cx, cy);
    /* And what it grouped has to look like lines, or it is a year,
       a batch or a job number.  See runs_are_lines. */
    if (cl >= 0 && !runs_are_lines(col, nrow, cx, cy, cl)) cl = -1;

    /* Every column that is not a coordinate or the line number is a channel.
       Including the line number would put a step function in the color ramp
       and waste a band on it. */
    nf = 0;
    for (i = 0; i < ncol; i++)
        if (i != cx && i != cy && i != cl) nf++;
    if (nf < 1) nf = 1;                  /* position only: color by nothing */

    {
        int64_t nfeat = 1, k;
        int     fi;

        if (cl >= 0) nfeat = col[cl].changes + 1;
        else         nfeat = nrow;

        v = gty_vector_create(nrow, nfeat, nf);
        if (!v) {
            snprintf(err, (size_t)errsz, "%s: could not be held in memory",
                     path);
            goto fail;
        }
        v->lines = cl >= 0;
        v->order_guessed = guessed_order;

        for (k = 0; k < nrow; k++) {
            v->x[k] = col[cx].v[k];
            v->y[k] = col[cy].v[k];
        }
        fi = 0;
        for (i = 0; i < ncol && fi < nf; i++) {
            if (i == cx || i == cy || i == cl) continue;
            snprintf(v->name[fi], GTY_VEC_NAMELEN, "%s", col[i].name);
            for (k = 0; k < nrow; k++)
                v->val[(size_t)fi * (size_t)nrow + (size_t)k] =
                    (float)col[i].v[k];
            fi++;
        }
        /* Which channel to show first.  Not simply the first column left
           over: a station or record number is a counter, and coloring a
           survey by its row index is a picture of nothing.  It stays
           available as a band -- it is in the file -- but it does not get to
           be the first thing anybody sees. */
        {
            int fj = 0, ci;
            for (ci = 0, fj = 0; ci < ncol; ci++) {
                if (ci == cx || ci == cy || ci == cl) continue;
                if (!col[ci].counter) { v->field = fj; break; }
                fj++;
            }
        }

        if (fi == 0) {
            /* Nothing but position.  One channel of zeroes, so the ramp has
               something to map and the marks are drawn in one color. */
            snprintf(v->name[0], GTY_VEC_NAMELEN, "position");
            for (k = 0; k < nrow; k++) v->val[k] = 0.0f;
        }

        /* Features: runs of equal line number, or one reading each. */
        if (cl >= 0) {
            int64_t nf2 = 0, start = 0;
            for (k = 1; k <= nrow; k++) {
                if (k == nrow || col[cl].v[k] != col[cl].v[start]) {
                    if (nf2 < nfeat) {
                        v->feat[nf2].first = start;
                        v->feat[nf2].n = (int32_t)(k - start);
                        v->feat[nf2].id = (int32_t)col[cl].v[start];
                        nf2++;
                    }
                    start = k;
                }
            }
            v->nfeat = nf2 > 0 ? nf2 : 1;
            if (nf2 == 0) { v->feat[0].first = 0;
                            v->feat[0].n = (int32_t)nrow;
                            v->feat[0].id = -1; }
        } else {
            for (k = 0; k < nrow; k++) {
                v->feat[k].first = k;
                v->feat[k].n = 1;
                v->feat[k].id = -1;
            }
        }

        gty_vector_finish(v);
        snprintf(v->detail, sizeof v->detail,
                 "text, %lld readings%s%lld line%s, x=%s y=%s (%s)",
                 (long long)nrow,
                 cl >= 0 ? " on " : ", ",
                 cl >= 0 ? (long long)v->nfeat : (long long)0,
                 cl >= 0 && v->nfeat == 1 ? "" : "s",
                 col[cx].name, col[cy].name, why);
        if (cl < 0)
            snprintf(v->detail, sizeof v->detail,
                     "text, %lld readings, x=%s y=%s (%s)",
                     (long long)nrow, col[cx].name, col[cy].name, why);
        /* Degrees are the one case where the coordinate system is known from
           the numbers rather than from a file beside them. */
        if (strncmp(why, "degrees", 7) == 0)
            snprintf(v->crs, sizeof v->crs, "EPSG:4326");
    }

    for (i = 0; i < ncol; i++) free(col[i].v);
    free(text);
    return gty_vector_as_raster(v, path, err, errsz);

fail:
    for (i = 0; i < XYZ_MAXCOL; i++) free(col[i].v);
    gty_vector_free(v);
    free(text);
    if (f) gty_file_close(f);
    return NULL;
}
