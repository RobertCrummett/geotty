"""app.c -- an option that cannot apply says so, and fails.

--swipe, --diff and --ternary were guarded by the dataset count:

    if (cfg->diff && a->nds > 1) gty_app_command(a, "diff on");
    if (cfg->ternary && a->nds > 2) gty_app_command(a, "ternary on");
    a->swipe = cfg->swipe && a->nds > 1;

so an option that could not apply was skipped without a word.  `geotty one.tif
--ternary` drew an ordinary picture, said nothing and exited 0.  A script
asked for a ternary image, was handed a PNG that is not one, and had no
way to tell -- while the same request through --cmd had always refused and
exited 1.  The commands say how far short the situation falls, too: "a
ternary image needs three datasets open -- 1 open".  The guard was the
only thing stopping them being asked.

The order matters and is the order they used to settle in.  Each composite
clears the others, so the last one asked for wins; with --swipe set during
init and the other two applied afterward, that was ternary over diff over
swipe, and the calls are in that order now.

Found running a ternary workflow on the Eagle airborne radiometric survey
-- pct_k, equiv_th, equiv_u -- where three grids are wanted and it is easy
to name two.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('--ternary skipped in silence again when it cannot apply',
     '    if (cfg->ternary && composite_option(a, "ternary on", "--ternary",\n'
     '                                         err, errsz)) return -1;',
     '    if (cfg->ternary && a->nds > 2) gty_app_command(a, "ternary on");'),

    ('--diff likewise',
     '    if (cfg->diff    && composite_option(a, "diff on",    "--diff",\n'
     '                                         err, errsz)) return -1;',
     '    if (cfg->diff && a->nds > 1) gty_app_command(a, "diff on");'),

    ('--swipe likewise, back to setting the flag past its own command',
     '    if (cfg->swipe   && composite_option(a, "swipe on",   "--swipe",\n'
     '                                         err, errsz)) return -1;',
     '    a->swipe = cfg->swipe && a->nds > 1;'),

    # Mutating composite_option's own -1 to -2 is vacuous: the caller tests
    # it for truth alone, so apply_options still returns -1 and nothing can
    # see the difference.  The status a script reads is decided at the call.
    ('refused as a misspelling instead, which is exit 2 and means a typo',
     '    if (cfg->ternary && composite_option(a, "ternary on", "--ternary",\n'
     '                                         err, errsz)) return -1;',
     '    if (cfg->ternary && composite_option(a, "ternary on", "--ternary",\n'
     '                                         err, errsz)) return -2;'),
]
