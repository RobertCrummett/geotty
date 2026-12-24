"""draw.c -- the coordinate system, said once when once is all there is.

The :info line is two halves: what the file said, and what this program
made of it.  They earn two fields when a file names a code and geotty resolves
it --

    EPSG:32755  --  UTM 55S

which is most files.  A file that spells its system out instead gives a
name that resolves to itself, and the line said one thing twice:

    WGS 84 / UTM zone 11N  --  WGS 84 / UTM zone 11N

from a Geosoft parameter registry, and a WKT description does the same.
Nothing was wrong behind it; the second field had nothing to add.

Both mutations below are worth having because the fix has two ways to be
wrong, and only one of them looks like a bug.  Dropping the second field
altogether tidies the .gdb line and quietly takes "UTM 55S" off every file
that had a code -- a fix by deletion, which reads as a success everywhere
except where somebody wanted the answer.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('said twice again when the two halves agree',
     '        if (made && strcmp(said, made) != 0) INFO("  %s  --  %s", said, made);\n'
     '        else                                 INFO("  %s", said);',
     '        if (made) INFO("  %s  --  %s", said, made);\n'
     '        else      INFO("  %s", said);'),

    ('the second half dropped from every file, which is a fix by deletion',
     '        if (made && strcmp(said, made) != 0) INFO("  %s  --  %s", said, made);\n'
     '        else                                 INFO("  %s", said);',
     '        (void)made;\n'
     '        INFO("  %s", said);'),
]
