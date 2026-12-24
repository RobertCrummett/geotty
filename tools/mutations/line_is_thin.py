"""xyz.c -- a column that repeats is only a line number if it groups lines.

pick_line_column looks at the column alone: an integer holding one value for
a run of readings and then another.  That is what a line number does.  It is
also what a survey year does, or a batch, or a job number -- and each of
those groups readings scattered over the whole survey rather than strung out
along it.

Found on stillwater_gravity_stations.csv, 168 published gravity stations
whose Year column holds 2013, 2014 and 2020.  geotty called them three flight
lines, the readout said "line 2020", and the picture was a spider-web of
segments joining every station surveyed in the same year right across the
map: 22,475 lit pixels at 800x500, of which 16,241 were those segments.  The
markers were untouched -- mark_radius depends on the zoom alone -- so 72 per
cent of what was drawn meant nothing.

A flight line is thin, measured about its own long axis so the answer does
not depend on which way it was flown, and so that one line in a file reads
the same as three hundred.  A bounding box gets both of those wrong.

    22103_spec_a1.csv    291,433 readings, 280 real lines
                         widest line, minor/major spread   0.0029
    stillwater           168 stations, Year in 3 values
                         thinnest group, minor/major spread 0.2086

Seventy-two times apart, so a tenth sits in the middle of an empty gap.
Every other delimited file in the tree keeps the answer it had: geodawn's
259 lines, survey.csv's 24, survey_lines.csv's 40, and no lines for the
iowa, adirondack and gravity_stations files that never had any.
"""
SOURCE = 'src/data/xyz.c'
MUTATIONS = [
    ('the shape never checked, so a year is a flight line again',
     '    if (cl >= 0 && !runs_are_lines(col, nrow, cx, cy, cl)) cl = -1;',
     '    if (0 && cl >= 0 && !runs_are_lines(col, nrow, cx, cy, cl)) cl = -1;'),

    ('every grouping called too fat, so real flight lines become points',
     '    if (counted < 2) return 1;              /* nothing to go on; leave it */\n'
     '    return thin * 2 >= counted;',
     '    if (counted < 2) return 1;              /* nothing to go on; leave it */\n'
     '    return 0;'),

    ('the threshold loose enough to let a year through',
     '                if (sqrt(l2 / l1) < 0.1) thin++;',
     '                if (sqrt(l2 / l1) < 0.5) thin++;'),

    ('the spread taken along the run instead of across it',
     '                if (sqrt(l2 / l1) < 0.1) thin++;',
     '                if (sqrt(l1 / l2) < 0.1) thin++;'),

    ('short runs counted, where two points are perfectly thin whatever '
     'they are',
     '        if (n >= 4) {',
     '        if (n >= 1) {',
     'Removing the guard makes a run of one or two readings count as '
     'perfectly thin -- two points lie on a line exactly -- but it changes '
     'no answer here.  Where every run is short, counted stays under two '
     'and the column is left alone either way; where every run is long, the '
     'guard never fires.  Only a file mixing many two-point runs with a few '
     'fat ones separates them, and inventing one would be a fixture built '
     'to catch a mutation rather than a survey anybody has.  Every '
     'delimited file in the tree gives the same answer with the guard and '
     'without it.'),
]
