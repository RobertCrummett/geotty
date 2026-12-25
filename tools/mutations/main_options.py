"""main.c -- the command line, and the two exit statuses that mean things.

658 lines, no mutations, and it is the whole of what a script sees: which
option takes an argument, what a bad one costs, and the difference between
"you asked for something that does not exist" and "the work did not come
off".  The manual documents both statuses and `geotty --help agent` is written
for programs that branch on them, so a status that quietly changes is a
promise broken to the one audience that cannot notice.

exitcheck.ps1 already drives the statuses from outside; these break the code
behind it, which is the half that was missing.

VERIFY is not optional here and mutate.py refuses the file without it.
main.c is compiled into geotty.exe alone -- tests.exe links gty_core and the test
files -- so the suite cannot see a fault in this file at all.  Run without a
second verdict source, all five of these were reported NOT CAUGHT by a tool
that had never executed a line of the code they change: a verdict from
nothing, in the direction that reads as a finding rather than as a tool that
cannot see.
"""
SOURCE = 'src/main.c'
VERIFY = 'tools\exitcheck.ps1'
MUTATIONS = [
    # -2 is "the command line named something that does not exist", which the
    # manual calls 2; anything else is work that did not come off, which is 1.
    # Collapsed to one status, a script cannot tell a typo from a bad file.
    ('every open failure reported as the same status',
     '            return rc == -2 ? 2 : 1;',
     '            return 1;'),

    # `--help TOPIC` must not read a following filename as a topic.  Without
    # the dot test, `geotty --help survey.tif` prints the help for a topic that
    # does not exist instead of opening anything -- and exits 0, so a script
    # sees success and no picture.
    ('a filename after --help taken as a topic',
     """            const char *topic = (i + 1 < argc && argv[i + 1][0] != '-' &&
                                 (!strchr(argv[i + 1], '.') ||
                                  gty_help_word_for(argv[i + 1])))
                                    ? argv[++i] : "";""",
     """            const char *topic = (i + 1 < argc && argv[i + 1][0] != '-')
                                ? argv[++i] : "";"""),

    # Sessions and loose datasets do not mix on one command line: a session
    # names its own files.  Allowing it opens the session and silently drops
    # everything else named beside it.
    ('sessions and loose datasets allowed on one command line',
     '            if (nsess != cfg.npaths) {',
     '            if (0 && nsess != cfg.npaths) {'),

    # The --print list is bounded and the refusal names the bound.  Off by
    # one, the last slot is written past the end of the array.
    ('one --print past the end of the array',
     '            if (cfg.nprints >= GTY_MAX_CMDS) {',
     '            if (cfg.nprints > GTY_MAX_CMDS) {'),

    # --version is an answer, not a setting: it prints and exits 0 without
    # opening anything.  Falling through means it is treated as a path.
    ('--version no longer answered',
     '''        if (strcmp(arg, "--version") == 0) {
            puts("geotty 0.1");
            return 0;
        }''',
     '''        if (0 && strcmp(arg, "--version") == 0) {
            puts("geotty 0.1");
            return 0;
        }'''),
]
