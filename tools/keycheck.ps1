# keycheck.ps1 -- which keys actually reach the program, in which terminal?
#
#   tools\keycheck.ps1                 # WezTerm
#   tools\keycheck.ps1 -Terminal wt
#   tools\keycheck.ps1 -Terminal mintty
#
# The other half of the input path. mousecheck.ps1 asks whether a click
# arrives; this asks whether a modifier does. The unit tests feed the parser
# synthetic escape sequences, which proves the parser and says nothing about
# what a terminal sends, what ConPTY forwards, or what the terminal keeps for
# itself -- and terminals keep a great deal for themselves.
#
# It takes no photograph, for the same reason mousecheck does not: what was
# decoded is text and should arrive as text. termcheck --report writes it.
#
# A key that does not arrive is not automatically a bug in this program -- a
# terminal is entitled to bind Alt+F to its own menu -- but it is a fact about
# what a keybinding may rely on, and it should be written down rather than
# discovered by a user whose shortcut does nothing.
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

# What to send, and what termcheck should say it decoded.
#
# Ctrl+C is deliberately absent: termcheck quits on it, and so does almost
# every terminal's own idea of what it means. Escape is absent for a duller
# reason -- a lone escape is indistinguishable from the start of a sequence
# until a timeout says otherwise, and that timing is not what is being
# measured here.
$WANT = @(
    @{ send = "a";        want = "key a";      why = "a letter" },
    @{ send = "^a";       want = "key C-a";    why = "control and a letter" },
    @{ send = "{LEFT}";   want = "key LEFT";   why = "an arrow" },
    @{ send = "^{LEFT}";  want = "key C-LEFT"; why = "control and an arrow" },
    @{ send = "+{LEFT}";  want = "key S-LEFT"; why = "shift and an arrow" },
    @{ send = "{F1}";     want = "key F1";     why = "a function key" },
    @{ send = "{HOME}";   want = "key HOME";   why = "home" },
    @{ send = "{PGDN}";   want = "key PGDN";   why = "page down" },
    @{ send = "{TAB}";    want = "key TAB";    why = "tab" },
    @{ send = "%a";       want = "key M-a";    why = "alt and a letter" }
)

$report = Join-Path $env:TEMP "scintilla-keys-$Terminal.txt"
$png    = Join-Path $env:TEMP "scintilla-keys-$Terminal.png"
Remove-Item $report -ErrorAction SilentlyContinue
$env:SCINTILLA_TERMCHECK_REPORT = $report

# One SendKeys string, then q.  Order is preserved and termcheck records the
# first sixteen inputs it decodes, which is more than this sends.
$keys = (($WANT | ForEach-Object { $_.send }) -join "") + "q"

$shotArgs = @{
    Command  = "build\termcheck.exe"
    Out      = $png
    Wait     = $Wait
    Terminal = $Terminal
    Keys     = $keys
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
$name  = ($lines | Where-Object { $_ -like "name *" }) -replace '^name ', ''
$got   = @($lines | Where-Object { $_ -like "input key *" } |
           ForEach-Object { $_ -replace '^input ', '' })

Write-Host ""
Write-Host ("terminal   {0}" -f $name)
Write-Host ("sent {0} keys, {1} decoded" -f $WANT.Count, $got.Count)
Write-Host ""

# Matched in order but tolerantly: a key the terminal swallowed shifts
# everything after it, and reporting nine failures for one missing key would
# hide which one it was.  So each expectation looks forward for its own
# answer, and anything it steps over is what went missing.
$at = 0
$missing = @()
foreach ($w in $WANT) {
    $found = -1
    for ($i = $at; $i -lt $got.Count; $i++) {
        if ($got[$i] -eq $w.want) { $found = $i; break }
    }
    if ($found -lt 0) {
        Write-Host ("  MISSING  {0,-9} {1,-12} {2}" -f $w.send, $w.want, $w.why) `
                   -ForegroundColor Yellow
        $missing += $w
    } else {
        for ($i = $at; $i -lt $found; $i++) {
            Write-Host ("  extra    {0}" -f $got[$i]) -ForegroundColor DarkGray
        }
        Write-Host ("  ok       {0,-9} {1,-12} {2}" -f $w.send, $w.want, $w.why)
        $at = $found + 1
    }
}
# The trailing q is the one this script sent to make termcheck exit, so it
# is not an extra anything.
for ($i = $at; $i -lt $got.Count; $i++) {
    if ($i -eq $got.Count - 1 -and $got[$i] -eq "key q") { continue }
    Write-Host ("  extra    {0}" -f $got[$i]) -ForegroundColor DarkGray
}

if (-not $Keep) { Remove-Item $report -ErrorAction SilentlyContinue }

# Which of these the program may actually rely on.  A letter and a bare arrow
# are the floor: without them there is no keyboard at all, and that is a
# failure wherever it happens.  A modifier that a terminal keeps for itself is
# a fact to write down, not a fault in this program -- so it is reported and
# does not fail the run.
$floor = @("key a", "key LEFT", "key C-a")
$broken = @($missing | Where-Object { $floor -contains $_.want })

Write-Host ""
if ($broken.Count -gt 0) {
    Write-Host ("$($broken.Count) key(s) this program cannot work without " +
                "never arrived") -ForegroundColor Red
    exit 1
}
if ($missing.Count -gt 0) {
    Write-Host ("ok -- every key this program relies on arrives; " +
                "$($missing.Count) more did not, see above") -ForegroundColor Green
} else {
    Write-Host "ok -- every key sent arrived, modifiers included" -ForegroundColor Green
}
exit 0
