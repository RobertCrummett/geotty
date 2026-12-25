# check.ps1 -- everything that can be checked without a person looking.
#
# There are a dozen ways to check this project and no single door to them,
# which means a developer coming back to it after a while has to remember them
# all.  The count is deliberately not written down: it was wrong twice.
# This is the door.  It runs, in order:
#
#   1. the build, under MSVC and gcc if gcc is there -- from clean, and
#      with what the compiler said, which is a verdict in its own right
#   2. the test suite, under each build
#   3. the fixtures under data\, which five of the checks below open and
#      none of them generates -- named once, ahead of all five, because in
#      a fresh clone each of them failed differently and one of them
#      reported "0 colormaps, 0 in the manual", which is the right verdict
#      from no evidence pointing at entirely the wrong file
#      examplecheck.py -- every command line the manual and README print
#      readmecheck.py  -- every command, option and backend the README names
#                        is one the program has, spelled the way it spells it
#   4. refcheck.py     -- every `:h TOPIC` the manual points at is a topic
#      msgcheck.py     -- every status message fits an eighty-column window
#      mosaiccheck.py  -- every mosaic glyph fills the subpixels its pattern
#                        asks for, read out of the C and checked against the
#                        Unicode database
#      mutcheck.py     -- every mutation in tools\mutations still matches
#                        the source it names, so a hand run of mutate.py
#                        cannot pass by testing nothing
#      deadcheck.py    -- every exported function in src\ has a caller, which
#                        is the half of dead code no compiler can see
#   5. exitcheck.ps1   -- the exit statuses and every documented option
#   5. pngcheck.py     -- read back by zlib, twice: the frame a terminal is
#                        handed, and the PNG file the user asks for
#   6. gdalcheck.ps1   -- eleven GeoTIFF encodings, one picture
#   7. matrix.ps1      -- with -Visual: every backend in each terminal
#   8. resizecheck.ps1 -- with -Visual: a square raster stays square when
#                        the terminal changes shape
#   8. mousecheck.ps1  -- with -Visual: a click, in each terminal
#   9. keycheck.ps1    -- with -Visual: the modifiers, in each terminal
#
# and three checks with no tool behind them: that every test suite declared
# in tests/test.h is called from test_main.c, since a suite nobody calls does
# not fail, it disappears; that no error message reaches stderr without
# going through the wrapper that breaks it to the window; and that the things
# geotty can write are the four the manual says it writes, read out of the code.
#
# Not run from here, because they need a person to look or a decision made:
# termcheck, passthru, glyphcheck, and interrupt (see docs/TESTING.md).
#
# -Visual adds the ones that need a terminal: every backend photographed in
# WezTerm, in Windows Terminal and in mintty, each capture measured, and a
# click driven into each of the three and read back.  The
# third is not padding -- it is the only one of the three where the automatic
# choice lands on a text backend, and that is where it drew a stretched frame
# for a week of green runs in the other two.  That used to be
# impossible to put here -- a photograph had to be looked at -- and is not any
# more, because matrix.ps1 reduces one to a number and to a verdict.  It is off
# by default because it opens windows on the machine it runs on, which is not
# something to do to somebody who typed `check`.
#
# What it still does not run: termcheck, passthru and glyphcheck, which ask a
# person a question.
#
# -Asan builds and runs the suite under the address sanitizer.  It used to say
# here that this could not be done because the runtime has to be on PATH,
# "which is a property of the machine rather than of the project".  That was
# wrong: the runtime ships beside the compiler, and the project already finds
# the compiler for itself.  It is opt-in because it is slow, not because it is
# unavailable.
#
# Its output goes to the console through Write-Host, which is the information
# stream and not the pipeline -- so `check.ps1 > log.txt` captures an empty
# file.  To keep a copy, redirect stream six:
#
#   tools\check.ps1 6>&1 | Tee-Object check.log
#
# Worth knowing before a failure rather than after: the suite is clean when run
# by hand often enough that a run which fails inside here is the one you want a
# transcript of.
#
#   tools\check.ps1            everything headless
#   tools\check.ps1 -Fast      skip gcc and the GDAL suite
#   tools\check.ps1 -Visual    and photograph every terminal
#   tools\check.ps1 -Asan      and run the suite under the sanitizer
param([switch]$Fast, [switch]$Visual, [switch]$Asan)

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

# What the compiler said, which until now nothing read.
#
# Both build steps below took the exit status as the whole verdict, so gcc
# printed fifty-two warnings and check.ps1 said "ok" fifty-two times.  Among
# them: a static function with no callers, a null test on an array member
# that could never fail, and an `else` with no braces whose comment said it
# covered the line indented under it when it did not -- that last one put a
# sentence addressed to a program into every :h panel a person opens.
#
# -Clean is not optional here and is the whole reason this is worth having.
# An incremental build recompiles nothing and prints no warnings, so a check
# that took the second run's output would report a clean build from no
# evidence -- the failure this file's own header already names about data\.
function Warnings($lines) {
    @($lines | Where-Object { $_ -match "warning( C\d|:)" })
}

