# exitcheck.ps1 -- does rv keep the promises its command line makes?
#
# A program driving this one has the exit status and nothing else to go on, so
# the three codes are a contract:
#
#   0   it did what was asked
#   2   the command line was wrong
#   1   the command line was fine and the work failed
#
# `rv --help options` states that.  Nothing held it there: main.c is not linked
# into the test binary, so the codes are only observable by running the thing.
# This runs it.
#
#   tools\exitcheck.ps1
#   tools\exitcheck.ps1 -Rv build-gcc\rv.exe
param(
    [string]$Rv   = "build\rv.exe",
    [string]$Data = "data\small.rvr"
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path $Rv))   { throw "$Rv not built -- run .\build.ps1 first" }
if (-not (Test-Path $Data)) { throw "$Data not found -- run tools\mkdata.ps1 first" }

$fails = 0
$ran   = 0

function Check($want, $why, [string[]]$rvArgs) {
    $script:ran++
    # Output is discarded: what is being measured is the status, and every
    # failing case prints to stderr by design.  PowerShell turns a native
    # program writing to stderr into an error record, which under
    # ErrorActionPreference = Stop would end the run on the first case that
    # behaves exactly as intended -- so it is lifted for the call itself.
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & $Rv @rvArgs 2>&1 | Out-Null
    $got = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($got -ne $want) {
        Write-Host ("  FAIL  wanted {0}, got {1}   rv {2}" -f $want, $got, ($rvArgs -join ' ')) -ForegroundColor Red
        Write-Host ("        {0}" -f $why)
        $script:fails++
    } else {
        Write-Host ("  ok    {0}   rv {1}" -f $got, ($rvArgs -join ' '))
    }
}

Write-Host ""
Write-Host "0 -- it did what was asked"
Check 0 "a question answered"              @("--print", "value", $Data)
Check 0 "the manual is not a failure"      @("--help")
Check 0 "nor is the version"               @("--version")
Check 0 "keys are typing; a mistyped one is not a failed run" `
        @("--keys", ":cmap nosuch`r", "--print", "value", $Data)

Write-Host ""
Write-Host "2 -- the command line was wrong"
Check 2 "no dataset named"                 @("--print", "value")
Check 2 "an option that does not exist"    @("--badoption", $Data)
Check 2 "a --print target that does not exist" @("--print", "nosuch", $Data)
Check 2 "an option with nothing after it"  @($Data, "--cmap")
Check 2 "a size that is not a size"        @("--size", "1200", $Data)
Check 2 "a cache of nothing is not a cache" @("--cache", "0", $Data)
Check 2 "an unset variable, which arrives empty" @("")
Check 2 "a size nothing could render"     @("--size", "100000x100000", "--render", "x.png", $Data)

# An unknown *value* is the same kind of mistake as an unknown option, and the
# manual has always said so: "2 -- the command line was wrong: an unknown
# option, an unknown value".  Four of them exited 1 for an implementation
# reason -- a colormap, a backend, a colour depth and a mode are all looked up
# after the application has been built, and everything from there was one
# status.  This file asserted the 1 and passed, so the checker and the manual
# disagreed with each other in writing for as long as both existed.
Check 2 "a colormap that does not exist"   @("--cmap", "nosuch", $Data)
Check 2 "a backend that does not exist"    @("--gfx", "nosuch", $Data)
Check 2 "a colour depth that is not one"   @("--colors", "nosuch", $Data)
Check 2 "a syntax that is not one"        @("--syntax", "nosuch", $Data)

Write-Host ""
Write-Host "1 -- the line was fine and the work failed"
Check 1 "a file that is not there"         @("--print", "value", "data\nosuch.rvr")
Check 1 "a picture that cannot be written" @("--render", "\nowhere\x.png", $Data)
Check 1 "a band the file does not have"    @("--band", "9", "--print", "value", $Data)
Check 1 "a --cmd is an instruction, and a refused one stops the run" `
        @("--cmd", "cmap nosuch", $Data)

# Every option the manual names has to be one the parser knows.  The manual's
# own table is what the parser reads, so a name that appears in the topic and
# not in the parser can only be a typo in the prose -- which is exactly the
# kind of thing nobody notices, because it looks like documentation.
Write-Host ""
Write-Host "every documented option is accepted"
$opts = & $Rv --help options 2>$null |
        Select-String -Pattern "--[a-z][a-z-]*" -AllMatches |
        ForEach-Object { $_.Matches } | ForEach-Object { $_.Value } |
        Sort-Object -Unique
if ($opts.Count -lt 10) {
    Write-Host "  FAIL  only $($opts.Count) options found in the topic" -ForegroundColor Red
    $fails++
}
foreach ($o in $opts) {
    $ran++
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $said = & $Rv $o 2>&1 | Out-String
    $ErrorActionPreference = $prev
    if ($said -match "unknown option") {
        Write-Host ("  FAIL  {0} is in the manual and the parser does not know it" -f $o) -ForegroundColor Red
        $fails++
    } else {
        Write-Host ("  ok    {0}" -f $o)
    }
}

# A picture that is not the picture that was asked for.
#
# A person watching the status line is told "contours need a closer view" the
# moment it happens.  A program driving --render was told nothing at all: it
# asked for contours, got a picture with none, and had no way to tell that
# from a viewer whose contours do not work.  The silent case is checked as
# hard as the two loud ones -- a version that always complained would satisfy
# them both and be worse than saying nothing.
Write-Host ""
Write-Host "an overlay that could not be drawn says so"
$png = Join-Path $env:TEMP "exitcheck-overlay.png"

function Says($want, $why, [string[]]$rvArgs) {
    $script:ran++
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $said = & $Rv @rvArgs 2>&1 | Out-String
    $ErrorActionPreference = $prev
    $got = if ($want -eq "") { $said -notmatch "has no " } else { $said -match $want }
    if (-not $got) {
        Write-Host ("  FAIL  {0}" -f $why) -ForegroundColor Red
        Write-Host ("        wanted {0}, said: {1}" -f $want, $said.Trim())
        $script:fails++
    } else {
        Write-Host ("  ok    {0}" -f $why)
    }
}

Says "has no contours" "too far out to place contours" `
     @("--zoom", "100", "--cmd", "contour on", "--render", $png, $Data)
Says "has no grid"     "a grid spacing finer than the screen" `
     @("--cmd", "grid 1", "--render", $png, $Data)
Says ""                "and nothing at all when the overlay drew" `
     @("--zoom", "0.25", "--cmd", "contour on", "--render", $png, $Data)
Says ""                "nor when no overlay was asked for" `
     @("--render", $png, $Data)
if (Test-Path $png) { Remove-Item $png -Force }

Write-Host ""
if ($fails -gt 0) {
    Write-Host ("$fails of $ran checks wrong") -ForegroundColor Red
    exit 1
}
Write-Host ("ok -- $ran checks: exit statuses, documented options, overlay reports") -ForegroundColor Green
