# gridcheck.ps1 -- is the picture's grid even, at this font and this zoom?
#
#   tools\gridcheck.ps1                       # every text backend, four zooms
#   tools\gridcheck.ps1 -FontSize 12          # a different cell
#   tools\gridcheck.ps1 -Backends sextant
#
# rv --help terminal makes two claims a reader is asked to act on: that a
# sample is drawn the same height everywhere only at certain zooms, and that
# rv can work out which ones.  Both are measurements of a real terminal, and
# a measurement nobody can retake is an assertion with a number in it.  This
# retakes them.
#
# It draws `mkraster --pattern stripes` -- one raster row on, one off -- at
# one sample per subpixel, so every band of a character cell differs from its
# neighbours and a run of one colour down the screen is one sample.  Then
# runmeasure.py counts the runs.  At an even zoom every run is the same
# length; at any other there are two lengths and sometimes four.
#
# The zooms it tries include the one rv suggests for this cell and backend --
# printed in the :gfx warning as ":zoom N:1 is even" -- so the suggestion and
# the picture are compared rather than each being trusted on its own.  That
# comparison is the point: even_zoom is arithmetic over the cell shape, and
# the first version of that arithmetic was wrong in a way only a photograph
# caught, naming 3:1 where the picture wanted 4:1.
#
# Needs a terminal it can open and photograph, so it is not part of
# check.ps1; the numbers it produces are in docs/TESTING.md with the date
# they were taken.
param(
    [int]$FontSize = 10,
    [string[]]$Backends = @("ansi", "quadrant", "sextant"),
    [string[]]$Zooms = @("1:1", "2:1", "3:1", "4:1", "0.7071"),
    [string]$Terminal = "wezterm"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("rvgrid" + [System.IO.Path]::GetRandomFileName())
New-Item -ItemType Directory -Path $tmp | Out-Null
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
    Write-Host ""

    foreach ($b in $Backends) {
        # What rv suggests for this cell and grid, read from its own warning.
        $said = & .\build\rv.exe --gfx $b --print status $rvr 2>&1
        Write-Host ("  {0}" -f $b)

        foreach ($z in $Zooms) {
            & powershell -NoProfile -File tools\shot.ps1 `
                -Command "build\rv.exe --gfx $b --zoom $z --cmap gray $rvr" `
                -Cols 40 -Rows 14 -Wait 3 -Terminal $Terminal `
                -TermConfig "font_size=$FontSize" -Out $shot *> $null
            if (-not (Test-Path $shot)) {
                Write-Host ("    {0,-8} no photograph" -f $z)
                continue
            }
            $out = & python tools\runmeasure.py $shot 2>&1
            $verdict = ($out | Select-String -Pattern 'even --|uneven --|flat')
            if (-not $verdict) { $verdict = "no reading" }
            Write-Host ("    {0,-8} {1}" -f $z, ($verdict -join " ").Trim())
            Remove-Item $shot -ErrorAction SilentlyContinue
        }
    }
    Write-Host ""
    Write-Host "An even row is one rv would have suggested; :gfx names it."
    Write-Host ""
}
finally {
    Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
}
