# gridcheck.ps1 -- is the picture's grid even, and does geotty know which zooms?
#
#   tools\gridcheck.ps1                       # every text backend, five zooms
#   tools\gridcheck.ps1 -FontSize 12          # a different cell
#   tools\gridcheck.ps1 -Backends sextant
#   tools\gridcheck.ps1 -Across            # the other axis
#
# geotty --help terminal makes two claims a reader is asked to act on: that a
# sample is drawn the same height everywhere only at certain zooms, and that
# geotty can work out which ones.  Both are measurements of a real terminal, and
# a measurement nobody can retake is an assertion with a number in it.  This
# retakes them, and checks them against each other.
#
# It draws `mkraster --pattern stripes` -- one raster row on, one off -- at
# one sample per subpixel, so every band of a character cell differs from its
# neighbors and a run of one color down the screen is one sample.  Then
# runmeasure.py counts the runs: at an even zoom every run is the same
# length, at any other there are two and sometimes four.
#
# The verdict is the comparison.  `geotty --print evenzoom` gives the smallest N
# of N:1 at which geotty expects every sample to be the same height, so every
# whole multiple of it should photograph even and nothing else should -- and
# this says whether that held rather than printing both numbers and leaving
# the reading to whoever ran it.  A tool that shows two answers and lets a
# person decide whether they agree will agree with itself on a tired
# afternoon.
#
# That comparison is the point.  even_zoom is arithmetic over the shape of a
# subpixel, and the first version of it was wrong in a way only a photograph
# caught: it named 3:1 for a 10x20 cell where the picture wanted 4:1, because
# N:1 counts columns and the rule is about rows.
#
# -Across measures the other axis, with `--pattern vstripes` and a row rather
# than a column.  It is the axis the complaint named first -- "shifted up and
# over" -- and the simpler of the two, because N:1 *is* the columns per
# sample: every whole N is even where the cell width divides by the grid, and
# only the multiples of it are even where the width is odd.  A cell nine
# pixels wide splits 5/4 for a sextant, a fifth, larger than any of the
# errors down the screen, so it is worth having measured rather than argued.
#
# The cell is measured, not assumed.  geotty run without a terminal -- which is
# how --print answers a question -- falls back to a default cell and answers
# for that one, so asking it what zoom is even gave an answer for a 10x20
# cell however the picture had been photographed.  That agreed anyway for a
# long time, because every font size tried gave a cell exactly twice as tall
# as it was wide (9x18, 10x20, 11x22, 12x24, 14x28) and the answer is the
# same for all of them.  Font size 20 gives 20x39 on the same font, where it
# is not.  So a frame of full blocks is photographed first and measured, and
# the cell that comes out is handed to geotty with --cell.
#
# Needs a terminal it can open and photograph, so it is not part of
# check.ps1; the numbers it produces are in docs/TESTING.md with the cell
# they were taken on.
param(
    [int]$FontSize = 10,
    [string[]]$Backends = @("ansi", "quadrant", "sextant"),
    # 6:1 and 8:1 are not padding.  Without them the set never tries a
    # second multiple of the even zoom, nor a whole ratio above the first
    # one that is not a multiple -- so "multiples of it, and only those"
    # was checked at the bottom of the range and assumed above it.  For a
    # sextant grid on a 10x20 cell, 6:1 must be uneven and 8:1 even.
    [string[]]$Zooms = @("1:1", "2:1", "3:1", "4:1", "6:1", "8:1", "0.7071"),
    [string]$Terminal = "wezterm",
    [switch]$Across
)

$ErrorActionPreference = "Stop"
Set-Location (Split-Path -Parent $PSScriptRoot)

# N of N:1, given what the option would be handed.  A colon is a ratio; a
# bare number is raster units per screen pixel, so N is its reciprocal.
function ZoomN([string]$z) {
    if ($z -match '^([\d.]+)\s*:\s*([\d.]+)$') {
        return [double]$Matches[1] / [double]$Matches[2]
    }
    return 1.0 / [double]$z
}

$tmp = Join-Path ([System.IO.Path]::GetTempPath()) `
                 ("rvgrid" + [System.IO.Path]::GetRandomFileName())
New-Item -ItemType Directory -Path $tmp | Out-Null
$bad = 0
$seen = 0
try {
    $pattern = if ($Across) { "vstripes" } else { "stripes" }
    $gty = Join-Path $tmp "stripes.gty"
    $shot = Join-Path $tmp "shot.png"
    $blocks = Join-Path $tmp "blocks.ps1"
    # mkraster says what it wrote on stderr, and a native command writing
    # there is a terminating error while ErrorActionPreference is Stop --
    # whatever the redirection.  2>$null, 2>&1 and *> $null were all tried
    # and all three raise; relaxing the preference around the one call is
    # what actually works, and the exit status is checked instead.
    $keep = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & .\build\mkraster.exe --size 256x256 --pattern $pattern `
        --pixel 1 --origin 0,256 $gty 2>$null | Out-Null
    $ErrorActionPreference = $keep
    if ($LASTEXITCODE -ne 0) { throw "mkraster failed" }

    # What cell this font size actually gives, measured from a frame of
    # glyphs that ink the whole cell.
    @'
