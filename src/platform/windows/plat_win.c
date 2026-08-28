/* plat_win.c -- Windows 11 implementation of the platform interface. */

#include "platform/platform.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
/* WIN32_LEAN_AND_MEAN drops this one, and CommandLineToArgvW lives in it.
   Without the declaration the call compiles to an int-returning function and
   the truncated pointer takes the process down. */
#include <shellapi.h>

#include "util/util.h"

/* ------------------------------------------------------------------ time */

int sc_stdout_is_terminal(void)
{
    DWORD mode;
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);

    /* GetConsoleMode succeeds only on a console handle, which is exactly the
       question -- redirected to a file or a pipe it fails, and that is the
       case where escapes would end up in somebody's data. */
    return h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode);
}

uint64_t sc_time_ns(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER t;

    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t);
    return (uint64_t)(t.QuadPart / freq.QuadPart) * 1000000000ull +
           (uint64_t)(t.QuadPart % freq.QuadPart) * 1000000000ull /
               (uint64_t)freq.QuadPart;
}


/* ------------------------------------------------------------------ files */

struct sc_file { HANDLE h; };

/* Paths are UTF-8 above this file, and Windows filenames are UTF-16.  The
   narrow API would encode them in the process code page instead, which cannot
   represent most of what a filename may contain -- so a survey under a path
   with an accent in it simply could not be opened.  Callers free with free(). */
static WCHAR *to_wide(const char *utf8)
{
    int n;
    WCHAR *w;

    if (!utf8) return NULL;
    n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (n <= 0) return NULL;
    w = sc_xmalloc((size_t)n * sizeof *w);
    if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, n) <= 0) {
        free(w);
        return NULL;
    }

    /* A path of 260 characters or more needs the extended-length prefix, or
       CreateFileW refuses it with "the system cannot find the path" -- which
       is a lie about a file that is sitting there, and the message this
       program built on top of it said "no such directory in that path" about
       a directory that exists.  Measured: 258 characters opened and 264 did
       not.
     *
     * `\\?\` turns off path normalisation as well as the length limit, so
       the path has to be normalised first -- backslashes, no `.` or `..`,
       fully qualified -- which is exactly what GetFullPathNameW does.  A UNC
       path needs `\\?\UNC\server\share`, its two leading backslashes replaced
       rather than kept.
     *
     * Only for the long ones.  A short path takes the same route it always
       has, so the change cannot affect the paths every existing run uses. */
    if (n >= MAX_PATH && wcsncmp(w, L"\\\\?\\", 4) != 0) {
        DWORD  full = GetFullPathNameW(w, 0, NULL, NULL);
        WCHAR *abs;

        if (full > 0) {
            abs = sc_xmalloc(((size_t)full + 8) * sizeof *abs);
            if (GetFullPathNameW(w, full, abs, NULL) > 0) {
                size_t unc = (abs[0] == L'\\' && abs[1] == L'\\') ? 1 : 0;
                size_t plen = unc ? 8 : 4;   /* \\?\UNC\ or \\?\ */
                WCHAR *out = sc_xmalloc((plen + wcslen(abs) + 1) * sizeof *out);

                if (unc) {
                    wcscpy(out, L"\\\\?\\UNC\\");
                    wcscat(out, abs + 2);
                } else {
                    wcscpy(out, L"\\\\?\\");
                    wcscat(out, abs);
                }
                free(abs);
                free(w);
                return out;
            }
            free(abs);
        }
    }
    return w;
}

static sc_file *file_wrap(HANDLE h)
{
    sc_file *f;
    if (h == INVALID_HANDLE_VALUE) return NULL;
    /* Only a file on a disk.  Windows keeps reserved device names in every
       directory -- CON, NUL, COM1, LPT1 and the rest -- and opening one
       succeeds, so `rv con` used to open the console and block for ever
       waiting to read a raster out of the keyboard.  A raster is a thing you
       can seek in; nothing else here is. */
    if (GetFileType(h) != FILE_TYPE_DISK) {
        CloseHandle(h);
        SetLastError(ERROR_INVALID_NAME);
        return NULL;
    }
    f = sc_xmalloc(sizeof *f);
    f->h = h;
    return f;
}

