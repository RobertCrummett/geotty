"""raster.c -- a TIFF that a shell re-encoded on its way down a pipe.

Windows PowerShell 5 decodes what one native program pipes to the next and
encodes it again, so a TIFF arrives behind a UTF-8 byte-order mark.  The
refusal names the shell, because the converter on the left of the bar just
worked and offering it again sends the reader round a loop.
"""
SOURCE = 'src/data/raster.c'
# The third of these is only reachable down a real pipe, which the suite
# cannot give itself; exitcheck.ps1 can.
VERIFY = 'tools\\exitcheck.ps1'
MUTATIONS = [
    ('a little-endian TIFF behind a mark offered the converter again',
     '        { "\\xef\\xbb\\xbfII",       5, "a TIFF",               ADV_REENCODED },',
     '        { "\\xef\\xbb\\xbfII",       5, "a TIFF",               ADV_GDAL },'),
    ('a big-endian one not recognised at all',
     '        { "\\xef\\xbb\\xbfMM",       5, "a TIFF",               ADV_REENCODED },',
     '        { "\\xef\\xbb\\xbfMN",       5, "a TIFF",               ADV_REENCODED },'),
    # Standard input has no name to hand to another program.
    ('advice that names the dash as a file',
     '        const char *in = strcmp(path, "-") == 0 ? "FILE" : path;',
     '        const char *in = path;'),
]
