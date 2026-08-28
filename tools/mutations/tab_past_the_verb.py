"""app.c -- Tab completes the argument, not only a path.

Reported from use: "We need a command to set the colorscheme directly.  This
should be selection by name, with tab complete.  That way, I do not have to
toggle through all of the colors every time I want to get to cet-r2.  It
should have a nice command short syntax, so that this can be done quickly."

Two of those three already existed and the report is the more useful half of
the day for saying so: `:cmap cet-r2` has always set a colormap by name, and
`:c cet-r2` is the short form, because cmap declares `least` 1 and no other
c-command reaches one letter.

Tab did not.  complete_path fired for the five verbs whose argument is a
file and returned in silence for every other verb -- so `:cmap ce<Tab>` did
nothing at all, which reads as a broken key rather than a key that does not
apply here.  Silence is the failure mode worth fixing twice over: it is
indistinguishable from a program that has stopped responding.

One completer now, with a table of who supplies the words, and
complete_path is one branch of it.  A table rather than a branch per verb
because the list is the thing worth seeing at a glance: what a reader can
Tab through is exactly what is written there, and a verb missing from it is
visible.

Three things this had to get right and each has a mutation.

The verb is resolved rather than prefix-tested, so `:c`, `:cm` and `:cmap`
are one command here as they are everywhere else.  A second rule for
deciding which command a prefix means is a second rule to drift.

The words are filtered by what has been typed before the common prefix is
taken.  Without the filter every Tab extends to the common prefix of *all*
the names, which for the colormaps is the empty string -- so Tab appears to
do nothing while listing everything.

And the extension is the common prefix of the matches, not the first match.
Choosing the first is what makes a completer untrustworthy: `:cmap ce<Tab>`
would commit to cet-l1 when four maps start that way, and the commitment is
invisible until it is run.

The shared tail is deliberate.  The path completer and the word completer
had the same twenty lines, including two traps -- the count of what did not
fit, and the list that must be initialised because the loop can break on its
first pass -- and a second copy is a second place for those to come back.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('Tab past the verb going quiet again for everything but a file',
     '            if (strchr(a->cmdline, \' \')) { complete_arg(a); return; }',
     '            if (strchr(a->cmdline, \' \')) { complete_path(a, NULL); return; }'),

    ('a verb Tab cannot help with saying nothing instead of saying so',
     '    status(a, "Tab has no names for :%s", cmd->name);',
     '    ;'),

    ('nothing matching completing silently rather than saying so',
     '        if (nh == 0) {\n'
     '            status(a, "no %s starts with %s", ARG_WORDS[i].kind, arg);\n'
     '            return;\n'
     '        }',
     '        if (nh == 0) return;'),

    ('the candidates not filtered by what has been typed',
     '            if (strncmp(all[k], arg, plen) == 0) hit[nh++] = all[k];',
     '            hit[nh++] = all[k];'),

    ('the first match taken rather than as far as they agree',
     '    common = strlen(names[0]);\n'
     '    for (i = 1; i < n; i++) {\n'
     '        size_t k = 0;\n'
     '        while (k < common && names[i][k] == names[0][k]) k++;\n'
     '        common = k;\n'
     '    }',
     '    common = strlen(names[0]);'),

    ('the line never extended, so Tab only ever lists',
     '        memcpy(at, names[0], common);\n'
     '        at[common] = 0;\n'
     '        a->cmdlen = (int)strlen(a->cmdline);',
     '        ;'),

    ('several candidates no longer listed, so Tab stops without saying why',
     '    if (n > 1) {',
     '    if (0) {'),

    ('hidden topics offered, which is an advertisement',
     '        if (!t[i].hidden) out[k++] = t[i].name;',
     '        out[k++] = t[i].name;'),

    ('the verb prefix-tested rather than resolved, so :c is not :cmap',
     '        if (strcmp(cmd->name, ARG_WORDS[i].verb) != 0) continue;',
     '        if (strncmp(a->cmdline, ARG_WORDS[i].verb,\n'
     '                    strlen(ARG_WORDS[i].verb)) != 0) continue;'),
]
