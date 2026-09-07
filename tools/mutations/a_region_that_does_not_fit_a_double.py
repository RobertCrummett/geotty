"""app.c -- a selection whose corners are finite and whose size is not.

`:region 1e308 1e308 -1e308 -1e308` is four finite doubles, so parse_double
is right to take them; the box they describe is 2e308 samples wide, which is
not a double at all.  The status line came out

    -- REGION --  4000000000000000068864258386945819315324351300052955929...
    nothing inside  inf x inf km   a z o v

-- sixty-three digits of a number nobody asked for, a size of infinity, and
117 columns of it in a window that shows 78.  The rule the rest of the file
already keeps for values read off a disk, that an infinity is not a
measurement, had no site on the one path that takes coordinates by hand.

The mutation removes the bound.  A run that does not catch it is a run in
which the selection can still be given a size the arithmetic cannot hold.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('a region far outside the raster was taken',
     '''                {
                    double mw = (double)a->raster->width;
                    double mh = (double)a->raster->height;

                    if (rx0 < -mw || rx0 > 2.0 * mw ||
                        rx1 < -mw || rx1 > 2.0 * mw ||
                        ry0 < -mh || ry0 > 2.0 * mh ||
                        ry1 < -mh || ry1 > 2.0 * mh) {''',
     '''                {
                    double mw = (double)a->raster->width;
                    double mh = (double)a->raster->height;

                    if (0 && (rx0 < -mw || rx0 > 2.0 * mw ||
                        rx1 < -mw || rx1 > 2.0 * mw ||
                        ry0 < -mh || ry0 > 2.0 * mh ||
                        ry1 < -mh || ry1 > 2.0 * mh)) {'''),
]