Step "build (msvc)" {
    $out = & powershell -NoProfile -File build.ps1 -Clean 2>&1
    $ok = $LASTEXITCODE -eq 0
    $w = Warnings $out
    Write-Host (LastLine $out)
    Write-Host "$($w.Count) warnings"
    foreach ($l in $w) { Write-Host "   $l" -ForegroundColor Yellow }
    $ok -and $w.Count -eq 0
}

# Beside the compiler, not on PATH: a sanitized binary that cannot find it
# dies with 0xC0000135 and no message, which reads as the suite crashing.
function Find-AsanRuntime {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} `
                         "Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { return $null }
    $vs = & $vswhere -latest -property installationPath
    if (-not $vs) { return $null }
    $dll = Get-ChildItem -Path (Join-Path $vs "VC\Tools\MSVC") -Recurse `
                         -Filter "clang_rt.asan_dynamic-x86_64.dll" `
                         -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($dll) { return $dll.DirectoryName }
    return $null
}

# The failing checks, not just the count.
#
# A step that reports "275125 checks, 110 failures" and nothing else leaves
# whoever ran it to reproduce the failure before they can even see it -- and
# the suite is clean when run by hand often enough that reproducing it is the
# hard part.  The lines are in $out already; printing them costs nothing and
# they are the whole of what a reader needs.
#
# Grouped, because 110 failures is usually one test asserting eleven things in
# a loop of ten, and a wall of a hundred identical lines hides that.
function ShowFails($out) {
    $names = @{}
    foreach ($l in $out) {
        if ($l -match '^\s*FAIL ([^:]+):') {
            $n = $Matches[1]
            if ($names.ContainsKey($n)) { $names[$n]++ } else { $names[$n] = 1 }
        }
    }
    foreach ($n in ($names.Keys | Sort-Object { -$names[$_] })) {
        Write-Host ("   {0,4} in {1}" -f $names[$n], $n) -ForegroundColor Red
    }
    foreach ($l in $out) {
        if ($l -match '^\s*FAIL ' -or $l -match '^\s{2}[a-z].*: ') {
            Write-Host "   $l" -ForegroundColor DarkYellow
            break
        }
    }
}

Step "tests (msvc)" {
    $out = & .\build\tests.exe 2>&1
    Write-Host (LastLine $out)
    if (-not ((LastLine $out) -match "checks, 0 failures")) { ShowFails $out }
    (LastLine $out) -match "checks, 0 failures"
}

# A whole suite that is never called.
#
# tests.exe reports what it ran, and there is nothing in "0 failures" to say
# that a file was left out -- add tests/test_foo.c, declare gty_tests_foo, and
# forget the one line in test_main.c, and it never runs.  The count would fall
# and no one reads a six-digit number closely enough to see it.
#
# Two greps and a set comparison, which is exact: no pattern to go stale, and
# the answer is a name rather than a judgment.
Step "every test suite is actually called" {
    $decl = (Select-String -Path tests\test.h -Pattern 'gty_tests_\w+' -AllMatches).
            Matches.Value | Sort-Object -Unique
    $call = (Select-String -Path tests\test_main.c -Pattern 'gty_tests_\w+' -AllMatches).
            Matches.Value | Sort-Object -Unique
    $missing = $decl | Where-Object { $call -notcontains $_ }
    foreach ($m in $missing) {
        Write-Host "   $m is declared in test.h and never called" -ForegroundColor Red
    }
    Write-Host ("{0} suites declared, {1} called" -f $decl.Count, $call.Count)
    ($decl.Count -gt 0) -and ($missing.Count -eq 0)
}

# An error message that goes out unwrapped.
#
# Every one of these is printed by errf, which breaks it to the width of the
# window it will be read in.  A plain fprintf to stderr skips that, and the
# terminal breaks the line wherever its edge happens to fall -- mid-word, and
# usually mid-remedy, since the remedy is at the end.  Six of them read that
# way before errf existed, the longest a hundred and fifty-three columns.
#
# Nothing about the wrapper makes it hard to forget: the two spellings look
# the same at a glance, and the message still appears, just badly.  So the
# check is that the old spelling is gone rather than that the new one is
# used.
Step "every error message goes through the wrapper" {
    $raw = Select-String -Path src\main.c -Pattern 'fprintf\(stderr,\s*$|fprintf\(stderr, *"geotty: '
    foreach ($m in $raw) {
        Write-Host ("   main.c:{0}: fprintf to stderr, not errf" -f $m.LineNumber) -ForegroundColor Red
    }
    Write-Host ("{0} unwrapped error messages" -f $raw.Count)
    $raw.Count -eq 0
}

if (-not $Fast -and (Get-Command gcc -ErrorAction SilentlyContinue)) {
    Step "build (gcc)" {
        $out = & powershell -NoProfile -File build.ps1 -Gcc -Clean 2>&1
        $ok = $LASTEXITCODE -eq 0
        $w = Warnings $out
        Write-Host (LastLine $out)
        Write-Host "$($w.Count) warnings"
        foreach ($l in $w) { Write-Host "   $l" -ForegroundColor Yellow }
        $ok -and $w.Count -eq 0
    }
    Step "tests (gcc)" {
        $out = & .\build-gcc\tests.exe 2>&1
        Write-Host (LastLine $out)
        if (-not ((LastLine $out) -match "checks, 0 failures")) { ShowFails $out }
        (LastLine $out) -match "checks, 0 failures"
    }
}

# The fixtures the rest of this depends on.
#
# Five checks open something under data\, which is generated and never
# committed, so in a fresh clone none of it is there.  Each of the five said
# so in its own way or not at all: examplecheck named mkdata.ps1, exitcheck
# threw, the two PNG checks printed a bare FAILED, and the colormap check
# reported "0 colormaps, 0 in the manual" -- the right verdict from no
# evidence, pointing at the manual, which is not where the problem is.
#
# One line, before any of them, saying the one thing to do.  A Step rather
# than a throw, because the sixteen checks that need no data are worth
# running anyway, and because a run that stops at its second step tells you
# less than one that reaches the end and names what it could not do.
Step "the test data the checks open" {
    $want = @("data\survey.gty", "data\small.gty", "data\relief.gty",
              "data\xy.gty", "data\survey.csv", "data\flight.shp")
    $missing = @($want | Where-Object { -not (Test-Path $_) })
    if ($missing.Count -gt 0) {
        Write-Host ("   " + $missing.Count + " of " + $want.Count +
                    " missing, the first " + $missing[0] +
                    " -- run tools\mkdata.ps1") -ForegroundColor Red
    }
    Write-Host ("{0} of {1} fixtures present" -f
                ($want.Count - $missing.Count), $want.Count)
    $missing.Count -eq 0
}

Step "the manual's examples" {
    $out = & python tools\examplecheck.py 2>&1
    Write-Host (LastLine $out)
    $LASTEXITCODE -eq 0
}

# The README is the first thing anybody reads and was the least checked thing
# in the tree: examplecheck ran the command lines it prints and nothing looked
# at anything else.  It had drifted nineteen ways -- `kitty` still offered as
# a backend long after that backend was measured drawing nowhere and deleted,
# six abbreviations longer than the program had since made them, ten commands
# and one option named nowhere at all.  Every one of those is a reader typing
# something the program will not take.
Step "the README names what the program has" {
    $out = & python tools\readmecheck.py 2>&1
    foreach ($l in $out) { if ($l -notmatch "^(ok|FAILED)") { Write-Host "  $l" -ForegroundColor Red } }
    Write-Host (LastLine $out)
    $LASTEXITCODE -eq 0
}

# A command the manual does not know about, or one it knows about that is not
# there.
#
# There are two lists and they have to agree: the table in help.c, which is
# what the manual prints and what resolves abbreviations, and the branches in
# app.c that actually do the work.  Neither one fails if the other is missing
# an entry.  A command dispatched but undocumented cannot be found, cannot be
# abbreviated, and -- because resolution happens against the table before any
# branch is reached -- cannot even be typed in full: `:colors` was in that
# state, unreachable code answering a spelling this manual uses on nearly
# every page.  A command documented but not dispatched is worse, because the
# manual promises it.
#
# The same shape as the suite check above: two greps and a set comparison, no
# pattern to go stale, and an answer that is a name rather than a judgment.
Step "the manual and the command table agree" {
    # Sliced to the CMDS table rather than grepped over the file: help.c also
    # holds the topic list and the key table, and every one of them is a
    # brace and a quoted name at the start of a line.  Grepping the lot
    # reported seventy-two commands, twenty-eight of which were topics and
    # keystrokes -- a checker whose inputs are wrong is worse than none,
    # because it fails loudly at something that is not a fault.
    $src = Get-Content -Raw src\app\help.c
    $i = $src.IndexOf('static const gty_cmd_doc CMDS[] = {')
    $j = if ($i -ge 0) { $src.IndexOf("`n};", $i) } else { -1 }
    if ($i -lt 0 -or $j -lt 0) {
        Write-Host "   cannot find the CMDS table in help.c" -ForegroundColor Red
        return $false
    }
    $region = $src.Substring($i, $j - $i)
    $table = @([regex]::Matches($region, '(?m)^\{"([a-z0-9]+)"') |
              ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)

    $app = Get-Content -Raw src\app\app.c
    $disp = @([regex]::Matches($app, 'strcmp\(verb, "([a-z0-9]+)"\)') |
             ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)

    $missing = @($table | Where-Object { $disp -notcontains $_ })
    $extra   = @($disp  | Where-Object { $table -notcontains $_ })
    foreach ($c in $extra) {
        Write-Host "   :$c is dispatched in app.c and not in the manual" -ForegroundColor Red }
    foreach ($c in $missing) {
        Write-Host "   :$c is in the manual and not dispatched in app.c" -ForegroundColor Red }

    Write-Host ("{0} documented, {1} dispatched" -f $table.Count, $disp.Count)
    ($table.Count -gt 10) -and ($missing.Count -eq 0) -and ($extra.Count -eq 0)
}

