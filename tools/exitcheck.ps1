# exitcheck.ps1 -- does geotty keep the promises its command line makes?
#
# A program driving this one has the exit status and nothing else to go on, so
# the three codes are a contract:
#
#   0   it did what was asked
#   2   the command line was wrong
#   1   the command line was fine and the work failed
#
# `geotty --help options` states that.  Nothing held it there: main.c is not linked
# into the test binary, so the codes are only observable by running the thing.
# This runs it.
#
#   tools\exitcheck.ps1
#   tools\exitcheck.ps1 -Geotty build-gcc\geotty.exe
param(
    [string]$Geotty    = "build\geotty.exe",
    [string]$Data  = "data\small.gty",
    # A second one, for the checks that need two names on one command line.
    [string]$Data2 = "data\survey.gty"
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path $Geotty))   { throw "$Geotty not built -- run .\build.ps1 first" }
if (-not (Test-Path $Data)) { throw "$Data not found -- run tools\mkdata.ps1 first" }
if (-not (Test-Path $Data2)) { throw "$Data2 not found -- run tools\mkdata.ps1 first" }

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
    & $Geotty @rvArgs 2>&1 | Out-Null
    $got = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($got -ne $want) {
        Write-Host ("  FAIL  wanted {0}, got {1}   geotty {2}" -f $want, $got, ($rvArgs -join ' ')) -ForegroundColor Red
        Write-Host ("        {0}" -f $why)
        $script:fails++
    } else {
        Write-Host ("  ok    {0}   geotty {1}" -f $got, ($rvArgs -join ' '))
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
# reason -- a colormap, a backend, a color depth and a mode are all looked up
# after the application has been built, and everything from there was one
# status.  This file asserted the 1 and passed, so the checker and the manual
# disagreed with each other in writing for as long as both existed.
Check 2 "a colormap that does not exist"   @("--cmap", "nosuch", $Data)
Check 2 "a backend that does not exist"    @("--gfx", "nosuch", $Data)
Check 2 "a color depth that is not one"   @("--colors", "nosuch", $Data)
Check 2 "a syntax that is not one"        @("--syntax", "nosuch", $Data)

# Three faults mutate.py found in main.c that nothing here could see.
#
# This file drives geotty.exe from outside and is the only verdict a fault in
# main.c can get -- tests.exe links gty_core and the test files, not main.c, so
# the suite cannot see one at all.  Once mutate.py was taught to run this file
# beside the suite, five deliberate faults in the command line got a real
# answer for the first time and three of them were not caught by anything.
Write-Host ""
Write-Host "the command line's own boundaries"

# `geotty --help FILE` must not read the filename as a topic.  The guard is that
# a topic contains no dot, and what it protects is the answer rather than the
# status: --help prints and exits 0 whatever follows it, so an exit status
# cannot tell the two apart.  Without the guard the name is looked up as a
# word, the index is replaced by "no help for data\small.gty", and the person
# who typed it is told their file does not exist.
#
# Asserted on the output for that reason, inline rather than through Says,
# which is defined further down this file and has not run yet.
$script:ran++
$helpOut = (& $Geotty "--help" $Data 2>&1 | Out-String)
if ($helpOut -match "geotty \[options\] FILE") {
    Write-Host "  ok    a filename after --help still prints the index"
} else {
    Write-Host "  FAIL  geotty --help $Data did not print the index" -ForegroundColor Red
    Write-Host ("        got: " + ($helpOut -split "`n" | Select-Object -First 1))
    $script:fails++
}

# A session names its own files, so the two do not mix on one command line.
# Allowed, the session opens and everything named beside it is dropped in
# silence -- which is the shape this project refuses everywhere else.
$Sess = Join-Path $env:TEMP "geotty-exitcheck-session.geotty"
& $Geotty "--cmd" "w $Sess" "--print" "value" $Data 2>&1 | Out-Null
if (Test-Path $Sess) {
    Check 2 "a session and a loose dataset on one command line" `
            @($Sess, $Data2, "--print", "value")
    Check 0 "and a session on its own is fine"  @($Sess, "--print", "value")
    Remove-Item $Sess -ErrorAction SilentlyContinue
} else {
    Write-Host "  FAIL  no session written, so the pair could not be checked" -ForegroundColor Red
    $script:fails++
    $script:ran++
}

# The bound on repeated options, at the bound rather than past it.  Sixteen is
# GTY_MAX_CMDS and is what the refusal names; the seventeenth is the one that
# has to be refused, and an off-by-one here writes a slot past the end of the
# array rather than saying so.
$many = @()
for ($i = 0; $i -lt 17; $i++) { $many += @("--print", "value") }
Check 2 "one --print more than the limit" ($many + @($Data))

Write-Host ""
Write-Host "1 -- the line was fine and the work failed"
Check 1 "a file that is not there"         @("--print", "value", "data\nosuch.gty")
Check 1 "a picture that cannot be written" @("--render", "\nowhere\x.png", $Data)
Check 1 "a band the file does not have"    @("--band", "9", "--print", "value", $Data)
Check 1 "a --cmd is an instruction, and a refused one stops the run" `
        @("--cmd", "cmap nosuch", $Data)
# So is an option, and these three used to be skipped in silence: guarded by
# the dataset count, they drew an ordinary picture and exited 0, which told a
# script asking for a ternary image that it had got one.
Check 1 "--ternary with one dataset is a request that cannot be met" `
        @("--ternary", "--print", "value", $Data)
Check 1 "--diff with one dataset likewise"   @("--diff", "--print", "value", $Data)
Check 1 "--swipe with one dataset likewise"  @("--swipe", "--print", "value", $Data)

# Every option the manual names has to be one the parser knows.  The manual's
# own table is what the parser reads, so a name that appears in the topic and
# not in the parser can only be a typo in the prose -- which is exactly the
# kind of thing nobody notices, because it looks like documentation.
Write-Host ""
Write-Host "every documented option is accepted"
$opts = & $Geotty --help options 2>$null |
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
    $said = & $Geotty $o 2>&1 | Out-String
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
    # Read as the message geotty wrote, not as the paragraph a console made of it.
    #
    # Two layers of wrapping sit between the two.  geotty folds its own messages
    # at 78 columns and indents the continuation four spaces.  On top of that,
    # stderr from a native program arrives as an ErrorRecord, and letting
    # PowerShell *format* one prefixes it with "geotty.exe : " and re-wraps the
    # result to the console width -- so nine more columns, and a wrap position
    # that depends on how wide the window happens to be.
    #
    # Between them they split "has no contours" across a line break, and this
    # check looked for that phrase and did not find it while the message was
    # perfectly correct.  It cost a full gate to attribute, because it had
    # passed an hour earlier in a wider window and the edits in between were
    # the obvious suspects.  Nothing about the message had changed.
    #
    # ToString on the record gives the line geotty actually wrote, with no prefix
    # and no reflowing; joining geotty's own continuations undoes the other layer.
    # Only line breaks are touched, because some of these checks assert the
    # column alignment inside a line -- "EPSG:32755  --  UTM 55S" is two
    # spaces either side and means to be.
    $said = (& $Geotty @rvArgs 2>&1 | ForEach-Object {
        if ($_ -is [System.Management.Automation.ErrorRecord]) { $_.ToString() }
        else { $_ }
    }) -join "`n"
    $said = $said -replace "`n {4}", " "
    $ErrorActionPreference = $prev
    # A want of "!pattern" means it must NOT say that, so a check can assert
    # silence as tightly as it asserts a sentence.  "" keeps the older
    # meaning: no overlay complaint of any kind.
    $got = if ($want -eq "")            { $said -notmatch "has no " }
           elseif ($want.StartsWith("!")) { $said -notmatch $want.Substring(1) }
           else                         { $said -match $want }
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

# A dataset that will be slow to look at says so to a program too.
#
# The sentence lives in gty_app_attach_terminal, which a --render or --print
# run never reaches, so a person was told and a program was not: the Arizona
# ternary is 4629x4658 in one-row strips with no pyramid, and a fit view of
# it reads all 361 tiles.  The threshold is checked from both sides, or the
# message is one that fires for every file and means nothing.
Write-Host ""
Write-Host "a dataset that will be slow to look at says so"
if (Test-Path "data\arizona\AZ_SE_ternary.tif") {
    Says "no overviews" "4629x4658 with no pyramid" `
         @("--print", "messages", "data\arizona\AZ_SE_ternary.tif")
    # And into that answer only.  `status` is the readout and `messages` is
    # the message; one function composed both, so every file without a
    # pyramid answered its readout with the gdaladdo advice, and asking for
    # the two printed it twice and the readout not at all.
    Says "!no overviews" "and not into --print status, which is the readout" `
         @("--print", "status", "data\arizona\AZ_SE_ternary.tif")
    Says "AZ_SE_ternary[.]tif.+4629x4658" "which names the file and its size" `
         @("--print", "status", "data\arizona\AZ_SE_ternary.tif")
}
if (Test-Path "data\abitibi\Abitibi_QC_ON_50m_mag_res_mask.GRD") {
    Says "!no overviews" "774x645 with no pyramid is not worth saying" `
         @("--print", "messages",
           "data\abitibi\Abitibi_QC_ON_50m_mag_res_mask.GRD")
}
Says "!no overviews" "nor is a file that has them" `
     @("--print", "messages", $Data)

# And the other advice, for a pyramid that is there and out of reach.
#
# gdaladdo writes the pyramid inside the file; gdaladdo -ro writes it beside
# the file as FILE.ovr, which is a second TIFF this does not open.  Telling
# somebody to run gdaladdo then is worse than saying nothing: it updates the
# sidecar, changes nothing here, and they run it again.  Found on a real
# delivery, so it is worth a check.  Copied out of data\ rather than tested
# in place, because the sidecar has to be created and a killed run must not
# leave one behind in the repository.
$src = "data\arizona\AZ_SE_ternary.tif"
if (Test-Path $src) {
    $tmp = Join-Path $env:TEMP "exitcheck-ovr.tif"
    Copy-Item $src $tmp -Force
    try {
        Says "!\.ovr" "no sidecar, so the advice is gdaladdo" `
             @("--print", "messages", $tmp)
        Set-Content -Path "$tmp.ovr" -Value "x" -NoNewline
        Says "\.ovr" "a sidecar, so the advice is not gdaladdo" `
             @("--print", "messages", $tmp)
        Says "!gdaladdo" "and does not say the word that would make it worse" `
             @("--print", "messages", $tmp)
    } finally {
        Remove-Item "$tmp.ovr" -Force -ErrorAction SilentlyContinue
        Remove-Item $tmp -Force -ErrorAction SilentlyContinue
    }
}

