"""app.c -- which backend, for every terminal in the table.

test_terminal_table replays what twenty-seven rows of terminals say -- environment,
XTVERSION reply, device attributes -- through the input parser and asserts
what geotty then draws with.  These are the three decisions in app.c the table
turns on, each broken the way it would plausibly be "simplified".

The two halves that live elsewhere have their own files, because a mutation
file names one source: every_terminal_reply.py for the parser and
every_terminal_colors.py for the depth.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    # A reply is the terminal's; a variable is inherited.  With the name
    # ignored, a WezTerm that answered from inside an inherited WT_SESSION is
    # drawn in characters, and a tmux inside WezTerm is sent a protocol tmux
    # does not pass through.
    ('the environment believed over the terminal naming itself',
     '    if (a->caps.name[0]) {\n        /* It named itself, so believe it',
     '    if (0 && a->caps.name[0]) {\n        /* It named itself, so believe it'),

    # Windows Terminal started from a WezTerm shell arrives claiming to be
    # WezTerm and draws a black screen for the protocol that name implies.
    ('an inherited TERM_PROGRAM believed inside Windows Terminal',
     '    return !terminal_is_wt() && prog &&',
     '    return prog &&'),

    # An advertised capability beats a guess from a name: iTerm2 that lists
    # Sixel gets Sixel, and gets its own protocol only when it does not.
    ('a name preferred to an advertised capability',
     '''    if (a->caps.sixel) return "sixel";
    if (terminal_draws_osc_images(a)) return "iterm";''',
     '''    if (terminal_draws_osc_images(a)) return "iterm";
    if (a->caps.sixel) return "sixel";'''),
]
