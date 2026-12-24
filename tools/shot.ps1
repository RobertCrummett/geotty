# shot.ps1 -- run a command in a real WezTerm and photograph the result.
#
# The terminal layer cannot be tested without a terminal, which normally means
# asking a human to look at their screen and describe it.  It does not have to:
# WezTerm can be started from a script, and the window it opens can be captured
# and looked at directly.  That closes the loop -- change, run, look -- without
# a person in the middle of every iteration.
#
# -Command is run by `cmd.exe /c`, so paths in it want backslashes.  A
# forward slash makes cmd fail before the program starts and the window closes
# before it draws, which reads from here as the terminal never opening.
#
#   tools\shot.ps1 -Command "build\termcheck.exe" -Wait 3
#   tools\shot.ps1 -Command "build\geotty.exe survey.gty" -Terminal mintty
#   tools\shot.ps1 -Command "build\geotty.exe survey.gty" -Terminal alacritty
#   tools\shot.ps1 -Command "build\termcheck.exe" -Click "300,200"
#   tools\shot.ps1 -Command "build\geotty.exe survey.gty --gfx sixel" -Keys ":q{ENTER}"
#
# Prefer geotty's own --keys for setting up what is to be photographed:
#
#   tools\shot.ps1 -Command "build\geotty.exe --keys xv8l6j data\survey.gty"
#
# -Keys goes through SendKeys, which needs the window to have focus and does
# not reliably get it -- several photographs have come back showing a program
# that never received the keystroke, which looks exactly like a feature that
# does not work.  --keys is applied by the program itself before the first
# frame and cannot miss.  Use -Keys only for what has to happen after
# startup, such as responding to a resize.
#
# -Post is the better tool for that when plain characters will do.  It posts
# WM_CHAR to the window by handle, so it needs no focus at all: it cannot
# miss, and -- the reason it exists -- it cannot land anywhere else.  SendKeys
# types into whatever is in front, so a raise that quietly failed would type
# a pan sequence into whatever the person at the machine was doing.  Use
# -Post for characters, -Keys only for what WM_CHAR cannot say (function
# keys, modifiers, {ESC}).
#
#   tools\shot.ps1 -Command "build\geotty.exe survey.gty" -Post "jjjjjjjj"
#
# -PostGapMs spaces them out.  The default is faster than a person and slower
# than a key repeat, which is what makes a burst of them look like a held
# key to anything measuring the gaps.
#
# It reaches WezTerm and mintty and does NOT reach Windows Terminal: twenty
# keys posted there produced no frames at all, while the same twenty produced
# twenty-two in mintty.  Windows Terminal's top-level window is a frame around
# a child control, and WM_CHAR posted to the frame never reaches the control.
# Finding that child and posting to it would fix it and has not been done,
# because nothing needs driving in Windows Terminal yet.  Written down so that
# the next person to try does not spend the afternoon concluding the feature
# under test is broken when it is the keystrokes that never arrived.
#
# Finding the right window is the whole safety story here.  Processes are the
# wrong handle for it: WezTerm frequently puts a new window inside an already
# running wezterm-gui process, so no new process appears, and a process exposes
# only one MainWindowHandle however many windows it owns.  Identifying by
# process therefore either finds nothing or -- worse, and this is what the
# first version of this script did -- finds the user's own session, photographs
# it and kills it.
#
# So the window is labeled instead.  --class sets the Windows window class for
# every window this instance opens, and nothing else on the system carries that
# class, so the match is exact and can never be a window we do not own.
#
# Whatever happens after that window opens, it is closed again: the body runs
# in a try whose finally does the closing.  It did not, once, and the failure
# compounded -- a throw left the window up, and the next run could not raise
# its own window past the one still standing, so one failure turned into a
# run of them and a geotty.exe sat in front of the user.  Confirmed by throwing
# on purpose just after the window appears and finding nothing left behind.
param(
    [Parameter(Mandatory=$true)][string]$Command,
    [double]$Wait = 2.5,
    [string]$Out  = "shot.png",
    [int]$Cols    = 0,          # 0 = let WezTerm choose a size that fits
    [int]$Rows    = 0,
    [string]$Keys = "",         # sent after the wait, before the capture
    [string]$Post = "",         # the same, but posted to the window by
                                # handle instead of typed at the foreground
    [int]$PostGapMs = 40,       # milliseconds between posted characters
    [switch]$Raise,             # bring the window to the front to photograph
                                # it, instead of asking it to draw itself
    [string]$Run  = "",         # a command run on *this* machine after the
                                # wait -- for reaching the program under test
                                # by some route other than its keyboard
    [string]$Resize = "",       # "WxH" in pixels, applied before the capture
    [string]$Click = "",        # "X,Y" in the window's own pixels, or
                                # "X,Y,wheelup" / "X,Y,wheeldown";
                                # several separated by ";"
    [string[]]$TermConfig = @(), # KEY=VALUE settings for the terminal
                                 # itself, not for the program under test
    [string]$Terminal = "wezterm"   # or "wt", "mintty", "alacritty"
)

