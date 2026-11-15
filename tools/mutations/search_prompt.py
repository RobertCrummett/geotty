"""draw.c -- the search prompt says it is one.

/ in a panel borrows the row and the editor that `:` uses.  The only thing
on the screen that says which of the two is open is its first character, and
a word typed after a colon reads as a command about to be run.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('a search prompt drawn with a colon',
     "        char lead = a->cmd_mode == 2 ? '/' : ':';",
     "        char lead = ':';"),
]