sc_file *sc_file_open_read(const char *path)
{
    WCHAR *w = to_wide(path);
    sc_file *f;

    if (!w) return NULL;
    /* FILE_SHARE_DELETE as well as the other two, so that this program is
       never in the way of whatever made the file.  Without it Windows refuses
       another process the rename and the delete -- with a sharing violation
       that names no program -- and a viewer that stops an export from
       replacing its own output is a worse bug than anything it could draw.
       Measured before it was added: neither succeeded while a raster was
       open.

       The handle stays valid after a delete: Windows keeps the bytes until
       the last one closes, the way unlink does, so a frame already being read
       finishes rather than tearing. */
    f = file_wrap(CreateFileW(w, GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE |
                              FILE_SHARE_DELETE, NULL,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL));
    free(w);
    return f;
}

void sc_file_why(const char *path, char *out, int outsz)
{
    WCHAR *w = to_wide(path);
    HANDLE h;
    DWORD  attr, e;

    if (!w) {
        snprintf(out, (size_t)outsz, "the name is not valid text");
        return;
    }

    /* Ask the same question the open asked, rather than a different one about
       the same path.  GetFileAttributes calls CON an ordinary file, so a
       check built on it says "permissions" about a console. */
    h = CreateFileW(w, GENERIC_READ,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD type = GetFileType(h);
        CloseHandle(h);
        free(w);
        if (type != FILE_TYPE_DISK)
            snprintf(out, (size_t)outsz,
                     "it is a device, not a file -- Windows keeps names like "
                     "CON and NUL in every directory");
        else
            snprintf(out, (size_t)outsz,
                     "it opens now, so whatever held it has let go");
        return;
    }

    e = GetLastError();
    attr = GetFileAttributesW(w);
    free(w);

    /* A directory is the one that catches people, because every shell
       completes one as readily as a file. */
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        snprintf(out, (size_t)outsz, "it is a directory");
        return;
    }

    /* A WSL path handed to a Windows program.
     *
     * This program runs perfectly well from a WSL shell -- checked, with a
     * Windows path -- and the first thing anybody there will type is the
     * path their shell just completed, which is /mnt/c/... .  Windows cannot
     * resolve that and says ERROR_PATH_NOT_FOUND, which comes out as "no
     * such directory in that path" and reads as though the file were
     * missing.  It is not: it is the same file under a name this side of the
     * boundary cannot spell.  Naming the drive costs three lines and saves
     * the reader working out that they have crossed one. */
    if (path[0] == '/' && path[1] == 'm' && path[2] == 'n' && path[3] == 't' &&
        path[4] == '/' && path[5] && path[6] == '/') {
        /* Offered as a path that can be pasted straight back, not as an
           instruction to convert one.  Forward slashes are fine here --
           checked, it opens -- so there is nothing for the reader to do but
           copy the drive letter and the rest. */
        snprintf(out, (size_t)outsz,
                 "that is a WSL path and this is a Windows program -- "
                 "try %c:%s",
                 path[5] >= 'a' && path[5] <= 'z' ? path[5] - 32 : path[5],
                 path + 6);
        return;
    }

    switch (e) {
    case ERROR_FILE_NOT_FOUND:
        snprintf(out, (size_t)outsz, "no such file");
        break;
    case ERROR_PATH_NOT_FOUND:
        snprintf(out, (size_t)outsz, "no such directory in that path");
        break;
    case ERROR_ACCESS_DENIED:
        snprintf(out, (size_t)outsz, "permission denied");
        break;
    case ERROR_INVALID_NAME:
        snprintf(out, (size_t)outsz, "not a usable filename");
        break;
    case ERROR_SHARING_VIOLATION:
        snprintf(out, (size_t)outsz, "another program has it open");
        break;
    default: {
        /* Windows' own words before a bare number: they are not as good as
           the sentences above, and they are far better than "error 1392". */
        char  msg[200];
        DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM |
                                     FORMAT_MESSAGE_IGNORE_INSERTS,
                                 NULL, e, 0, msg, (DWORD)sizeof msg, NULL);
        while (n > 0 && (msg[n - 1] == '\r' || msg[n - 1] == '\n' ||
                         msg[n - 1] == '.' || msg[n - 1] == ' '))
            msg[--n] = 0;
        if (n > 0) {
            /* Lower case, so it reads as the end of our sentence rather than
               the start of somebody else's. */
            if (msg[0] >= 'A' && msg[0] <= 'Z') msg[0] = (char)(msg[0] + 32);
            snprintf(out, (size_t)outsz, "%s", msg);
        } else {
            snprintf(out, (size_t)outsz, "Windows error %lu",
                     (unsigned long)e);
        }
        break;
    }
    }
}

