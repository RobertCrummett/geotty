#include "test.h"

#include "terminal/term.h"

#include <errno.h>
#include <direct.h>
#include <process.h>
#include <stdlib.h>
#include <string.h>

int         gty_test_checks;
int         gty_test_fails;
const char *gty_test_group_name = "";

/* A group that checked nothing.
 *
 * Sixty-one places in the interaction suite alone return early -- a fixture
 * that would not write, an app that would not open, a backend that is not
 * built.  Each prints a line saying so and returns, and the suite goes on to
 * report "0 failures", because nothing failed.  Nothing happened either.
 *
 * That is the same fault as a benchmark timing an empty screen and a PNG
 * checker passing a picture of nothing, in the instrument this project leans
 * on hardest: two hundred and sixty-five thousand assertions is a number
 * nobody reads closely enough to notice ten thousand missing.
 *
 * So each group is required to have checked something.  It is counted as a
 * failure rather than a warning: a test that did not run is not a test that
 * passed. */
static int  g_group_at;
static int  g_group_open;

static void close_group(void)
{
    if (!g_group_open) return;
    g_group_open = 0;
    if (gty_test_checks == g_group_at) {
        gty_test_fails++;
        printf("  FAIL %s  checked nothing -- the group ran and asserted "
               "not one thing, which is not the same as passing\n",
               gty_test_group_name);
    }
}

void gty_test_group(const char *name)
{
    close_group();
    gty_test_group_name = name;
    g_group_at = gty_test_checks;
    g_group_open = 1;
    printf("%s\n", name);
}

/* The suite writes its fixtures under fixed names -- gty_test_*.gty and
 * friends -- in whatever directory it was started from.  That is fine once
 * and wrong twice: two copies of tests.exe running at the same time write and
 * remove each other's files, and what comes out is a scatter of failures in
 * whichever suite lost the race, in files neither run has touched.  It was
 * seen exactly that way while four agents shared this tree, and a failure
 * that belongs to another process is the most expensive kind to read.
 *
 * The names are not the thing to fix.  There are over a hundred of them and
 * several are compile-time concatenations -- `"open " TMPFILE2`, `BASE
 * ".dat"` -- so making them run-time values would touch every suite to solve
 * a problem none of them has.  The directory is the thing to fix: one per
 * process, entered before the first test and removed after the last, and not
 * one fixture name changes.
 *
 * A side benefit worth having on its own: the suite no longer leaves its
 * fixtures in the repository when it is interrupted. */
static char g_dir[64];

static void enter_scratch(void)
{
    snprintf(g_dir, sizeof g_dir, "geotty-tests-%d", (int)_getpid());
    if (_mkdir(g_dir) != 0 && errno != EEXIST) {
        printf("  cannot create %s -- running in the current directory, "
               "which is safe unless another copy is running too\n", g_dir);
        g_dir[0] = 0;
        return;
    }
    if (_chdir(g_dir) != 0) {
        printf("  cannot enter %s -- running in the current directory\n",
               g_dir);
        _rmdir(g_dir);
        g_dir[0] = 0;
    }
}

/* Anything left behind is a fixture some test did not remove, which is worth
   knowing about rather than deleting silently: the directory is only removed
   when it is empty, and its name is printed when it is not. */
static void leave_scratch(void)
{
    if (!g_dir[0]) return;
    if (_chdir("..") != 0) return;
    if (_rmdir(g_dir) != 0)
        printf("left behind: %s (a test did not remove its fixtures)\n",
               g_dir);
}

/* The color depth the suite asserts against, rather than the one the shell
 * it was started from happens to imply.
 *
 * The text backends write the escape a depth calls for, and a hundred and
 * thirty of these checks name that escape byte for byte.  Nothing set the
 * depth, so it came from COLORTERM and TERM -- and TERM is empty in
 * PowerShell, which reads as truecolor, and "xterm-256color" in Git Bash and
 * in mintty, which reads as 256.  So `build.ps1 -Test` said 0 failures and
 * `./build/tests.exe` from a Git Bash prompt in the same tree said 133, in
 * groups with nothing wrong in them, on one of the three terminals this
 * project supports.
 *
 * That is a verdict taken from the environment rather than from the code,
 * which is the fault this project cares about most: the suite has to measure
 * the same thing wherever it is run.  test_truecolor_by_name already ends by
 * putting these three back "so the rest of the suite is not run at sixteen
 * colors" -- this is the same sentence said at the start, where it also
 * covers every group that runs before that one.
 *
 * The groups that are about the depth set it themselves and put it back; they
 * are unaffected. */
static void fix_color_depth(void)
{
    (void)_putenv("COLORTERM=");
    (void)_putenv("TERM=");
    (void)_putenv("TERM_PROGRAM=");
    gty_term_detect_colors();
    if (gty_term_colors() != GTY_COLOR_TRUE)
        printf("  the color depth would not normalize -- the backend "
               "groups measure the escapes of whatever depth is in force\n");
}

