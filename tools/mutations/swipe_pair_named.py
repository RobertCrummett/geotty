"""app.c -- a switch under a swipe says which two it is now comparing.

With three or more datasets the swipe's pair is the current one and the
next, wrapping, so tab changes it.  The line said only where you had moved
to -- "2/3 eagle_rad_equiv_u.ers" -- while the picture had stopped being
th against u and become u against k.

Nothing else on screen carried it.  The swipe's status line names the side
the cursor is on, because that is where the value came from, so one name is
all it has room to mean.  A difference needs none of this: its own line
reads "u.ers - k.ers" and re-pairs with the switch, so the pair is on
screen for as long as the difference lasts.

:swipe, :swipe on and :swipe? all answer with the pair -- checked, all
three name it correctly after a switch -- so it could always be asked for.
It was only never volunteered.

The third mutation is the one that matters: naming a pair on every switch
puts a bar and a second filename on a line that is about one dataset, in
the ordinary case where there is no composite at all.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the pair not named again, so tab re-pairs in silence',
     '        else if (a->swipe && a->nds > 1)\n'
     '            status(a, "%d/%d  %s | %s", a->cur + 1, a->nds,',
     '        else if (0 && a->swipe && a->nds > 1)\n'
     '            status(a, "%d/%d  %s | %s", a->cur + 1, a->nds,'),

    ('the wrong half named, so it reads as paired with itself',
     '            status(a, "%d/%d  %s | %s", a->cur + 1, a->nds,\n'
     '                   a->raster->name, a->ds[swipe_other(a)].raster->name);',
     '            status(a, "%d/%d  %s | %s", a->cur + 1, a->nds,\n'
     '                   a->raster->name, a->raster->name);'),

    ('a pair named on every switch, composite or not',
     '        else if (a->swipe && a->nds > 1)\n'
     '            status(a, "%d/%d  %s | %s", a->cur + 1, a->nds,',
     '        else if (a->nds > 1)\n'
     '            status(a, "%d/%d  %s | %s", a->cur + 1, a->nds,'),
]