sc_file *sc_file_create(const char *path)
{
    WCHAR *w = to_wide(path);
    sc_file *f;

    if (!w) return NULL;
    f = file_wrap(CreateFileW(w, GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL));
    free(w);
    return f;
}

/* The C runtime hands main() its arguments in the process code page, so a
   path this program can open is not necessarily one it can be given.  The
   real arguments are always available as UTF-16; this converts them once, to
   UTF-8, which is what everything above the platform layer speaks. */
char **sc_argv_utf8(int argc, char **argv, int *out_argc)
{
    LPWSTR  *wargv;
    int      wargc = 0, i;
    char   **out;

    wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (!wargv || wargc <= 0) {          /* no reason for this to happen */
        *out_argc = argc;
        return argv;
    }
    out = sc_xmalloc(((size_t)wargc + 1) * sizeof *out);
    for (i = 0; i < wargc; i++) {
        int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1,
                                    NULL, 0, NULL, NULL);
        if (n <= 0) {
            out[i] = sc_xmalloc(1);
            out[i][0] = 0;
            continue;
        }
        out[i] = sc_xmalloc((size_t)n);
        WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, out[i], n, NULL, NULL);
    }
    out[wargc] = NULL;
    LocalFree(wargv);
    *out_argc = wargc;
    return out;
}

/* One UTF-16 string as UTF-8, freed by the caller.  Two callers wanted it
   and had a copy each. */
static char *to_utf8(const WCHAR *w)
{
    int   n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *out;

    if (n <= 0) return NULL;
    out = sc_xmalloc((size_t)n);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, NULL, NULL);
    return out;
}

/* ASCII case folding only.  A filesystem folds far more than that, and
   getting Turkish dotless i right is not what a completion needs: the
   names in a survey directory are ASCII, and a prefix that is not simply
   does not match, which shows nothing rather than something wrong. */
static int ci_prefix(const char *name, const char *prefix, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        int a = (unsigned char)name[i], b = (unsigned char)prefix[i];

        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return 1;
}

int sc_dir_list(const char *dir, const char *prefix, char **out, int max)
{
    WIN32_FIND_DATAW fd;
    HANDLE  h;
    WCHAR  *pat;
    char    glob[1024];
    size_t  plen = prefix ? strlen(prefix) : 0;
    int     n = 0;

    if (max <= 0) return 0;
    /* FindFirstFileW matches case-insensitively and ignores what follows a
       `*`, so the prefix goes into the pattern and is checked again below.
       Asking Windows to do the matching alone would accept "Survey.tif"
       for "sur" -- which is right on this filesystem -- and also accept
       names the prefix does not start, which is not. */
    snprintf(glob, sizeof glob, "%s%s*",
             dir && *dir ? dir : ".\\", prefix ? prefix : "");
    pat = to_wide(glob);
    if (!pat) return -1;
    h = FindFirstFileW(pat, &fd);
    free(pat);
    if (h == INVALID_HANDLE_VALUE) {
        /* A pattern nothing matches fails exactly as an unreadable
           directory does, and the two want different sentences: "nothing
           starts with sur" is the user's own doing, "cannot read data\\"
           is the machine's.  The error code is the only thing that tells
           them apart. */
        DWORD e = GetLastError();

        return (e == ERROR_FILE_NOT_FOUND ||
                e == ERROR_NO_MORE_FILES) ? 0 : -1;
    }

    do {
        char *name;
        int   isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        size_t len;

        /* `.` and `..` complete to nothing anybody typed toward. */
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == 0 ||
             (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0)))
            continue;
        name = to_utf8(fd.cFileName);
        if (!name) continue;
        /* Checked again because FindFirstFileW matches a file's short
           8.3 name as well as its long one, so `pro*` can return a name
           that does not begin with "pro" at all.
         *
           Case-insensitively, because that is what this filesystem is:
           a survey typed as `abi` should find Abitibi, and completing it
           to the name as stored -- capital and all -- is what every
           shell on this system does. */
        if (plen && !ci_prefix(name, prefix, plen)) { free(name); continue; }
        len = strlen(name);
        if (isdir) {
            name = sc_xrealloc(name, len + 2);
            name[len] = '\\';       /* walk into it without a second Tab */
            name[len + 1] = 0;
        }
        out[n++] = name;
    } while (n < max && FindNextFileW(h, &fd));

    FindClose(h);
    return n;
}

