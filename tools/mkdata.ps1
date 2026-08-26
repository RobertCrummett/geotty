# scintilla test data.
#
# Generates the standard set of synthetic rasters into data\.  They are never
# committed -- one of them is 21 GB -- so this script is the definition of
# what "the test data" means, and the docs refer to the names it writes.
#
# Values are deterministic functions of (x, y), so a regenerated file is the
# same file: a test that passed against one made last month passes against one
# made just now.
#
#   .\tools\mkdata.ps1          the everyday set (~100 MB, seconds)
#   .\tools\mkdata.ps1 -Huge    add huge.rvr (21 GB, minutes)
#   .\tools\mkdata.ps1 -Force   rebuild files that already exist
#   .\tools\mkdata.ps1 -List    say what exists and how big, make nothing

[CmdletBinding()]
param(
    [switch]$Huge,
    [switch]$Force,
    [switch]$List
)

$ErrorActionPreference = "Stop"
Set-Location (Split-Path $PSScriptRoot -Parent)

$mkraster = "build\mkraster.exe"
$dir = "data"

# name -> arguments and one line saying what it is for.  Anything added here
# should be needed by a documented test; test data nobody runs is just files.
$sets = @(
    @{
        Name = "survey.rvr"
        Why  = "the everyday one: float32, holes, a UTM grid"
        Args = @("--size", "4096x4096", "--nodata", "-9999", "--crs", "EPSG:32755")
    },
    @{
        Name = "relief.rvr"
        Why  = "the same survey from gradient noise, for anything lit"
        Args = @("--size", "2048x2048", "--pattern", "relief",
                 "--nodata", "-9999", "--crs", "EPSG:32755")
    },
    @{
        Name = "small.rvr"
        Why  = "small enough to run under the address sanitiser"
        Args = @("--size", "320x320", "--nodata", "-9999")
    },
    @{
        Name = "xy.rvr"
        Why  = "value == x + y*width, so indexing is checkable by hand"
        Args = @("--size", "1024x1024", "--pattern", "xy", "--type", "f64", "--tile", "64")
    },
    @{
        Name = "huge.rvr"
        Why  = "65536x65536, far larger than RAM -- the point of the project"
        Args = @("--size", "65536x65536", "--pixel", "25", "--crs", "EPSG:32755")
        Big  = $true
    }
)

function Show-Size([string]$path) {
    $mb = (Get-Item $path).Length / 1MB
    if ($mb -ge 1024) { "{0:N1} GB" -f ($mb / 1024) } else { "{0:N0} MB" -f $mb }
}

if ($List) {
    foreach ($s in $sets) {
        $path = Join-Path $dir $s.Name
        $state = if (Test-Path $path) { Show-Size $path } else { "-" }
        "{0,-14} {1,10}   {2}" -f $s.Name, $state, $s.Why
    }
    return
}

if (-not (Test-Path $mkraster)) {
    throw "$mkraster not found. Run .\build.ps1 first."
}
if (-not (Test-Path $dir)) { New-Item -ItemType Directory $dir | Out-Null }

foreach ($s in $sets) {
    if ($s.Big -and -not $Huge) { continue }

    $path = Join-Path $dir $s.Name
    if ((Test-Path $path) -and -not $Force) {
        Write-Host ("skip  {0,-14} {1}" -f $s.Name, (Show-Size $path)) -ForegroundColor DarkGray
        continue
    }

    Write-Host ("make  {0,-14} {1}" -f $s.Name, $s.Why) -ForegroundColor Cyan
    & $mkraster @($s.Args) $path
    if ($LASTEXITCODE -ne 0) { throw "mkraster failed for $($s.Name)" }
}

# The vector fixtures.  Not mkraster's job -- they are points and lines, not
# a grid -- so they come from a Python writer that lays the shapefile out
# from the specification rather than from our reader's idea of it.
#
# survey_lines.csv is the one the manual's examples use, and it is written
# with the coordinates in the middle of the row and a header that does not
# say which columns they are, because that is the case the reader has to get
# right without being told.
$py = Get-Command python -ErrorAction SilentlyContinue
if ($py) {
    $shp = Join-Path $dir "flight.shp"
    if ($Force -or -not (Test-Path $shp)) {
        Write-Host ("make  {0,-14} {1}" -f "flight.shp",
                    "twelve flight lines, with a .dbf and a .prj") `
                   -ForegroundColor Cyan
        & python tools\mkshp.py lines $shp | Out-Null
    } else {
        Write-Host ("skip  {0,-14} {1}" -f "flight.shp",
                    (Show-Size $shp)) -ForegroundColor DarkGray
    }

    $stn = Join-Path $dir "stations.shp"
    if ($Force -or -not (Test-Path $stn)) {
        Write-Host ("make  {0,-14} {1}" -f "stations.shp",
                    "six hundred gravity stations") -ForegroundColor Cyan
        & python tools\mkshp.py points $stn | Out-Null
    } else {
        Write-Host ("skip  {0,-14} {1}" -f "stations.shp",
                    (Show-Size $stn)) -ForegroundColor DarkGray
    }

    $csv = Join-Path $dir "survey.csv"
    if ($Force -or -not (Test-Path $csv)) {
        Write-Host ("make  {0,-14} {1}" -f "survey.csv",
                    "a line survey as text, coordinates not first") `
                   -ForegroundColor Cyan
        $rows = New-Object System.Text.StringBuilder
        [void]$rows.AppendLine("MAG,TC,LINE,EAST,NORTH")
        for ($li = 0; $li -lt 24; $li++) {
            for ($s = 0; $s -lt 150; $s++) {
                $e = 500000.0 + $li * 200.0
                $n = 6500000.0 + $s * 25.0
                $dx = ($e - 502400.0) / 1500.0
                $dy = ($n - 6501900.0) / 1500.0
                $mag = 52000.0 + 300.0 * [math]::Exp(-($dx*$dx + $dy*$dy)) `
                       + 0.002 * ($n - 6500000.0)
                $tc = 40.0 + 25.0 * [math]::Sin($s / 37.0)
                [void]$rows.AppendLine(
                    ("{0:F3},{1:F2},{2},{3:F1},{4:F1}" -f `
                     $mag, $tc, (10010 + $li * 10), $e, $n))
            }
        }
        [System.IO.File]::WriteAllText((Resolve-Path $dir).Path +
                                       "\survey.csv", $rows.ToString())
    } else {
        Write-Host ("skip  {0,-14} {1}" -f "survey.csv",
                    (Show-Size $csv)) -ForegroundColor DarkGray
    }
} else {
    Write-Host "skip  the vector fixtures -- python is not on PATH" `
               -ForegroundColor DarkYellow
}

Write-Host "ok -> $dir\" -ForegroundColor Green