$ErrorActionPreference = "Stop"
$CLASS = "geotty-shot"
$minttyBat = $null

# Settle where the picture goes before anything else happens.  Getting this
# wrong used to cost a terminal launch, a five-second wait and a screen capture
# before failing with "The given path's format is not supported" -- which is
# .NET describing the string it was handed, not the mistake that produced it.
# The mistake is nearly always one of two: an absolute path, which the old code
# glued onto the working directory and turned into nonsense, or a directory
# that does not exist.  Both are worth saying plainly, and worth saying first.
$outPath = $Out
if (-not [System.IO.Path]::IsPathRooted($outPath)) {
    $outPath = Join-Path (Get-Location).Path $outPath
}
try {
    $outPath = [System.IO.Path]::GetFullPath($outPath)
} catch {
    throw ("-Out is not a usable path: '$Out'`n" +
           "  Give a file name (shot.png), a relative path (docs/shot.png) " +
           "or a full one (C:\tmp\shot.png).")
}
$outDir = [System.IO.Path]::GetDirectoryName($outPath)
if (-not (Test-Path -LiteralPath $outDir -PathType Container)) {
    throw ("-Out names a directory that does not exist: $outDir`n" +
           "  Create it first, or write into one that is already there.")
}
if ([System.IO.Path]::GetExtension($outPath) -eq "") {
    throw ("-Out has no file extension: $outPath`n" +
           "  The capture is written as PNG, so end the name in .png.")
}

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class W {
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r);
    // Without this the process is DPI-unaware, and Windows quietly rewrites
    // every coordinate it hands us: GetWindowRect returns logical pixels and
    // the screen copy comes back rescaled.  Measurements taken from such a
    // capture cannot be compared with the pixel sizes the terminal reports,
    // which are real ones -- and comparing them anyway is how a display scaled
    // at 120% turns into an imaginary bug in the image protocol.
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int w, int ht, uint flags);
    // The mouse is driven the same way a hand drives it, through the system
    // cursor, because that is the only path that reaches a terminal: there is
    // no "send a click to this window" that a terminal emulator will honor.
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, int data, IntPtr extra);
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int ht, bool repaint);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetWindowThreadProcessId(IntPtr h, ref int pid);
    [DllImport("user32.dll")] public static extern IntPtr PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f, IntPtr p);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    delegate bool EnumProc(IntPtr h, IntPtr p);
    [StructLayout(LayoutKind.Sequential)] public struct R {
        public int Left, Top, Right, Bottom;
    }
    // Every visible top-level window carrying the given class, optionally
    // narrowed to those whose title contains `title`.  WezTerm can be given a
    // class of its own and so needs no title; Windows Terminal shares one
    // class with every window the user already has open, so there the title is
    // the only thing that distinguishes ours -- and getting that wrong would
    // mean photographing, and later closing, somebody else's session.
    public static List<IntPtr> ByClass(string want, string title) {
        var hits = new List<IntPtr>();
        EnumWindows((h, p) => {
            if (IsWindowVisible(h)) {
                var c = new StringBuilder(256);
                GetClassNameW(h, c, 256);
                if (c.ToString() == want) {
                    if (title == null || title.Length == 0) {
                        hits.Add(h);
                    } else {
                        var t = new StringBuilder(512);
                        GetWindowTextW(h, t, 512);
                        if (t.ToString().Contains(title)) hits.Add(h);
                    }
                }
            }
            return true;
        }, IntPtr.Zero);
        return hits;
    }
}
"@

