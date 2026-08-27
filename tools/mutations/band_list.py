"""draw.c -- :info lists the channels, in as many columns as there is room.

A name is no use to somebody who cannot see it.  :info named the band on
screen, which is what a reader wants while looking at it, and finding a
different one had no answer at all -- so reaching final_mag in a 24-channel
magnetic database meant pressing Ctrl-N until it appeared.

Two things about the layout, and both were got wrong first.

How wide a column is, is the names' answer: written with three fixed
columns, and this survey's own micro_leveled_correction ran the row past
the panel.

How many columns there are, is the window's answer: written with a fixed
seventy, and the panel clips to the terminal like every other line, so a
narrow window would have dropped the second column -- losing the names the
list exists to show.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ("the row width fixed rather than the window's",
     '            room = a->term.cols - 6;',
     '            room = 70;'),

    ('one name a row whatever the room, so a wide window wastes it',
     '            per = room / (wide + 5);',
     '            per = 1;'),

    ('a column no wider than the shortest name, so long ones collide',
     '                if (w > wide) wide = w;',
     '                if (w > wide && 0) wide = w;'),
]
