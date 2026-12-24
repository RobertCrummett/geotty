# Terminals: what actually reaches one, and how it was measured

`:h terminal` says what to do. This says why, and shows the measurements the
advice rests on, so that a future decision can be argued with rather than
inherited.

Everything here was measured on Windows 11 against WezTerm, Windows Terminal
and mintty. Where a number is quoted, `tools/passthru.exe` or
`tools/termcheck.exe` produced it and will produce it again on your machine.


## The one fact that decides everything: ConPTY is not a wire

On Windows the program's output does not reach the terminal. It reaches
ConPTY, which parses the stream, keeps a screen model, and re-emits it.
Sequence classes it does not handle are dropped rather than passed along, and
the classes are not treated alike:

| Class | Introducer | Through ConPTY |
|---|---|---|
| OSC | `ESC ]` | forwarded even when unrecognized |
| DCS | `ESC P` | dropped when unrecognized |
| APC | `ESC _` | dropped |

Every graphics protocol is one of the three, so this table is the whole story:

| Backend | Class | WezTerm | Windows Terminal | mintty |
|---|---|---|---|---|
| iterm (OSC 1337) | OSC | **draws** | blank | blank |
| sixel | DCS | blank | **draws** | blank |
| kitty | APC | blank | blank | blank |
| sextant / quadrant / ansi | text | draws | quadrant/ansi only | draws |

Chosen automatically: WezTerm → `iterm`, Windows Terminal → `sixel`, mintty →
`quadrant`.

Two of those cells are worth reading twice.

**Windows Terminal draws Sixel and WezTerm does not**, though WezTerm is the
one with a Sixel implementation. The system ConPTY understands Sixel and
forward it; WezTerm ships its own older `conpty.dll`, which does not, so the
DCS is dropped on the way out and never reaches the terminal that would have
drawn it. Nothing about WezTerm is at fault, and nothing in this program can
fix it.

**mintty implements Sixel and is told it does not.** The device-attributes
reply says no Sixel, because the reply is ConPTY's rather than mintty's — and
the picture would not draw anyway, because the Sixel is dropped downstream.
Same outcome, two independent reasons. The reason is what decides where a bug
report should go.

**There is no Kitty backend** for this reason and no other. The protocol is
APC; APC is dropped; it drew nothing in any terminal this program supports.
It was written, measured, and removed. Reviving it needs a platform where the
output path is a wire — a Linux or macOS terminal layer — not a change here.


## Do not read a reply as proof the terminal sent it

Several queries are answered by ConPTY itself, from its screen model, without
ever reaching the terminal: device attributes everywhere, the pixel size under
Windows Terminal, and any question about whether a private mode is set.

The round trip tells you which happened. A reply from ConPTY comes back in
well under a millisecond. A reply that traveled to a terminal and back takes
fifteen to forty.

| Query | WezTerm | Windows Terminal | mintty |
|---|---|---|---|
| cell size (`CSI 16 t`) | 25–38 ms | **0.1 ms** | 15 ms |

`tools/passthru.exe` reports both the answer and the time, which is the only
way to tell an answer from an echo.


## The nominal 10x20 cell, and why not to correct it

Windows Terminal reports a cell of 10x20 pixels whatever font is loaded.
Shrink the font and the character grid grows while the reported cell does not
move, so the frame is built for a smaller window than the real one, and the
terminal then scales it up by exactly the ratio it was out by. The picture
fills the window and lands where it should. Only detail is lost.

`:cell WxH` with the true measured numbers makes it worse. Photographed both
ways:

| `:cell` | Frame built | On screen |
|---|---|---|
| reported 10x20 | small | fills the window, soft |
| true 8x17 | larger, sharper | runs off the right and the bottom |

The terminal applies its own scaling either way; supplying a bigger frame
does not stop it. So the reported value is kept, `:cell` says when it is that
nominal one, and `:cell WxH` exists for the opposite fault — a picture that
does *not* fill the window, where the reported cell is wrong in a way the
terminal does not compensate for.


## What a frame costs, and where it goes

