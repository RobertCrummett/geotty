# shot.ps1 -- run a command in a real WezTerm and photograph the result.
#
# The terminal layer cannot be tested without a terminal, which normally means
# asking a human to look at their screen and describe it.  It does not have to:
# WezTerm can be started from a script, and the window it opens can be captured
# and looked at directly.  That closes the loop -- change, run, look -- without
# a person in the middle of every iteration.
#
# Only the WezTerm window is captured, not the whole desktop.
#
#   tools\shot.ps1 -Command "build\termcheck.exe" -Wait 3
#   tools\shot.ps1 -Command "build\rv.exe survey.rvr --gfx sixel" -Keys "q"
#
param(
    [Parameter(Mandatory=$true)][string]$Command,
    [double]$Wait = 2.5,
    [string]$Out  = "shot.png",
    [int]$Cols    = 0,          # 0 = let WezTerm choose a size that fits
    [int]$Rows    = 0,
    [string]$Keys = ""          # sent after the wait, before the capture
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W {
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [StructLayout(LayoutKind.Sequential)] public struct R {
        public int Left, Top, Right, Bottom;
    }
}
"@

# wezterm-gui.exe, not wezterm.exe.  The latter asks the running instance to do
# the work, which means it can exit 0 having opened a tab in the user's own
# window -- or, once the mux has an opinion, do nothing at all.  The GUI binary
# always creates its own process and its own window, which is both reliable and
# the only version of this that cannot disturb a session we do not own.
$wez = "C:\Program Files\WezTerm\wezterm-gui.exe"
if (-not (Test-Path $wez)) { throw "wezterm-gui not found at $wez" }

# A fixed grid keeps captures comparable between runs.
# --config is a global option and has to come before the subcommand.  Forcing
# a grid larger than the screen can hold is worse than useless: the program is
# told it has columns that are not there, its status line overruns, and the
# scroll that follows walks any image off the top of the screen.  Ask for a
# size only when one was requested.
$wargs = @()
if ($Cols -gt 0) { $wargs += @("--config", "initial_cols=$Cols") }
if ($Rows -gt 0) { $wargs += @("--config", "initial_rows=$Rows") }
$wargs += @("start", "--always-new-process",
           "--cwd", (Get-Location).Path,
           "--", "cmd.exe", "/c", $Command)
# Everything below must only ever touch a window this script opened.  The GUI
# runs in its own process rather than as a child of the one we start, so there
# is no parent link to follow -- which makes it dangerously easy to pick up the
# user's own terminal by accident, photograph their session and then kill it.
# So: record what already exists, and consider only what is new.
$before = @(Get-Process wezterm-gui -ErrorAction SilentlyContinue |
            ForEach-Object { $_.Id })

$proc = Start-Process -FilePath $wez -ArgumentList $wargs -PassThru

# Poll for the new window rather than sleeping a fixed time and hoping.  A
# process can exist for a while before it owns a window handle, and the whole
# run fails if we look one moment too early.
$gui = $null
$deadline = (Get-Date).AddSeconds([Math]::Max($Wait, 3) + 12)
while ((Get-Date) -lt $deadline) {
    $gui = Get-Process wezterm-gui -ErrorAction SilentlyContinue |
           Where-Object { $before -notcontains $_.Id -and $_.MainWindowHandle -ne 0 } |
           Sort-Object StartTime | Select-Object -Last 1
    if ($gui) { break }
    Start-Sleep -Milliseconds 250
}
if (-not $gui) {
    # Nothing new appeared.  Do not fall back to an existing window.
    throw "no new wezterm-gui window appeared -- refusing to touch an existing one"
}

# The window exists; now give the command its time to draw.
Start-Sleep -Seconds $Wait

# The capture copies screen pixels, not window contents, so anything overlapping
# the window is what gets photographed -- raise it first, always.  (PrintWindow
# would avoid stealing focus, but WezTerm draws with the GPU and comes back
# black through it.)
[void][W]::SetForegroundWindow($gui.MainWindowHandle)
Start-Sleep -Milliseconds 400

if ($Keys) {
    Add-Type -AssemblyName System.Windows.Forms
    [System.Windows.Forms.SendKeys]::SendWait($Keys)
    Start-Sleep -Milliseconds 800
    [void][W]::SetForegroundWindow($gui.MainWindowHandle)
    Start-Sleep -Milliseconds 200
}

$r = New-Object W+R
if (-not [W]::GetWindowRect($gui.MainWindowHandle, [ref]$r)) { throw "GetWindowRect failed" }
$w = $r.Right - $r.Left
$h = $r.Bottom - $r.Top
if ($w -le 0 -or $h -le 0) { throw "window has no area" }

$bmp = New-Object System.Drawing.Bitmap($w, $h)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
$bmp.Save((Join-Path (Get-Location).Path $Out), [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()

# Same rule on the way out: $gui is known to be new, $proc is ours by PID.
try { $gui.CloseMainWindow() | Out-Null } catch {}
Start-Sleep -Milliseconds 400
foreach ($p in @($proc, $gui)) {
    if ($null -eq $p) { continue }
    if ($p.Id -ne $gui.Id -and $p.Id -ne $proc.Id) { continue }
    try { if (-not $p.HasExited) { $p.Kill() } } catch {}
}
Write-Output "captured ${w}x${h} -> $Out"
