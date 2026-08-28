/* platform.h -- the only interface through which scintilla touches the OS.
 *
 * Everything above this header is portable C.  The Windows implementation
 * lives in platform/windows/plat_win.c; other platforms come later and must
 * not be stubbed out in the meantime.
 */
#ifndef SC_PLATFORM_H
#define SC_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

/* ------------------------------------------------------------------ time */

/* Monotonic nanoseconds from an arbitrary origin. */
uint64_t sc_time_ns(void);

/* Runs `fn` when the console is taken away rather than left: the window
   closed, Ctrl-Break, a logoff or a shutdown.
 *
 * Not Ctrl-C, which in raw mode arrives as an ordinary byte and is handled
 * like any other key.  These four do not: the process is about to be
 * terminated with the alternate screen up, the cursor hidden, mouse reporting
 * on and possibly an image left on the terminal.  Windows allows a few
 * seconds to put that right, and `fn` is called on another thread, so it must
 * do nothing but write a fixed string and restore what it saved.

   Passing NULL removes the handler. */
void sc_console_on_interrupt(void (*fn)(void));

/* Why a file could not be opened, in words somebody can act on.
 *
 * "cannot open survey.tif" tells a user nothing they did not already know.
 * Whether it is missing, a directory, or held open by something else is the
 * whole content of the message, and it is the difference between fixing the
 * problem and guessing at it.
 *
 * Probes the path itself rather than reading a saved error code, so it does
 * not matter what has been called in between. */
void sc_file_why(const char *path, char *out, int outsz);

/* Whether standard output goes to a terminal rather than a file or a pipe.
   Colour is for a person looking at it; a pipe wants the characters. */
int sc_stdout_is_terminal(void);

/* Columns available on standard error, or 0 when it is not a console.
 *
 * Not sc_console_size: that measures the window this program took over, and
 * these messages are printed before it takes one over and after it has given
 * it back.  A redirected stderr has no width at all, and says so rather than
 * reporting eighty as though eighty had been measured -- the caller decides
 * what a page is worth when nobody is watching. */
int sc_stderr_width(void);

/* Why sc_console_init refused, in words, the way sc_file_why explains a path
   that would not open.  There are four reasons and the return code carries
   none of them, which leaves the one message a user gets naming both streams
   and blaming neither: "run rv directly" is no use to somebody who ran it
   directly and redirected the output to capture it. */
void sc_console_why(char *out, int outsz);

/* ------------------------------------------------------------------ files */

/* Positional I/O only: no shared file cursor, so several worker threads can
   read one dataset without coordination. */
typedef struct sc_file sc_file;

sc_file *sc_file_open_read(const char *path);
sc_file *sc_file_create(const char *path);
void     sc_file_close(sc_file *f);
int64_t  sc_file_size(sc_file *f);

/* What a path looks like from outside, without opening it: how big the file
   is and when it was last written.  Returns 0 and fills both, or -1 when the
   path names nothing -- which is the answer to "has it been deleted".
 *
   Both, not either.  A modification time alone misses a write that lands
   inside the clock's resolution; a size alone misses an edit that replaces a
   file with one of the same length, which is exactly what re-exporting a grid
   does.  Together they miss only a same-length rewrite within the same
   hundred-nanosecond tick.
 *
   Cheap enough to ask on every frame: one directory lookup, no handle. */
int sc_file_stamp(const char *path, uint64_t *size, uint64_t *mtime);

/* Read or write exactly n bytes at off.  Return 0 on success, -1 otherwise
   (a short read at end-of-file is an error). */
int sc_file_pread(sc_file *f, void *buf, size_t n, uint64_t off);
int sc_file_pwrite(sc_file *f, const void *buf, size_t n, uint64_t off);

/* Deletes a file.  Returns 0 on success.  Takes a UTF-8 path like the rest of
   this interface, which the C library's remove() does not. */
int sc_file_remove(const char *path);

/* Command-line arguments as UTF-8, whatever the OS hands the C runtime.  On
   Windows the runtime encodes them in the process code page, which cannot
   represent most filenames; the UTF-16 originals are recovered instead.  The
   result may be `argv` itself, and is never freed -- it lives as long as the
   process, like the arguments it replaces. */
char **sc_argv_utf8(int argc, char **argv, int *out_argc);

/* One environment variable as UTF-8, or NULL if it is unset or empty.  The C
   library's getenv has the same trouble as its argv: on Windows it encodes
   the value in the process code page, so a path through a home directory
   named Muller with an umlaut comes back in bytes that are not UTF-8 and
   every path function downstream is handed nonsense.  The result is owned by
   the caller and must be freed. */
char *sc_getenv_utf8(const char *name);

