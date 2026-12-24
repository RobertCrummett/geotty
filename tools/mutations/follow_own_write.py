"""session.c -- rv's own :w is not somebody else's edit."""
SOURCE = 'src/app/session.c'
MUTATIONS = [
    ('our own write taken for news and replayed',
     '    rv_session_stamp(a);                 /* our own write is not news */\n',
     ''),
]
