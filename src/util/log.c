#include "util/log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "platform/platform.h"

/* Written through the platform layer rather than the C library.
 *
 * Every path in this program is UTF-8 -- that is what the terminal sends and
 * what the command line is converted to -- and fopen on Windows reads the
 * process code page instead, so a name with an ideograph in it becomes a
 * mojibake file somewhere the user will not think to look.  The open would
 * still succeed and `:log` would still report success, which is the worst
 * shape for a diagnostic tool to fail in: it is reached by someone already
 * trying to explain a problem.
 *
 * Positional writes also flush harder than fflush did.  Each line reaches the
 * operating system as it is written, so it survives the process dying, which
 * is most of what this file is for.
 *
 * And a lock, because not every line comes from the UI thread: the GeoTIFF
 * reader logs a damaged block from wherever the tile cache's worker happens
 * to decode it, at the same moment the UI thread may be logging a frame or
 * `:log` may be swapping the file out from under both.  That last one is
 * the band-change shape -- a handle closed while another thread is inside a
 * write on it -- and it is the same fix: nothing touches g_f without the
 * lock.  Uncontended, an SRW lock is a compare-and-swap, which is nothing
 * against the positional write beside it. */
static gty_file *g_f;
static uint64_t g_off;
static uint64_t g_t0;
static char     g_path[512];
static gty_mutex g_lock;
static int      g_lock_ready;

/* Called before workers exist: main() opens the environment's log and the
   `:log` command runs on the UI thread, so first use is single-threaded by
   construction and the flag needs no atomics. */
static void lock_ready(void)
{
    if (!g_lock_ready) {
        gty_mutex_init(&g_lock);
        g_lock_ready = 1;
    }
}

static void put(const char *s, size_t n)
{
    if (!g_f || n == 0) return;
    if (gty_file_pwrite(g_f, s, n, g_off) != 0) {
        /* The disk filled, or the share went away.  A viewer that died
           because its log could not be written would be a poor trade; stop
           logging and let gty_log_path() go quiet, which is what the status
           line reads to tell the user where the log is. */
        gty_file_close(g_f);
        g_f = NULL;
        g_path[0] = 0;
        return;
    }
    g_off += n;
}

void gty_log_open(const char *path)
{
    static const char HDR[] = "--- geotty log ---\n";
    gty_file *f;

    if (!path || !*path) return;
    lock_ready();

    /* Already logging to this file, so there is nothing to do.
     *
     * Reopening would mean taking the handle from ourselves -- the create
     * below happens while the old one is still held, which Windows refuses
     * -- and the failure was neither rare nor obvious.  A session written
     * while logging carries a `log FILE` line, so reopening that session
     * with GEOTTY_LOG still pointing at the same file failed on that
     * line and took the whole session down with it:
     *
     *     geotty: session line "log ...": cannot write ...: it opens now, so
     *     whatever held it has let go
     *
     * which blames a previous holder for a handle this process is sitting
     * on.  Found by writing a session and reopening it, which is what a
     * session is for; no test of logging alone or of sessions alone could
     * have seen it. */
    gty_mutex_lock(&g_lock);
    if (g_f && strcmp(g_path, path) == 0) {
        gty_mutex_unlock(&g_lock);
        return;
    }
    gty_mutex_unlock(&g_lock);

    f = gty_file_create(path);
    gty_mutex_lock(&g_lock);
    if (g_f) gty_file_close(g_f);
    g_off = 0;
    g_f = f;
    if (!g_f) {
        g_path[0] = 0;
        gty_mutex_unlock(&g_lock);
        return;
    }
    snprintf(g_path, sizeof g_path, "%s", path);
    g_t0 = gty_time_ns();
    put(HDR, sizeof HDR - 1);
    gty_mutex_unlock(&g_lock);
}

void gty_log_close(void)
{
    lock_ready();
    gty_mutex_lock(&g_lock);
    if (g_f) gty_file_close(g_f);
    g_f = NULL;
    g_path[0] = 0;
    gty_mutex_unlock(&g_lock);
}

const char *gty_log_path(void) { return g_f ? g_path : NULL; }

int gty_log_enabled(void) { return g_f != NULL; }

void gty_log(const char *fmt, ...)
{
    char    buf[1024];
    va_list ap;
    double  ms;
    int     head, n;

    /* The unlocked early-out is fine either way it races: a line lost while
       the log is being closed is a line the close was asked to stop. */
    if (!g_f || !g_lock_ready) return;
    ms = (double)(gty_time_ns() - g_t0) / 1e6;
    head = snprintf(buf, sizeof buf, "%8.2f  ", ms);
    if (head < 0 || head >= (int)sizeof buf) return;

    va_start(ap, fmt);
    n = vsnprintf(buf + head, sizeof buf - (size_t)head, fmt, ap);
    va_end(ap);
    if (n < 0) return;

    if (n >= (int)sizeof buf - head) {
        /* Say so in the file.  A silently halved line in a log is worse than
           a short one, because the reader has no way to tell. */
        static const char CUT[] = " [cut]";
        n = (int)sizeof buf - head - 1;
        memcpy(buf + head + n - (int)(sizeof CUT - 1), CUT, sizeof CUT - 1);
    }
    buf[head + n] = '\n';
    gty_mutex_lock(&g_lock);
    put(buf, (size_t)(head + n + 1));
    gty_mutex_unlock(&g_lock);
}
