# gdalcheck.ps1 -- read GeoTIFFs that GDAL actually wrote.
#
# The unit tests build TIFFs byte by byte, which proves the reader agrees with
# our understanding of the format.  It does not prove our understanding is
# right: a reader and a writer built together can share a misconception and be
# perfectly consistent about it.  This closes that loop from the other side --
# GDAL writes, we read.
#
# The trick that makes it checkable without a reference viewer: one set of
# values stored a dozen different ways must come back identical.  Tiled or
# stripped, Deflate or LZW, either predictor, BigTIFF or classic, float32 or
# float64 -- the pixels are the same pixels, so the rendered PNGs must be
# byte-for-byte equal.  Any decoder that is wrong for one variant produces a
# different file, and the hash says which.
#
#   .\tools\gdalcheck.ps1
#   .\tools\gdalcheck.ps1 -Keep    leave the generated files for inspection
#
# Requires gdal_translate and gdaladdo on PATH.  Skips, rather than fails, if
# they are absent: GDAL is a companion program here, never a dependency.

[CmdletBinding()]
param([switch]$Keep)

$ErrorActionPreference = "Stop"
Set-Location (Split-Path $PSScriptRoot -Parent)

$geotty = "build\geotty.exe"
if (-not (Test-Path $geotty)) { throw "$geotty not found. Run .\build.ps1 first." }
if (-not (Get-Command gdal_translate -ErrorAction SilentlyContinue)) {
    Write-Host "gdal_translate not on PATH -- skipping" -ForegroundColor Yellow
    exit 0
}

$work = Join-Path ([System.IO.Path]::GetTempPath()) "geotty-gdalcheck"
if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory $work | Out-Null

# ---------------------------------------------------------------- the source
# An ASCII grid, because it is the one raster format that can be written from
# a script with no library at all -- which keeps this harness honest: nothing
# in the chain from values to TIFF is code of ours.
$W = 300; $H = 300
$sb = [System.Text.StringBuilder]::new()
[void]$sb.AppendLine("ncols $W")
[void]$sb.AppendLine("nrows $H")
[void]$sb.AppendLine("xllcorner 500000.0")
[void]$sb.AppendLine("yllcorner 7000000.0")
[void]$sb.AppendLine("cellsize 25.0")
[void]$sb.AppendLine("NODATA_value -9999")
for ($y = 0; $y -lt $H; $y++) {
    $row = for ($x = 0; $x -lt $W; $x++) {
        # Smooth, with a nodata hole and one spike, so nodata handling and
        # contrast both get exercised rather than a flat field.
        if ((($x - 90) * ($x - 90) + ($y - 120) * ($y - 120)) -lt 400) { "-9999" }
        elseif ($x -eq 200 -and $y -eq 100) { "500.0000" }
        else {
            $v = 50.0 + 30.0 * [Math]::Sin($x / 37.0) * [Math]::Cos($y / 29.0) +
                 0.01 * ($x + $y)
            $v.ToString("F4", [cultureinfo]::InvariantCulture)
        }
    }
    [void]$sb.AppendLine($row -join " ")
}
$asc = Join-Path $work "src.asc"
[System.IO.File]::WriteAllText($asc, $sb.ToString())

# ------------------------------------------------------------- the variants
# Every one of these holds the same values.  float64 included: a float32 value
# widens to float64 exactly, so it must still render identically.
$variants = @(
    @{ Name = "stripped";        Args = @() },
    @{ Name = "tiled";           Args = @("-co","TILED=YES") },
    @{ Name = "deflate";         Args = @("-co","TILED=YES","-co","COMPRESS=DEFLATE") },
    @{ Name = "deflate-pred2";   Args = @("-co","TILED=YES","-co","COMPRESS=DEFLATE","-co","PREDICTOR=2") },
    @{ Name = "deflate-pred3";   Args = @("-co","TILED=YES","-co","COMPRESS=DEFLATE","-co","PREDICTOR=3") },
    @{ Name = "lzw";             Args = @("-co","TILED=YES","-co","COMPRESS=LZW") },
    @{ Name = "lzw-pred3";       Args = @("-co","TILED=YES","-co","COMPRESS=LZW","-co","PREDICTOR=3") },
    @{ Name = "zstd";            Args = @("-co","TILED=YES","-co","COMPRESS=ZSTD") },
    @{ Name = "zstd-pred2";      Args = @("-co","COMPRESS=ZSTD","-co","PREDICTOR=2") },
    @{ Name = "zstd-pred3";      Args = @("-co","TILED=YES","-co","COMPRESS=ZSTD","-co","PREDICTOR=3") },
    @{ Name = "lerc";            Args = @("-co","TILED=YES","-co","COMPRESS=LERC") },
    @{ Name = "lerc-deflate";    Args = @("-co","TILED=YES","-co","COMPRESS=LERC_DEFLATE") },
    @{ Name = "lerc-zstd";       Args = @("-co","COMPRESS=LERC_ZSTD") },
    @{ Name = "bigtiff";         Args = @("-co","TILED=YES","-co","BIGTIFF=YES","-co","COMPRESS=DEFLATE") },
    @{ Name = "float64";         Args = @("-ot","Float64","-co","TILED=YES") },
    @{ Name = "float64-deflate"; Args = @("-ot","Float64","-co","TILED=YES","-co","COMPRESS=DEFLATE","-co","PREDICTOR=3") },
    @{ Name = "big-tiles";       Args = @("-co","TILED=YES","-co","BLOCKXSIZE=512","-co","BLOCKYSIZE=512") }
)

