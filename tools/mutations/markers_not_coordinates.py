"""xyz.c -- a column of "no reading" markers is not a column of coordinates.

data/ak97_grd/ak_10km.grd is a USGS gdcnv grid: a line of title, then
Fortran-formatted numbers with .99999968E+38 wherever there is no reading.
Every column parses as a number, two were taken for x and y, and geotty opened
it -- 1001x1001, `:info` reporting "x=column 1 y=column 2 (projected)", a
pixel 1e+35 meters across, an extent running to 1e+38, a picture, a status
line and exit 0.  Every number in it nonsense, and nothing said so.  That is
the worst answer this program can give; refusing is the second worst and
much better.

Found by opening every raster in data/ and reading the ranges and positions
off the status lines.  Two files showed a coordinate of 5e37 and nothing
else in the tree did.

The bound is not tuned and does not need to be.  A meter coordinate on this
planet does not pass 1e7 in any projection anybody uses, a geocentric one
reaches 6.4e6, and a degree reaches 180.  1e12 is five orders clear of the
largest of those and twenty-six clear of the sentinel, so no real file is
anywhere near the line.  That is why the third mutation below -- moving the
bound down to where real coordinates live -- is a mutation and not a
judgment call: nothing between 1e7 and 1e30 is either, and the check may
sit anywhere in that gap.

The narrowness matters as much as the check.  Only the two columns picked as
position are held to it: a *channel* full of markers is ordinary, since an
instrument with gaps in it is still a survey.
"""
SOURCE = 'src/data/xyz.c'
MUTATIONS = [
    ('the bound never applied, so a grid of markers opens as a survey',
     '        if (bad >= 0) {',
     '        if (0) {'),

    ('only x checked, so a marker column reaching y is still a position',
     '                         : fabs(col[cy].min) > FAR || fabs(col[cy].max) > FAR\n'
     '                           ? cy : -1;',
     '                         : -1;',
     'Nothing reaches it, and the reason is worth writing down.  A column '
     'that is mostly one enormous value stops looking like a coordinate '
     'before anything asks how large it is: pick_xy declines it and the '
     'file is refused a step earlier, with "no two of its 3 columns look '
     'like coordinates".  The gdcnv grids carry the marker in the easting '
     'and the northing on the same rows, so the easting half answers for '
     'both, and a fixture with it in the northing alone -- which the test '
     'has -- never reaches this line.  Kept because the two halves are one '
     'statement about a pair of columns, and a bound that held only the '
     'first would be a trap for whoever next changes pick_xy.  Named here '
     'rather than left looking covered.'),

    ('the bound brought down to where real coordinates live',
     '        const double FAR = 1e12;',
     '        const double FAR = 1e5;'),

    ('the refusal made silent about which column and what is in it',
     '                     "%s: column %d reaches %.3g, which is a marker for "\n'
     '                     "\\"no reading\\" rather than a position -- these are "\n'
     '                     "not coordinates",\n'
     '                     path, bad + 1,\n'
     '                     fabs(col[bad].max) > fabs(col[bad].min)\n'
     '                         ? col[bad].max : col[bad].min);',
     '                     "%s: these are not coordinates", path);'),
]
