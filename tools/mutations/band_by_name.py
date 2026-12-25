"""app.c, draw.c -- a band by its name, and the names listed to find it by.

:cmap, :syntax, :gfx and :mode all take a name.  :band took a number alone,
for the command where names are most worth having.

22103_mag_a1.gdb is 24 channels of an airborne magnetic survey.  Its first
five are Line, flight, heading, fid and time; its measurement is final_mag,
the twenty-fourth.  So it opens on a picture of the line number -- a ramp
with the tie lines picked out, carrying no magnetic information at all --
and reaching the data meant knowing the number or pressing Ctrl-N
twenty-three times.  Typing the name it is called by answered "band must be
between 1 and 24".

Exact first and then an unambiguous prefix, which is how a command, a
colormap and a topic are all matched here.  Exact has to win outright, or a
channel whose name begins another's could not be reached: `:band base`
means base and not filtered_base.  Ambiguity is said rather than resolved --
`:band micro` names three of that survey's channels.

And :info lists them, because a name is no use to somebody who cannot see
it.  Naming the band on screen is what a reader wants while looking at it;
finding a different one had no answer at all.

The two that were here about exact-beating-prefix and about ambiguity have
moved to pick_by_name.py, along with the matching itself: :ds and :buffer
take a name the same way now, so the rule is one function and its mutations
belong beside it rather than in three copies.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('a name refused again, with a range nobody asked about',
     '        else if (rest[strspn(rest, "0123456789")]) {',
     '        else if (0) {'),

    ('a name that begins with a digit taken for a number',
     '        else if (rest[strspn(rest, "0123456789")]) {',
     "        else if (rest[0] < '0' || rest[0] > '9') {"),

    ('the refusal made silent about where the names are',
     '                    status(a, "no band called \\"%s\\"  (:i lists them)", rest);',
     '                    status(a, "no band called \\"%s\\"", rest);')
]
