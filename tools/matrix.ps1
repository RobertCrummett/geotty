# matrix.ps1 -- every backend, at several window sizes, photographed and measured.
#
#   tools\matrix.ps1                       # WezTerm, three sizes
#   tools\matrix.ps1 -Terminal wt          # Windows Terminal, one size
#   tools\matrix.ps1 -Backends auto,sixel  # just these two
#
# The exit criterion for the first phase of this project is that every backend
# draws correctly at three window sizes in each target terminal. That was met
# by photographing them one at a time and looking, which is fine once and
# useless as a check: nobody repeats it after every change, and a backend that
# quietly stops drawing looks exactly like a backend nobody has looked at
# lately.
#
# So this drives the whole matrix and measures each photograph rather than
# showing it. `shotmeasure.py` reduces a capture to a number -- how much of the
# window is coloured -- and a blank window is unmistakable in that number: a
# real frame covers a third of the window or so, measured between 28% and 48%
# across window shapes, and a backend that draws nothing measures a third of
# one percent.
#
# It measures whether something was drawn, not whether it was the right thing.
# Windows Terminal has no sextant glyphs and draws a replacement character in
# every cell, in the colours that cell asked for -- which measures exactly like
# a working frame and looks, zoomed in, like a grid of question marks. Use
# -Keep and look, when a text backend is what is in question.
#
# Two things are asserted. The backend the viewer *chooses for itself* must
# draw. And a backend that draws nothing must have said so: most of the blanks
# in this table are correct behaviour on Windows -- Kitty graphics is APC and
# ConPTY drops it, Sixel is DCS and WezTerm never sees it, Windows Terminal
# does not implement the iTerm2 protocol -- but a blank window that explains
# itself is a limitation, and a blank window that says nothing is a bug. The
# viewer writes that explanation to its log as well as its status line, so the
# check is a search of the log rather than a reading of the screen.
param(
    [string]$Terminal = "wezterm",
    [string[]]$Backends = @("auto", "iterm", "sixel", "kitty",
                            "sextant", "quadrant", "ansi"),
    [int[]]$Cols = @(80, 120, 40),
    [int[]]$Rows = @(24, 30, 12),
    [string]$Dataset = "data\survey.rvr",
    [string]$Colors  = "",         # true, 256 or 16; blank leaves it alone
    [string]$Cmap    = "",         # a colormap; blank leaves it alone
    [double]$Wait = 4.0,
    [switch]$Keep                  # leave the captures on disk to look at
)

$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Split-Path -Parent $here