# The same defect as the one above, one level down: not which commands exist
# but which *values* one of them takes.
#
# `--print` had four copies of its list.  draw.c dispatches ten names; main.c's
# refusal named ten in a different order; the manual's --print line named
# eight; the README's named seven; and app.h's comment named four.  So
# `--print buffers` and `--print layers` worked and no document said so, which
# is the same as their not existing for anybody who did not read draw.c.
#
# Found by mistyping `--print info,status` and reading the refusal, which is
# the only one of the four that was right -- and it is right by having been
# edited at the same time as the code, not by anything holding it there.
#
# So hold it there.  draw.c is the list; the other three are checked against
# it.  Same shape as the command-table check above: greps and a set
# comparison, no pattern to go stale, an answer that is a name.
Step "every --print value is in all three lists" {
    $draw = Get-Content -Raw src\app\draw.c
    $have = @([regex]::Matches($draw, 'strcmp\(what, "([a-z]+)"\)') |
              ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    if ($have.Count -lt 8) {
        Write-Host "   read $($have.Count) values out of draw.c -- a broken grep" -ForegroundColor Red
        return $false
    }

    # Each of the three, sliced to the run of words that follows --print, so
    # a word elsewhere in the file cannot stand in for one that is missing.
    $texts = @{
        "main.c's refusal" = ([regex]::Match((Get-Content -Raw src\main.c),
            '--print %s: try([^"]|"\s*\n\s*")*')).Value
        "the manual"       = ([regex]::Match((Get-Content -Raw src\app\help.c),
            '--print WHAT(.|\n)*?repeatable')).Value
        "the guide"        = ([regex]::Match((Get-Content -Raw docs\GUIDE.md),
            '--print WHAT(.|\n)*?repeatable')).Value
    }

    $bad = 0
    foreach ($where in $texts.Keys) {
        if (-not $texts[$where]) {
            Write-Host "   cannot find the --print list in $where" -ForegroundColor Red
            $bad++
            continue
        }
        foreach ($v in $have) {
            if ($texts[$where] -notmatch "\b$v\b") {
                Write-Host "   --print $v works and $where does not name it" -ForegroundColor Red
                $bad++
            }
        }
    }
    if ($bad -eq 0) { Write-Host "$($have.Count) values, named in all three lists" }
    else { Write-Host "$($have.Count) values, $bad namings missing" }
    $bad -eq 0
}

# The first rule of this project is a list: the only things geotty may write.
# It is stated in AGENTS.md, in `:h limits` and in the README, and for two
# months the three disagreed -- the clipboard was added, deliberately, as
# the fourth, and the manual went on saying "Three things are written" and
# the command-line topic "a picture and a log, and nothing else".  A rule
# this project calls absolute was being counted three different ways by its
# own documents, and nothing read any of them.
#
# So read the code.  A file can only come into being through gty_file_create
# and the clipboard only through gty_clipboard_set, both behind platform/, so
# the callers of those two are the whole list.  Each is named here with what
# it writes; a fifth caller fails this until somebody has decided, in this
# table and in the manual, that it is a picture of a session and not data.
#
# native.c is the one that needs saying: the .gty writer lives in the library
# because mkraster and the tests need it, and the viewer never calls it.
# That is checked rather than asserted -- nothing under app/ or in main.c
# may name the writer.
Step "what geotty writes is what the manual says it writes" {
    $allowed = @{
        "src\app\draw.c"    = "a PNG of what is on screen"
        "src\app\session.c" = "a session file"
        "src\util\log.c"    = "a diagnostic log"
        "src\data\native.c"    = "the fixture writer, which the viewer never calls"
    }
    $bad = 0
    $creators = @(Get-ChildItem -Recurse src -Include *.c |
        Where-Object { $_.FullName -notlike '*\platform\*' } |
        Select-String -Pattern 'gty_file_create\(' |
        ForEach-Object { (Resolve-Path -Relative $_.Path).TrimStart('.\') } |
        Sort-Object -Unique)
    if ($creators.Count -lt 3) {
        Write-Host "   found $($creators.Count) callers of gty_file_create -- a broken grep" -ForegroundColor Red
        return $false
    }
    foreach ($c in $creators) {
        if (-not $allowed.ContainsKey($c)) {
            Write-Host "   $c creates a file and is not on the list of what geotty writes" -ForegroundColor Red
            $bad++
        }
    }
    $clip = @(Get-ChildItem -Recurse src -Include *.c |
        Where-Object { $_.FullName -notlike '*\platform\*' } |
        Select-String -Pattern 'gty_clipboard_set\(' |
        ForEach-Object { (Resolve-Path -Relative $_.Path).TrimStart('.\') } |
        Sort-Object -Unique)
    if ($clip.Count -ne 1 -or $clip[0] -ne "src\app\app.c") {
        Write-Host "   the clipboard is written from: $($clip -join ', ') -- expected app.c alone" -ForegroundColor Red
        $bad++
    }
    $viewer = @(Get-ChildItem -Recurse src\app -Include *.c) + @(Get-Item src\main.c)
    $w = @($viewer | Select-String -Pattern 'gty_native_writer|gty_native_write_row|gty_native_create')
    foreach ($m in $w) {
        Write-Host ("   {0}:{1} names the .gty writer -- the viewer does not write rasters" -f $m.Filename, $m.LineNumber) -ForegroundColor Red
        $bad++
    }
    # Three files and the clipboard make four, and the documents say four.
    $said = @{
        "the manual (:h limits)" = ((Get-Content -Raw src\app\help.c) -match 'Four things are written')
        "AGENTS.md"              = ((Get-Content -Raw AGENTS.md) -match 'All four are pictures of a session')
    }
    foreach ($k in $said.Keys) {
        if (-not $said[$k]) {
            Write-Host "   $k does not say four things are written" -ForegroundColor Red
            $bad++
        }
    }
    foreach ($stale in @('Three things are written', 'writes a picture and a log, and')) {
        foreach ($f in @("src\app\help.c", "README.md", "docs\GUIDE.md")) {
            if ((Get-Content -Raw $f) -match [regex]::Escape($stale)) {
                Write-Host "   $f still says: $stale" -ForegroundColor Red
                $bad++
            }
        }
    }
    if ($bad -eq 0) { Write-Host "three files and the clipboard, and both documents say four" }
    $bad -eq 0
}

Step "every status message fits the window" {
    $out = & python tools\msgcheck.py 2>&1
    foreach ($l in $out) { if ($l -match "is \d+ columns$|^      ") { Write-Host "   $l" -ForegroundColor Red } }
    Write-Host (LastLine $out)
    (LastLine $out) -match "^ok"
}

# The manual is read in the same window the status line is, and nothing
# measured it.
#
# msgcheck covers the status messages.  The topics had no check at all, and
# they are the part that grows: a table of symptoms and remedies indents
# thirty columns before its second sentence starts, so a paragraph that reads
# comfortably in a source file can arrive at the panel four columns too wide.
# Nothing was over when this was written -- the widest topic was 78 exactly
# and three of them were at 78 -- which is the argument for measuring it
# rather than the argument against.
#
# What it costs when it is wrong: `:h` wraps, and a wrapped line in a table
# of aligned columns stops looking like a table.
Step "every help topic fits the window" {
    $limit = 78
    $topics = @("agent")            # hidden, so not in the index
    # The whole name, not the abbreviation.  The index prints `u[ndo]`, and
    # capturing only what precedes the bracket named the topic "u" in every
    # message this step writes -- true, since geotty answers to it, and no help
    # at all to somebody looking for where it is written.
    foreach ($l in (& .\build\geotty.exe --help)) {
        if ($l -match '^\s{4}([a-z]+)\[([a-z]*)\]') {
            $topics += ($Matches[1] + $Matches[2])
        }
    }
    $worst = 0
    $where = ""
    # And the other end of the same measure.  A paragraph is hard-wrapped in
    # the source, so an edit that shortens one line leaves it ragged: the
    # undo topic carried "Session machinery --" alone on twenty-two columns,
    # mid-sentence, with the paragraph continuing underneath.  The panel
    # reflows prose and hid it; `geotty --help TOPIC` prints the lines as written
    # and did not.  Two outputs of one text and only one of them looked
    # wrong, which is why this measures the shell's.
    #
    # A prose line is indented exactly two by the renderer; deeper is an
    # example or a table, laid out by hand.  A short line is ragged only if
    # the paragraph goes on -- one at the end is where the sentence stopped.
    # And a third thing the same walk can see for nothing.  A topic body is a
    # *value*, not a format: gty_help_render prints it with "%.*s".  So a
    # doubled percent written out of printf habit reaches the reader as two
    # characters.  Three had, and one of them was a table transcribing what
    # :ls prints -- the program showing `%` against the current buffer and
    # the manual showing `%%` against it, which reads as a different mark.
    $ragged = @()
    $percent = @()
    foreach ($topic in $topics) {
        $ls = @(& .\build\geotty.exe --help $topic)
        for ($i = 0; $i -lt $ls.Count; $i++) {
            $l = $ls[$i]
            if ($l -match '%%') { $percent += ($topic + ": " + $l.Trim()) }
            if ($l.Length -gt $worst) { $worst = $l.Length; $where = $topic }
            if ($i + 1 -ge $ls.Count) { continue }
            if ($l -notmatch '^  \S' -or $ls[$i + 1] -notmatch '^  \S') {
                continue
            }
            if ($l.TrimEnd().Length -lt 58) {
                $ragged += ($topic + ": " + $l.TrimEnd().Length +
                            " columns -- " + $l.Trim())
            }
        }
    }
    foreach ($r in $ragged) { Write-Host "   $r" -ForegroundColor Red }
    foreach ($r in $percent) {
        Write-Host "   $r -- %% reaches the reader as two characters" `
                   -ForegroundColor Red
    }

    # The coloring itself is NOT checked here, and the reason is worth
    # writing down so the next person does not spend the afternoon I did.
    # gty_help_write_line copies each line out in pieces and a run-joining rule
    # decides where the pieces end, so an off-by-one drops a character -- the
    # invariant being that the colored render, escapes stripped, is the plain
    # render.  PowerShell removes ANSI from a native program's captured
    # output, so a check written here compares two escape-free strings and
    # passes without measuring anything: a verdict from nothing, which is
    # worth less than no check at all.  tools\inkcheck.py holds the
    # comparison and is run from a shell that does not strip:
    #
    #   CLICOLOR_FORCE=1 geotty --help $t > col.txt ; geotty --help $t > plain.txt
    #   python tools/inkcheck.py same col.txt plain.txt
    if ($worst -gt $limit) {
        # $where, not $topic: the loop variable is left holding whichever
        # topic happened to be last, which named the wrong one when this
        # first fired.
        Write-Host ("   $where" + ": a line of $worst columns") `
                   -ForegroundColor Red
    }
    Write-Host ("$($topics.Count) topics, the widest line $worst columns " +
                "in $where (limit $limit), $($ragged.Count) ragged, " +
                "$($percent.Count) doubled percent")
    $worst -le $limit -and $topics.Count -gt 20 -and $ragged.Count -eq 0 `
        -and $percent.Count -eq 0
}

# A format the program reads and the manual has never heard of.
#
# The formats arrive one at a time and the prose does not follow on its own.
# The usage line said "(.gty or .tif)" long after ERS and Geosoft readers had
# been added -- the first line a new user sees, and the last one anybody
# thinks to update.  It says nothing about extensions now, because every
# format here is told apart by what is inside the file, but the topic still
# has to list them.
#
# The dispatch in raster.c is the authority: whatever it calls, the topic
# must name.
Step "every format the code reads is in the manual" {
    $src = Get-Content -Raw src\data\raster.c
    $names = @([regex]::Matches($src, 'gty_([a-z0-9]+)_open\(path') |
              ForEach-Object { $_.Groups[1].Value -replace '^native$', '.gty' } |
              Sort-Object -Unique)
    $topic = ((& build\geotty.exe --help formats) -join " ")
    $missing = @($names | Where-Object { $topic -notmatch [regex]::Escape($_) })
    foreach ($n in $missing) {
        Write-Host "   $n is read by the code and not named in :h formats" -ForegroundColor Red
    }
    Write-Host ("{0} readers, {1} named in the manual" -f $names.Count,
                ($names.Count - $missing.Count))
    ($names.Count -gt 1) -and ($missing.Count -eq 0)
}

# A colormap the program has and the manual has not.
#
# The same drift as the formats above, and likelier: colormaps arrive in
# batches.  The program is its own authority here -- refusing an unknown name
# lists the real ones, straight out of the table the code selects from -- so
# the list cannot go stale against the code, only against the prose.
#
# Read from the command line rather than the status line, because there the
# list is wrapped rather than cut to fit the window.
Step "every colormap is in the manual" {
    $msg = (& build\geotty.exe --cmap nosuch data\survey.gty 2>&1) -join " "
    $tail = if ($msg -match "-- try (.+)$") { $Matches[1] } else { "" }
    $names = @($tail -split ",| or " | ForEach-Object { $_.Trim() } |
               Where-Object { $_ -match "^[a-z0-9][a-z0-9-]*$" } | Sort-Object -Unique)
    $topic = ((& build\geotty.exe --help display) -join " ")
    $missing = @($names | Where-Object { $topic -notmatch [regex]::Escape($_) })
    foreach ($n in $missing) {
        Write-Host "   :cmap $n exists and is not in :h display" -ForegroundColor Red
    }
    Write-Host ("{0} colormaps, {1} in the manual" -f $names.Count,
                ($names.Count - $missing.Count))
    ($names.Count -gt 3) -and ($missing.Count -eq 0)
}

Step "every cross-reference in the manual resolves" {
    $out = & python tools\refcheck.py 2>&1
    Write-Host (LastLine $out)
    foreach ($l in $out) { if ($l -match "goes nowhere|written as") { Write-Host "   $l" -ForegroundColor Red } }
    (LastLine $out) -match "^ok"
}

# The table of words a reader arrives with that this manual does not use.
#
# It is allowed to grow, and this is what makes growing it safe.  The row
# that goes wrong quietly is the one whose word the manual *starts* using:
# a new command or topic takes the word, the search finds the real content
# first, and the row is never consulted again -- so it sits there being a
# redirection away from the right answer until the content moves.
Step "every word a reader arrives with still needs its row" {
    $out = & python tools\synonymcheck.py 2>&1
    foreach ($l in $out) {
        if ($l -match "^   ") { Write-Host $l -ForegroundColor Red }
    }
    Write-Host (LastLine $out)
    (LastLine $out) -match ", 0 wrong$"
}

# Every mosaic glyph fills the subpixels its pattern asks for.
#
# The text backends turn a bit pattern into a character and there is no way to
# look at the result without a terminal and a person -- but Unicode's own names
# for these characters say which subpixels they fill, so the mapping can be
# checked against the standard.  mosaiccheck.py reads the tables out of
# gfx_text.c and compares them with the database Python ships.
#
# Both halves of that matter.  A copy of the table kept in the checker is a
# second statement of the same rule, and a second statement agrees with the
# first however wrong the first is -- which is what happened once already,
# inside test_interaction.c, where a helper re-derived the mapping the way the
# encoder did and the two agreed while the display was wrong.
Step "every mosaic glyph fills the right subpixels" {
    $out = & python tools\mosaiccheck.py 2>&1
    Write-Host (LastLine $out)
    foreach ($l in $out) { if ($l -match "which fills|not a character") { Write-Host "   $l" -ForegroundColor Red } }
    (LastLine $out) -match "^ok"
}

# Every mutation still matches the code it means to break.
#
# mutate.py is run by hand, so nothing used to notice when the code under a
# mutation was renamed: the file still ran, applied nothing, and said
# "0 mutations nothing noticed" -- a verdict from nothing.  It happened to
# split.py and outline.py, and the first run of this check found nine more
# files the same way.  This does not run the mutations -- that is still by
# hand, one file at a time -- it holds the precondition that makes a past
# run's verdict still mean something.
# Every exported function has a caller.
#
# gcc covers the static half -- `defined but not used`, and the build is held
# at zero warnings -- and no compiler covers the other half at all: a
# non-static function is kept by the linker because it is exported, and
# nothing objects however long it goes uncalled.
#
# gty_proj_set_oblique went that way.  Twenty-six lines and a paragraph in
# proj.h explaining when to reach for it, with no caller anywhere: the
# oblique Mercators are built from a PROJ string and from WKT, which set the
# fields directly.  It was found by reading, which does not scale.
Step "every exported function has a caller" {
    $out = & python tools\deadcheck.py 2>&1
    foreach ($l in $out) { if ($l -match "^   ") { Write-Host $l -ForegroundColor Red } }
    Write-Host (LastLine $out)
    $LASTEXITCODE -eq 0
}

Step "every mutation matches its source" {
    $out = & python tools\mutcheck.py 2>&1
    Write-Host (LastLine $out)
    foreach ($l in $out) { if ($l -match "matches nothing|matches \d+ places|names no|does not exist") { Write-Host "   $l" -ForegroundColor Red } }
    (LastLine $out) -match "^ok"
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
    $png = Join-Path $env:TEMP "geotty-frame.png"
    & .\build\gtybench.exe --frames 1 --size 400x300 --png $png data\survey.gty > $null 2>&1
    if ($LASTEXITCODE -ne 0) { return $false }
    $out = & python tools\pngcheck.py $png 2>&1
    Write-Host (LastLine $out)
    $rc = $LASTEXITCODE
    Remove-Item $png -ErrorAction SilentlyContinue
    $rc -eq 0
}

Step "a PNG read back by zlib" {
    $png = Join-Path $env:TEMP "geotty-check.png"
    & .\build\geotty.exe --render $png --size 400x300 data\survey.gty > $null 2>&1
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

if ($Asan) {
    Step "tests (address sanitizer)" {
        $rt = Find-AsanRuntime
        if (-not $rt) {
            Write-Host "   no asan runtime found beside the compiler" `
                       -ForegroundColor Red
            return $false
        }
        $out = & powershell -NoProfile -File build.ps1 -Asan 2>&1
        if ($LASTEXITCODE -ne 0) { Write-Host (LastLine $out); return $false }
        $saved = $env:PATH
        $env:PATH = "$rt;$env:PATH"
        try {
            $out = & .\build-asan\tests.exe 2>&1
        } finally {
            $env:PATH = $saved
        }
        # The sanitizer aborts, so the last line is "==1234==ABORTING",
        # which says nothing at all.  What is worth seeing is the kind of
        # fault and the line it happened on, and both are further up.
        $out | Where-Object { $_ -match "^(==\d+==ERROR|SUMMARY: |    #[01] )" } |
            Select-Object -First 5 |
            ForEach-Object { Write-Host "   $_" }
        Write-Host (LastLine $out)
        (LastLine $out) -match "checks, 0 failures"
    }
}

# Last, because they take a minute each and open windows while they do it.
if ($Visual) {
    # mintty last, and included at all because it is the one terminal here
    # that is neither of the other two: the automatic choice lands on a text
    # backend there and nowhere else, which is how the stretched-frame bug in
    # 4c62a71 was found after a week of green runs in the other two.
    foreach ($term in @("wezterm", "wt", "mintty")) {
        Step "every backend in $term" {
            # One window size here rather than three: this is a door people
            # walk through often, and the sizes are what matrix.ps1 is for.
            $out = & powershell -NoProfile -File tools\matrix.ps1 `
                       -Terminal $term -Cols 100 -Rows 16 2>&1
            $out | Where-Object { $_ -match "NOTHING DREW|SAID NOTHING" } |
                ForEach-Object { Write-Host "   $_" }
            Write-Host (LastLine $out)
            $LASTEXITCODE -eq 0
        }
    }

    # And the same backends at sixteen colors with a gray map, which is what
    # geotty itself advises at that depth and what a terminal that has never had
    # more than sixteen gives you.  Untested until recently for a reason
    # worth remembering: the measurement looked for hue, so it could not see
    # a gray picture and called a working backend blank.
    Step "every backend at sixteen colors" {
        $out = & powershell -NoProfile -File tools\matrix.ps1 `
                   -Colors 16 -Cmap gray -Cols 100 -Rows 16 2>&1
        $out | Where-Object { $_ -match "NOTHING DREW|SAID NOTHING" } |
            ForEach-Object { Write-Host "   $_" }
        Write-Host (LastLine $out)
        $LASTEXITCODE -eq 0
    }

    # The terminal changing shape, which every user does and nothing checked.
    # A square raster must come out square at four very different window
    # shapes, and the picture must change size with the window -- a viewer
    # that stopped redrawing would draw a perfectly square picture of the
    # wrong size for ever and pass a check that only looked at the aspect.
    Step "the picture survives a resize" {
        $out = & powershell -NoProfile -File tools\resizecheck.ps1 2>&1
        $out | Where-Object { $_ -match "NOT SQUARE|never changed|no capture" } |
            ForEach-Object { Write-Host "   $_" }
        Write-Host (LastLine $out)
        $LASTEXITCODE -eq 0
    }

    # Cheaper than the matrix -- no image is drawn and nothing is
    # photographed -- and it covers the half of the terminal layer the matrix
    # cannot see: the half where the terminal is talking to us.
    Step "a click in every terminal" {
        $ok = $true
        foreach ($term in @("wezterm", "wt", "mintty")) {
            $out = & powershell -NoProfile -File tools\mousecheck.ps1 `
                       -Terminal $term 2>&1
            $out | Where-Object { $_ -match "^measured|FAIL|further apart" } |
                ForEach-Object { Write-Host "   $_" }
            Write-Host ("   {0,-8} {1}" -f $term, (LastLine $out))
            if ($LASTEXITCODE -ne 0) { $ok = $false }
        }
        $ok
    }

    # And the keyboard.  A modifier a terminal keeps for itself is not a bug
    # in this program, so this fails only when something the program cannot
    # work without -- a letter, an arrow, control-and-a-letter -- never
    # arrives.  The rest is reported, because "my shortcut does nothing" is
    # not a thing anybody should have to investigate twice.
    Step "the modifiers in every terminal" {
        $ok = $true
        foreach ($term in @("wezterm", "wt", "mintty")) {
            $out = & powershell -NoProfile -File tools\keycheck.ps1 `
                       -Terminal $term 2>&1
            $out | Where-Object { $_ -match "MISSING" } |
                ForEach-Object { Write-Host "   $_" }
            Write-Host ("   {0,-8} {1}" -f $term, (LastLine $out))
            if ($LASTEXITCODE -ne 0) { $ok = $false }
        }
        $ok
    }
}

Write-Host ""
if ($failed.Count -gt 0) {
    Write-Host ("$($failed.Count) of $ran failed: " + ($failed -join ", ")) -ForegroundColor Red
    exit 1
}
Write-Host "ok -- all $ran checks passed" -ForegroundColor Green