char *sc_getenv_utf8(const char *name)
{
    WCHAR *wname = to_wide(name);
    DWORD  n;
    WCHAR *wval;
    char  *out;
    int    m;

    if (!wname) return NULL;
    /* Ask for the length first: the value may be longer than any buffer
       worth guessing at, and a PATH-sized log directory is not absurd. */
    n = GetEnvironmentVariableW(wname, NULL, 0);
    if (n == 0) { free(wname); return NULL; }        /* unset */
    wval = sc_xmalloc((size_t)n * sizeof *wval);
    n = GetEnvironmentVariableW(wname, wval, n);
    free(wname);
    if (n == 0 || wval[0] == 0) { free(wval); return NULL; }

    m = WideCharToMultiByte(CP_UTF8, 0, wval, -1, NULL, 0, NULL, NULL);
    if (m <= 0) { free(wval); return NULL; }
    out = sc_xmalloc((size_t)m);
    WideCharToMultiByte(CP_UTF8, 0, wval, -1, out, m, NULL, NULL);
    free(wval);
    return out;
}

int sc_file_stamp(const char *path, uint64_t *size, uint64_t *mtime)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    WCHAR *w = to_wide(path);
    int    ok;

    if (!w) return -1;
    ok = GetFileAttributesExW(w, GetFileExInfoStandard, &d) ? 0 : -1;
    free(w);
    if (ok != 0) return -1;

    if (size)
        *size = ((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
    if (mtime)
        *mtime = ((uint64_t)d.ftLastWriteTime.dwHighDateTime << 32) |
                 d.ftLastWriteTime.dwLowDateTime;
    return 0;
}

int sc_file_remove(const char *path)
{
    WCHAR *w = to_wide(path);
    int ok;

    if (!w) return -1;
    ok = DeleteFileW(w) ? 0 : -1;
    free(w);
    return ok;
}

void sc_file_close(sc_file *f)
{
    if (!f) return;
    CloseHandle(f->h);
    free(f);
}

int64_t sc_file_size(sc_file *f)
{
    LARGE_INTEGER sz;
    if (!f || !GetFileSizeEx(f->h, &sz)) return -1;
    return (int64_t)sz.QuadPart;
}

int sc_file_pread(sc_file *f, void *buf, size_t n, uint64_t off)
{
    char *p = buf;

    if (!f) return -1;
    while (n > 0) {
        OVERLAPPED ov;
        DWORD want = (DWORD)(n > 0x10000000u ? 0x10000000u : n);
        DWORD got = 0;

        memset(&ov, 0, sizeof ov);
        ov.Offset     = (DWORD)(off & 0xffffffffu);
        ov.OffsetHigh = (DWORD)(off >> 32);
        if (!ReadFile(f->h, p, want, &got, &ov) || got == 0) return -1;
        p   += got;
        off += got;
        n   -= got;
    }
    return 0;
}

int sc_file_pwrite(sc_file *f, const void *buf, size_t n, uint64_t off)
{
    const char *p = buf;

    if (!f) return -1;
    while (n > 0) {
        OVERLAPPED ov;
        DWORD want = (DWORD)(n > 0x10000000u ? 0x10000000u : n);
        DWORD put = 0;

        memset(&ov, 0, sizeof ov);
        ov.Offset     = (DWORD)(off & 0xffffffffu);
        ov.OffsetHigh = (DWORD)(off >> 32);
        if (!WriteFile(f->h, p, want, &put, &ov) || put == 0) return -1;
        p   += put;
        off += put;
        n   -= put;
    }
    return 0;
}

/* ---------------------------------------------------------------- threads */

struct sc_thread {
    HANDLE h;
    void (*fn)(void *);
    void  *arg;
};

static DWORD WINAPI thread_trampoline(LPVOID p)
{
    sc_thread *t = p;
    t->fn(t->arg);
    return 0;
}

sc_thread *sc_thread_start(void (*fn)(void *), void *arg)
{
    sc_thread *t = sc_xmalloc(sizeof *t);
    t->fn  = fn;
    t->arg = arg;
    t->h = CreateThread(NULL, 0, thread_trampoline, t, 0, NULL);
    if (!t->h) sc_fatal("CreateThread failed");
    return t;
}

void sc_thread_join(sc_thread *t)
{
    if (!t) return;
    WaitForSingleObject(t->h, INFINITE);
    CloseHandle(t->h);
    free(t);
}

typedef char sc_mutex_fits[sizeof(CRITICAL_SECTION) <= sizeof(sc_mutex) ? 1 : -1];

void sc_mutex_init(sc_mutex *m)    { InitializeCriticalSection((CRITICAL_SECTION *)m); }
void sc_mutex_destroy(sc_mutex *m) { DeleteCriticalSection((CRITICAL_SECTION *)m); }
void sc_mutex_lock(sc_mutex *m)    { EnterCriticalSection((CRITICAL_SECTION *)m); }
void sc_mutex_unlock(sc_mutex *m)  { LeaveCriticalSection((CRITICAL_SECTION *)m); }

typedef char sc_cond_fits[sizeof(CONDITION_VARIABLE) <= sizeof(sc_cond) ? 1 : -1];

void sc_cond_init(sc_cond *c)
{
    InitializeConditionVariable((CONDITION_VARIABLE *)c);
}

void sc_cond_destroy(sc_cond *c)
{
    SC_UNUSED(c);   /* condition variables need no teardown on Windows */
}

void sc_cond_wait(sc_cond *c, sc_mutex *m)
{
    SleepConditionVariableCS((CONDITION_VARIABLE *)c, (CRITICAL_SECTION *)m,
                             INFINITE);
}

void sc_cond_signal(sc_cond *c) { WakeConditionVariable((CONDITION_VARIABLE *)c); }
void sc_cond_broadcast(sc_cond *c) { WakeAllConditionVariable((CONDITION_VARIABLE *)c); }

void sc_event_init(sc_event *e)
{
    e->opaque[0] = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!e->opaque[0]) sc_fatal("CreateEvent failed");
}