A frame is render + encode + write, and the three are unequal. WezTerm at
2640x1419:

| Stage | ms |
|---|---|
| render | 10 |
| encode | 17 |
| write | 38 |
| **total** | **65** |

The write is bytes through a pipe at roughly 100 MB/s. It is *not* the
terminal doing image work: a control payload of the same size that the
terminal recognizes and discards costs the same, and asking the terminal to
scale the image into a cell box is free. So the lever is payload size, and
only payload size.

That is what half detail is. Halving the framebuffer quarters the coloring,
the encoding and the write; the iTerm2 protocol sizes the image in *cells*, so
the picture comes back softer rather than smaller. 65 ms → 17.5 ms.

It is switched on only after a full frame has actually been measured over
about 25 ms, and a single key press does not count as movement — so a tap
draws sharp rather than flashing soft first.

**Compressing the payload was measured and rejected.** To pay for itself at
this frame rate the compressor would have to run at 107 MB/s. Ours does 17.


## quadrant is cheaper than ansi, not dearer

The obvious expectation is that more detail per cell costs more. At the same
cell grid:

| Backend | Bytes/frame | ms/frame |
|---|---|---|
| quadrant (2x2, two colors) | 74 KB | 0.49 |
| ansi (1x2, exact color) | 145 KB | 0.65 |

Quantizing a cell to two colors makes long runs of identical cells, and exact
per-subpixel color makes none. On colormapped data the loss is hard to see,
which is why quadrant is the fallback and not ansi.

`ansi` is still the one to reach for deliberately: it is the only text backend
that keeps color exactly, so it separates a color problem from a protocol
problem.

`sextant` is 2x3 to a cell and is never chosen automatically. No terminal can
be asked whether it has the glyphs. WezTerm draws them; Windows Terminal shows
a replacement character in every cell, which is what a grid of boxes on screen
means. The quadrants are Block Elements from Unicode 1.0 and every terminal
tested draws them.


## Color depth is guessed, because it cannot be asked

No terminal answers a question about its own color depth. So:

1. `COLORTERM` saying `truecolor` or `24bit` → twenty-four bit.
2. A `TERM` naming `256color` → the xterm palette.
3. A `TERM` mentioning no color → the sixteen every terminal has had since
   the 1980s.
4. No `TERM` at all → the ordinary Windows console, which has done truecolor
   for as long as it has understood escapes.

Then the terminal's *name* can raise the guess, because several terminals have
been twenty-four bit for a decade and still hand a program `TERM=xterm` and no
`COLORTERM`. mintty is the one that made this necessary: read from the
environment alone, it drew a viridis ramp as three blocks of gray, teal and
yellow.

The name is taken from `TERM_PROGRAM`, or from the terminal's own answer to
XTVERSION. The second is better, and the difference matters:

- `TERM_PROGRAM` is an environment variable, so it is inherited by every child
  process and says what terminal you *were* in. It does not cross ssh.
- An answer to XTVERSION comes from the terminal that is actually there, and
  does cross ssh.

`:stats` shows both, the terminal's own answer first. The name can only raise
the guess, and never over an explicit `:colors`.


## Terminals nobody here has sat at

Three terminals are supported, which means three have been photographed. That
is a statement about evidence, and it used to be mistaken for a statement
about behavior: what geotty would do in a fourth terminal was a matter of
reading four functions and guessing.

`test_terminal_table` in `tests/test_interaction.c` is that reading written
down and run. Each row is what a terminal says -- the environment a program
started in it inherits, its answer to XTVERSION, its device attributes -- and
the row is replayed through the input parser as bytes. Two decisions are
asserted: which backend draws, and how many colors it is given. The encoded
frame is then checked for the protocol the name implies, DCS for Sixel and
OSC 1337 for iTerm2 images, because a backend's name is a string and the
introducer on the wire is what a terminal draws or does not.