if ($Terminal -eq "wezterm") {
    # wezterm-gui.exe, not wezterm.exe.  The latter asks the running instance to
    # do the work and exits, which can leave a tab inside a window we do not own.
    $exe = "C:\Program Files\WezTerm\wezterm-gui.exe"
    if (-not (Test-Path $exe)) { throw "wezterm-gui not found at $exe" }
    $winclass = $CLASS
    $wintitle = ""

    # --config is a global option and has to precede the subcommand.  Forcing a
    # grid larger than the screen can hold is worse than useless: the program is
    # told it has columns that are not there, its status line overruns, and the
    # scroll that follows walks any image off the top of the screen.  Ask only
    # when asked.
    $wargs = @()
    if ($Cols -gt 0) { $wargs += @("--config", "initial_cols=$Cols") }
    if ($Rows -gt 0) { $wargs += @("--config", "initial_rows=$Rows") }
    # Settings for the terminal, so that a question about what it does when
    # configured differently can be photographed rather than argued about.
    # enable_kitty_graphics is the one this was added for: it is off by
    # default in WezTerm, and every measurement this project had taken of
    # Kitty graphics was therefore taken with the protocol switched off at
    # the far end.
    foreach ($c in $TermConfig) { $wargs += @("--config", $c) }
    $wargs += @("start", "--class", $CLASS,
                "--cwd", (Get-Location).Path,
                "--", "cmd.exe", "/c", $Command)
} elseif ($Terminal -eq "wt") {
    # Windows Terminal has no equivalent of --class: every one of its windows
    # carries the same one, including the user's.  --window -1 forces a new
    # window rather than a tab in an existing one, and --title gives it a name
    # nothing else will have, which is what makes the match safe.
    $exe = "wt.exe"
    $winclass = "CASCADIA_HOSTING_WINDOW_CLASS"
    $wintitle = $CLASS
    if ($Cols -gt 0 -or $Rows -gt 0) {
        # Silently doing nothing is worse than refusing: a measurement taken
        # at a size that was never applied looks like a result.
        Write-Warning ("-Cols/-Rows do not apply to Windows Terminal; " +
                       "use wt --size COLS,ROWS by hand, or -Terminal wezterm")
    }
    if ($TermConfig.Count -gt 0) {
        throw ("-TermConfig is a WezTerm thing; Windows Terminal is " +
               "configured through its settings file, and a photograph taken " +
               "as though the setting had applied would be a lie")
    }
    $wargs = @("--window", "-1", "new-tab", "--title", $CLASS,
               "--startingDirectory", (Get-Location).Path,
               "cmd.exe", "/c", $Command)
} elseif ($Terminal -eq "mintty") {
    # The terminal Git for Windows installs, and the reason it is worth
    # photographing: it is the one terminal on this machine that is not
    # WezTerm or Windows Terminal, and DCS survives the round trip to it,
    # which it does not to the other two.
    #
    # Matched the way Windows Terminal is -- shared class, unique title --
    # because mintty's own window class is shared with any Git Bash the user
    # already has open, and photographing one of those would be photographing
    # somebody's shell.
    $exe = "C:\Program Files\Git\usr\bin\mintty.exe"
    if (-not (Test-Path $exe)) { throw "mintty not found at $exe" }
    $winclass = "mintty"
    $wintitle = $CLASS

    # ConfirmExit=no or the WM_CLOSE at the end raises a "close?" dialog
    # instead of closing, and the window -- and the program under test -- are
    # still there when the next capture runs.  That left a geotty.exe holding
    # its own binary open, which the next build reported as
    # "LNK1104: cannot open file geotty.exe".
    if ($TermConfig.Count -gt 0) {
        throw "-TermConfig is a WezTerm thing; mintty takes -o instead"
    }
    $wargs = @("-o", "ConfirmExit=no", "-t", $CLASS)
    if ($Cols -gt 0 -and $Rows -gt 0) { $wargs += @("-s", "$Cols,$Rows") }
    elseif ($Cols -gt 0 -or $Rows -gt 0) {
        # Half a size is not a size: mintty takes both or neither, and
        # silently applying one of them is a measurement at a width nobody
        # asked for.
        throw "-Cols and -Rows go together for mintty"
    }

    # The command goes into a batch file rather than after -e.
    #
    # mintty is a Cygwin program and does its own command-line splitting;
    # handed `-e cmd.exe /c "build\geotty.exe survey.gty"` through PowerShell it
    # opened an interactive shell and ran nothing, which photographs as a
    # command prompt and reads as a program that produced no output.  One
    # argument with no spaces in it cannot be re-split, so that is what it
    # gets.
    #
    # Written a line at a time.  The first version built the cd line with `+`
    # inside the array literal, and PowerShell split it into three elements
    # instead of concatenating them -- so every mintty capture began with
    #
    #     The filename, directory name, or volume label syntax is incorrect.
    #     'C:\Users\...\geotty' is not recognized as an internal or ...
    #
    # and nobody noticed for a dozen photographs, because the program being
    # photographed drew over the top of it.  The cd was failing harmlessly
    # only because mintty inherits this script's working directory anyway,
    # which is exactly the kind of luck that stops being luck later.
    $minttyBat = Join-Path $env:TEMP "geotty-shot-$PID.bat"
    $cwd = (Get-Location).Path
    $bat = @()
    $bat += "@echo off"
    $bat += "cd /d `"$cwd`""
    $bat += $Command
    Set-Content -Path $minttyBat -Encoding ASCII -Value $bat
    $wargs += @("-e", $minttyBat)
} elseif ($Terminal -eq "alacritty") {
    # Added 15 November with the terminal itself, which is the first one here
    # that draws no pixels by any protocol and names itself by none: what geotty
    # shows in it is what geotty shows anywhere it knows nothing.
    #
    # Matched by title, as Windows Terminal and mintty are.  Its window class
    # is winit's and is literally "Window Class", shared with every other
    # program built on that library.  dynamic_title is turned off or the
    # title is replaced by cmd.exe's the moment the shell starts, and the
    # window this script is polling for stops existing by that name.
    $exe = "C:\Program Files\Alacritty\alacritty.exe"
    if (-not (Test-Path $exe)) { throw "alacritty not found at $exe" }
    $winclass = "Window Class"
    $wintitle = $CLASS
    if ($TermConfig.Count -gt 0) {
        throw "-TermConfig is a WezTerm thing; alacritty takes -o instead"
    }
    $wargs = @("--title", $CLASS, "-o", "window.dynamic_title=false")
    if ($Cols -gt 0 -and $Rows -gt 0) {
        $wargs += @("-o", "window.dimensions.columns=$Cols",
                    "-o", "window.dimensions.lines=$Rows")
    } elseif ($Cols -gt 0 -or $Rows -gt 0) {
        throw "-Cols and -Rows go together for alacritty"
    }
    $wargs += @("--working-directory", "`"$((Get-Location).Path)`"",
                "-e", "cmd.exe", "/c", $Command)
} else {
    throw "-Terminal must be wezterm, wt, mintty or alacritty"
}

