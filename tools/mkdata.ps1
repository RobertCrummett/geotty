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

Write-Host "ok -> $dir\" -ForegroundColor Green
