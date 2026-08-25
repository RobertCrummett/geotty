#include "util/log.h"

#include <stdarg.h>
#include <stdio.h>

#include "platform/platform.h"

static FILE    *g_fp;
static uint64_t g_t0;
static char     g_path[512];

void sc_log_open(const char *path)
{
    if (!path || !*path) return;
    if (g_fp) fclose(g_fp);
    g_fp = fopen(path, "w");
    if (!g_fp) { g_path[0] = 0; return; }
    snprintf(g_path, sizeof g_path, "%s", path);
    g_t0 = sc_time_ns();
    fprintf(g_fp, "--- scintilla log ---\n");
    fflush(g_fp);
}

void sc_log_close(void)
{
    if (g_fp) fclose(g_fp);
    g_fp = NULL;
    g_path[0] = 0;
}

const char *sc_log_path(void) { return g_fp ? g_path : NULL; }

int sc_log_enabled(void) { return g_fp != NULL; }

void sc_log(const char *fmt, ...)
{
    va_list ap;
    double ms;

    if (!g_fp) return;
    ms = (double)(sc_time_ns() - g_t0) / 1e6;
    fprintf(g_fp, "%8.2f  ", ms);
    va_start(ap, fmt);
    vfprintf(g_fp, fmt, ap);
    va_end(ap);
    fputc('\n', g_fp);
    fflush(g_fp);
}
