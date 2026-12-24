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

# --------------------------------------------------------------- alignment
#
# Having the glyphs is not the same as having them in the right place, and the
# sextant backend is the one place geotty mixes two Unicode blocks in one grid.
# Sixty of its sixty-four patterns are Legacy Computing (Unicode 13, 2020);
# the other four -- empty, full, left column, right column -- are Block
# Elements (Unicode 1.0), because Unicode omitted them from the run precisely
# because characters for them already existed.
#
# So a cell can be drawn from either block depending on what is in it, and if
# a terminal draws one family itself and takes the other from the font, the
# two disagree about where a cell's edges are.  The symptom is not a missing
# glyph -- it is a picture that is mostly right with occasional cells looking
# shifted by half a cell, which is what was reported from WezTerm.
#
# Two things to look at.  Neither needs measuring; both are wrong at a glance.

function Rep($name, $s, $n) { Write-Host ("{0,-12} {1}" -f $name, ($s * $n)) }

# The same, with a bar at the end.  Where the bar lands is the measurement:
# it is drawn after N glyphs, so it sits at whatever column the terminal has
# advanced to, and a row that ends short or long has told you the advance
# width without anybody having to count anything.
function Rep2($name, $s, $n) {
    Write-Host ("{0,-12} {1}|" -f $name, ($s * $n))
}

$SEXTANT_TL = [char]::ConvertFromUtf32(0x1FB00)  # top-left sixth
$QUAD_TL    = [char]::ConvertFromUtf32(0x2598)   # top-left quarter
$LEFT_HALF  = [char]::ConvertFromUtf32(0x258C)   # pattern 21, substituted
$RIGHT_HALF = [char]::ConvertFromUtf32(0x2590)   # pattern 42, substituted

Write-Host "0. advance width: every row below must end in the same column."
Write-Host "   This is the one that matters, and it is not about the glyph"
Write-Host "   being present or well drawn -- it is about how many columns the"
Write-Host "   terminal moves after drawing it.  Block Elements are East Asian"
Write-Host "   Width *Ambiguous*, and a terminal set to draw ambiguous"
Write-Host "   characters wide advances two cells for them while the Legacy"
Write-Host "   Computing sextants get one.  Mixed in a picture, that shifts"
Write-Host "   the rest of every row containing one -- which is exactly what"
Write-Host "   'some cells look shifted' looks like."
Write-Host "   Forty of each, then a bar.  If the bars do not line up, this is"
Write-Host "   the bug, and :gfx quadrant is the way out today."
Rep2 "ascii" "#" 40
Rep2 "sextant" $SEXTANT_TL 40
Rep2 "quadrant" $QUAD_TL 40
Rep2 "half-block" $LEFT_HALF 40
Rep2 "full-block" ([char]::ConvertFromUtf32(0x2588)) 40
Rep2 "upper-half" ([char]::ConvertFromUtf32(0x2580)) 40
Write-Host ""

Write-Host "1. left edges: every mark below must sit flush in its own column."
Write-Host "   Legacy Computing and Block Elements alternate; a jog between"
Write-Host "   the rows means the two families are not drawn to one grid."
Rep "sextant-1" $SEXTANT_TL 24
Rep "quadrant-tl" $QUAD_TL 24
Rep "sextant-1" $SEXTANT_TL 24
Rep "quadrant-tl" $QUAD_TL 24
Write-Host ""

Write-Host "2. the two substituted halves: right-half then left-half should"
Write-Host "   make one solid bar exactly one cell wide, straddling the cell"
Write-Host "   boundary, with a one-cell gap after it.  A bar that is not one"
Write-Host "   cell wide, or not centered on the boundary, is the bug."
Rep "halves" ($RIGHT_HALF + $LEFT_HALF) 12
Rep "halves" ($RIGHT_HALF + $LEFT_HALF) 12
Write-Host ""
Write-Host "If either is wrong, it is the terminal or the font, not geotty:"
Write-Host "  WezTerm draws these itself when custom_block_glyphs = true (the"
Write-Host "  default).  A font supplying its own Legacy Computing glyphs, or"
Write-Host "  that setting turned off, is how the two families come apart."
Write-Host "  :gfx quadrant uses Block Elements only and cannot show this."
Write-Host ""

Start-Sleep -Seconds $Hold
