SOURCE = 'src/data/gpx.c'
MUTATIONS = [
    ('two segments of a track joined across the gap',
     '''gty_xml_is(&x, "trk") ||
                     gty_xml_is(&x, "trkseg")) {''',
     '''gty_xml_is(&x, "trk")) {'''),
    ('a waypoint called 17 measured as 17',
     'else if ((inside || along) && !is_words(&x))',
     'else if (inside || along)'),
    ('a point with no latitude kept',
     'if (!inside) continue;',
     ''),
]