static const struct {
    const char *name;
    void      (*run)(void);
} SUITES[] = {
    { "core",        gty_tests_core },
    { "interaction", gty_tests_interaction },
    { "proj",        gty_tests_proj },
    { "inflate",     gty_tests_inflate },
    { "deflate",     gty_tests_deflate },
    { "lzw",         gty_tests_lzw },
    { "jpeg",        gty_tests_jpeg },
    { "zstd",        gty_tests_zstd },
    { "lerc",        gty_tests_lerc },
    { "gdb",         gty_tests_gdb },
    { "tiff",        gty_tests_tiff },
    { "ers",         gty_tests_ers },
    { "grd",         gty_tests_grd },
    { "flat",        gty_tests_flat },
    { "netcdf",      gty_tests_netcdf },
    { "hdf5",        gty_tests_hdf5 },
    { "vector",      gty_tests_vector },
    { "las",         gty_tests_las },
    { "gdf",         gty_tests_gdf },
    { "geojson",     gty_tests_geojson },
    { "gpkg",        gty_tests_gpkg },
    { "stress",      gty_tests_stress },
};
#define NSUITES ((int)(sizeof SUITES / sizeof SUITES[0]))

/* Every suite in a process of its own, a few at once.
 *
 * One after another they came to take most of two minutes when the formats
 * arrived, nearly all of it opening damaged files, and a suite nobody waits
 * for is a suite nobody runs.  They were already strangers: each has its own
 * directory because two copies of this program had to be able to run at once.
 *
 * A child writes to a file rather than a pipe, so that its output is printed
 * whole and in order, and a child that dies without its last line is a
 * failure however it died. */
#define ATONCE 8

static int run_all(const char *exe)
{
    intptr_t pid[NSUITES];
    char     out[NSUITES][64];
    int      i, dead = 0;

    for (i = 0; i < NSUITES + ATONCE; i++) {
        int   k = i - ATONCE, rc = -1, checks = -1, fails = -1;
        char  line[512];
        FILE *f;

        /* The oldest is waited for before another starts. */
        if (k >= 0 && k < NSUITES) {
            if (pid[k] != -1) (void)_cwait(&rc, pid[k], 0);
            f = fopen(out[k], "r");
            while (f && fgets(line, sizeof line, f)) {
                int c, n;
                if (sscanf(line, "%d checks, %d failures", &c, &n) == 2) {
                    checks = c;
                    fails = n;
                } else if (line[0] != '\n') {
                    fputs(line, stdout);
                }
            }
            if (f) fclose(f);
            (void)remove(out[k]);
            if (checks < 0 || rc != (fails != 0)) {
                printf("  FAIL %s  stopped before its end, status %d\n",
                       SUITES[k].name, rc);
                dead++;
            }
            if (checks > 0) gty_test_checks += checks;
            if (fails > 0) gty_test_fails += fails;
        }
        if (i < NSUITES) {
            snprintf(out[i], sizeof out[i], "geotty-tests-%d-%s.txt",
                     (int)_getpid(), SUITES[i].name);
            fflush(stdout);
            pid[i] = _spawnl(_P_NOWAIT, exe, "tests", "-o", out[i],
                             SUITES[i].name, NULL);
        }
    }
    gty_test_fails += dead;
    printf("\n%d checks, %d failures\n", gty_test_checks, gty_test_fails);
    return gty_test_fails ? 1 : 0;
}

/* tests            every suite
 * tests NAME ...   those, in this process, which is what a debugger wants */
int main(int argc, char **argv)
{
    int i, k, at = 1;

    if (argc < 2) {
        char *exe = NULL;

        if (_get_pgmptr(&exe) != 0 || !exe) return 2;
        return run_all(exe);
    }
    if (strcmp(argv[1], "-o") == 0 && argc > 3) {
        if (!freopen(argv[2], "w", stdout)) return 2;
        at = 3;
    }
    for (i = at; i < argc; i++) {
        for (k = 0; k < NSUITES && strcmp(argv[i], SUITES[k].name) != 0; k++) {}
        if (k == NSUITES) {
            printf("no suite called %s; there are:", argv[i]);
            for (k = 0; k < NSUITES; k++) printf(" %s", SUITES[k].name);
            printf("\n");
            return 2;
        }
    }

    fix_color_depth();
    enter_scratch();
    for (i = at; i < argc; i++)
        for (k = 0; k < NSUITES; k++)
            if (strcmp(argv[i], SUITES[k].name) == 0) SUITES[k].run();
    close_group();
    leave_scratch();

    printf("\n%d checks, %d failures\n", gty_test_checks, gty_test_fails);
    return gty_test_fails ? 1 : 0;
}
