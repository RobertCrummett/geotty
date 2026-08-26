# gridcheck.ps1 -- is the picture's grid even, and does rv know which zooms?
#
#   tools\gridcheck.ps1                       # every text backend, five zooms
#   tools\gridcheck.ps1 -FontSize 12          # a different cell
#   tools\gridcheck.ps1 -Backends sextant
#
# rv --help terminal makes two claims a reader is asked to act on: that a
# sample is drawn the same height everywhere only at certain zooms, and that
# rv can work out which ones.  Both are measurements of a real terminal, and
# a measurement nobody can retake is an assertion with a number in it.  This
# retakes them, and checks them against each other.
#
# It draws `mkraster --pattern stripes` -- one raster row on, one off -- at
# one sample per subpixel, so every band of a character cell differs from its
# neighbours and a run of one colour down the screen is one sample.  Then
# runmeasure.py counts the runs: at an even zoom every run is the same
# length, at any other there are two and sometimes four.
#
# The verdict is the comparison.  `rv --print evenzoom` gives the smallest N
# of N:1 at which rv expects every sample to be the same height, so every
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
# Needs a terminal it can open and photograph, so it is not part of
# check.ps1; the numbers it produces are in docs/TESTING.md with the cell
# they were taken on.
param(
    [int]$FontSize = 10,
    [string[]]$Backends = @("ansi", "quadrant", "sextant"),
    [string[]]$Zooms = @("1:1", "2:1", "3:1", "4:1", "0.7071"),
    [string]$Terminal = "wezterm"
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
    $rvr = Join-Path $tmp "stripes.rvr"
    $shot = Join-Path $tmp "shot.png"
    # mkraster says what it wrote on stderr, and a native command writing
    # there is a terminating error while ErrorActionPreference is Stop --
    # whatever the redirection.  2>$null, 2>&1 and *> $null were all tried
    # and all three raise; relaxing the preference around the one call is
    # what actually works, and the exit status is checked instead.
    $keep = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & .\build\mkraster.exe --size 256x256 --pattern stripes `
        --pixel 1 --origin 0,256 $rvr 2>$null | Out-Null
    $ErrorActionPreference = $keep
    if ($LASTEXITCODE -ne 0) { throw "mkraster failed" }

    Write-Host ""
    Write-Host ("font size {0}, {1}" -f $FontSize, $Terminal)

    foreach ($b in $Backends) {
        $even = [int](& .\build\rv.exe --gfx $b --print evenzoom $rvr |
                      Select-Object -First 1)
        Write-Host ""
        Write-Host ("  {0}: rv says {1}" -f $b,
                    $(if ($even) { "${even}:1" } else { "no cell grid" }))

        foreach ($z in $Zooms) {
            & powershell -NoProfile -File tools\shot.ps1 `
                -Command "build\rv.exe --gfx $b --zoom $z --cmap gray $rvr" `
                -Cols 40 -Rows 14 -Wait 3 -Terminal $Terminal `
                -TermConfig "font_size=$FontSize" -Out $shot *> $null
            if (-not (Test-Path $shot)) {
                Write-Host ("    {0,-8} no photograph" -f $z)
                $bad++
                continue
            }
            $out = & python tools\runmeasure.py $shot 2>&1
            Remove-Item $shot -ErrorAction SilentlyContinue

            $said = (($out |
                      Select-String -Pattern 'even --|uneven --|flat') `
                     -join " ").Trim()
            if ($said -match 'flat') {
                # Nothing to measure: at half a row per sample the stripes
                # sit at the Nyquist limit and alias to one colour.  That is
                # the right answer to what was asked and no verdict either
                # way, so it is counted as neither.
                Write-Host ("    {0,-8} aliased, nothing to measure" -f $z)
                continue
            }

            $n = ZoomN $z
            $whole = [Math]::Abs($n - [Math]::Round($n)) -lt 1e-9
            $want = ($even -gt 0) -and $whole -and
                    (([int][Math]::Round($n)) % $even -eq 0)
            $got = $said -match '^even --'
            $seen++
            if ($got -eq $want) {
                Write-Host ("    {0,-8} {1}" -f $z, $said)
            } else {
                $bad++
                Write-Host ("    {0,-8} {1}   MISMATCH: rv expects {2}" `
                            -f $z, $said,
                            $(if ($want) { "even" } else { "uneven" }))
            }
        }
    }

    Write-Host ""
    if ($bad) {
        Write-Host ("{0} of {1} zooms disagree with rv" -f $bad, $seen)
        exit 1
    }
    # A run that measured almost nothing must not read like a run that
    # agreed about everything.
    if ($seen -lt 4) {
        Write-Host ("only {0} zooms measured -- too few to mean anything" `
                    -f $seen)
        exit 1
    }
    Write-Host ("ok -- {0} zooms, every one as rv predicts" -f $seen)
}
finally {
    Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
}
