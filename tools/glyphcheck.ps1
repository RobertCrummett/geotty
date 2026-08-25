# glyphcheck.ps1 -- which mosaic glyphs a terminal can actually draw.
#
# The text backends work by choosing a character that partitions a cell into
# the shape the data wants, and there is no way to ask a terminal whether it
# has such a character.  The usual trick -- print one and ask where the cursor
# ended up -- measures width accounting rather than glyph coverage, and on
# Windows ConPTY answers that query itself, so the reply describes ConPTY.
#
# So look instead.  This prints a run of each block and holds the window open
# long enough to photograph:
#
#   tools\shot.ps1 -Terminal wt -Command "powershell -NoProfile -File tools\glyphcheck.ps1" -Out wt.png
#   tools\shot.ps1              -Command "powershell -NoProfile -File tools\glyphcheck.ps1" -Out wez.png
#
# A row of empty or question-marked boxes is a block the terminal cannot draw.
# The answers as of August 2026 are recorded in docs/TESTING.md; rerun this
# when a terminal or a font is updated, since that table is the only reason
# `quadrant` is the automatic text backend and `sextant` is not.
param([int]$Hold = 30)

$OutputEncoding = [System.Text.Encoding]::UTF8
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8

function Row($name, $from, $to) {
    $s = ""
    for ($c = $from; $c -le $to; $c++) { $s += [char]::ConvertFromUtf32($c) }
    Write-Host ("{0,-12} {1}" -f $name, $s)
}

Write-Host ""
Row "half"     0x2580 0x2580     # UPPER HALF BLOCK, what `ansi` draws with
Row "blocks"   0x2588 0x258F     # the eighths, for comparison
Row "quadrant" 0x2596 0x259F     # `quadrant`: Block Elements, Unicode 1.0
Row "sextant"  0x1FB00 0x1FB0F   # `sextant`: Legacy Computing, Unicode 13
Row "octant"   0x1CD00 0x1CD0F   # Unicode 16; no backend uses these yet
Write-Host ""

Start-Sleep -Seconds $Hold