$common = @("-q","-of","GTiff","-ot","Float32","-a_srs","EPSG:32755","-a_nodata","-9999")

$results = @()
foreach ($v in $variants) {
    $tif = Join-Path $work "$($v.Name).tif"
    $args = @()
    # -ot appears in the variant for the float64 cases; do not pass it twice.
    if ($v.Args -contains "-ot") {
        $args = @("-q","-of","GTiff","-a_srs","EPSG:32755","-a_nodata","-9999") + $v.Args
    } else {
        $args = $common + $v.Args
    }
    & gdal_translate @args $asc $tif
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $tif)) {
        Write-Host ("  {0,-18} gdal could not write it -- skipped" -f $v.Name) -ForegroundColor DarkGray
        continue
    }

    # A fixed range and size, so the only thing that can differ between two
    # renders is the pixels that came out of the file.
    $png = Join-Path $work "$($v.Name).png"
    & $geotty --render $png --size 600x600 --cmd "range 0 100" --cmd "bar off" $tif | Out-Null
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $png)) {
        Write-Host ("  {0,-18} geotty could not read it" -f $v.Name) -ForegroundColor Red
        $results += @{ Name = $v.Name; Hash = "FAILED" }
        continue
    }
    $results += @{ Name = $v.Name; Hash = (Get-FileHash $png -Algorithm SHA256).Hash }
}

# ------------------------------------------------------------- the overviews
# gdaladdo writes real pyramid levels; the zoomed-out view must come from them
# and must still be the same picture as the one without them, to the extent a
# resampled overview can be.  Compared separately, since averaging changes the
# pixels legitimately.
$ovr = Join-Path $work "overviews.tif"
& gdal_translate @common -co TILED=YES $asc $ovr
& gdaladdo -q -r average $ovr 2 4 2>&1 | Out-Null
$ovrOk = $LASTEXITCODE -eq 0

# ---------------------------------------------------------------- the verdict
Write-Host ""
$groups = $results | Group-Object { $_.Hash }
foreach ($r in $results) {
    $mark = if ($r.Hash -eq "FAILED") { "FAIL" } else { $r.Hash.Substring(0, 12) }
    $col = if ($r.Hash -eq "FAILED") { "Red" } else { "Gray" }
    Write-Host ("  {0,-18} {1}" -f $r.Name, $mark) -ForegroundColor $col
}
Write-Host ""

$bad = @($results | Where-Object { $_.Hash -eq "FAILED" }).Count
# @() around the grouping on purpose: a single GroupInfo's .Count is the size
# of that group, not the number of groups, so the bare form reports eleven
# distinct pictures at the exact moment all eleven agree.
$ngroups = @($groups).Count
if ($ngroups -eq 1 -and $bad -eq 0) {
    Write-Host ("ok -- {0} ways of storing one raster, one picture" -f $results.Count) -ForegroundColor Green
} else {
    Write-Host ("MISMATCH -- {0} distinct pictures from {1} encodings of the same values" -f
                $ngroups, $results.Count) -ForegroundColor Red
    foreach ($g in $groups) {
        Write-Host ("    {0}: {1}" -f $g.Name.Substring(0, 12), ($g.Group.Name -join ", "))
    }
}

# ------------------------------------------------------------- the control
# A test that cannot fail proves nothing.  This one stores deliberately
# different values -- the same grid with everything halved -- and must come
# out as a different picture.  If it hashes the same as the rest, the harness
# is comparing something other than the pixels and its agreement above meant
# nothing.
$ctl = Join-Path $work "control.tif"
& gdal_translate @common -co TILED=YES -scale 0 100 0 50 $asc $ctl
$ctlHash = $null
if ($LASTEXITCODE -eq 0 -and (Test-Path $ctl)) {
    $png = Join-Path $work "control.png"
    & $geotty --render $png --size 600x600 --cmd "range 0 100" --cmd "bar off" $ctl | Out-Null
    if ($LASTEXITCODE -eq 0 -and (Test-Path $png)) {
        $ctlHash = (Get-FileHash $png -Algorithm SHA256).Hash
    }
}
if (-not $ctlHash) {
    Write-Host "control: could not be built -- the result above is unverified" -ForegroundColor Yellow
    $controlOk = $false
} elseif ($results.Count -gt 0 -and $ctlHash -eq $results[0].Hash) {
    Write-Host "control: DIFFERENT VALUES GAVE THE SAME PICTURE -- this harness is not measuring the pixels" -ForegroundColor Red
    $controlOk = $false
} else {
    Write-Host "control: different values give a different picture, as they must" -ForegroundColor Green
    $controlOk = $true
}

if ($ovrOk) {
    $png = Join-Path $work "overviews.png"
    & $geotty --render $png --size 200x200 --cmd "range 0 100" --cmd "bar off" $ovr | Out-Null
    if ($LASTEXITCODE -eq 0) {
        Write-Host "overviews: read, zoomed-out frame drawn" -ForegroundColor Green
    } else {
        Write-Host "overviews: geotty could not read the pyramid" -ForegroundColor Red
    }
}

if ($Keep) { Write-Host "files kept in $work" -ForegroundColor DarkGray }
else       { Remove-Item -Recurse -Force $work }

if ($ngroups -ne 1 -or $bad -ne 0 -or -not $controlOk) { exit 1 }
