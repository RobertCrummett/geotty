"""plat_win.c -- a dataset on standard input, held in memory.

`geotty -` reads the pipe to its end once and serves it to every reader as a
file made of memory.  None of that can be reached from tests.exe: the
suite's own standard input is whatever started it, and a test that fed
itself a pipe would be testing its harness.  So the verdict comes from
exitcheck.ps1, which hands geotty.exe real pipes through cmd, and VERIFY names
it -- the same arrangement main.c needed, for the same reason.

What is NOT covered here, and cannot be from a script: keyboard_handle,
which finds the console behind a pipe so the viewer still takes keys after
`... | geotty -`.  There is no keyboard in a check.  It was tried by hand in a
terminal when it was written and the manual says so.
"""
SOURCE = 'src/platform/windows/plat_win.c'
VERIFY = 'tools\exitcheck.ps1'
MUTATIONS = [
    # The commonest failure there is: the command upstream failed and wrote
    # nothing.  Without its own state that arrives as "too short to be a
    # raster", which describes a file that never existed.
    ('an empty pipe no longer told from a short file',
     '    if (g_stdin.size == 0) {',
     '    if (0 && g_stdin.size == 0) {'),

    # A dash on the status line reads as a missing name.
    ('standard input shown as a dash',
     '    if (is_stdin_name(path)) return "stdin";',
     '    if (0 && is_stdin_name(path)) return "stdin";'),

    # The bytes are served by position.  An offset ignored means every read
    # returns the head of the stream: the magic number matches, the header
    # parses, and every tile after it is the header again.
    ('every positional read served from the start',
     '        memcpy(buf, f->mem + off, n);',
     '        memcpy(buf, f->mem, n);'),

    # Held for the life of the process because a reader opens its file more
    # than once.  A size that does not survive to the second open is a
    # dataset that identifies itself and then cannot be read.
    ('the held bytes handed out with no length',
     '        f->size = g_stdin.size;',
     '        f->size = 0;'),

    # A keyboard is not a dataset.  The refusal is what stops `geotty -` at a
    # prompt from sitting there waiting for somebody to type a raster -- but
    # no check can hold a console on standard input, so nothing notices.
    ('a console on standard input read as data',
     '    if (GetConsoleMode(h, &mode)) { g_stdin.state = IN_CONSOLE; return; }',
     '    if (0 && GetConsoleMode(h, &mode)) { g_stdin.state = IN_CONSOLE; return; }',
     'exitcheck runs geotty with its input redirected, so standard input is '
     'never a console there; this is the case only a person at a prompt '
     'reaches'),
]
