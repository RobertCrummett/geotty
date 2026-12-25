"""gdb.c -- the log counts bands the way the reader of it does.

Everything a user types and reads numbers bands from one.  app.c states the
rule where :band applies it -- "bands are numbered from one on the command
line and in this command, because that is what every other tool does" -- and
the log printed the raster's own index instead.

Found by turning logging on over a real workflow: 22103_mag_a1.gdb at
final_mag logged

    gdb: gridded band 23 (final_mag) into 2048x1505, 405175 cells carry data
    status: band 24 of 24, final_mag

so the one line naming what had just been read disagreed with every other
line about which band it was.  The channel name beside it is what kept this
from being ambiguous, and is also why it went unnoticed.

Both call sites are mutated, because the second is the one nobody sees
until something has gone wrong -- a channel that cannot be gridded is
reported by number, and by then the number is all there is.
"""
SOURCE = 'src/data/gdb.c'
SUITE = 'gdb'
MUTATIONS = [
    ('the raster index again, so the log disagrees with the status line',
     '           band + 1, g->chans[chan].name, (long long)w, (long long)h,',
     '           band, g->chans[chan].name, (long long)w, (long long)h,'),

    ('and on the failure path, where the number is all there is',
     '        gty_log("gdb: cannot grid band %d: %s", band + 1, err);',
     '        gty_log("gdb: cannot grid band %d: %s", band, err);',
     'Nothing reaches it.  build_grid fails in two places and both are out '
     'of memory -- "not enough memory for a %lldx%lld grid" and "not enough '
     'memory for the overviews" -- so a test would have to make an '
     'allocation fail, which needs a shim this tree does not have and which '
     'would be a larger thing than the line it checks.  Corrected with its '
     'neighbor because the two are one sentence about numbering, and named '
     'here rather than left looking covered: it is the path where the number '
     'is all the reader gets, and the only one nobody can watch.'),
]
