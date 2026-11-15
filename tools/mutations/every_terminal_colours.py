"""term.c -- how many colours, when the environment has not travelled.

COLORTERM and TERM_PROGRAM do not cross an ssh connection.  What does is
TERM, and the terminal's own answer to XTVERSION if it gives one.  These are
the two terminals in the table that each of those is the last evidence for.
"""
SOURCE = 'src/terminal/term.c'
MUTATIONS = [
    # Alacritty does not answer XTVERSION, so TERM=alacritty is all there is.
    ('a TERM that is a terminal\'s own name read as sixteen colours',
     '        static const char *OWN[] = { "alacritty", "kitty", "ghostty",',
     '        static const char *OWN[] = { "kitty", "ghostty",'),

    # The VS Code terminal answers xterm.js(5.3.0); "vscode" is only its
    # TERM_PROGRAM, which stays behind.
    ('the VS Code terminal not known by the name it answers with',
     '        "xterm.js",\n',
     ''),

    # tmux names itself and is deliberately not on the list: its colours
    # are whatever it was configured to pass.  A prefix match that turned
    # into a substring match would not change that row, and nothing here
    # says otherwise.
]
