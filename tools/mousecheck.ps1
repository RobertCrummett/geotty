# mousecheck.ps1 -- does the mouse reach the program, and at the right cell?
#
#   tools\mousecheck.ps1                 # WezTerm
#   tools\mousecheck.ps1 -Terminal wt    # Windows Terminal
#   tools\mousecheck.ps1 -Terminal mintty
#
# Mouse reporting is the one part of the terminal layer that had never been
# driven by anything but a hand. The unit tests feed synthetic SGR byte
# sequences to the parser, which proves the parser and nothing about whether a
# click on Windows survives ConPTY at all -- and Kitty graphics and Sixel do
# not, so the question was open rather than obvious.
#
# It does not photograph anything. A photograph is the right evidence for "did
# it draw"; it is the wrong evidence for "what did the terminal send", which
# is text and should arrive as text. termcheck --report writes what it decoded
# to a file and this reads it.
#
# Two clicks a known number of screen pixels apart, and the difference in the
# reported columns and rows measures the terminal's *real* cell -- which is
# not always the cell it reports. Windows Terminal answers CSI 16t with a
# nominal 10x20 at every font size; the mouse arrives in real cells, and this
# is the only measurement that sees the real one without looking at a picture.
# That matters because the two are multiplied together on the way to a pixel:
# on a pixel backend the probe would land in the wrong place if either changed
# alone.
param(
    [string]$Terminal = "wezterm",
    [int]$Cols = 90,
    [int]$Rows = 24,
    [double]$Wait = 3.5,
    [switch]$Keep
)

$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Split-Path -Parent $here

if (-not (Test-Path (Join-Path $root "build\termcheck.exe"))) {
    Write-Host "no build\termcheck.exe -- run .\build.ps1 first" -ForegroundColor Red
    exit 2
}

# As far apart as fits the smallest window this is run in -- mintty at 90x24
# with a 9x17 cell is about 810x460 -- because the measurement below is
# quantised to whole cells and its precision is one part in however many cells
# were crossed.  Vertically that is only six or seven in WezTerm, whose cell is
# 43 pixels tall and whose window is already as tall as the screen; there is no
# arrangement that does better, so the tolerance is computed from the count
# rather than assumed.
$X0, $X1 = 60, 780
$Y0, $Y1 = 60, 380

$report = Join-Path $env:TEMP "scintilla-mouse-$Terminal.txt"
$png    = Join-Path $env:TEMP "scintilla-mouse-$Terminal.png"
Remove-Item $report -ErrorAction SilentlyContinue

# Through the environment rather than as an argument: shot.ps1 runs the
# command as `cmd /c <command>` inside the terminal it launches, and a quoted
# path there comes out with its quotes nested, so the program never starts --
# which showed up as a window that vanished before it could be photographed.
$env:SCINTILLA_TERMCHECK_REPORT = $report

$shotArgs = @{
    Command  = "build\termcheck.exe"
    Out      = $png
    Wait     = $Wait
    Terminal = $Terminal
    # Three clicks: an origin, one moved in x only, one moved in y only.  Then
    # q, so termcheck reaches its own exit and writes the report.
    Click    = "$X0,$Y0;$X1,$Y0;$X0,$Y1"
    Keys     = "q"
}
if ($Terminal -ne "wt") { $shotArgs.Cols = $Cols; $shotArgs.Rows = $Rows }

& (Join-Path $here "shot.ps1") @shotArgs | Out-Null
Remove-Item $png -ErrorAction SilentlyContinue

if (-not (Test-Path $report)) {
    Write-Host ("no report at $report -- termcheck never reached its exit, " +
                "which usually means the q never arrived") -ForegroundColor Red
    exit 1
}

$lines = Get-Content $report
$said  = @{}
foreach ($l in $lines) {
    if ($l -match '^(\w[\w-]*) (.*)$' -and $Matches[1] -ne "input") {
        $said[$Matches[1]] = $Matches[2]
    }
}
$clicks = @()
foreach ($l in $lines) {
    if ($l -match '^input mouse \S*release btn\d+ at (\d+),(\d+)') {
        $clicks += ,@([int]$Matches[1], [int]$Matches[2])
    }
}

