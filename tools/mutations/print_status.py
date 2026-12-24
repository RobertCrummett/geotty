"""draw.c -- --print status is the readout, --print messages is the message.

The agent topic names the two apart: `status` is "the whole readout line"
and `messages` is "what the status line said and lost".  One function
composed both, and status_text hands back a pending message instead of the
readout -- which is exactly what a status line is for on screen, and wrong
for a script.

So every file without pyramids answered its readout with the gdaladdo
advice, and `--print status --print messages` printed that sentence twice
and the readout not at all.  That is the one shape a script cannot recover
from: the answers come in the order asked, so two prints have to be two
answers.

Found on the Eagle radiometric grids, none of which carry pyramids.  The
three-channel ternary readout the manual promises -- "= 1.174 / 5.2903 /
6.6624" -- had been there the whole time, behind the advice.

gty_app_open already cleared the line after --cmd for this reason.  That
covered the messages a --cmd leaves and not the ones opening a file leaves,
which is why a targeted workaround hid a general fault for so long.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('the message wins again, which is what the screen wants and not this',
     '        memcpy(held, a->status, sizeof held);\n'
     '        a->status[0] = 0;\n'
     '        status_text(a, line, (int)sizeof line, 1, 0);',
     '        memcpy(held, a->status, sizeof held);\n'
     '        status_text(a, line, (int)sizeof line, 1, 0);'),

    ('the message not put back, so asking the readout consumes it',
     '        status_text(a, line, (int)sizeof line, 1, 0);\n'
     '        memcpy(a->status, held, sizeof held);',
     '        status_text(a, line, (int)sizeof line, 1, 0);'),
]
