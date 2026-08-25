# check.ps1 -- everything that can be checked without a person looking.
#
# There are eight ways to check this project and no single door to them, which
# means a developer coming back to it after a while has to remember all eight.
# This is the door.  It runs, in order:
#
#   1. the build, under MSVC and gcc if gcc is there
#   2. the test suite, under each build
#   3. examplecheck.py -- every command line the manual and README print
#   4. exitcheck.ps1   -- the exit statuses and every documented option
#   5. pngcheck.py     -- read back by zlib, twice: the frame a terminal is
#                        handed, and the PNG file the user asks for
#   6. gdalcheck.ps1   -- eleven GeoTIFF encodings, one picture
#
# What it deliberately does not run: anything needing a terminal or a person.
# shot.ps1, termcheck, passthru and glyphcheck are in TESTING.md and are run by
# hand, because a photograph has to be looked at.  An ASan build is not run
# either: it needs its runtime on PATH, which is a property of the machine
# rather than of the project.
#
#   tools\check.ps1            everything
#   tools\check.ps1 -Fast      skip gcc and the GDAL suite
param([switch]$Fast)

$ErrorActionPreference = "Continue"
$failed = @()
$ran = 0

function Step($name, [scriptblock]$body) {
    $script:ran++
    Write-Host ""
    Write-Host "== $name" -ForegroundColor Cyan
    $ok = $false
    try { $ok = & $body } catch { Write-Host $_ -ForegroundColor Red; $ok = $false }
    if (-not $ok) {
        $script:failed += $name
        Write-Host "   FAILED" -ForegroundColor Red
    }
}

function LastLine($lines) { if ($lines) { ($lines | Select-Object -Last 1) } else { "" } }

Step "build (msvc)" {
    $out = & powershell -NoProfile -File build.ps1 2>&1
    Write-Host (LastLine $out)
    $LASTEXITCODE -eq 0
}

Step "tests (msvc)" {
    $out = & .\build\tests.exe 2>&1
    Write-Host (LastLine $out)
    (LastLine $out) -match "0 failures"
}

if (-not $Fast -and (Get-Command gcc -ErrorAction SilentlyContinue)) {
    Step "build (gcc)" {
        $out = & powershell -NoProfile -File build.ps1 -Gcc 2>&1
        Write-Host (LastLine $out)
        $LASTEXITCODE -eq 0
    }
    Step "tests (gcc)" {
        $out = & .\build-gcc\tests.exe 2>&1
        Write-Host (LastLine $out)
        (LastLine $out) -match "0 failures"
    }
}

Step "the manual's examples" {
    $out = & python tools\examplecheck.py 2>&1
    Write-Host (LastLine $out)
    $LASTEXITCODE -eq 0
}

Step "exit statuses and options" {
    $out = & powershell -NoProfile -File tools\exitcheck.ps1 2>&1
    Write-Host (LastLine $out)
    $LASTEXITCODE -eq 0
}

# The one below is the file the user asks for, which is compressed.  This is
# the frame the *terminal* is handed sixty times a second, which is a palette
# PNG with a stored stream -- a different encoder, and the one that decides
# what actually appears on screen.
Step "the frame a terminal is handed" {
    $png = Join-Path $env:TEMP "scintilla-frame.png"
    & .\build\rvbench.exe --frames 1 --size 400x300 --png $png data\survey.rvr > $null 2>&1
    if ($LASTEXITCODE -ne 0) { return $false }
    $out = & python tools\pngcheck.py $png 2>&1
    Write-Host (LastLine $out)
    $rc = $LASTEXITCODE
    Remove-Item $png -ErrorAction SilentlyContinue
    $rc -eq 0
}

Step "a PNG read back by zlib" {
    $png = Join-Path $env:TEMP "scintilla-check.png"
    & .\build\rv.exe --render $png --size 400x300 data\survey.rvr > $null 2>&1
    if ($LASTEXITCODE -ne 0) { return $false }
    $out = & python tools\pngcheck.py $png 2>&1
    Write-Host (LastLine $out)
    $rc = $LASTEXITCODE
    Remove-Item $png -ErrorAction SilentlyContinue
    $rc -eq 0
}

if (-not $Fast) {
    Step "eleven GeoTIFF encodings" {
        $out = & powershell -NoProfile -File tools\gdalcheck.ps1 2>&1
        Write-Host (LastLine $out)
        $LASTEXITCODE -eq 0
    }
}

Write-Host ""
if ($failed.Count -gt 0) {
    Write-Host ("$($failed.Count) of $ran failed: " + ($failed -join ", ")) -ForegroundColor Red
    exit 1
}
Write-Host "ok -- all $ran checks passed" -ForegroundColor Green