# The terminal being launched sets its own identity; the one this script was
# started from must not leak into it.  Without this, running the harness from
# WezTerm hands TERM_PROGRAM=WezTerm to Windows Terminal, the program under
# test believes it, picks a protocol Windows Terminal does not implement, and
# draws a black screen -- a bug in the measurement that looks exactly like a
# bug in the program.
foreach ($v in @("TERM_PROGRAM", "TERM_PROGRAM_VERSION", "TERM",
                 "WEZTERM_PANE", "WEZTERM_UNIX_SOCKET", "WEZTERM_EXECUTABLE",
                 "WT_SESSION", "WT_PROFILE_ID", "COLORTERM")) {
    Remove-Item "env:$v" -ErrorAction SilentlyContinue
}

# Opt in to real pixels before anything measures or captures.  -4 is
# DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2; it fails harmlessly on a display
# at 100%, where there is nothing to correct.
try { [void][W]::SetProcessDpiAwarenessContext([IntPtr](-4)) } catch { }

$before = [W]::ByClass($winclass, $wintitle)
$proc = Start-Process -FilePath $exe -ArgumentList $wargs -PassThru

# Poll for the window rather than sleeping a fixed time and hoping.
# Everything this script has to undo, in one place so it can be undone from
# more than one.
#
# It used to live at the end of the success path, which meant any throw after
# the window opened left the window open -- and the throw that actually
# happens is the foreground check three lines of setup later.  Twice that
# left a geotty.exe running in front of the user, and the second time the next
# attempt could not raise its own window because the first one was still
# there, so one failure quietly became a run of them.  It is a finally block
# now.
#
# Idempotent on purpose: it is called from a finally that also runs after the
# normal close, and asking a window that has gone to close again must be
# quiet rather than an error.
# Is this bitmap all one color?  Then it is not a picture of anything.
#
# Sampled on a coarse grid rather than read whole: a 2 megapixel bitmap read a
# pixel at a time through GetPixel takes longer than the photograph did, and
# any blank frame is blank everywhere.
function Test-Uniform {
    param($bmp)

    $first = $bmp.GetPixel(0, 0)
    for ($y = 0; $y -lt $bmp.Height; $y += 37) {
        for ($x = 0; $x -lt $bmp.Width; $x += 41) {
            if ($bmp.GetPixel($x, $y) -ne $first) { return $false }
        }
    }
    return $true
}