void sc_event_signal(sc_event *e) { SetEvent((HANDLE)e->opaque[0]); }

int sc_event_wait(sc_event *e, int timeout_ms)
{
    DWORD t = timeout_ms < 0 ? INFINITE : (DWORD)timeout_ms;
    return WaitForSingleObject((HANDLE)e->opaque[0], t) == WAIT_OBJECT_0;
}

/* ---------------------------------------------------------------- console */

/* Input arrives on a dedicated thread so the UI loop can wait with a timeout
   without risking a blocking ReadFile on a console handle. */

#define IN_RING (1 << 16)

static HANDLE   g_in, g_out;
static DWORD    g_in_mode, g_out_mode;
static int      g_console_live;
static char     g_ring[IN_RING];
static size_t   g_head, g_tail;      /* head == tail means empty */
static sc_mutex g_ring_mu;
static sc_event g_ring_ev;

static size_t ring_used(void) { return (g_head - g_tail) & (IN_RING - 1); }

static void reader_thread(void *unused)
{
    char tmp[4096];
    DWORD got;

    SC_UNUSED(unused);
    for (;;) {
        if (!ReadFile(g_in, tmp, sizeof tmp, &got, NULL) || got == 0) break;

        sc_mutex_lock(&g_ring_mu);
        for (DWORD i = 0; i < got; i++) {
            size_t next = (g_head + 1) & (IN_RING - 1);
            if (next == g_tail) break;       /* full: drop the rest */
            g_ring[g_head] = tmp[i];
            g_head = next;
        }
        sc_mutex_unlock(&g_ring_mu);
        sc_event_signal(&g_ring_ev);
    }
}

