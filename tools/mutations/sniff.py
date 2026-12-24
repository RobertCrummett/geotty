"""raster.c -- what a file is, and what to say when it is not one we read.

Every file opened goes through here, and the part worth mutating is not the
dispatch -- a reader that stops being tried fails loudly in a dozen suites
-- but the table that names a refusal.  Naming it wrongly is silent: the
file is refused either way, and only the sentence changes.  A sentence is
the whole of what somebody gets, so it is the whole of what is being
tested.

test_sniff_names_what_it_found in test_tiff.c is the fixture: a table of
first bytes, the word the message must contain, and the remedy it must
offer.
"""
SOURCE = 'src/data/raster.c'
MUTATIONS = [
    # A survey leaves a spreadsheet as UTF-16 by two ordinary routes: `>`
    # in Windows PowerShell, and Excel's "Unicode Text (*.txt)".  Both used
    # to be told "it starts ff fe" and offered gdal_translate, which is the
    # wrong tool for a file that is already a table -- the remedy is to
    # save it again.  The advice is only true because a UTF-8 table with a
    # mark on the front now reads; before that it sent somebody in a circle.
    ('UTF-16 text left to the generic advice',
     '''        { "\\xff\\xfe",             2, "text in UTF-16",          ADV_UTF16 },
        { "\\xfe\\xff",             2, "text in UTF-16",          ADV_UTF16 },''',
     ''),

    # An archive is not converted, it is unpacked, and saying "gdal_translate"
    # at a zip sends somebody to run a tool that will also refuse it.
    ('an archive offered a converter rather than unpacking',
     "        { \"PK\\x03\\x04\",         4, \"a zip archive\",            ADV_UNPACK },",
     "        { \"PK\\x03\\x04\",         4, \"a zip archive\",            ADV_GDAL },"),

    # A file that begins like a shapefile and does not continue like one is
    # a damaged download, and the dispatcher has already tried and failed to
    # open it.  Calling it "vector data geotty does not read" would be false --
    # geotty reads shapefiles -- and would hide a truncated file behind a
    # limitation that is not there.
    ('a truncated shapefile described as a format we do not read',
     '        { "\\x00\\x00\\x27\\x0a",   4, "an ESRI shapefile",      ADV_BADSHP },',
     '        { "\\x00\\x00\\x27\\x0a",   4, "an ESRI shapefile",      ADV_VECTOR },'),
]
