"""main.c -- the error stream and --print, which are as often a terminal as a pipe.

VERIFY because main.c is compiled into geotty.exe alone and the suite cannot see
it; tools\\exitcheck.ps1 writes a hostile ERS header, runs the real program
and looks for the byte in what comes back.
"""
SOURCE = 'src/main.c'
VERIFY = 'tools\\exitcheck.ps1'
MUTATIONS = [
    ('a refusal printed with the file\'s bytes in it',
     '    gty_text_scrub(msg, strlen(msg));\n',
     ''),

    ('an answer printed with the file\'s bytes in it',
     '        gty_text_scrub((char *)text.data, text.len);\n',
     ''),
]