/* The codepages as we found them, so they can be put back. */
static UINT g_out_cp, g_in_cp;

int sc_console_init(void)
{
    g_in  = GetStdHandle(STD_INPUT_HANDLE);
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (g_in == INVALID_HANDLE_VALUE || g_out == INVALID_HANDLE_VALUE) return -1;
    if (!GetConsoleMode(g_in, &g_in_mode))   return -1;
    if (!GetConsoleMode(g_out, &g_out_mode)) return -1;

    /* Both directions, and both remembered.
     *
     * Output, because the half-block and sextant glyphs are UTF-8 and any
     * other codepage renders them as mojibake.  Input, because a path typed
     * at the `:` prompt arrives as bytes in the input codepage -- the parser
     * decodes UTF-8, so anything else mis-decodes, and the one thing that
     * work was for was being able to type a path that can be opened from the
     * command line.
     *
     * Remembered because a codepage is the console's, not ours.  Leaving it
     * changed after we exit is the same discourtesy as leaving the alternate
     * screen up, and it can break an older program run afterwards in the same
     * window. */
    g_out_cp = GetConsoleOutputCP();
    g_in_cp  = GetConsoleCP();
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    if (!SetConsoleMode(g_out, g_out_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING |
                                   DISABLE_NEWLINE_AUTO_RETURN))
        return -1;
    /* Raw: no line buffering, echo, Ctrl-C translation or quick-edit. */
    if (!SetConsoleMode(g_in, ENABLE_VIRTUAL_TERMINAL_INPUT |
                                  ENABLE_EXTENDED_FLAGS | ENABLE_MOUSE_INPUT)) {
        SetConsoleMode(g_out, g_out_mode);
        if (g_out_cp) SetConsoleOutputCP(g_out_cp);
        if (g_in_cp)  SetConsoleCP(g_in_cp);
        return -1;
    }

    sc_mutex_init(&g_ring_mu);
    sc_event_init(&g_ring_ev);
    g_console_live = 1;

    /* Never joined: the thread is parked in ReadFile and dies with the
       process.  Cancelling console reads portably is not worth the code. */
    sc_thread_start(reader_thread, NULL);
    return 0;
}

static void (*g_interrupt_fn)(void);

static BOOL WINAPI ctrl_handler(DWORD type)
{
    switch (type) {
    case CTRL_BREAK_EVENT:
    case CTRL_CLOSE_EVENT:
    case CTRL_LOGOFF_EVENT:
    case CTRL_SHUTDOWN_EVENT:
        if (g_interrupt_fn) g_interrupt_fn();
        /* FALSE, so the default handler still ends the process.  Returning
           TRUE here would mean claiming to have dealt with a shutdown. */
        return FALSE;
    default:
        return FALSE;
    }
}

void sc_console_on_interrupt(void (*fn)(void))
{
    g_interrupt_fn = fn;
    SetConsoleCtrlHandler(ctrl_handler, fn != NULL);
}

void sc_console_restore(void)
{
    if (!g_console_live) return;
    g_console_live = 0;
    SetConsoleMode(g_in, g_in_mode);
    SetConsoleMode(g_out, g_out_mode);
    if (g_out_cp) SetConsoleOutputCP(g_out_cp);
    if (g_in_cp)  SetConsoleCP(g_in_cp);
}