| terminal | bytes | backend | colors |
|---|---|---|---|
| WezTerm on Windows | captured | iterm | true |
| Windows Terminal | captured | sixel | true |
| mintty | captured | quadrant | true |
| the Windows console host | captured | quadrant | true |
| Alacritty on Windows | captured | quadrant | true |
| kitty, in WSL, running `geotty.exe` | captured | quadrant | true |
| WezTerm, started from Windows Terminal | captured | iterm | true |
| Windows Terminal, started from WezTerm | recalled | quadrant | true |
| xterm | recalled | quadrant | 256 |
| xterm `-ti vt340` | recalled | sixel | 256 |
| foot | recalled | sixel | true |
| kitty | recalled | quadrant | true |
| Ghostty | recalled | quadrant | true |
| Alacritty, off Windows and over ssh | recalled | quadrant | true |
| iTerm2 | recalled | sixel | true |
| iTerm2 with Sixel not claimed | recalled | iterm | true |
| Konsole | recalled | sixel | true |
| the VS Code terminal | recalled | quadrant | true |
| tmux | recalled | quadrant | 256 |
| tmux inside WezTerm | recalled | quadrant | 256 |
| tmux built with Sixel | recalled | sixel | 256 |
| GNU screen | recalled | quadrant | 16 |
| Apple Terminal | recalled | quadrant | 256 |
| the Linux console | recalled | quadrant | 16 |
| PuTTY | recalled | quadrant | 16 |
| one that answers nothing | -- | quadrant | 16 |

**"Recalled" is the word to read twice.** Those rows are what each terminal's
documentation and source say it sends, as remembered by whoever wrote the row.
Nobody captured them and nobody has run geotty in any of those terminals. A
row says what geotty does *given* that reply; whether the terminal sends that
reply is a separate fact, and for eighteen rows it is unverified. When one is
captured
-- `tools/passthru.exe` prints the reply -- the row's bytes are corrected, its
`seen` column changes from `DOC` to `HERE`, and the test says whether anything
else has to change. That is the use of having it as a table.

### Raising a row from recalled to captured

It takes a minute and needs nothing but the terminal in question:

    cd somewhere-you-can-write
    C:\path\to\geotty\build\passthru.exe

run *inside that terminal*. It asks the terminal its name, its device
attributes and its size, and writes what came back to `passthru.txt` in the
current directory, because every probe clears the screen and a report printed
as it went would be wiped by the next one. The two lines a row is made of are

    device attributes -- what the terminal says it is
      CSI ? 61;1;6;7;21;22;23;24;28;32;42;52 c
    xtversion -- does the terminal name itself?
      CSI > 0 q   no reply (but it answered the fence)

Put those bytes in the row, change its `seen` from `DOC` to `HERE`, and run
the suite. If the row's expected backend or depth no longer holds, that is a
finding about geotty in that terminal, which is the whole point.

Done this way on 15 November for the Windows console host, launched as
`conhost.exe cmd /c passthru.exe`: the reply above, no answer to XTVERSION,
and no answer to the pixel-size query either -- `CSI 14t` and `CSI 16t` both
silent, `CSI 18t` answering 120 x 30 cells. That is the row already in the
table, byte for byte, which is one row confirmed and no new information.

**Alacritty 0.17.0**, the same day, installed with `winget` and started with
every other terminal's variables taken out of the environment first:

    CSI ? 61;6;7;22;23;24;28;32;42 c
    CSI > 0 q   no reply (but it answered the fence)
    TERM=xterm-256color   COLORTERM=truecolor

Three things the recalled row had not got. On Windows it sets
`TERM=xterm-256color`, not `alacritty` -- there is no terminfo entry here for
it to name -- so the `TERM=alacritty` rule is for the far end of an ssh
connection and is still recalled. Its truecolor comes from a `COLORTERM` it
sets itself. And the attributes, which are ConPTY's and answered in 0.0 ms,
are shorter than the console host's: no 1, no 21, no 52, so the ConPTY it
carries is its own and not the system's. `CSI 14t` answered 800 x 588 and
`CSI 16t` did not answer. A photograph (`tools\shot.ps1 -Terminal alacritty`,
new with this) shows the terrain tile drawn in quadrants in 24-bit color with
the scale bar and the status line in place, which is what the row says.

