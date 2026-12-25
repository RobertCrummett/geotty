SOURCE = 'src/data/kml.c'
MUTATIONS = [
    ('an overlay\'s corners drawn as a place',
     'if (in_coords && kind != NOTHING)',
     'if (in_coords)'),
    ('the size a zip claims believed',
     'if (m.full == 0 || (int64_t)m.full > (int64_t)m.packed * 1032 + 64 ||',
     'if (m.full == 0 ||',
     'inflate still refuses it, for not filling the size it was given.  What '
     'the test saves is the allocation, up to 512 MB from a two-kilobyte '
     'file, which no check here can see'),
    ('the extra field of a zip entry not stepped over',
     'at += 30 + le16(local + 26) + le16(local + 28);',
     'at += 30 + le16(local + 26);'),
    ('the label of a value read as the value',
     'else if (gty_xml_is(&x, "value") && name[0]) {',
     'else if (gty_xml_is(&x, "displayName") && name[0]) {'),
]