/* What a standard handle actually is, when it is not a console. */
static const char *handle_kind(HANDLE h)
{
    if (!h || h == INVALID_HANDLE_VALUE) return "closed";
    switch (GetFileType(h)) {
    case FILE_TYPE_PIPE: return "a pipe";
    case FILE_TYPE_DISK: return "a file";
    /* A character device that is not a console: NUL is the one anybody
       actually meets, usually from a launcher that gave the child no
       terminal at all. */
    case FILE_TYPE_CHAR: return "a device such as NUL";
    default:             return "not a terminal";
    }
}

void sc_console_why(char *out, int outsz)
{
    HANDLE in  = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE out_h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD  mode;
    int    in_ok, out_ok;

    in_ok  = in != INVALID_HANDLE_VALUE && GetConsoleMode(in, &mode);
    out_ok = out_h != INVALID_HANDLE_VALUE && GetConsoleMode(out_h, &mode);

    if (!in_ok && !out_ok)
        snprintf(out, (size_t)outsz,
                 "neither standard input nor standard output is a terminal "
                 "(input is %s, output is %s)",
                 handle_kind(in), handle_kind(out_h));
    else if (!out_ok)
        snprintf(out, (size_t)outsz,
                 "standard output is %s rather than a terminal, so there is "
                 "nowhere to draw", handle_kind(out_h));
    else if (!in_ok)
        snprintf(out, (size_t)outsz,
                 "standard input is %s rather than a terminal, so there is "
                 "no keyboard to read", handle_kind(in));
    else
        /* Both are consoles and it still failed, which leaves the modes:
           another program holding them, or a console that will not take
           virtual terminal processing. */
        snprintf(out, (size_t)outsz,
                 "the console would not enter raw mode");
}

int sc_stderr_width(void)
{
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    int    c;

    if (!h || h == INVALID_HANDLE_VALUE) return 0;
    if (!GetConsoleScreenBufferInfo(h, &csbi)) return 0;   /* redirected */
    c = csbi.srWindow.Right - csbi.srWindow.Left + 1;
    return c > 0 ? c : 0;
}

void sc_console_size(int *cols, int *rows)
{
    CONSOLE_SCREEN_BUFFER_INFO csbi;

    *cols = 80;
    *rows = 24;
    if (g_out && GetConsoleScreenBufferInfo(g_out, &csbi)) {
        int c = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        int r = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
        if (c > 0) *cols = c;
        if (r > 0) *rows = r;
    }
}

/* Bytes that could not be written.  An image protocol fails silently and
   invisibly if part of its payload is dropped -- the terminal sees a truncated
   escape sequence and discards the whole thing -- so this is counted rather
   than ignored.  The viewer says it on the status line the first time and
   again only if it grows, and :stats carries the total; termcheck and passthru
   report it too, being the tools that push a payload until something breaks. */
static uint64_t g_dropped;

/* 32 KB at a time.  WriteFile to a console handle is documented to fail with
   ERROR_NOT_ENOUGH_MEMORY on large buffers when memory is tight, and the
   practical ceiling is well under 64 KB; a multi-megabyte frame written in one
   call is exactly the case that hits it.  Smaller writes also let the terminal
   start decoding before the whole frame has been handed over.

   Larger chunks were measured, since a 6.8 MB frame is 213 calls at this size
   and the write is most of a frame.  They do not help: three runs each in
   WezTerm gave a best frame of 63.1 ms at 32 KB and 63.4 ms at 1 MB.  The cost
   is what ConPTY does with the bytes, not the number of times it is handed
   them -- so this stays where it is, and the progressive-decoding argument
   above is the only reason that still has to hold. */
#define WRITE_CHUNK 0x8000u

