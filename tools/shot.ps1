# shot.ps1 -- run a command in a real WezTerm and photograph the result.
#
# The terminal layer cannot be tested without a terminal, which normally means
# asking a human to look at their screen and describe it.  It does not have to:
# WezTerm can be started from a script, and the window it opens can be captured
# and looked at directly.  That closes the loop -- change, run, look -- without
# a person in the middle of every iteration.
#
#   tools\shot.ps1 -Command "build\termcheck.exe" -Wait 3
#   tools\shot.ps1 -Command "build\rv.exe survey.rvr --gfx sixel" -Keys "q"
#
# Finding the right window is the whole safety story here.  Processes are the
# wrong handle for it: WezTerm frequently puts a new window inside an already
# running wezterm-gui process, so no new process appears, and a process exposes
# only one MainWindowHandle however many windows it owns.  Identifying by
# process therefore either finds nothing or -- worse, and this is what the
# first version of this script did -- finds the user's own session, photographs
# it and kills it.
#
# So the window is labelled instead.  --class sets the Windows window class for
# every window this instance opens, and nothing else on the system carries that
# class, so the match is exact and can never be a window we do not own.
param(
    [Parameter(Mandatory=$true)][string]$Command,
    [double]$Wait = 2.5,
    [string]$Out  = "shot.png",
    [int]$Cols    = 0,          # 0 = let WezTerm choose a size that fits
    [int]$Rows    = 0,
    [string]$Keys = "",         # sent after the wait, before the capture
    [string]$Resize = ""        # "WxH" in pixels, applied before the capture
)

$ErrorActionPreference = "Stop"
$CLASS = "scintilla-shot"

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
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int ht, bool repaint);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f, IntPtr p);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    delegate bool EnumProc(IntPtr h, IntPtr p);
    [StructLayout(LayoutKind.Sequential)] public struct R {
        public int Left, Top, Right, Bottom;
    }
    // Every visible top-level window carrying the given class.
    public static List<IntPtr> ByClass(string want) {
        var hits = new List<IntPtr>();
        EnumWindows((h, p) => {
            if (IsWindowVisible(h)) {
                var c = new StringBuilder(256);
                GetClassNameW(h, c, 256);
                if (c.ToString() == want) hits.Add(h);
            }
            return true;
        }, IntPtr.Zero);
        return hits;
    }
}
"@

# wezterm-gui.exe, not wezterm.exe.  The latter asks the running instance to do
# the work and exits, which can leave a tab inside a window we do not own.
$wez = "C:\Program Files\WezTerm\wezterm-gui.exe"
if (-not (Test-Path $wez)) { throw "wezterm-gui not found at $wez" }

# --config is a global option and has to precede the subcommand.  Forcing a grid
# larger than the screen can hold is worse than useless: the program is told it
# has columns that are not there, its status line overruns, and the scroll that
# follows walks any image off the top of the screen.  Ask only when asked.
$wargs = @()
if ($Cols -gt 0) { $wargs += @("--config", "initial_cols=$Cols") }
if ($Rows -gt 0) { $wargs += @("--config", "initial_rows=$Rows") }
$wargs += @("start", "--class", $CLASS,
            "--cwd", (Get-Location).Path,
            "--", "cmd.exe", "/c", $Command)

# Opt in to real pixels before anything measures or captures.  -4 is
# DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2; it fails harmlessly on a display
# at 100%, where there is nothing to correct.
try { [void][W]::SetProcessDpiAwarenessContext([IntPtr](-4)) } catch { }

$before = [W]::ByClass($CLASS)
$proc = Start-Process -FilePath $wez -ArgumentList $wargs -PassThru

# Poll for the window rather than sleeping a fixed time and hoping.
$hwnd = [IntPtr]::Zero
$deadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $deadline) {
    $now = [W]::ByClass($CLASS) | Where-Object { $before -notcontains $_ }
    if ($now) { $hwnd = @($now)[-1]; break }
    Start-Sleep -Milliseconds 200
}
if ($hwnd -eq [IntPtr]::Zero) { throw "no window with class $CLASS appeared" }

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
[void][W]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 400

if ($Keys) {
    Add-Type -AssemblyName System.Windows.Forms
    [System.Windows.Forms.SendKeys]::SendWait($Keys)
    Start-Sleep -Milliseconds 800
    [void][W]::SetForegroundWindow($hwnd)
    Start-Sleep -Milliseconds 200
}

$r = New-Object W+R
if (-not [W]::GetWindowRect($hwnd, [ref]$r)) { throw "GetWindowRect failed" }
$w = $r.Right - $r.Left
$h = $r.Bottom - $r.Top
if ($w -le 0 -or $h -le 0) { throw "window has no area" }

$bmp = New-Object System.Drawing.Bitmap($w, $h)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
$bmp.Save((Join-Path (Get-Location).Path $Out), [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()

# Close by window handle, never by process: the process may well be hosting the
# user's session too.  WM_CLOSE on our own window is the whole cleanup.
[void][W]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 500
try { if ($proc -and -not $proc.HasExited) { $proc.Kill() } } catch {}

Write-Output "captured ${w}x${h} -> $Out"
