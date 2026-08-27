"""app.c -- a coordinate reads like a coordinate, and zero has no sign.

Two things a message got wrong about numbers.

%.6g and %g both render a seven-digit northing in scientific notation, and
a northing has seven digits, so every projected survey read

    region from 550000 6.85e+06 to 650000 6.95e+06
    frame origin 603600 6.8956e+06

for places a person would write as 6850000 and 6895600.  Ten figures
instead, which also hides the ulp of drift a world-to-raster round trip
leaves: a corner typed as 442000 reads back as 442000 rather than
441999.99999999994.

And negating an angle that is zero gives negative zero, which %g prints as
"-0".  `:frame rot 0` answered "grid north bearing -0" and `:frame
bearing 0` answered "frame turned -0".  -0.0 == 0.0 is true, which is what
makes that the test; adding 0.0 to it does not clear the sign.

The last mutation is the one worth having.  Stripping every minus sign
fixes "-0" and makes rot and bearing indistinguishable -- which is the one
thing those two commands exist to keep apart, and the manual says so: "the
sign is the thing that gets got wrong ... each command says the other back
to you so a wrong sign shows up immediately rather than as a tilted map."
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('six figures again, so a northing goes exponential',
     '                status(a, "%s from %.10g %.10g to %.10g %.10g",',
     '                status(a, "%s from %.6g %.6g to %.6g %.6g",'),

    ('the frame origin likewise',
     '            status(a, "frame origin %.10g %.10g", v, v2);',
     '            status(a, "frame origin %g %g", v, v2);'),

    ('negative zero back in the bearing',
     '    return x == 0.0 ? 0.0 : x;',
     '    return x;'),

    ('every minus stripped, which loses the sign rot and bearing differ by',
     '    return x == 0.0 ? 0.0 : x;',
     '    return x < 0.0 ? -x : x;'),
]
