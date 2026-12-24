#include "geo/frame.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define DEG (3.14159265358979323846 / 180.0)

void gty_frame_none(gty_frame *f)
{
    memset(f, 0, sizeof *f);
    f->cs = 1.0;
    f->sn = 0.0;
}

void gty_frame_set(gty_frame *f, double x0, double y0, double rot_deg)
{
    /* Wrapped, so that -370 and 350 are the same frame and the status line
       says something a person recognizes. */
    double r = fmod(rot_deg, 360.0);

    if (r <= -180.0) r += 360.0;
    if (r >   180.0) r -= 360.0;

    f->on  = 1;
    f->x0  = x0;
    f->y0  = y0;
    f->rot = r;
    f->cs  = cos(r * DEG);
    f->sn  = sin(r * DEG);
    if (!f->name[0]) snprintf(f->name, sizeof f->name, "local");
}

void gty_frame_set_bearing(gty_frame *f, double x0, double y0, double bearing)
{
    /* Grid north at bearing B is the +y axis turned B clockwise, which is the
       whole frame turned B counterclockwise negated: rot = -B. */
    gty_frame_set(f, x0, y0, -bearing);
}

void gty_frame_to_local(const gty_frame *f, double x, double y,
                       double *lx, double *ly)
{
    double dx, dy;

    if (!f->on) { *lx = x; *ly = y; return; }
    dx = x - f->x0;
    dy = y - f->y0;
    *lx =  dx * f->cs + dy * f->sn;
    *ly = -dx * f->sn + dy * f->cs;
}

void gty_frame_to_file(const gty_frame *f, double lx, double ly,
                      double *x, double *y)
{
    if (!f->on) { *x = lx; *y = ly; return; }
    *x = f->x0 + lx * f->cs - ly * f->sn;
    *y = f->y0 + lx * f->sn + ly * f->cs;
}
