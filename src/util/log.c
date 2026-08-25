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
 * is most of what this file is for. */
static sc_file *g_f;
static uint64_t g_off;
static uint64_t g_t0;
static char     g_path[512];

static void put(const char *s, size_t n)
{
    if (!g_f || n == 0) return;
    if (sc_file_pwrite(g_f, s, n, g_off) != 0) {
        /* The disk filled, or the share went away.  A viewer that died
           because its log could not be written would be a poor trade; stop
           logging and let sc_log_path() go quiet, which is what the status
           line reads to tell the user where the log is. */
        sc_file_close(g_f);
        g_f = NULL;
        g_path[0] = 0;
        return;
    }
    g_off += n;
}

void sc_log_open(const char *path)
{
    static const char HDR[] = "--- scintilla log ---\n";

    if (!path || !*path) return;
    if (g_f) sc_file_close(g_f);
    g_off = 0;
    g_f = sc_file_create(path);
    if (!g_f) { g_path[0] = 0; return; }
    snprintf(g_path, sizeof g_path, "%s", path);
    g_t0 = sc_time_ns();
    put(HDR, sizeof HDR - 1);
}

void sc_log_close(void)
{
    if (g_f) sc_file_close(g_f);
    g_f = NULL;
    g_path[0] = 0;
}

const char *sc_log_path(void) { return g_f ? g_path : NULL; }

int sc_log_enabled(void) { return g_f != NULL; }

void sc_log(const char *fmt, ...)
{
    char    buf[1024];
    va_list ap;
    double  ms;
    int     head, n;

    if (!g_f) return;
    ms = (double)(sc_time_ns() - g_t0) / 1e6;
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
    put(buf, (size_t)(head + n + 1));
}