function Close-Shot {
    param([IntPtr]$hwnd, $proc, [string]$minttyBat)

    if ($minttyBat) { Remove-Item $minttyBat -ErrorAction SilentlyContinue }
    if ($hwnd -eq [IntPtr]::Zero -or -not [W]::IsWindow($hwnd)) {
        try { if ($proc -and -not $proc.HasExited) { $proc.Kill() } } catch {}
        return
    }

    # Close by window handle, never by process: the process may well be hosting the
    # user's session too.  WM_CLOSE on our own window is the whole cleanup.
    [void][W]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 500
    try { if ($proc -and -not $proc.HasExited) { $proc.Kill() } } catch {}

    # Then check it actually went.
    #
    # WM_CLOSE is a request, and a terminal running a full-screen program does not
    # always grant it -- mintty has left a window and a geotty.exe behind twice now,
    # once in front of the user and once holding its own binary open so the next
    # build failed with "LNK1104: cannot open file geotty.exe".  Killing $proc does
    # not always help either: mintty runs as a pair and the one this script
    # started is not always the one owning the window.
    #
    # So the window is asked, waited for, and then closed the blunt way -- by the
    # process that owns it, which is found from the window rather than guessed.
    if ([W]::IsWindow($hwnd)) {
        $owner = 0
        [void][W]::GetWindowThreadProcessId($hwnd, [ref]$owner)
        for ($i = 0; $i -lt 8 -and [W]::IsWindow($hwnd); $i++) {
            Start-Sleep -Milliseconds 250
        }
        if ([W]::IsWindow($hwnd) -and $owner -ne 0) {
            # Said only where it is news.  mintty refuses WM_CLOSE every
            # single time -- it is the reason the paragraph above exists --
            # so announcing it on every capture puts twenty-one warnings in
            # a matrix run that is going perfectly, and a warning that is
            # always there is one people stop reading.  Anywhere else it has
            # not happened before and is worth knowing.
            if ($Terminal -ne "mintty") {
                Write-Host "window did not close on request; ending process $owner"
            }
            try { Stop-Process -Id $owner -Force -ErrorAction Stop } catch {}
        }
    }
}

$hwnd = [IntPtr]::Zero
$deadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $deadline) {
    $now = [W]::ByClass($winclass, $wintitle) |
           Where-Object { $before -notcontains $_ }
    if ($now) { $hwnd = @($now)[-1]; break }
    Start-Sleep -Milliseconds 200
}
if ($hwnd -eq [IntPtr]::Zero) {
    # Name the cause that is nearly always the cause.  -Command is handed to
    # `cmd.exe /c`, and cmd will not run a program whose path is written with
    # forward slashes: it reads the first one as the start of a switch, fails
    # immediately, and the terminal closes before it has drawn anything.  What
    # that looks like from here is indistinguishable from a terminal that
    # refused to start, and two attempts at a measurement were spent on the
    # wrong half of it -- once on the theory that WezTerm was folding the
    # window into a running instance, which it does not.
    $hint = ""
    if ($Command -match '(^|\s)[\w.]+/') {
        $hint = "  The command has a forward slash in a path; cmd.exe needs " +
                "backslashes and exits at once without one."
    }
    throw "no new $Terminal window matching class $winclass appeared.$hint"
}

