/* interrupt.c -- raise Ctrl+Break in another program's console.
 *
 * The viewer installs a console control handler so that being interrupted
 * still puts the terminal back: leaves the alternate screen, shows the
 * cursor, turns mouse reporting off.  That handler had never been fired by
 * anything but hope.  It cannot be fired from the outside in the ordinary
 * way -- SendKeys can deliver the *keystroke* Ctrl+Break to a window, and no
 * terminal on this machine turns it into a console control event -- so this
 * asks Windows to do it directly.
 *
 *     interrupt PID
 *     interrupt NAME.exe
 *
 * A name rather than only a number because the caller is a script, and the
 * script would otherwise have to find the number and hand it over through a
 * shell -- which on this machine means a quoted argument through `cmd /c`,
 * and that has already broken the harness twice.  A name has no spaces in it.
 *
 * The mechanism is three calls.  A process has at most one console, so this
 * one lets go of its own, attaches to the target's, and raises the event
 * there.  The event goes to every process attached to that console, which
 * includes the cmd.exe running whatever script started the target -- cmd
 * answers a break with "Terminate batch job (Y/N)?", and seeing that prompt
 * on a *normal* screen rather than over a half-drawn raster is exactly the
 * evidence this exists to produce.
 *
 * It also goes to this process, which would end it before it could report.
 * Hence the handler that ignores it: SetConsoleCtrlHandler(NULL, TRUE) sets
 * the ignore flag for Ctrl+C, and the explicit TRUE-returning handler covers
 * Ctrl+Break, which the ignore flag does not.
 */
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The newest process with this image name, or 0.
 *
 * Newest, because the one a script has just started is the one it means, and
 * an older copy left over from a previous run is exactly what would otherwise
 * be interrupted instead -- silently, and looking like the right answer. */
static DWORD by_name(const char *want, int *ncand)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 e;
    DWORD best = 0;
    FILETIME newest = {0, 0};

    *ncand = 0;
    if (snap == INVALID_HANDLE_VALUE) return 0;
    e.dwSize = sizeof e;
    if (Process32First(snap, &e)) {
        do {
            HANDLE h;
            FILETIME c, x, k, u;

            if (_stricmp(e.szExeFile, want) != 0) continue;
            (*ncand)++;
            h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                            e.th32ProcessID);
            if (!h) continue;
            if (GetProcessTimes(h, &c, &x, &k, &u) &&
                CompareFileTime(&c, &newest) >= 0) {
                newest = c;
                best = e.th32ProcessID;
            }
            CloseHandle(h);
        } while (Process32Next(snap, &e));
    }
    CloseHandle(snap);
    return best;
}

static BOOL WINAPI swallow(DWORD type)
{
    (void)type;
    return TRUE;                /* handled -- do not end this process */
}

int main(int argc, char **argv)
{
    DWORD pid;

    if (argc != 2) {
        fprintf(stderr,
                "usage: interrupt PID | NAME.exe\n"
                "\n"
                "  Raises Ctrl+Break in the console the given process is\n"
                "  attached to, so a program's interrupt handling can be\n"
                "  driven from a script.  Every process on that console\n"
                "  gets the event; there is no way to single one out unless\n"
                "  it was started in its own process group.\n");
        return 2;
    }

    pid = (DWORD)strtoul(argv[1], NULL, 10);
    if (pid == 0) {
        int n = 0;

        pid = by_name(argv[1], &n);
        if (pid == 0) {
            fprintf(stderr, "interrupt: nothing running called %s\n",
                    argv[1]);
            return 1;
        }
        /* Said out loud.  Picking one of several silently is how a script
           interrupts last week's leftover and reports it as this run. */
        printf("interrupt: %s is %lu%s\n", argv[1], (unsigned long)pid,
               n > 1 ? " (the newest of several)" : "");
    }

    SetConsoleCtrlHandler(swallow, TRUE);

    /* Detaching is allowed to fail: a process started without a console has
       nothing to let go of, and that is the good case rather than an error. */
    FreeConsole();

    if (!AttachConsole(pid)) {
        DWORD e = GetLastError();
        fprintf(stderr, "interrupt: cannot attach to the console of %lu: %s\n",
                (unsigned long)pid,
                e == ERROR_INVALID_HANDLE
                    ? "it has no console -- a GUI process, or one already gone"
                : e == ERROR_ACCESS_DENIED
                    ? "this process already has one it could not let go of"
                : e == ERROR_INVALID_PARAMETER
                    ? "no such process"
                    : "unexpected error");
        return 1;
    }

    if (!GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, 0)) {
        fprintf(stderr, "interrupt: the event was refused (error %lu)\n",
                (unsigned long)GetLastError());
        return 1;
    }
    return 0;
}