# A projection named but not carried.
#
# The manual lists Lambert conformal conic among what p can place, and the
# Abitibi grid is in one -- and cannot be placed, because a Geosoft .gi
# carries the projection's name and not its numbers.  Both halves are
# checked: the name is reported, and degrees are refused rather than
# invented.  A file with an EPSG code is the control.
Write-Host ""
Write-Host "a projection named, and carried by the sidecar beside it"
$grd = "data\abitibi\Abitibi_QC_ON_50m_mag_res_mask.GRD"
if (Test-Path $grd) {
    Says "Lambert Conic Conformal" "the .gi's name is reported" `
         @("--cmd", "crs", "--print", "messages", $grd)
    # This asserted the opposite until the .xml was read.  The .gi carries a
    # name and no numbers, so the grid was named confidently and could not
    # place a coordinate; the .xml beside it holds the whole projection as
    # WKT, and now it can.
    Says "!not a system this knows" "and degrees are given, not refused" `
         @("--cmd", "crs latlon", "--print", "messages", $grd)
    Says "47.32236N 83.29850W" "at the corner PROJ puts there" `
         @("--print", "info", $grd)
}
Says "!not a system this knows" "a file with a code can be placed" `
     @("--cmd", "crs latlon", "--print", "messages", $Data)

# Which sidecar does what.  The .gi names the system and the .xml spells it
# out, and neither is the other's fallback -- so each is put there alone.
# Copied out of data\ for that, since a real grid has both.
if (Test-Path $grd) {
    $tmp = Join-Path $env:TEMP "exitcheck-gi.GRD"
    Copy-Item $grd $tmp -Force
    try {
        Copy-Item "$grd.gi" "$tmp.gi" -Force
        # A name and nothing to compute with, which is the case this whole
        # section was written for and the one that still refuses.
        Says "Lambert Conic Conformal" "the .gi alone carries the name" `
             @("--print", "info", $tmp)
        Says "not a system this knows" "and alone it cannot place a degree" `
             @("--cmd", "crs latlon", "--print", "messages", $tmp)
        Remove-Item "$tmp.gi" -Force
        if (Test-Path "$grd.xml") { Copy-Item "$grd.xml" "$tmp.xml" -Force }
        Says "!not a system this knows" "the .xml alone can place one" `
             @("--cmd", "crs latlon", "--print", "messages", $tmp)
        Says "Lambert_Conic_Conformal_2SP" "and names it out of the WKT" `
             @("--print", "info", $tmp)
    } finally {
        Remove-Item "$tmp.gi", "$tmp.xml", $tmp -Force `
                    -ErrorAction SilentlyContinue
    }
}

# A command that is not a switch answers when asked with no argument, and
# the commands topic names which ones.  The list is read out of the manual
# rather than repeated here, so the check follows the sentence if somebody
# adds a sixth or drops one -- :zoom was in the sentence and refused, which
# is the defect this exists to keep from coming back.
$topic = (& $Geotty --help commands 2>&1 | Out-String) -replace "`r", ""
if ($topic -match "(?s)spelled the older way:(.*?)\.\s") {
    $named = [regex]::Matches($matches[1], ":([a-z]+)") |
             ForEach-Object { $_.Groups[1].Value }
    if ($named.Count -lt 2) {
        Write-Host "  FAIL  the commands topic no longer names any" -f Red
        $fails++; $ran++
    }
    foreach ($n in $named) {
        # It must name itself and its value; a usage line begins "geotty:" and
        # silence matches nothing, so one pattern rules out both.
        Says ("(?m)^" + $n + " ") ("bare :$n answers, as the topic says") `
             @("--size", "80x24", "--cmd", $n, "--print", "messages", $Data)
    }
} else {
    Write-Host "  FAIL  cannot find the sentence naming them" -f Red
    $fails++; $ran++
}

# A selection's count is read at the level the view is on, so it drops as
# you zoom out -- which the region topic says, and which makes a short count
# ambiguous.  Unless the file has no overviews: then there is one level to
# read from, nothing for the zoom to change, and a short count is missing
# data.  That distinction was nearly written the other way round, from a
# measurement taken only on files without overviews.
$az = "data\arizona\AZ_SE_ternary.tif"
if (Test-Path $az) {
    Write-Host ""
    Write-Host "a count that cannot drop, because there is no coarser level"
    $sel = "region 500000 3600000 505000 3595000"
    $a = (& $Geotty $az "--size" "700x550" "--cmd" "zoom 1|$sel" `
              "--print" "status" 2>$null | Out-String)
    $b = (& $Geotty $az "--size" "700x550" "--cmd" "zoom 8|$sel" `
              "--print" "status" 2>$null | Out-String)
    $na = if ($a -match "n=(\d+)") { $matches[1] } else { "" }
    $nb = if ($b -match "n=(\d+)") { $matches[1] } else { "" }
    $script:ran++
    if ($na -ne "" -and $na -eq $nb) {
        Write-Host ("  ok    the same count at 1:1 and zoomed out (n=$na)")
    } else {
        Write-Host ("  FAIL  the same count at 1:1 and zoomed out") -f Red
        Write-Host ("        1:1 said n=$na, zoomed out said n=$nb")
        $script:fails++
    }
}

# The coordinate-system line is two halves: what the file said, and what geotty
# made of it.  They earn two fields when a file names a code and geotty resolves
# it -- "EPSG:32755  --  UTM 55S".  A file that spells its system out gives a
# name that resolves to itself, and the line said it twice.
$gdb = "data\geodawn\22103_mag_a1.gdb"
if (Test-Path $gdb) {
    Write-Host ""
    Write-Host "a system that spells itself out is not said twice"
    $line = ((& $Geotty "--print" "info" $gdb 2>$null | Out-String) -split "\n" |
             Where-Object { $_ -match "UTM zone 11N" } | Select-Object -First 1)
    $script:ran++
    $halves = $line -split "  --  "
    if ($halves.Count -eq 1 -and $line -match "UTM zone 11N") {
        Write-Host ("  ok    said once: " + $line.Trim())
    } else {
        Write-Host ("  FAIL  said twice or not at all") -f Red
        Write-Host ("        the line was: " + $line.Trim())
        $script:fails++
    }
}
# And the halves still both appear where they differ, or the fix above would
# be a fix by deletion.
Says "EPSG:32755  --  UTM 55S" "a code and what it resolves to, both" `
     @("--print", "info", "data\survey.gty")

# What a new buffer starts with, which the buffers topic states: the
# colormap, the stretch and anything --cmap, --syntax or --zoom asked for go
# back to their defaults, and what describes the screen carries.  Both halves
# are checked, because a rule that resets everything and a rule that keeps
# everything each satisfy one of them.
Write-Host ""
Write-Host "a new buffer starts as geotty starts"
$two = @($Data, "data\xy.gty")
if ((Test-Path $two[0]) -and (Test-Path $two[1])) {
    $ed = "edit " + $two[1]
    Says "viridis" "--cmap does not cross into a new buffer" `
         @("--cmap", "magma", "--size", "700x550",
           "--cmd", $ed, "--print", "status", $two[0])
    Says "!magma" "and magma is not what it draws with" `
         @("--cmap", "magma", "--size", "700x550",
           "--cmd", $ed, "--print", "status", $two[0])
    # And the second buffer is really the second file, or the two checks
    # above would pass on a run that never left the first.
    Says "xy.gty" "and the buffer it landed in is the file :edit named" `
         @("--cmap", "magma", "--size", "700x550",
           "--cmd", $ed, "--print", "status", $two[0])
    # ...and the first buffer really did have magma, or the check above
    # passes on a build where --cmap never worked at all.
    Says "magma" "though the buffer it came from had it" `
         @("--cmap", "magma", "--size", "700x550", "--print", "status",
           $two[0])
}

# The tile cache is floored at eight tiles, for the reason gty_cache_create
# gives -- a slot refilled while the renderer reads it needs more outstanding
# reads than slots, and eight against two workers keeps that out of reach.
# So a budget under that is rounded up, the options topic says so, and the
# line that reports it says which of the two numbers is the floor.  Both
# halves: the note appears when the floor bites and not when it does not.
Write-Host ""
Write-Host "a cache budget under the eight-tile floor"
Says "eight tiles is the floor" "a 1 MB budget is rounded up, and says so" `
     @("--cache", "1", "--size", "400x300", "--print", "value",
       "--print", "stats", $Data)
Says "!eight tiles is the floor" "and a budget it fits inside says nothing" `
     @("--cache", "256", "--size", "400x300", "--print", "value",
       "--print", "stats", $Data)

# Three answers shaped for the next program's argument list.  Each is one
# line, and the shape is the contract: a code cs2cs takes, and four numbers
# in the order gdalwarp -te takes them.
Write-Host ""
Write-Host "answers another program's arguments can take"
Says "^EPSG:32755$" "--print crs is the code and nothing else" `
     @("--print", "crs", $Data)
# A file that records no system answers a word, so the answer cannot be
# mistaken for a system by whatever it is handed to.
Says "^none$" "a file with no system recorded says none" `
     @("--print", "crs", "data\survey.csv")
Says "^500000 6984000 516000 7000000$" "--print extent is xmin ymin xmax ymax" `
     @("--print", "extent", $Data)
Says "^none$" "--print region with no box is a word, not four numbers" `
     @("--print", "region", $Data)
Says "^none$" "and a line is not a box" `
     @("--keys", "V5l", "--print", "region", $Data)
# Sorted, whichever way the box was dragged: this one is drawn up and to the
# left, so the anchor is the larger corner on both axes.
Says "^[\d.]+ [\d.]+ [\d.]+ [\d.]+$" "a box is four numbers" `
     @("--keys", "10j10lv5k5h", "--print", "region", $Data)
& {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $n = (& $Geotty --keys 10j10lv5k5h --print region $Data 2>$null) -split " "
    $ErrorActionPreference = $prev
    $script:ran++
    if ($n.Count -eq 4 -and [double]$n[0] -lt [double]$n[2] -and
        [double]$n[1] -lt [double]$n[3]) {
        Write-Host "  ok    and they come sorted, min before max"
    } else {
        Write-Host "  FAIL  --print region is not xmin ymin xmax ymax: $n" -ForegroundColor Red
        $script:fails++
    }
}

# Standard input, by the name every other program gives it.
#
# Through cmd rather than through PowerShell's own pipe: Windows PowerShell
# decodes what one native program writes and re-encodes it for the next, which
# is harmless to a table of digits and fatal to a raster.  That is a property
# of the shell and the manual says so; what is being measured here is geotty, so
# the bytes are handed over by something that does not touch them.
Write-Host ""
Write-Host "a dataset on standard input"
function Piped($want, $why, [string]$source, [string]$rvArgs) {
    $script:ran++
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $said = (& cmd /c "$source | `"$Geotty`" $rvArgs 2>&1") -join "`n"
    $status = $LASTEXITCODE
    $ErrorActionPreference = $prev
    $said = $said -replace "`n {4}", " "
    $ok = if ($want -is [int]) { $status -eq $want } else { $said -match $want }
    if (-not $ok) {
        Write-Host ("  FAIL  {0}" -f $why) -ForegroundColor Red
        Write-Host ("        wanted {0}, status {1}, said: {2}" -f $want, $status, $said.Trim())
        $script:fails++
    } else {
        Write-Host ("  ok    {0}" -f $why)
    }
}
# The same answers as the file gives, which is the whole claim: a reader
# cannot tell memory from disk.  Compared against the file rather than
# against a constant, so the check cannot pass on a build where both are
# wrong the same way and cannot fail because a fixture was regenerated.
& {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $q = "--zoom 1 --print crs --print extent --print value --print position"
    $fromFile = (& cmd /c "`"$Geotty`" $q $Data 2>&1") -join "`n"
    $fromPipe = (& cmd /c "type $Data | `"$Geotty`" $q - 2>&1") -join "`n"
    $ErrorActionPreference = $prev
    $script:ran++
    if ($fromFile -eq $fromPipe -and $fromFile -match "EPSG") {
        Write-Host "  ok    a raster through a pipe answers as the file does"
    } else {
        Write-Host "  FAIL  a raster through a pipe answers differently" -ForegroundColor Red
        Write-Host "        file: $fromFile"
        Write-Host "        pipe: $fromPipe"
        $script:fails++
    }
}
Piped "^stdin" "and is called stdin, not a dash" "type $Data" "--print info -"
Piped "readings" "a table through a pipe is a survey" "type data\survey.csv" "--print info -"
Piped 0 "which is a run that worked" "type data\survey.csv" "--print value -"
# An empty pipe is the commonest failure there is -- the command upstream
# failed -- and it is refused as that rather than as a short raster.
Piped "standard input was empty" "an empty pipe says it was empty" "type NUL" "--print info -"
Piped 1 "and that is work that failed, not a bad command line" "type NUL" "--print info -"
# Something geotty does not read, arriving down a pipe, is offered the converter
# with FILE where the name would go: standard input has no name to hand to
# another program, and "gdal_translate -of GTiff - out.tif" is advice nobody
# can follow.
Piped "GTiff FILE out.tif" "advice for a pipe does not name the dash as a file" "type CMakeLists.txt" "--print info -"
# No terminal to draw in is still refused when the data came down a pipe:
# the keyboard is found behind the pipe, a screen behind a redirect is not.
Piped "nowhere to draw" "a piped dataset still needs somewhere to draw" "type $Data" "-"

# A file is not trusted with the terminal.
#
# A refusal quotes the file it refuses and an answer names its bands, and
# both go to streams that are as often a terminal as a pipe.  A header whose
# cell type is `Sig`, ESC [ 2 J, ESC ] 0 ; owned, BEL, `ned` used to be
# refused with a message that cleared the screen and retitled the window.
# The suite holds the three ways out it can reach; these are the two in
# main.c, which only a real process has.
Write-Host ""
Write-Host "a file is not trusted with the terminal"
$esc  = [char]27
$bel  = [char]7
$evil = Join-Path $env:TEMP "geotty-exitcheck-evil.ers"
$evilData = Join-Path $env:TEMP "geotty-exitcheck-evil"
function ErsHeader([string]$cellType, [string]$bandName) {
    $t  = "DatasetHeader Begin`n`tVersion`t`t= `"5.5`"`n`tDataSetType`t= ERStorage`n"
    $t += "`tDataType`t= Raster`n`tByteOrder`t= LSBFirst`n`tRasterInfo Begin`n"
    $t += "`t`tCellType`t= $cellType`n`t`tNrOfLines`t= 4`n`t`tNrOfCellsPerLine = 4`n"
    $t += "`t`tNrOfBands`t= 2`n"
    $t += "`t`tBandId Begin`n`t`t`tValue`t`t= `"$bandName`"`n`t`tBandId End`n"
    $t += "`t`tBandId Begin`n`t`t`tValue`t`t= `"Thorium`"`n`t`tBandId End`n"
    $t += "`tRasterInfo End`nDatasetHeader End`n"
    [System.IO.File]::WriteAllBytes($evil, [System.Text.Encoding]::GetEncoding(28591).GetBytes($t))
    [System.IO.File]::WriteAllBytes($evilData, (New-Object byte[] 32))
}
function Raw([string[]]$rvArgs) {
    # The bytes geotty wrote, both streams, with nothing reformatting them: the
    # question is whether one particular byte is among them.
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = (Resolve-Path $Geotty).Path
    $psi.Arguments = ($rvArgs | ForEach-Object { '"' + $_ + '"' }) -join ' '
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.UseShellExecute = $false
    $p = [System.Diagnostics.Process]::Start($psi)
    $o = $p.StandardOutput.ReadToEnd()
    $e = $p.StandardError.ReadToEnd()
    $p.WaitForExit()
    $o + $e
}
function Clean($why, [string]$mustSay, [string[]]$rvArgs) {
    $script:ran++
    # geotty folds a long message to the window, and where it folds is not what
    # is being asked.  The first run of this failed on a message that was
    # perfectly clean and broke between "CellType" and what followed it.
    $said = (Raw $rvArgs) -replace "\s+", " "
    if ($said.IndexOf($esc) -ge 0 -or $said.IndexOf($bel) -ge 0) {
        Write-Host ("  FAIL  {0}" -f $why) -ForegroundColor Red
        Write-Host "        an escape or a bell from the file reached the output"
        $script:fails++
    } elseif ($said -notmatch $mustSay) {
        # Clean because it said nothing would pass a check that only looked
        # for the byte.  The words around the hole have to be there.
        Write-Host ("  FAIL  {0}" -f $why) -ForegroundColor Red
        Write-Host ("        clean, but it does not say {0}: {1}" -f $mustSay, $said.Trim())
        $script:fails++
    } else {
        Write-Host ("  ok    {0}" -f $why)
    }
}
ErsHeader "Sig$esc[2J$esc]0;owned${bel}ned" "Potassium"
Clean "a refusal quoting the file's own bytes" "CellType Sig\?\[2J\?\]0;owned\?ned" `
      @("--print", "info", $evil)
ErsHeader "Unsigned8BitInteger" "K$esc[2J$esc]0;owned${bel}40"
Clean "an answer naming a band the file named" "K\?\[2J\?\]0;owned\?40" `
      @("--print", "info", $evil)
Clean "and the readout line with it" "evil" `
      @("--print", "status", $evil)
Remove-Item $evil, $evilData -Force -ErrorAction SilentlyContinue

Write-Host ""
if ($fails -gt 0) {
    Write-Host ("$fails of $ran checks wrong") -ForegroundColor Red
    exit 1
}
Write-Host ("ok -- $ran checks: exit statuses, documented options, overlay reports, pipes") -ForegroundColor Green