# From here the window exists, so from here it has to be closed again however
# this ends -- a throw, an early exit, or the photograph being taken.
try {
    # Loaded here rather than beside the first use: two of the three things this
    # script can do after the wait need it, and one of them used to load it only
    # when the other had already run.
    Add-Type -AssemblyName System.Windows.Forms

    Start-Sleep -Seconds $Wait

    # Resizing after the program has drawn is the only way to test that it survives
    # a resize.  The program hears about it through the console, not from us.
    if ($Resize) {
        if ($Resize -notmatch '^(\d+)x(\d+)$') { throw "-Resize wants WxH in pixels" }
        $rw = [int]$Matches[1]
        $rh = [int]$Matches[2]
        $r0 = New-Object W+R
        if (-not [W]::GetWindowRect($hwnd, [ref]$r0)) { throw "GetWindowRect failed" }
        [void][W]::MoveWindow($hwnd, $r0.Left, $r0.Top, $rw, $rh, $true)
        Start-Sleep -Seconds 2
    }

    # The capture copies screen pixels, not window contents, so anything overlapping
    # the window is what gets photographed -- raise it first.  (PrintWindow would
    # avoid stealing focus, but WezTerm draws with the GPU and comes back black.)
    #
    # SetForegroundWindow alone is not enough and its failure is silent: Windows
    # refuses the call whenever the caller does not already own the foreground,
    # returns false, and the capture then photographs whatever is on top.  That
    # came back as "NOTHING DREW -- 0.00% colored" for backends that draw
    # perfectly, moving from run to run, which is the worst kind of test result:
    # it reads as a finding about the program and is a finding about the desktop.
    #
    # So the window is made topmost first -- which needs no foreground rights and
    # is what actually guarantees nothing overlaps it -- and then the foreground
    # is checked rather than assumed.  If it cannot be had, this refuses to take
    # the photograph at all.
    function Raise-Window([IntPtr]$h) {
        $HWND_TOPMOST = [IntPtr](-1)
        $SWP = 0x0001 -bor 0x0002 -bor 0x0040   # NOSIZE | NOMOVE | SHOWWINDOW
        [void][W]::ShowWindow($h, 9)            # SW_RESTORE, in case it minimized
        [void][W]::SetWindowPos($h, $HWND_TOPMOST, 0, 0, 0, 0, $SWP)
        for ($i = 0; $i -lt 12; $i++) {
            [void][W]::SetForegroundWindow($h)
            Start-Sleep -Milliseconds 250
            if ([W]::GetForegroundWindow() -eq $h) { return }
            # A window that has gone is a different failure and needs a different
            # sentence: the raise cannot succeed and never will, and the cause is
            # almost always the command itself -- a bad argument, a quoting
            # mistake, a missing exe.  Saying "could not bring it to the
            # foreground" about a window that no longer exists sends the reader
            # looking at window management.
            if (-not [W]::IsWindow($h)) {
                throw ("the $Terminal window closed before it could be " +
                       "photographed -- the command it was given probably " +
                       "failed straight away.  Run it in a terminal by hand: " +
                       $Command)
            }
        }
        throw ("could not bring the $Terminal window to the foreground after " +
               "three seconds -- refusing to photograph whatever is on top of it")
    }

    if ($Raise) { Raise-Window $hwnd }

    # Clicks, in the window's own pixels rather than the screen's, so a
    # coordinate written down in a test still means the same place when the window
    # opens somewhere else.  Before -Keys rather than after: the useful order is
    # "do something, then quit", and nothing wants a keystroke that has to precede
    # a click.
    #
    # The system cursor really moves, which is the only way to reach a terminal
    # emulator -- none of them accept a synthesized WM_LBUTTONDOWN from outside.
    # It is put back afterward, because moving somebody's pointer and leaving it
    # there is rude and because the next capture would inherit it.
    if ($Click) {
        $rc = New-Object W+R
        if (-not [W]::GetWindowRect($hwnd, [ref]$rc)) { throw "GetWindowRect failed" }
        $was = [System.Windows.Forms.Cursor]::Position

        foreach ($one in $Click.Split(";")) {
            if ($one -notmatch '^\s*(\d+),(\d+)(,(wheelup|wheeldown))?\s*$') {
                throw ("-Click wants X,Y or X,Y,wheelup or X,Y,wheeldown in " +
                       "window pixels, several separated by ';' -- got '$one'")
            }
            $cx = [int]$Matches[1]
            $cy = [int]$Matches[2]
            $wheel = $Matches[4]

            [void][W]::SetCursorPos($rc.Left + $cx, $rc.Top + $cy)
            Start-Sleep -Milliseconds 250
            if ($wheel) {
                # WHEEL, one notch; the sign is the direction.
                [W]::mouse_event(0x0800, 0, 0,
                                 $(if ($wheel -eq "wheelup") { 120 } else { -120 }),
                                 [IntPtr]::Zero)
            } else {
                [W]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)   # LEFTDOWN
                Start-Sleep -Milliseconds 120
                [W]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)   # LEFTUP
            }
            Start-Sleep -Milliseconds 400
        }
        [System.Windows.Forms.Cursor]::Position = $was
        Start-Sleep -Milliseconds 200
    }

    # Something done to the program under test from outside it, after it has
    # started and before the photograph.  -Keys and -Click reach it through the
    # terminal; this reaches it any other way -- today, raising a console control
    # event in it, which no keystroke on this machine can be made to do.
    #
    # Run before -Keys for the same reason clicks are: the useful order is "do
    # something, then quit".
    if ($Run) {
        Write-Host "run: $Run"
        & cmd.exe /c $Run
        Start-Sleep -Milliseconds 1200
        if (-not [W]::IsWindow($hwnd)) {
            Write-Host "window closed after -Run; no capture taken"
            exit 0
        }
        if ($Raise) { Raise-Window $hwnd }
    }

    if ($Post) {
        foreach ($ch in $Post.ToCharArray()) {
            # 0x0102 is WM_CHAR.  lParam is a repeat count of one; the scan
            # code and flags are not read by anything that takes text this
            # way, and posting rather than sending keeps this off the
            # terminal's thread.
            [void][W]::PostMessage($hwnd, 0x0102, [IntPtr][int][char]$ch,
                                   [IntPtr]1)
            Start-Sleep -Milliseconds $PostGapMs
        }
        Start-Sleep -Milliseconds 500
        if (-not [W]::IsWindow($hwnd)) {
            Write-Host "window closed after -Post; no capture taken"
            exit 0
        }
    }

    if ($Keys) {
        [System.Windows.Forms.SendKeys]::SendWait($Keys)
        Start-Sleep -Milliseconds 800
        # Sending q to a program whose job is to quit is a legitimate use of this
        # -- mousecheck.ps1 does exactly that, so termcheck reaches its own exit
        # and writes its report -- and there is then nothing left to photograph.
        # That is the run doing what it was asked, not a failure.
        if (-not [W]::IsWindow($hwnd)) {
            Write-Host "window closed after -Keys; no capture taken"
            exit 0
        }
        if ($Raise) { Raise-Window $hwnd }
    }

    $r = New-Object W+R
    if (-not [W]::GetWindowRect($hwnd, [ref]$r)) { throw "GetWindowRect failed" }
    $w = $r.Right - $r.Left
    $h = $r.Bottom - $r.Top
    if ($w -le 0 -or $h -le 0) { throw "window has no area" }

    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)

    # Ask the window to draw itself into our bitmap rather than copying
    # whatever happens to be on the glass.  Nothing has to be in front, so
    # nothing flashes over whoever is using the machine -- which matters
    # because this runs on somebody's desktop while they are working on it,
    # and a photograph that steals the foreground twice a minute is its own
    # kind of damage.
    #
    # This was tried once and written off as coming back black: WezTerm draws
    # with the GPU and a plain PrintWindow does not see that.  The missing
    # piece was flag 2, PW_RENDERFULLCONTENT, which exists for exactly that
    # case.  With it, a GPU-drawn WezTerm captures correctly -- raster,
    # colorbar, scale bar and status line all present -- with the window
    # untouched behind whatever is in front of it.
    #
    # Black is still the failure mode to expect on a terminal that has not
    # been tried, so it is checked for rather than trusted: a capture that
    # comes back all one color is not a picture of anything, and the raise
    # is what to fall back on.
    $printed = $false
    if (-not $Raise) {
        $hdc = $g.GetHdc()
        $printed = [W]::PrintWindow($hwnd, $hdc, 2)
        $g.ReleaseHdc($hdc)
        if ($printed -and (Test-Uniform $bmp)) {
            Write-Host "PrintWindow came back blank; raising the window instead"
            $printed = $false
        }
    }
    if (-not $printed) {
        Raise-Window $hwnd
        $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
    }
    $bmp.Save($outPath, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()

    Write-Output "captured ${w}x${h} -> $outPath"
}
finally {
    Close-Shot $hwnd $proc $minttyBat
}

# Explicit, because without it PowerShell hands back whatever the last native
# command happened to return -- and with -Run that is somebody else's program.
# A capture that succeeded reported 58 once, which any caller checking the
# status would have read as a failed photograph.
exit 0
