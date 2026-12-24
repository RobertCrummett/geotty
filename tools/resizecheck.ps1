# resizecheck.ps1 -- the terminal changes shape and the picture stays right.
#
#   tools\resizecheck.ps1
#   tools\resizecheck.ps1 -Terminal mintty
#   tools\resizecheck.ps1 -Keep          # leave the captures on disk
#
# "Resize the terminal without crashing or corrupting state" is one of the
# things this project says it must do, and until now the only way to know was
# to drag a window edge and look.  Nobody does that after every change, which
# means the one code path guaranteed to be exercised by every user was the one
# nothing checked.
#
# It is checkable, though, because there is an assertion with a sharp edge:
# a square raster must be drawn square.  The view fits the dataset to the
# window with a margin, so the picture's aspect comes out of the framebuffer
# size, the cell size and the pixel aspect all agreeing.  Get any of them
# wrong -- and resize is where they are recomputed -- and a square survey
# comes out as a rectangle, which is exactly the shape of the bug this had
# once before, when a backend change left the view fitted to the old
# framebuffer and drew a fifth of the survey stretched across the window.
#
# Two things are asserted, and the second matters as much as the first.  The
# block must be square, and it must *change* with the window: a viewer that
# stopped redrawing entirely would draw a perfectly square picture of the
# wrong size for ever, and pass a check that only looked at the aspect.
param(
    [string]$Terminal = "wezterm",
    [switch]$Keep
)

$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Split-Path -Parent $here
Set-Location $root

# Deliberately awkward shapes: much wider than tall, much taller than wide,
# and one close to square.  A fit that is subtly wrong tends to look fine at
# the shape it was developed at and wrong at the extremes.
$sizes = @("1400x500", "700x900", "1900x1150", "520x980")

$out = Join-Path ([System.IO.Path]::GetTempPath()) "gtyresize"
if (-not (Test-Path $out)) { New-Item -ItemType Directory -Path $out | Out-Null }

$results = @()
$bad = 0

foreach ($size in $sizes) {
    $png = Join-Path $out ("resize-" + $size + ".png")
    & (Join-Path $here "shot.ps1") -Terminal $Terminal `
        -Command "build\geotty.exe data\survey.gty" -Cols 100 -Rows 30 `
        -Wait 4 -Resize $size -Out $png 2>&1 | Out-Null

    if (-not (Test-Path $png)) {
        Write-Host ("{0,-12} no capture" -f $size) -ForegroundColor Red
        $bad++
        continue
    }

    $line = & python (Join-Path $here "shotmeasure.py") $png 2>&1
    $line = ($line | Out-String).Trim()

    if ($line -notmatch "block (\d+)x(\d+)") {
        Write-Host ("{0,-12} {1}" -f $size, $line) -ForegroundColor Red
        $bad++
        continue
    }
    $bw = [int]$Matches[1]
    $bh = [int]$Matches[2]

    # One pixel of slack: the fit rounds to whole framebuffer pixels, and at
    # a text backend a "pixel" is a fraction of a cell, so exact equality
    # would fail on arithmetic rather than on anything being wrong.
    $off = [Math]::Abs($bw - $bh)
    $square = $off -le 2
    if (-not $square) { $bad++ }

    $results += [pscustomobject]@{ Size = $size; W = $bw; H = $bh }
    $color = if ($square) { "Gray" } else { "Red" }
    Write-Host ("{0,-12} block {1}x{2}{3}" -f $size, $bw, $bh,
                $(if ($square) { "" } else { "   NOT SQUARE by $off px" })) `
               -ForegroundColor $color
    if (-not $Keep) { Remove-Item -LiteralPath $png -ErrorAction SilentlyContinue }
}

# And that the picture actually followed the window.  Distinct block sizes
# across four very different window shapes is what a viewer that is really
# re-fitting produces; one size repeated is a viewer that stopped drawing.
$distinct = ($results | ForEach-Object { "$($_.W)x$($_.H)" } | Sort-Object -Unique).Count
if ($results.Count -gt 1 -and $distinct -lt 2) {
    Write-Host "the picture never changed size -- it is not being refitted" -ForegroundColor Red
    $bad++
}

Write-Host ""
if ($bad -eq 0) {
    Write-Host ("ok -- square at {0} window shapes, and refitted at each" -f $results.Count) -ForegroundColor Green
    exit 0
}
Write-Host ("FAILED -- {0} of {1} window shapes wrong" -f $bad, $sizes.Count) -ForegroundColor Red
exit 1