$OutputEncoding = [System.Text.Encoding]::UTF8
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$FULL = [char]::ConvertFromUtf32(0x2588)
Write-Host ""
for ($i = 0; $i -lt 6; $i++) { Write-Host ([string]$FULL * 20) }
Write-Host ""
Start-Sleep -Seconds 25
'@ | Set-Content -Path $blocks -Encoding UTF8
    & powershell -NoProfile -File tools\shot.ps1 `
        -Command "powershell -NoProfile -File $blocks" `
        -Cols 30 -Rows 12 -Wait 3 -Terminal $Terminal `
        -TermConfig "font_size=$FontSize" -Out $shot *> $null
    $cell = (& python tools\cellmeasure.py $shot 20 6 |
             Select-Object -First 1)
    Remove-Item $shot -ErrorAction SilentlyContinue
    if ($cell -notmatch '^(\d+)x(\d+)$') {
        throw "could not measure the cell: $cell"
    }
    $cw = [int]$Matches[1]
    $chh = [int]$Matches[2]

    Write-Host ""
    Write-Host ("font size {0} -- cell {1}x{2} -- {3}, {4}" -f $FontSize,
                $cw, $chh, $Terminal,
                $(if ($Across) { "across" } else { "down" }))

    foreach ($b in $Backends) {
        $even = [int](& .\build\geotty.exe --gfx $b --cell "${cw}x${chh}" `
                          --print evenzoom $gty | Select-Object -First 1)
        # Across, the condition is about columns and N:1 is the columns per
        # sample, so it is read off the cell rather than from even_zoom:
        # every whole N where the width divides by the grid, the multiples
        # of the grid where it does not.
        $px = 1
        $stats = & .\build\geotty.exe --gfx $b --cell "${cw}x${chh}" `
                     --print stats $gty 2>$null
        foreach ($ln in $stats) {
            if ($ln -match 'subdivided (\d+)x(\d+)') { $px = [int]$Matches[1] }
        }
        Write-Host ""
        if ($Across) {
            Write-Host ("  {0}: {1} columns a cell" -f $b, $px)
        } else {
            Write-Host ("  {0}: geotty says {1}" -f $b,
                        $(if ($even) { "${even}:1" } else { "no cell grid" }))
        }

        foreach ($z in $Zooms) {
            & powershell -NoProfile -File tools\shot.ps1 `
                -Command "build\geotty.exe --gfx $b --zoom $z --cmap gray $gty" `
                -Cols 40 -Rows 30 -Wait 3 -Terminal $Terminal `
                -TermConfig "font_size=$FontSize" -Out $shot *> $null
            if (-not (Test-Path $shot)) {
                Write-Host ("    {0,-8} no photograph" -f $z)
                $bad++
                continue
            }
            $out = if ($Across) {
                       & python tools\runmeasure.py $shot --across 2>&1
                   } else {
                       & python tools\runmeasure.py $shot 2>&1
                   }
            Remove-Item $shot -ErrorAction SilentlyContinue

            $said = (($out |
                      Select-String -Pattern 'even --|uneven --|flat|too few') `
                     -join " ").Trim()
            if ($said -match 'flat|too few') {
                # Nothing to measure: at half a row per sample the stripes
                # sit at the Nyquist limit and alias to one color.  That is
                # the right answer to what was asked and no verdict either
                # way, so it is counted as neither.
                Write-Host ("    {0,-8} {1}" -f $z,
                            $(if ($said -match 'flat')
                              { "aliased, nothing to measure" }
                              else { "too few samples in the window" }))
                continue
            }

            $n = ZoomN $z
            $whole = [Math]::Abs($n - [Math]::Round($n)) -lt 1e-9
            if ($Across) {
                $want = ($cw -gt 0) -and $whole -and
                        (($cw % $px -eq 0) -or
                         (([int][Math]::Round($n)) % $px -eq 0))
            } else {
                $want = ($even -gt 0) -and $whole -and
                        (([int][Math]::Round($n)) % $even -eq 0)
            }
            $got = $said -match '^even --'
            $seen++
            if ($got -eq $want) {
                Write-Host ("    {0,-8} {1}" -f $z, $said)
            } else {
                $bad++
                Write-Host ("    {0,-8} {1}   MISMATCH: geotty expects {2}" `
                            -f $z, $said,
                            $(if ($want) { "even" } else { "uneven" }))
            }
        }
    }

    Write-Host ""
    if ($bad) {
        Write-Host ("{0} of {1} zooms disagree with geotty" -f $bad, $seen)
        exit 1
    }
    # A run that measured almost nothing must not read like a run that
    # agreed about everything.
    if ($seen -lt 4) {
        Write-Host ("only {0} zooms measured -- too few to mean anything" `
                    -f $seen)
        exit 1
    }
    Write-Host ("ok -- {0} zooms, every one as geotty predicts" -f $seen)
}
finally {
    Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
}