if (-not (Test-Path (Join-Path $root $Dataset))) {
    Write-Host ("no dataset at $Dataset -- tools\mkdata.ps1 writes the test " +
                "rasters, and they are not committed because one is 21 GB") `
               -ForegroundColor Red
    exit 2
}
if (-not (Test-Path (Join-Path $root "build\rv.exe"))) {
    Write-Host "no build\rv.exe -- run .\build.ps1 first" -ForegroundColor Red
    exit 2
}

# Windows Terminal has no way to be started at a given grid, so asking for
# three sizes there would photograph the same window three times and report it
# as three results. One size, and say why.
$sizes = @()
if ($Terminal -eq "wt") {
    Write-Host ("Windows Terminal cannot be started at a chosen size, so " +
                "this is one size only.") -ForegroundColor DarkGray
    $sizes += ,@(0, 0)
} else {
    for ($i = 0; $i -lt $Cols.Count; $i++) {
        $sizes += ,@($Cols[$i], $Rows[$i])
    }
}

$outDir = Join-Path $env:TEMP "scintilla-matrix"
New-Item -ItemType Directory -Force $outDir | Out-Null

$results = @()
$failed = @()

foreach ($size in $sizes) {
    foreach ($b in $Backends) {
        $label = if ($size[0] -gt 0) { "$b @ $($size[0])x$($size[1])" }
                 else                { "$b" }
        $gfx = if ($b -eq "auto") { "" } else { "--gfx $b " }
        # Reduced colour depth is a compatibility axis rather than a
        # preference: plenty of terminals have never had more than
        # sixteen colours, and the viewer's own advice at that depth is
        # to ask for a grey colormap.  That advice went untested for a
        # long time because the measurement could not see a grey picture
        # at all -- it looked for hue -- so a working backend measured as
        # blank.  Both are fixed; this is what keeps them fixed.
        $depth = if ($Colors) { "--colors $Colors " } else { "" }
        $cm    = if ($Cmap)   { "--cmap $Cmap " } else { "" }
        $png = Join-Path $outDir ("{0}-{1}-{2}x{3}.png" -f `
                                  $Terminal, $b, $size[0], $size[1])

        # Its own log, so the explanation for a blank window can be found
        # without reading the screen.  shot.ps1 runs in this process, and the
        # terminal it starts inherits this.
        $log = Join-Path $outDir ("{0}-{1}-{2}x{3}.log" -f `
                                  $Terminal, $b, $size[0], $size[1])
        Remove-Item $log -ErrorAction SilentlyContinue
        $env:SCINTILLA_LOG = $log

        $shotArgs = @{
            Command  = "build\rv.exe $gfx$depth$cm$Dataset"
            Out      = $png
            Wait     = $Wait
            Terminal = $Terminal
        }
        if ($size[0] -gt 0) { $shotArgs.Cols = $size[0]; $shotArgs.Rows = $size[1] }

        try {
            & (Join-Path $here "shot.ps1") @shotArgs | Out-Null
        } catch {
            $results += [pscustomobject]@{ What = $label; Result = "no capture: $_" }
            if ($b -eq "auto") { $failed += $label }
            continue
        }

        $out = & python (Join-Path $here "shotmeasure.py") $png 2>&1
        $rc = $LASTEXITCODE
        # The file name is in every line and says nothing the table does not.
        $text = ($out -join " ") -replace [regex]::Escape($png), ""
        $text = $text.TrimStart(": ".ToCharArray())

        if ($rc -ne 0) {
            # Blank.  Did it say why?  The viewer warns when the evidence says
            # the backend it was told to use cannot draw here.
            $said = (Test-Path $log) -and
                    (Select-String -Path $log -Pattern "may not draw" -Quiet)
            if ($said) {
                $text += "  (and said so)"
            } else {
                $text += "  AND SAID NOTHING"
                $failed += $label
            }
        }

        # And did it say it in a width somebody can read?
        #
        # These messages end in the remedy -- ":gfx iterm" -- and the status
        # line clips from the right, so a message too long for the window
        # loses exactly the part that says what to do about it.  Three
        # separate wordings have been written here that read well and did not
        # fit, so it is measured rather than judged.  Eighty is the width to
        # survive; seventy-eight leaves room for the clip marker itself.
        if (Test-Path $log) {
            foreach ($m in Select-String -Path $log -Pattern "status: (.+)$") {
                $msg = $m.Matches[0].Groups[1].Value.TrimEnd()
                if ($msg.Length -gt 78) {
                    # Parenthesised, because -f binds tighter than + and a
                    # concatenation formats only its last fragment.  Made
                    # this exact mistake in mousecheck.ps1 as well; it fails
                    # by printing "{0}" where the number should be.
                    Write-Host ((("   TOO WIDE ({0} columns, the remedy is " +
                                  "what an 80-column window loses):")) `
                                -f $msg.Length) -ForegroundColor Red
                    Write-Host "   $msg" -ForegroundColor Red
                    $failed += "$label (message $($msg.Length) columns)"
                }
            }
        }
        $results += [pscustomobject]@{ What = $label; Result = $text }
        if ($rc -ne 0 -and $b -eq "auto") { $failed += $label }
        if (-not $Keep) {
            Remove-Item $png -ErrorAction SilentlyContinue
            Remove-Item $log -ErrorAction SilentlyContinue
        }
    }
}

Write-Host ""
$results | ForEach-Object {
    "{0,-24}  {1}" -f $_.What, $_.Result | Write-Host
}
Write-Host ""

$env:SCINTILLA_LOG = $null

if ($failed.Count -gt 0) {
    Write-Host ("drew nothing, or drew nothing without explaining itself: " +
                (($failed | Sort-Object -Unique) -join ", ")) -ForegroundColor Red
    exit 1
}
Write-Host ("ok -- the automatic choice drew everywhere, and every blank " +
            "explained itself") -ForegroundColor Green
if ($Keep) { Write-Host "captures in $outDir" }
exit 0
