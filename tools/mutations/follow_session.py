"""buffer.c -- the session file, edited in another window and replayed."""
SOURCE = 'src/app/buffer.c'
MUTATIONS = [
    ('the place always the file\'s, so every save throws you back to it',
     'if (!was_fit && (asked_fit ? is_fit : same_place(&asked, &a->view)) &&',
     'if (0 &&'),
    ('the place never the file\'s, so an edited zoom does nothing',
     'if (!was_fit && (asked_fit ? is_fit : same_place(&asked, &a->view)) &&',
     'if (!was_fit &&'),
    ('having panned counted as work the file did not have',
     '    *lost     = more_than_moved(a);',
     '    *lost     = gty_session_dirty(a);'),
    ('the selection the file asked for cleared after it was drawn',
     '''    a->undo_skip = 1;                 /* arriving is not a change to undo */
''',
     '''    a->mode = GTY_MODE_MOVE;
'''),
    ('the stamp not parked, so a switch away forgets what was read',
     '    b->follow = a->follow;\n',
     ''),
]
