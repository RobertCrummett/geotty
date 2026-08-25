#include "test.h"

#include <errno.h>
#include <direct.h>
#include <process.h>
#include <stdlib.h>
#include <string.h>

int         sc_test_checks;
int         sc_test_fails;
const char *sc_test_group_name = "";

void sc_test_group(const char *name)
{
    sc_test_group_name = name;
    printf("%s\n", name);
}

/* The suite writes its fixtures under fixed names -- scintilla_test_*.rvr and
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
    snprintf(g_dir, sizeof g_dir, "scintilla-tests-%d", (int)_getpid());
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

int main(void)
{
    enter_scratch();

    sc_tests_core();
    sc_tests_interaction();
    sc_tests_proj();
    sc_tests_inflate();
    sc_tests_deflate();
    sc_tests_lzw();
    sc_tests_gdb();
    sc_tests_tiff();
    sc_tests_ers();
    sc_tests_stress();

    leave_scratch();

    printf("\n%d checks, %d failures\n", sc_test_checks, sc_test_fails);
    return sc_test_fails ? 1 : 0;
}