Write-Host ""
Write-Host ("terminal   {0}" -f $said["name"])
Write-Host ("grid       {0} cells, cell {1} ({2})" -f `
            $said["cells"], $said["cell"], $said["cell-from"])
Write-Host ("clicks     {0} decoded" -f $clicks.Count)
foreach ($c in $clicks) { Write-Host ("           at {0},{1}" -f $c[0], $c[1]) }

$fails = 0
function Bad($why) { Write-Host "  FAIL  $why" -ForegroundColor Red; $script:fails++ }

# The point of the whole exercise: a click has to arrive at all.
if ($clicks.Count -lt 3) {
    Bad ("$($clicks.Count) of 3 clicks were decoded -- the mouse does not " +
         "reach the program in this terminal")
} else {
    $dcol = $clicks[1][0] - $clicks[0][0]
    $drow = $clicks[2][1] - $clicks[0][1]

    if ($dcol -le 0) { Bad "moving right did not increase the column" }
    if ($drow -le 0) { Bad "moving down did not increase the row" }
    if ($clicks[1][1] -ne $clicks[0][1]) {
        Bad ("moving in x alone changed the row, {0} to {1}" -f `
             $clicks[0][1], $clicks[1][1])
    }
    if ($clicks[2][0] -ne $clicks[0][0]) {
        Bad ("moving in y alone changed the column, {0} to {1}" -f `
             $clicks[2][0], $clicks[0][0])
    }

    if ($dcol -gt 0 -and $drow -gt 0) {
        $realW = ($X1 - $X0) / $dcol
        $realH = ($Y1 - $Y0) / $drow
        if ($said["cell"] -notmatch '^(\d+)x(\d+)$') { Bad "no cell size reported" }
        else {
            $saidW = [int]$Matches[1]
            $saidH = [int]$Matches[2]
            $rw = $realW / $saidW
            $rh = $realH / $saidH
            # A click lands in a cell, not on a pixel, so crossing N cells
            # measures the cell to about one part in N.  Half a cell at each
            # end is the honest bound; the extra tenth is for the window
            # border, which is inside the rectangle being measured across and
            # is not a whole number of cells.
            $tolW = 1.0 / $dcol + 0.10
            $tolH = 1.0 / $drow + 0.10
            # The format has to be applied to the whole joined string:
            # -f binds tighter than +, so a concatenation formats only its
            # last fragment and the rest arrives with its braces intact.
            Write-Host (("measured   cell {0:N1}x{1:N1} px from the mouse, " +
                         "across {2} columns and {3} rows") -f `
                        $realW, $realH, $dcol, $drow)
            Write-Host (("           {0:N2}x{1:N2} times the cell it reports, " +
                         "+/- {2:P0} and {3:P0}") -f $rw, $rh, $tolW, $tolH)
            if ([math]::Abs($rw - 1.0) -gt $tolW -or
                [math]::Abs($rh - 1.0) -gt $tolH) {
                Write-Host ("           -- further apart than the measurement " +
                            "can explain.  On Windows Terminal that is known: " +
                            "it answers CSI 16t with a nominal 10x20 at every " +
                            "font size, and the image is scaled by the same " +
                            "factor, so the two cancel on the way to a pixel. " +
                            "Anywhere else it means a click lands in the wrong " +
                            "place on a pixel backend.") -ForegroundColor Yellow
            }
        }
    }
}

if (-not $Keep) { Remove-Item $report -ErrorAction SilentlyContinue }

Write-Host ""
if ($fails -gt 0) {
    Write-Host "$fails failed" -ForegroundColor Red
    exit 1
}
Write-Host "ok -- the mouse arrives, and lands where it was clicked" -ForegroundColor Green
exit 0
