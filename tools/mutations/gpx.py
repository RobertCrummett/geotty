SOURCE = 'src/data/gpx.c'
SUITE = 'geojson'
MUTATIONS = [
    ('two segments of a track joined across the gap',
     '''gty_xml_is(&x, "trk") ||
                     gty_xml_is(&x, "trkseg")) {''',
     '''gty_xml_is(&x, "trk")) {'''),
    ('a waypoint called 17 measured as 17',
     'if (leaf[0] && inside >= 0 && !is_words(&x) && (inside || along) &&',
     'if (leaf[0] && inside >= 0 && (inside || along) &&'),
    ('a point with no latitude kept',
     'if (inside < 0) continue;',
     ''),

    # What the format says besides positions and numbers.
    ('a point that is nowhere gives its numbers to the track',
     '? 1 : -1;',
     '? 1 : 0;'),
    ("the author's name taken for the file's",
     'top ? "" : in,',
     '"",'),
    ("a track's time only of its first point",
     'gty_text_clean(line.until, sizeof line.until, value,',
     'if (!line.until[0]) gty_text_clean(line.until, sizeof line.until, value,'),
    ('the turns of a route not named',
     'gty_text_list(line.names, sizeof line.names, value);',
     ';'),
]