/* Names in a directory that begin with `prefix`, for the command line's Tab.
 *
 * `dir` is a directory path ("" or "." for the working directory) and
 * `prefix` is what has been typed of a name.  Up to `max` matches are
 * written to `out` as UTF-8 strings the caller frees; a directory's name
 * comes back with a trailing separator, which is what lets Tab walk into
 * one without a second keystroke.  Returns how many were written, or -1
 * when the directory cannot be read.
 *
 * Here rather than in app/ because it is the one thing completion needs
 * that the C library cannot do portably, and on Windows cannot do at all
 * for a path with a character the process code page lacks -- the same
 * reason every other path function in this header exists. */
int sc_dir_list(const char *dir, const char *prefix,
                char **out, int max);

/* ---------------------------------------------------------------- threads */

typedef struct sc_thread sc_thread;

sc_thread *sc_thread_start(void (*fn)(void *), void *arg);
void       sc_thread_join(sc_thread *t);

/* Opaque storage sized generously for the underlying primitive; the
   implementation static-asserts that it fits. */
typedef struct { void *opaque[8]; } sc_mutex;
typedef struct { void *opaque[2]; } sc_event;

void sc_mutex_init(sc_mutex *m);
void sc_mutex_destroy(sc_mutex *m);
void sc_mutex_lock(sc_mutex *m);
void sc_mutex_unlock(sc_mutex *m);

/* Condition variable, paired with an sc_mutex.  Used by the tile cache to
   park workers on an empty queue and to wake readers when a tile lands. */
typedef struct { void *opaque[2]; } sc_cond;

void sc_cond_init(sc_cond *c);
void sc_cond_destroy(sc_cond *c);
void sc_cond_wait(sc_cond *c, sc_mutex *m);        /* releases m while waiting */
void sc_cond_signal(sc_cond *c);
void sc_cond_broadcast(sc_cond *c);

/* Auto-reset event: sc_event_wait consumes one signal.
 *
 * No destroy, deliberately.  There is one event in the program, held for the
 * life of the process by the console reader, and that thread is never joined
 * -- it is parked in ReadFile and dies with the process, which is what the
 * comment where it is started says.  A destroy nothing can call is a promise
 * that something can be torn down, and nothing here can be. */
void sc_event_init(sc_event *e);
void sc_event_signal(sc_event *e);
int  sc_event_wait(sc_event *e, int timeout_ms);   /* 1 signalled, 0 timeout */

/* ---------------------------------------------------------------- console */

/* Puts the console into raw VT mode and starts the input reader thread.
   Returns 0 on success, -1 if stdin/stdout is not a console. */
int  sc_console_init(void);
void sc_console_restore(void);

/* Current window size in character cells. */
void sc_console_size(int *cols, int *rows);

/* Writes exactly n bytes to stdout. */
void sc_console_write(const void *buf, size_t n);

/* Bytes sc_console_write was unable to hand over, ever.  A truncated escape
   sequence is discarded whole by the terminal, so a dropped write shows up as
   an image that simply never appears -- worth being able to rule out. */
uint64_t sc_console_write_dropped(void);

/* Pops up to n buffered input bytes, waiting at most timeout_ms
   (0 = poll, -1 = forever).  Returns bytes read, or 0 on timeout. */
int sc_console_read(void *buf, size_t n, int timeout_ms);

/* ------------------------------------------------------------- clipboard */

/* Puts UTF-8 text on the system clipboard.  Returns 0, or -1 with a reason in
 * `err` -- another program can hold the clipboard open, and a copy that
 * silently did not happen is worse than one that says so, because the next
 * paste lands whatever was there before.
 *
 * Here rather than through OSC 52, which is the other way a terminal program
 * can do this.  OSC 52 travels over ssh and depends on the terminal agreeing
 * to it; every terminal in the support table is on this machine, where the
 * Win32 clipboard is the thing the rest of the desktop actually reads, and it
 * cannot be silently dropped by a ConPTY that does not recognise it.  If rv
 * ever runs at the far end of a connection, OSC 52 is the second
 * implementation to add, not the first.
 *
 * Line endings become CRLF on the way, because that is what everything
 * pasting on Windows expects -- Notepad and Excel among them, and a column of
 * numbers pasted into a spreadsheet as one cell is the failure this avoids.
 *
 * This does not make rv a program that writes data.  The rule in CLAUDE.md is
 * about spatial files, and the clipboard is a picture of a session: the text
 * that is already on the screen, which the user is looking at and asked for. */
int sc_clipboard_set(const char *utf8, char *err, int errsz);

/* Basename of a path, for display. */
const char *sc_path_basename(const char *path);

#endif /* SC_PLATFORM_H */
