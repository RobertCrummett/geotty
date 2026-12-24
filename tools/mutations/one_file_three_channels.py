"""app.c -- one file opened three times is opened three times.

Most radiometric grids ship potassium, thorium and uranium as three bands
of one file, and a ready-made ternary image arrives the same way --
data/arizona/AZ_SE_ternary.tif is 4629x4658 in three uint8 bands.
:ternary composes three *datasets*, so the way to see one of those is to
open the file three times and turn each copy to its own band.  It works;
the ternary topic did not say so, and now does.

The risk the test is really about is sharing.  Three datasets naming one
path could reasonably have been one raster behind three slots -- it is the
obvious economy, the paths are equal and the tiles are the same tiles --
and then setting a band on the second sets it on all three.  What that
draws is a ternary of one channel repeated, which reads as a gray picture
rather than as a bug: nothing errors, nothing is refused, and the only
evidence is that the readout says the same number three times.

Checked on the real file before it was written down: bands 1, 2 and 3 read
160, 112 and 88 at one point, and the ternary readout says 208 / 176 / 152
at its own.  Three numbers, three bands.

It is caught as a crash -- 0xC0000374, heap corruption -- as well as by the
three pointer checks, because a shared raster is closed three times on the
way out.  That is the honest description and it is worth writing down: the
double free is the loud half of the fault and the gray picture is the quiet
half, and only the quiet half is what a user would ever see.  The pointer
checks are in the test so that the quiet half has its own witness rather
than resting on the allocator noticing.

One mutation, and it is the one that matters: every slot pointed at the
first raster, which is the economy somebody would reach for.  A second was
drafted -- "the band set on every dataset at once" -- and thrown away
rather than kept: its anchor was in raster.c, not here, and what it
actually did was add a statement that changes nothing.  A mutation that
mutates nothing passes and proves nothing, which is worse than not having
written it.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('every slot pointed at the first raster, so one band is drawn thrice',
     '        d->raster = gty_raster_open(paths[i], err, errsz);',
     '        d->raster = i > 0 ? a->ds[0].raster\n'
     '                          : gty_raster_open(paths[i], err, errsz);'),

]
