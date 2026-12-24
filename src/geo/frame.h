/* frame.h -- a local coordinate frame: shifted origin, turned axes.
 *
 * Survey data is very often worked in a system that is not the one the file
 * is written in.  A grid is laid out along the flight lines rather than along
 * north; a mine grid has its own origin a few kilometers from anything the
 * projection knows about; a local scheme is meters east and north of a peg
 * somebody drove in.  The raster is still in its own projection and stays
 * there -- what changes is the numbers a person reads and the lines they want
 * drawn over the picture.
 *
 * So this is deliberately not a projection.  It is the last step after one: a
 * rigid motion of the plane, applied to already-projected coordinates.  Two
 * numbers for where the origin is and one for how far the axes are turned,
 * which is the whole of what a local survey grid is.  Anything that needs a
 * different ellipsoid or a different developable surface is a projection and
 * belongs in proj.h.
 *
 * The angle is degrees counterclockwise from the file's own +x axis, which for
 * a north-up projected raster is east.  A survey quoting its grid north as a
 * bearing is quoting 90 minus this, and gty_frame_set_bearing takes it that
 * way round so nobody has to do the subtraction in their head at the point
 * where getting it wrong is a rotated map.
 */
#ifndef GTY_FRAME_H
#define GTY_FRAME_H

typedef struct {
    int    on;          /* 0: the file's own coordinates, untouched     */
    double x0, y0;      /* where the local origin is, in file coordinates */
    double rot;         /* degrees the axes are turned, counterclockwise   */
    double cs, sn;      /* cos and sin of rot, so a pixel loop does not
                           recompute them                               */
    char   name[32];    /* what to call it on the status line           */
} gty_frame;

/* The identity: no origin shift, no rotation, `on` clear.  A frame in this
   state passes coordinates through unchanged, so callers do not need a
   separate path for "no local frame". */
void gty_frame_none(gty_frame *f);

/* Origin in file coordinates, rotation in degrees counterclockwise. */
void gty_frame_set(gty_frame *f, double x0, double y0, double rot_deg);

/* The same, with the rotation given as the bearing of the local +y axis --
   grid north -- clockwise from the file's +y.  This is how a survey states
   it, and it is 90 degrees away from the other convention in the direction
   that is easy to get backward. */
void gty_frame_set_bearing(gty_frame *f, double x0, double y0, double bearing);

/* File coordinates to local and back.  Exact inverses of each other to
   within rounding, which is what makes reading a position off the screen and
   typing it back in land in the same place. */
void gty_frame_to_local(const gty_frame *f, double x, double y,
                       double *lx, double *ly);
void gty_frame_to_file(const gty_frame *f, double lx, double ly,
                      double *x, double *y);

#endif /* GTY_FRAME_H */
