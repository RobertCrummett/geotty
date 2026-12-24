/* log.h -- a diagnostic log, because the terminal is busy.
 *
 * A full-screen program cannot printf: stdout is the display.  Everything we
 * would want to know while it runs -- what the terminal replied, which backend
 * was chosen, why a size was rejected -- has nowhere to go.  This gives it
 * somewhere.
 *
 * Off unless GEOTTY_LOG names a file, so it costs a load and a branch in
 * normal use.  Not a general logging framework and not intended to become one.
 */
#ifndef GTY_LOG_H
#define GTY_LOG_H

/* Starts logging to `path`.  NULL or empty disables it, which is what passing
   getenv("GEOTTY_LOG") does when the variable is unset. */
void gty_log_open(const char *path);
void gty_log_close(void);

/* Appends one line, timestamped from gty_log_open.  Flushed immediately: a log
   that loses its last line before a crash is worth very little. */
#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
void gty_log(const char *fmt, ...);

int gty_log_enabled(void);

/* Where it is being written, or NULL.  The viewer says so when asked,
   which is the difference between "logging is on" and a file you can
   actually find afterward. */
const char *gty_log_path(void);

#endif /* GTY_LOG_H */
