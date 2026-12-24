"""log.c -- the diagnostic that has to work when nothing else does.

A log is reached by somebody already trying to explain a problem, so the way
it fails matters more than most: a log that quietly stops, or that takes
something else down with it, costs the reader the one tool they had left.

The mutation here is the second kind.  gty_log_open creates the new handle
before releasing the old one, which is right when the path changes and
wrong when it does not -- naming the file already being written means
asking Windows to hand a process its own handle, and it will not.  That is
not an exotic path: a session written while logging carries a `log FILE`
line, so reopening one with GEOTTY_LOG still set failed on that line and
lost the whole session, with a message blaming a previous holder.
"""
SOURCE = 'src/util/log.c'
MUTATIONS = [
    ('the log reopened on the file it already has',
     '''    gty_mutex_lock(&g_lock);
    if (g_f && strcmp(g_path, path) == 0) {
        gty_mutex_unlock(&g_lock);
        return;
    }
    gty_mutex_unlock(&g_lock);''',
     ''),

    # The other way a log fails a reader: a write that cannot land must
    # stop logging and say so through gty_log_path, not carry on pretending.
    # A viewer that died because its log filled the disk would be a poor
    # trade, and one that says it is logging when it is not is worse.
    ('a failed write left the log claiming to be open',
     '''        gty_file_close(g_f);
        g_f = NULL;
        g_path[0] = 0;
        return;''',
     '        return;'),
]