It also found a fault in the instrument. `passthru.exe` did not finish in
Alacritty: seven minutes into its drawing section it was still running, and
because the report was written once, at the end, there was no file. It is
written twice now, the first time as soon as the terminal has said what it is.
What it was stuck on was not established -- the section sends megabytes of
image data in three protocols, none of which this terminal draws.

**kitty 0.50.0**, which has no Windows build. It was reached the one way this
machine can: unpacked into a home directory under WSL, opened on WSLg, and
`geotty.exe` started from the Linux shell inside it.

    CSI ? 61;6;7;21;22;23;24;28;32;42 c
    CSI > 0 q   kitty(0.50.0)

The name is kitty's and crossed both pipes. The attributes are not kitty's --
its own end in an empty parameter, as the recalled row has them -- they are
the console's that WSL puts in front of a Windows program, a third spelling of
the same reply. The APC query got no answer and kitty's own log shows the
iTerm2 images arriving and being refused as an OSC too long, so no pixel
protocol reaches kitty by this route and quadrants is the right answer. Not
photographed: the window belongs to WSLg's remote-desktop client and
`shot.ps1` has no way to find it. The row with `TERM=xterm-kitty` stays
recalled, because that is kitty with a Linux program in it, which geotty is not.

WSL passes a Windows program none of the Linux environment unless `WSLENV`
lists it. That cuts both ways and is worth knowing before believing a capture:
this one was first taken from a WezTerm shell, whose `WSLENV` carried
`TERM_PROGRAM=WezTerm` straight through kitty and into geotty.


Three things the table cannot say, each a limit rather than an oversight:

- **Whether Sixel is drawn.** "sixel" means geotty would send it because the reply
  claimed it. For the captured rows the claim is ConPTY's and is known to be
  right about the pipe. For the others it is the terminal's word.
- **Anything about a terminal reached without ConPTY.** geotty runs on Windows
  only, so every recalled row describes a terminal at the far end of
  an ssh connection into a Windows machine, with ConPTY still in the path on
  this side. What ConPTY does to another terminal's replies on the way back
  has been measured for three terminals and assumed for the rest.
- **How any of it looks.** That is what the photographs are for.

Writing the table found two defects, and both would have been silent.

**Sixel was looked for among the parameters that were kept, not the ones that
were sent.** The CSI parser keeps eight; a device-attributes reply runs to
thirteen, and everything past the seventh separator overwrites the last slot.
So attribute 4 was seen in the first seven places or the very last and nowhere
between. Every reply captured so far lists it second, which is the only reason
it had never mattered. It is noted as each parameter ends now, and the row
"Sixel listed ninth" is the one that fails without that.

**`TERM=alacritty` was sixteen colors.** Alacritty does not answer XTVERSION,
and `COLORTERM` does not cross ssh, so its `TERM` is the only thing left that
says what it is -- and the rule for a `TERM` that does not mention color is
sixteen. A `TERM` that is a terminal's own entry is read as that terminal now:
`alacritty`, `xterm-kitty`, `xterm-ghostty`, `foot`, `wezterm`, `contour`, and
anything ending `-direct`, which is terminfo's own suffix for 24-bit color.
The VS Code terminal had the same gap one step along: it answers
`xterm.js(5.3.0)` and was known only by `vscode`, which is its `TERM_PROGRAM`
and stays behind.

`tools\mutations\every_terminal*.py` breaks each of those and the three
decisions in `app.c` the table turns on. Eight mutations, eight caught.


## Reproducing all of this

    tools/passthru.exe          what survives the pipe, with round-trip times
    tools/termcheck.exe         an interactive check of the whole layer
    tools/matrix.ps1            every backend in the terminal you are in
    tools/shotmeasure.py        did anything actually draw, from a screenshot

`tools/matrix.ps1` is the one that catches a regression: it draws through
every backend and reports which produced a picture, so a claim in this
document can be re-checked in a minute rather than believed.
