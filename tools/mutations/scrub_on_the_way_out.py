"""draw.c -- the panels, one of the four places text leaves the program.

gty_text_scrub is applied where text goes out rather than where it comes in:
there are seven readers and a dozen fields in each, and four ways out.  That
is only a good trade if every way out has it, so each is broken on its own.
The status message is in scrub_in_a_message.py and the two in main.c in
scrub_at_the_command_line.py.

There were five.  The readout line was the fifth, scrubbed on the argument
that it names the band being shown -- and the mutation that removed that
scrub survived, correctly: the readout says "b1/2", a number, and never the
name a file gives a band.  Nothing out of a file's contents reaches that
line, so the scrub guarded nothing and was taken out rather than kept as a
precaution nobody could show working.  If the readout ever does name a band,
this is the note that says what to put back.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    # :info, :ls and :layers are made of what files say about themselves.
    ("a panel drawn with the file's bytes as written",
     '    gty_text_scrub((char *)raw.data, raw.len);\n',
     ''),
]