void sc_console_write(const void *buf, size_t n)
{
    const char *p = buf;
    size_t      chunk = WRITE_CHUNK;

    if (!g_out) g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    while (n > 0) {
        DWORD want = (DWORD)(n > chunk ? chunk : n);
        DWORD put = 0;

        if (!WriteFile(g_out, p, want, &put, NULL)) {
            /* Out of memory means the buffer was too big, not that the write
               is impossible; halve it and try again, down to a floor.  The
               smaller size sticks for the rest of the payload. */
            if (GetLastError() == ERROR_NOT_ENOUGH_MEMORY && chunk > 1024) {
                chunk /= 2;
                continue;
            }
            g_dropped += n;
            return;
        }
        if (put == 0) { g_dropped += n; return; }
        p += put;
        n -= put;
    }
}

uint64_t sc_console_write_dropped(void) { return g_dropped; }

int sc_console_read(void *buf, size_t n, int timeout_ms)
{
    char  *out = buf;
    size_t got = 0;

    if (!g_console_live) return 0;

    sc_mutex_lock(&g_ring_mu);
    if (ring_used() == 0) {
        sc_mutex_unlock(&g_ring_mu);
        if (!sc_event_wait(&g_ring_ev, timeout_ms)) return 0;
        sc_mutex_lock(&g_ring_mu);
    }
    while (got < n && g_tail != g_head) {
        out[got++] = g_ring[g_tail];
        g_tail = (g_tail + 1) & (IN_RING - 1);
    }
    sc_mutex_unlock(&g_ring_mu);
    return (int)got;
}

/* ------------------------------------------------------------- clipboard */

/* CRLF on the way out, counted before anything is allocated.
 *
 * Everything that pastes on Windows expects it, and the case that matters
 * here is a column of numbers out of the inspect panel going into a
 * spreadsheet: with bare newlines it arrives as one cell. */
static size_t crlf_len(const char *s)
{
    size_t n = 0;

    for (; *s; s++) n += *s == '\n' ? 2u : 1u;
    return n;
}

int sc_clipboard_set(const char *utf8, char *err, int errsz)
{
    HGLOBAL  mem;
    WCHAR   *dst;
    char    *crlf;
    size_t   n, i;
    int      wide;

    if (!utf8) utf8 = "";

    /* Widened from the CRLF form rather than fixing up the wide string,
       so the conversion sees the exact bytes that will be pasted. */
    n = crlf_len(utf8);
    crlf = sc_xmalloc(n + 1);
    for (i = 0; *utf8; utf8++) {
        if (*utf8 == '\n') crlf[i++] = '\r';
        crlf[i++] = *utf8;
    }
    crlf[i] = 0;

    wide = MultiByteToWideChar(CP_UTF8, 0, crlf, -1, NULL, 0);
    if (wide <= 0) {
        free(crlf);
        snprintf(err, (size_t)errsz, "that text is not valid UTF-8");
        return -1;
    }
    /* GMEM_MOVEABLE because SetClipboardData takes ownership of a moveable
       block and frees it itself -- a fixed one leaks or faults depending on
       the version, and both are invisible until they are not. */
    mem = GlobalAlloc(GMEM_MOVEABLE, (size_t)wide * sizeof(WCHAR));
    if (!mem) {
        free(crlf);
        snprintf(err, (size_t)errsz, "out of memory for %zu characters", n);
        return -1;
    }
    dst = GlobalLock(mem);
    MultiByteToWideChar(CP_UTF8, 0, crlf, -1, dst, wide);
    GlobalUnlock(mem);
    free(crlf);

    /* NULL, not a window: a console program has no window of its own, and
       the clipboard does not need one.  It can still be held open by
       something else for a moment, which is the ordinary failure here and
       the reason this reports one rather than returning void. */
    if (!OpenClipboard(NULL)) {
        GlobalFree(mem);
        snprintf(err, (size_t)errsz,
                 "another program is holding the clipboard");
        return -1;
    }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, mem)) {
        CloseClipboard();
        GlobalFree(mem);
        snprintf(err, (size_t)errsz, "the clipboard refused the text");
        return -1;
    }
    /* Owned by the clipboard now; freeing it here would free it twice. */
    CloseClipboard();
    return 0;
}

const char *sc_path_basename(const char *path)
{
    const char *b = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\') b = p + 1;
    return b;
}
