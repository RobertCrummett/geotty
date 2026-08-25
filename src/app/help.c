/* help.c -- the vocabulary and the manual.
 *
 * Everything a user can type is described here exactly once.  See help.h for
 * why the tables rather than the parser are the source of truth.
 */

#include "app/help.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "terminal/term.h"

/* ------------------------------------------------------------- commands */

/* `least` is how few characters may stand for the command.  It is chosen, not
   derived: deriving it would mean every new command silently changed what an
   old abbreviation meant.  tests/test_interaction.c asserts that each one
   still resolves, so adding a colliding command fails the build rather than
   surprising somebody a month later. */
static const sc_cmd_doc CMDS[] = {
{"help",  1, "[TOPIC]",     "open the manual, at a topic if you name one",
                            ":h motion"},
{"quit",  1, "",            "leave; the terminal is put back as it was",
                            ":q"},
{"write", 1, "FILE.png",    "save what is on screen as a PNG",
                            ":w figure.png"},
{"info",  1, "",            "everything the file says about itself",
                            ":i"},
{"next",  1, "",            "show the next open dataset",             ":n"},
{"prev",  1, "",            "show the previous open dataset",         ":p"},
{"ds",    1, "N",           "show dataset N, counting from one",      ":ds 2"},
{"open",  1, "FILE",        "open another dataset and show it",
                            ":o survey2.tif"},
{"close", 2, "",            "close the one being shown",              ":cl"},
{"range", 1, "MIN MAX",     "set the colour range by value",
                            ":range 0 250"},
{"auto",  1, "[LOW HIGH]",  "stretch to percentiles of what is visible",
                            ":auto 2 98"},
{"zoom",  1, "SCALE",       "raster samples per screen pixel",
                            ":zoom 1"},
{"swipe", 1, "[on|off|F]",  "compare two datasets across a line",
                            ":swipe 0.5"},
{"diff",  2, "[on|off]",    "show one dataset minus the next",        ":diff"},
{"ternary", 3, "[on|off]",  "three datasets as one colour image",
                            ":ter on"},
{"hillshade", 3, "[on|off|grey]",
                            "light the surface from a low sun -- s",
                            ":hil az 45"},
{"goto",  2, "X Y",         "centre on a position, degrees or file units",
                            ":goto 27.3S 147.3E"},
{"gfx",   2, "BACKEND",     "choose the graphics backend by hand",
                            ":gfx quadrant"},
{"full",  2, "",            "colour range back to the dataset's own",
                            ":full"},
{"fit",   2, "",            "frame the whole dataset",                ":fit"},
{"colors", 3, "[true|256|16]", "how many colours to ask the terminal for",
                            ":col 256"},
{"cmap",  2, "NAME",        "colormap by name -- c cycles  (:h display)",
                            ":cmap viridis"},
{"crs",   2, "[latlon|file]", "the file's system, or the readout's",
                            ":crs latlon"},
/* Five, not three: contrast got here first and owns con, cont and every
   shorter form of both.  The resolver only offers a command once the
   typed length reaches that command's own minimum, so this takes conto
   and leaves contrast alone rather than making both ambiguous. */
{"contour", 5, "[on|off|N]", "contour lines N apart  (:h contour)",
                            ":contour 25"},
{"grid",  2, "[on|off|N]",  "a coordinate grid, N apart  (:h grid)",
                            ":grid 1000"},
{"frame", 2, "[SETTING]",   "a local grid, turned and shifted  (:h grid)",
                            ":frame origin 500000 7000000"},
{"cell",  2, "[WxH]",       "pixels per cell, when the terminal is wrong",
                            ":cell 10x20"},
{"bar",   3, "[on|off]",    "the colour scale down the side",         ":bar"},
{"hist",  2, "[on|off]",    "the distribution of what is on screen",  ":hist"},
{"band",  3, "N|next|prev", "band of a multi-band file -- Ctrl-N, Ctrl-P",
                            ":ban next"},
{"line",  2, "[on|off]",    "the selection line -- V   (:h region)",
                            ":li on"},
{"log",   2, "[FILE]",      "where diagnostics go, or start writing them",
                            ":log rv.log"},
{"mode",  2, "[KIND]",      "survey kind: radiometric, magnetic, gravity",
                            ":mo magnetic"},
{"messages", 3, "",        "every status message so far, scrollable",
                            ":mes"},
{"stats", 2, "",           "what the cache and the terminal are doing",
                            ":st"},

/* The long forms.  Each is the key beside it, spelled out: same behaviour,
   two spellings, one implementation.  A script and a reader get the sentence;
   the hands get the letter. */
{"normal", 3, "KEYS",      "run a key sequence as though it were typed",
                            ":nor 10jv5l5ja"},
{"pan",   2, "DIR [N]",    "left, down, up or right -- h j k l",
                            ":pa right 10"},
{"invert", 3, "[on|off]",  "invert the colormap -- i",       ":inv"},
{"contrast", 3, "WHAT [N]", "narrow, widen, down or up -- [ ] { }",
                            ":con narrow 3"},
{"mark",  1, "KEY",        "set a mark here -- m{key}",      ":m a"},
{"jump",  1, "KEY",        "go to a mark -- '{key}",         ":j a"},
{"marks", 5, "",           "which marks are set",            ":marks"},
{"region", 2, "[on|off]",  "the selection box -- v",         ":re on"},
{"probe", 3, "centre|COL ROW", "where the value readout points -- x",
                            ":pro 2048 1024"},
};

/* ----------------------------------------------------------------- keys */

/* Nothing here uses Alt, and nothing here should.
 *
 * Measured with tools\keycheck.ps1, which sends a real Alt+A into a real
 * terminal and reads back what was decoded: WezTerm and Windows Terminal
 * deliver it as Alt+A, and mintty delivers a bare `a`.  Not "nothing" -- the
 * letter, with the modifier gone.  In this program that is the difference
 * between a shortcut doing nothing and a shortcut silently stretching the
 * contrast, and a user would have no way to tell which had happened.
 *
 * Control and Shift arrive everywhere, as do the arrows, the function keys
 * and the navigation block.  Those are what a binding may rely on. */
static const sc_key_doc KEYS[] = {
{"h j k l",     "pan one step; the arrow keys do the same"},
{"5j  12l",     "a count repeats a motion"},
{".",           "repeat the last action; a count on the . wins"},
{"Ctrl-F/B",    "one page down or up; PgDn/PgUp and shift-arrow too"},
{"Ctrl-N/P",    "next, previous band of a multi-band dataset"},
{"''",          "back to where you were before the last jump"},
{"=  -",        "zoom in, zoom out"},
{"gg",          "frame the whole dataset"},
{"G",           "1:1, one raster sample per screen pixel"},
{"m{key}",      "set a mark here, remembering position and zoom"},
{"'{key}",      "jump back to that mark"},
{"c  C",        "next, previous colormap"},
{"i",           "invert the colormap"},
{"a",           "auto contrast, clipping 2% off each end"},
{"A",           "back to the dataset's full range"},
{"[  ]",        "narrow, widen the contrast window"},
{"{  }",        "shift the contrast window down, up"},
{"s",           "hillshade: off, into the colours, alone in grey"},
{"S",           "turn the light 45 degrees; 2S turns it 90"},
{"b",           "the colour scale on or off"},
{"d",           "the distribution of the values on screen"},
{"I",           "everything the file says about itself"},
{"p",           "position in degrees, or the file's own coordinates"},
{"x",           "put the value readout back on the centre"},
{"v",           "select a box to act on         (:h region)"},
{"V",           "select a line, and profile along it"},
{"tab",         "next dataset; shift-tab for the previous"},
{"w",           "swipe: two datasets split by a line"},
{"<  >",        "move the swipe line"},
{"?",           "says where the manual is; :h opens it"},
{":",           "the command line"},
{"Ctrl-L",      "redraw"},
{"q",           "close what is open; :q quits"},
};

/* -------------------------------------------------------------- options */

/* Ordered as the options topic lists them, so a reader comparing the two is
   comparing like with like. */
static const sc_opt_doc OPTS[] = {
    { "--band",    1 },
    { "--cmap",    1 },
    { "--mode",    1 },
    { "--colors",  1 },
    { "--zoom",    1 },
    { "--goto",    1 },
    { "--swipe",   0 },
    { "--diff",    0 },
    { "--ternary", 0 },
    { "--hillshade", 0 },
    { "--cache",   1 },
    { "--workers", 1 },
    { "--gfx",     1 },
    { "--cell",    1 },
    { "--cmd",     1 },
    { "--keys",    1 },
    { "--print",   1 },
    { "--render",  1 },
    { "--size",    1 },
    { "--help",    0 },
    { "--version", 0 },
};

const sc_opt_doc *sc_option_table(int *n)
{
    *n = (int)(sizeof OPTS / sizeof OPTS[0]);
    return OPTS;
}

/* --------------------------------------------------------------- topics */

static const sc_help_topic TOPICS[] = {
{"intro", 3, "What this is",
"scintilla shows one 2D scientific raster at a time, in a terminal, and\n"
"tries to make looking at it fast and quiet.  It is keyboard-first: the\n"
"mouse works, but nothing needs it.\n"
"\n"
"The model is small enough to hold in your head.  A dataset is a grid of\n"
"samples with a position on the ground.  A view is a window onto that grid:\n"
"a centre, and a scale in raster samples per screen pixel.  Everything you\n"
"press moves the view, changes how values become colours, or asks a\n"
"question about what is under the cursor.\n"
"\n"
"Nothing is ever loaded whole.  A 21 GB file opens as fast as a small one,\n"
"because only the tiles the view needs are read, on a background thread, and\n"
"a coarse version from the overview pyramid is shown until they land.\n"
"\n"
"    :h keys       every key\n"
"    :h commands   every command\n"
"    :h options    every command-line option\n"},

{"keys", 1, "Keys",
"Every binding, with the rule they follow underneath.\n"
"\n"
"@KEYS@\n"
"Shift changes what a key does; it never means the same thing with a bigger\n"
"number in it.  That is why there is no H, J, K or L: distance is a count,\n"
"10j, and `.` repeats.  Where shift is bound it does something else --  c\n"
"and C go opposite ways through the colormaps, a and A are two different\n"
"ways to choose a contrast range, and shift-arrow moves by a page, which is\n"
"a unit rather than a multiple.\n"
"\n"
"q closes whatever is open -- a panel, a selection -- and does not\n"
"leave.  :q does that, spelt out.  A viewer is something you arrange,\n"
"and there is nothing in it to save: what a stray keystroke costs is\n"
"the view itself, which no undo brings back.  Ctrl-C still works,\n"
"being the terminal's way out rather than this program's.\n"
"\n"
"See also  :h motion  :h count  :h display  :h inspect  :h region\n"},

{"motion", 3, "Moving around",
"h j k l pan by a tenth of the window.  The arrow keys are the same motions\n"
"for anyone who has not settled into hjkl yet.\n"
"\n"
"A count multiplies a motion: 10j pans ten steps, which is one full screen.\n"
"Type the digits first, then the motion.\n"
"\n"
"Panning stops with the middle of the screen over the edge of the data, so\n"
"a quarter of the window always holds some.  The raster cannot be pushed\n"
"out of sight: a black window and a readout saying -- would say nothing\n"
"about where you are or how to get back.  gg frames the whole dataset.\n"
"\n"
"A page is a whole screen at once: Ctrl-F and Ctrl-B, or PgDn and PgUp, or\n"
"shift with an arrow key.  A count applies: 3Ctrl-F is three screens.\n"
"\n"
"= zooms in and - zooms out, by a factor of the square root of two, so two\n"
"presses double or halve the scale.  A count applies here too: 4= is four\n"
"steps in.  Zoom keeps the point under the mouse fixed if the mouse is over\n"
"the image, and the centre of the view otherwise.\n"
"\n"
"gg frames the whole dataset.  G goes to 1:1, one raster sample per screen\n"
"pixel, which is the scale at which you are seeing the real data rather\n"
"than a resampling of it.\n"
"\n"
"The view is bounded: pan as far as you like and the dataset stays at least\n"
"partly on screen.  Zooming out stops once the dataset is an eighth of the\n"
"window, because a speck in the middle of an empty screen helps nobody.\n"
"\n"
"    :goto 27.3S 147.3E     centre on a position in degrees\n"
"    :goto 512300 7233100   or in the file's own coordinates\n"
"    :zoom 1                the same scale G gives\n"
"    :fit                   the same framing gg gives\n"
"\n"
"See also  :h count  :h marks  :h mouse\n"},

{"count", 3, "Counts and repeating",
"Two mechanisms replace every \"do it harder\" key.\n"
"\n"
"A count before a motion repeats it: 10j, 25l, 4=.  Digits accumulate until\n"
"a non-digit arrives, so 100j is a hundred steps, not ten then zero.  A\n"
"leading zero is not a count -- there is nothing for it to mean yet.\n"
"\n"
"`.` repeats the last action, whatever it was: a pan, a zoom, a colormap\n"
"change, a contrast adjustment.  A count on the `.` replaces the one the\n"
"original had, exactly as in vim:\n"
"\n"
"    3l      pan three steps right\n"
"    .       three more\n"
"    10.     ten, not three\n"
"    .       ten again -- the count is remembered\n"
"\n"
"Actions that are waiting for a second keystroke are not repeatable: `m`,\n"
"a quote, `g` and `:` all expect something to follow, and replaying half of\n"
"an intention is not a useful thing for a program to do.\n"},

{"marks", 3, "Marks and jumps",
"m followed by any key sets a mark there.  A quote followed by the same key\n"
"jumps back to it.\n"
"\n"
"    ma      set mark a here\n"
"    'a      go back to it\n"
"    ''      back to where you were before the last jump\n"
"\n"
"A mark remembers the zoom as well as the position, so jumping back to a\n"
"feature returns you to it at the scale you were looking at it.  Marks last\n"
"as long as the program does; there is no file of them.\n"
"\n"
"Any printable key can name a mark, which is more than anyone uses.  A mark\n"
"that has not been set says so rather than jumping somewhere arbitrary.\n"
"\n"
"The mark named by a quote is written for you, by anything that moves the\n"
"view somewhere else in one step -- gg, G, :goto, jumping to another mark,\n"
"zooming to a selection.  So '' comes back, and '' again returns,\n"
"which makes it a way of flicking between two places.  A pan or a zoom\n"
"step does not set it: those are how you look around from where you are,\n"
"and if they did, '' would take you back one keystroke rather\n"
"than to where you were before you left.\n"},

{"display", 3, "Colour and contrast",
"A raster is numbers; what you see is a choice about how numbers become\n"
"colours.  Two things make that choice: a colormap, and a range.\n"
"\n"
"c and C step forward and back through the colormaps and i inverts\n"
"whichever is current.  :cmap names one directly.\n"
"\n"
"    gray viridis magma turbo coolwarm     the usual ones\n"
"    cet-l1                                grey, done properly\n"
"    cet-l4                                black-red-yellow, for counts\n"
"    cet-r2                                a rainbow that is safe to use\n"
"    cet-d1a                               blue-white-red, for a signed field\n"
"\n"
"The cet- maps are Peter Kovesi\'s, published by the Centre for Exploration\n"
"Targeting, and they are perceptually uniform: equal steps along the map are\n"
"equal steps to the eye.  An ordinary ramp is not.  Measured on what this\n"
"program shipped before them, the lightness step over an eighth of the map\n"
"varies by 30% in gray and by 100% in viridis; in cet-l1 it varies by 12%.\n"
"turbo is not monotonic in lightness at all -- ninety of its 255 steps go\n"
"backwards -- which is why it draws boundaries that are not in the data.\n"
"\n"
"That matters when a picture is being read rather than looked at: through a\n"
"map whose lightness races and crawls, the same anomaly looks strong in one\n"
"part of the range and weak in another, and nothing on screen says which is\n"
"which.\n"
"\n"
"The range is the pair of values mapped to the two ends of the colormap.\n"
"It starts at the dataset's full range, which is usually the wrong thing to\n"
"look at: one hot pixel flattens everything else into the middle of the\n"
"scale.\n"
"\n"
"    a               stretch to the 2nd and 98th percentile of what is\n"
"                    visible right now -- the key you will use most\n"
"    A               back to the dataset's full range\n"
"    [  ]            narrow, widen the window about its centre\n"
"    {  }            shift the window down, up\n"
"    :range 0 250    set it by value\n"
"    :auto 5 95      auto contrast, at percentiles you choose\n"
"\n"
"`a` works on what is on screen, not on the whole file, so panning into a\n"
"quiet area and pressing it again gives that area its own stretch.  The\n"
"percentiles are taken from a sample of the visible pixels, not all of\n"
"them, which is why it is instant on a large view.\n"
"\n"
"For a stretch to something smaller than the screen, draw a box round it\n"
"with v and press a there instead -- see :h region.\n"
"\n"
"b turns the colour scale on and off.  It is labelled with the ends of the\n"
"current range, so a screenshot says what it means.\n"
"\n"
"d turns on the distribution of the values on screen, in the top-right\n"
"corner.  Each bar is drawn in the colour the picture is giving that value,\n"
"and bars outside the display range are grey -- so it shows at a glance how\n"
"much data is being flattened onto the ends of the ramp, which is the\n"
"question [ ] { } are being pressed to answer.  With a region up it shows\n"
"the distribution inside the region instead.\n"
"\n"
"The bars are square-rooted, not linear.  A radiometric channel is mostly\n"
"background: on a linear axis it draws one spike and sixty empty bins, and\n"
"the tail -- the part being looked at -- is invisible.\n"
"\n"
"Nodata is never coloured as if it were a value.  It draws in a flat grey\n"
"that is deliberately outside every colormap, and it is never averaged into\n"
"a neighbouring sample when the view is resampled.\n"},

{"inspect", 3, "Reading values and positions",
"The status line always says what is under the probe: the value there, the\n"
"raster column and row, and the position on the ground.\n"
"\n"
"The probe follows the mouse when the mouse is over the image, and sits at\n"
"the centre of the view otherwise.  x puts it back on the centre.\n"
"\n"
"The value is read from the pyramid level being drawn, which the status\n"
"line names as L0, L1 and so on.  L0 is the stored sample.  Above it each\n"
"sample is an average of the block beneath, so the number changes with\n"
"the zoom, and that is the point: zoomed out you are reading the\n"
"average of an area, which is usually what you want to see.  For the\n"
"value that is in the file, zoom to L0 -- `:zoom 1` -- and the status\n"
"line will say so.\n"
"\n"
"Nodata is left out of those averages rather than counted as a number, so\n"
"a block that is half missing averages the half that is there.  That is\n"
"why a place can read `nodata` at L0 and a value one level up: both are\n"
"true of what they are describing.  `--print level` says which level\n"
"answered, for a script that needs to know.\n"
"\n"
"p switches the position between degrees and the file's own coordinates.\n"
"It works when the file's coordinate system is one this program knows --\n"
"UTM and MGA zones, Lambert conformal conic, Albers equal area, Web\n"
"Mercator and plain longitude/latitude -- and says so plainly when it is\n"
"not.  The raster is never reprojected: it stays in the grid it was written\n"
"in, and only the number in the status line is translated.\n"
"\n"
"    :crs            what system the file says it is in\n"
"    :crs latlon     read positions in degrees\n"
"    :crs file       read them in the file's own units\n"
"\n"
"I opens everything the file says about itself: size, type, bands, tiling,\n"
"pyramid levels, nodata, coordinate system, origin, pixel size, extent in\n"
"both systems, and the range currently being shown.  Any key closes it.\n"
"\n"
"A position printed in degrees can be pasted straight back into :goto, in\n"
"this program or another copy of it.\n"
"\n"
"In a window too narrow for the whole line, whole fields are dropped\n"
"rather than the line being cut, and a > at the end says that some\n"
"were.  The frame time goes first, then the colour range, then the size\n"
"and type of the file, then its name; the zoom and the readout are the\n"
"last to go, and I shows everything the line had to leave out.  A\n"
"coordinate or a value is never shown with its end cut off, because\n"
"602400.00 6897600. reads exactly like a position and is not one.\n"},

{"datasets", 3, "Several datasets at once",
"Name more than one file on the command line and they all open together.\n"
"\n"
"    rv 2019.tif 2024.tif\n"
"\n"
"    :o[pen] FILE    open another one and show it\n"
"    :cl[ose]        close the one being shown\n"
"\n"
"A file opened this way arrives with its own contrast, found from its own\n"
"data, rather than inheriting the range of whatever was open before.  The\n"
"last one cannot be closed -- :q is what leaves.\n"
"\n"
"tab moves to the next, shift-tab to the previous, and :ds N goes to one by\n"
"number.  The view is shared and translated through each file's own\n"
"geotransform on the way, so the next dataset arrives showing the same\n"
"ground at the same scale -- which is what makes flipping between them a\n"
"comparison rather than two separate pictures.\n"
"\n"
"Colormap, contrast, band and readout mode stay with their own dataset, so\n"
"two surveys can be stretched differently without one undoing the other.\n"
"\n"
"w puts two of them side by side, split by a vertical line that < and >\n"
"move.  The readout answers for whichever side the cursor is on, so moving\n"
"the mouse across the line reads first one file and then the other at the\n"
"same place on the ground.\n"
"\n"
"    :swipe          on or off\n"
"    :swipe 0.25     put the line a quarter of the way across\n"
"\n"
":diff shows one dataset minus the next instead of either of them.  Both are\n"
"resampled through the same view and translated into each file\'s own pixels\n"
"on the way, so a pixel of the result is one place on the ground in both\n"
"surveys whatever grids they were flown on.  Where either side has no value\n"
"the difference has none -- a difference against nothing is not zero.\n"
"\n"
"It switches to a diverging colormap and a range symmetric about zero, so\n"
"the middle colour is no change and the two ends are the two signs.  `a`\n"
"re-stretches it, still symmetric.  The readout gives both values and the\n"
"difference between them.  Turning it off puts the dataset\'s own colormap\n"
"and range back.\n"
"\n"
"At most sixteen datasets open at once.\n"},

{"ternary", 4, "Ternary radiometric images",
"A radiometric survey is three counts of the same ground -- potassium,\n"
"thorium and uranium -- and the question asked of them is which of the\n"
"three dominates where.  A ternary image answers it by drawing all three at\n"
"once, one per colour, instead of three pictures side by side.\n"
"\n"
"    rv k.rvr th.rvr u.rvr --ternary\n"
"    :ternary            on or off; :ter will do\n"
"\n"
"The channels are the first three datasets in the order they were opened.\n"
"Nothing guesses which file is which mineral: a program that read that off\n"
"a filename would be right most of the time and silently wrong the rest.\n"
"The status line says which file has which colour, and the readout gives\n"
"all three values at the probe rather than one of them.\n"
"\n"
"The three ramps are not red, green and blue.  The eye is not equally\n"
"sensitive to the primaries -- in CIELAB their lightnesses are 53, 88 and\n"
"32 -- so a unit of thorium on a green channel arrives looking nearly three\n"
"times as strong as the same unit of uranium on a blue one, and which\n"
"mineral appears to dominate depends partly on which channel it was given.\n"
"These are Kovesi\'s basis colours for ternary images: they reach lightness\n"
"50, 46 and 44, within six of each other, so the picture says what the data\n"
"says.  (:h display, for the rest of his maps.)\n"
"\n"
"Each channel keeps its own colour range, because three counts of different\n"
"minerals in different units share no scale.  tab picks a channel and a, [,\n"
"], { and } stretch that one; the status line names the channel they are\n"
"working on.\n"
"\n"
"A pixel needs a value in all three.  Two counts and a hole is not a\n"
"ternary colour, and drawing it as though the missing one read zero would\n"
"invent a deficit the survey never measured -- so it draws as nodata, for\n"
"the same reason a difference against nothing is not zero.\n"
"\n"
"There is no colour scale in this mode.  Three ramps have no single bar,\n"
"and a bar showing whichever map happened to be current would be a legend\n"
"for a picture that is not on screen.  The distance scale still applies and\n"
"is still drawn.\n"
"\n"
"Ternary, the swipe and the difference are three answers to the same\n"
"question and one picture can only be one of them, so turning any of them\n"
"on turns the others off.\n"},

{"contour", 5, "Contour lines",
"Lines along constant value, drawn over the colours rather than instead\n"
"of them.  Colour says roughly how much and a contour says exactly where\n"
"a level is, which is why maps have carried both for two hundred years.\n"
"\n"
"    :conto[ur]          on, then off\n"
"    :contour 25         every 25, and on\n"
"    :contour base 100   a level that is always a line\n"
"    :contour index 5    every fifth line heavier\n"
"    :contour auto       choose the interval from the view, and on\n"
"\n"
"The interval is the step between levels and the base is a level that is\n"
"always one of them.  Together they say exactly which values get a line:\n"
"base 100 every 25 draws 100, 125, 150, and also 75 and 50.  A base is\n"
"worth setting when a particular value matters -- sea level, a detection\n"
"threshold, zero on a difference -- because otherwise the lines land\n"
"wherever the interval happens to put them.\n"
"\n"
"Nothing has to be chosen to start.  Turned on with no interval set, one\n"
"is picked from the range in view and rounded to one, two or five times a\n"
"power of ten, because a map contoured every 6.4375 is a map nobody can\n"
"read a value off.  That choice follows the view: zoom into a flatter\n"
"part and the interval finds a finer step, until an interval is named,\n"
"after which it is left alone.  :contour auto goes back to choosing.\n"
"\n"
"The lines are not a colour, and cannot be set to one.  No single tone is\n"
"legible over every colormap -- black disappears into the dark end of\n"
"viridis and white into the light end of grey -- so each line pushes the\n"
"pixels it covers away from what they already are, darker where the\n"
"picture is light and lighter where it is dark.\n"
"\n"
"An interval finer than the screen can show is refused rather than drawn\n"
"as a solid block, and the status line says so while it is refused.  Zoom\n"
"in, or name a wider interval; :contour auto always names one that works.\n"
"\n"
"Contours follow one surface, so they are not drawn on a ternary image or\n"
"either side of a swipe: three channels at once and two datasets at once\n"
"are more than one surface, and a line over them would belong to none of\n"
"them in particular.  A difference is one surface and is contoured.\n"
"\n"
"    rv --render fig.png --cmd \"contour 25\" survey.rvr\n"
"    rv --render fig.png --cmd \"contour base 0 | contour index 5\" survey.rvr\n"
"\n"},

{"grid",  2, "A coordinate grid",
"Straight lines at a chosen spacing, drawn over the picture and labelled\n"
"at the edge, so a position can be read off the map instead of off the\n"
"status line one point at a time.\n"
"\n"
"    :gr[id]             on, then off\n"
"    :grid 1000          every 1000, and on\n"
"    :grid spacing 500 200   lines 500 apart, stations 200\n"
"    :grid origin 0 0    a line runs through here\n"
"    :grid labels        the numbers at the edge, on or off\n"
"\n"
"The units are whatever the file is in -- metres for a projected raster,\n"
"degrees for a geographic one -- unless a local frame is set, and then\n"
"they are the frame.\n"
"\n"
"    A local frame\n"
"\n"
"Survey data is routinely worked in a system that is not the one the file\n"
"is written in: a mine grid with its own origin, a set of lines flown on\n"
"a bearing, metres east and north of a peg somebody drove in.  A frame is\n"
"that system -- an origin and a rotation, which is the whole of what a\n"
"rigid local grid is.\n"
"\n"
"    :fr[ame]                    say what is set\n"
"    :frame origin 500000 7000000    put the local zero there\n"
"    :frame rot 30               turn the axes 30 degrees anticlockwise\n"
"    :frame bearing 30           the same, said as grid north\n"
"    :frame off                  back to the file own coordinates\n"
"\n"
"Two ways of saying the angle, because there are two conventions and the\n"
"sign is the thing that gets got wrong.  rot is degrees anticlockwise\n"
"from the file own x axis, which for a north-up raster is east.  bearing\n"
"is how a survey states it: the compass bearing of grid north, clockwise\n"
"from file north.  They are the same frame from opposite ends -- rot 30\n"
"and bearing -30 are one thing -- and each command says the other back to\n"
"you so a wrong sign shows up immediately rather than as a tilted map.\n"
"\n"
"The frame does not move, reproject or alter the data in any way.  The\n"
"raster stays in the projection it was written in.  What changes is the\n"
"numbers the grid is drawn on, which is the point: the grid then falls on\n"
"the lines the survey was flown on rather than on lines of easting.\n"
"\n"
"It is deliberately not a projection.  An origin and a rotation applied\n"
"to already-projected coordinates covers local survey grids and nothing\n"
"else; anything wanting another ellipsoid or another kind of surface is\n"
"a projection, and belongs with the dataset's own coordinate system\n"
"rather than here.\n"
"\n"
"A spacing that would put more lines on the screen than there are pixels\n"
"is refused rather than drawn, and the status line says so while it is.\n"
"Labels stop being drawn well before that, once they would be closer\n"
"together than the digits are wide.\n"
"\n"
"    rv --render fig.png --cmd \"grid 20000\" survey.rvr\n"
"    rv --render fig.png --cmd \"frame bearing 30 | grid 10000\" survey.rvr\n"
"\n"},

{"hillshade", 3, "Shaded relief",
"The surface lit from a low sun, so that shape is read as shape instead of\n"
"being inferred from colour.  It is the oldest trick in terrain drawing and\n"
"it works on anything that varies smoothly across the ground, which is most\n"
"potential-field and radiometric data.\n"
"\n"
"    s               off, then lit colour, then the light alone in grey\n"
"    S               turn the light 45 degrees; 2S turns it 90\n"
"    45s             a count on s sets the bearing instead: from the NE\n"
"    :hillshade      the same three states; :hil will do\n"
"    :hil grey       the light alone\n"
"    :hil az 45      where the light comes from, degrees clockwise from N\n"
"    :hil alt 30     how high it is above the horizon\n"
"    :hil z 2        vertical exaggeration; :hil z auto measures one\n"
"    rv --hillshade survey.rvr\n"
"\n"
"Two combinations, because they answer different questions.  Blended keeps\n"
"the colours -- the value is still readable off the picture, darkened where\n"
"the ground faces away from the light.  Grey throws the values away and\n"
"shows only the shape, which is what to reach for when the question is\n"
"about texture, fabric or the direction a lineament runs.\n"
"\n"
"Turning the light is the control worth pressing repeatedly.  A feature\n"
"running along the light disappears in it -- that is a property of the\n"
"lighting, not of the ground -- so a lineament seen at one bearing and not\n"
"at another is a lineament, and one seen at every bearing is a feature.\n"
"Nothing else tells the two apart.\n"
"\n"
"WHAT IT IS THE RELIEF OF\n"
"\n"
"The gradient is taken across the picture, at the overview level the view\n"
"is drawn from, not across the file.  Zoomed out, that means it is the\n"
"relief of the averaged surface: the slopes are gentler than the ground's\n"
"and small features are not in it, because they are not on screen either.\n"
"Shading the full-resolution data instead would draw relief the screen\n"
"cannot show, which is aliasing noise into a landscape.  G, one sample per\n"
"pixel, is where the shading is of the data itself.\n"
"\n"
"It sharpens as the tiles land, with the picture, for the same reason.\n"
"\n"
"Magnified past 1:1 the difference is taken over a whole sample rather\n"
"than a pixel, or the shading would be a waffle iron: flat inside each\n"
"nearest-neighbour block and a cliff at its edge.  At a magnification\n"
"that is not a whole number of samples -- 6.7 screen pixels to a sample,\n"
"say -- a faint grid remains, because a nearest-neighbour picture has a\n"
"sample grid in it and a gradient finds edges.  It is the same grid the\n"
"unshaded picture shows as a staircase, and it goes away at a whole\n"
"number: 2, 4, 8 screen pixels to a sample.\n"
"\n"
"THE EXAGGERATION, AND WHY IT IS A CHOICE\n"
"\n"
"z is the ratio of the value's units to the ground's.  For elevation in\n"
"metres on a metre grid it is 1 and the slope on screen is the real slope.\n"
"For counts per second against metres there is no such number -- relief is\n"
"a metaphor here -- so unless you name one, it is measured: the value that\n"
"puts the steepest tenth of what is on screen at 45 degrees.  The status\n"
"line shows it, with a star when the program chose it rather than you.\n"
"\n"
"    shade 315/45 z229* per metre\n"
"\n"
"A measured z is taken again when the zoom crosses into another overview\n"
"level, and not while panning: relief that breathed as the view moved would\n"
"be a picture changing while the data did not.\n"
"\n"
"A geotransform in degrees is converted to metres first, at the latitude in\n"
"the middle of the view, and the status line says so.  Without that a z of\n"
"1 would be wrong by a factor of about a hundred thousand, and wrong by\n"
"different factors east and north, which tilts the light rather than merely\n"
"exaggerating it -- a plausible picture of a survey nobody flew.  A file\n"
"with no geotransform at all has no ground and no north: the gradient is\n"
"per sample, the status line says \"per sample\", and up the screen is taken\n"
"to be north so the default light still arrives from the top left.\n"
"\n"
"NODATA AND EDGES\n"
"\n"
"A sample with no value is not shaded and keeps the nodata colour; a hole\n"
"is not a flat plain.  Nor does it enter its neighbours' gradients -- they\n"
"are differenced one-sidedly against what is really there.  The edge of the\n"
"raster is the same case as the edge of a hole, so neither draws a rim that\n"
"is not in the data.\n"
"\n"
"WHAT IT DOES NOT DO\n"
"\n"
"The colour bar describes level ground only.  Once the light is blended in,\n"
"a colour is a value and a slope together, and the bar cannot say which --\n"
"read exact values off the readout, or press s again.  In grey there is\n"
"no colour bar at all, because there are no values on the screen for it\n"
"to be a legend for.  The distance scale stays in both.\n"
"\n"
"It is not drawn across a swipe or under a ternary image, which compose\n"
"their pixels from two and three datasets; :diff can be shaded, and the\n"
"relief is then the relief of the difference.\n"
"\n"
"See also  :h display  :h modes  :h inspect\n"},

{"mouse", 3, "The mouse",
"Optional, but it works.\n"
"\n"
"    move        the value readout follows the pointer\n"
"    drag        pan\n"
"    wheel       zoom about the pointer, not about the centre\n"
"\n"
"Zooming about the pointer is the one place the mouse does something the\n"
"keyboard does differently: = and - zoom about the centre unless the\n"
"pointer is already over the image.  x takes the readout back to the\n"
"centre when you are done pointing at things.\n"},

{"modes", 3, "Modes: what kind of survey this is",
"A mode here is a property of the data, not of your fingers.  It says what\n"
"kind of survey is being looked at, and the program uses that to decide what\n"
"to assume.\n"
"\n"
"    :mo[de]                 say which one is in force\n"
"    :mode generic           no assumptions -- the default\n"
"    :mode radiometric       counts: potassium, thorium, uranium\n"
"    :mode magnetic          a signed residual field\n"
"    :mode gravity           a signed anomaly\n"
"\n"
"    rv --mode magnetic rtp.tif\n"
"\n"
"Today it chooses how values become colours, and that is worth having on its\n"
"own.  A magnetic residual and a gravity anomaly are signed, read against\n"
"zero: they want a diverging ramp with zero in the middle, and shown through\n"
"a sequential one stretched to percentiles -- which is right for counts --\n"
"the sign stops being visible at all, when the sign is the thing being\n"
"looked for.\n"
"\n"
"The defaults are applied on the way in rather than held as a rule.  Once a\n"
"mode is set the colormap and the range are yours again, and changing them\n"
"does not quietly put the mode back.\n"
"\n"
"A mode belongs to its dataset, so two files open together can be two\n"
"different kinds of survey.  It is named in the status line when it is not\n"
"generic, and always in :i.\n"
"\n"
"Nothing guesses.  A filename with \"mag\" in it means nothing reliable, and a\n"
"wrong assumption about what a number means is worse than no assumption --\n"
"the same reason an unrecognised coordinate system is reported rather than\n"
"guessed at.  Say which it is, or leave it generic.\n"
"\n"
"This is also where per-kind keys will attach when there is a reason for\n"
"them: a gravity dataset and a radiometric one want different questions\n"
"asked, and the place to hang the difference is the data rather than the key\n"
"handler.  Nothing does that yet.\n"
"\n"
"The two states that do change what the keyboard means are not called modes\n"
"here, because they are not about the data:\n"
"\n"
"    a selection     v or V, and keys act on the box or the line -- :h region\n"
"    the : line      entered with `:`, left with Enter or Escape\n"
"\n"
"Escape leaves whatever it is in: a selection, a panel, a half-typed count,\n"
"or a pending m, quote or g.\n"
"\n"
"There is deliberately no mode per property.  One for colour and one for\n"
"zoom would spend a keystroke to enter and one to leave in order to save\n"
"none: `c` already means colormap from anywhere.\n"},

{"region", 3, "Selecting: a box and a line",
"v draws a box; V draws a line.  hjkl size either, and everything you press\n"
"next acts on what is selected rather than on the whole screen.  vim spells\n"
"its two visual modes the same way round.\n"
"\n"
"    v               a box, from the readout\n"
"    V               a line, from the readout\n"
"    h j k l         move the corner, or the far end; a count multiplies\n"
"    o               swap ends, to adjust the one you started from\n"
"    a               stretch the contrast to what is selected\n"
"    A               stretch it to the selection\'s full range\n"
"    z  or  Enter    zoom to it\n"
"    Escape  q       clear it\n"
"    v / V           switch between a box and a line, keeping the ends\n"
"\n"
"A line draws its profile across the top of the frame: the values along it,\n"
"in the colours the map is giving them, so a feature on the profile and the\n"
"same feature on the map can be found by eye.  The profile has its own\n"
"vertical scale, labelled at both ends -- a transect is read for the shape\n"
"of the variation along it, and squeezing that into whatever the picture is\n"
"stretched to would flatten the shape.  The distribution overlay gives way\n"
"to it, since both want the top of the frame and the profile is the more\n"
"specific answer.\n"
"\n"
"The status line reports the length in samples and on the ground, and the\n"
"count, minimum, mean and maximum along it.\n"
"\n"
"For a box the status line reports how many samples across, how far that is\n"
"on the ground, and the count, minimum, mean and maximum of what is inside.\n"
"Panning, zooming and the colormap keys still work in both, so a selection\n"
"stays put while you look around it.\n"
"\n"
"This is the one mode that earns its place, and `a` is the reason.  A key\n"
"pressed on its own can only ever mean \"stretch to what is on screen\";\n"
"only a selection can mean \"stretch to this anomaly, and leave the rest of\n"
"the survey out of it\".  Once a region exists, zooming to it and measuring\n"
"it come for nothing -- which is Vim\'s actual idea: select, then operate.\n"
"\n"
"The statistics are read at the pyramid level the screen is drawn from, so\n"
"they describe the data you are looking at rather than finer data you are\n"
"not.  Zoom in and measure again to refine them.\n"
"\n"
"Nodata is left out of every number.\n"
"\n"
"Both readouts are the status line, so a program can have them without\n"
"a terminal: set the selection up with --keys and ask for it.\n"
"\n"
"    rv --keys v10j20l --print status survey.rvr    a box\n"
"    rv --keys V20l10j --print status survey.rvr    a line\n"},

{"language", 2, "Keys and commands are one thing",
"Everything has two spellings.  A key, for the hands; a command, which says\n"
"what it does.  They are not two implementations -- every long form is\n"
"written as \"press this key\", so they cannot disagree about what happens.\n"
"\n"
"    h j k l          :pan left|down|up|right [N]\n"
"    =  -             :zoom in|out [N]      (:zoom SCALE still sets one)\n"
"    c  C             :cmap next|prev       (:cmap NAME still names one)\n"
"    i                :invert [on|off]\n"
"    [ ] { }          :contrast narrow|widen|down|up [N]\n"
"    m{key} \'{key}    :mark KEY  :jump KEY  :marks\n"
"    v                :region [on|off]\n"
"    x                :probe centre   or   :probe COL ROW\n"
"    gg  G            :fit  :zoom 1\n"
"    a  A             :auto [LOW HIGH]  :full\n"
"    b  d             :bar  :hist\n"
"    tab  w           :next  :swipe\n"
"\n"
"The join between them is :normal, which presses keys:\n"
"\n"
"    :normal 10j              ten steps down\n"
"    :nor v8l6ja              select a box and stretch the contrast to it\n"
"\n"
"so a command can reach anything a key can, and a key can reach anything a\n"
"command can by typing it.  Neither half is the poor relation.\n"
"\n"
"A key sequence has to survive a shell, a command line and a C string, none\n"
"of which can carry an Escape.  So:\n"
"\n"
"    \\e   Escape          \\t   Tab\n"
"    \\r   Enter           \\\\   a backslash\n"
"    \\xNN any byte        -- \\x06 is Ctrl-F, one page down\n"
"\n"
"Like vim, :normal finishes what it starts: a sequence that leaves a\n"
"half-typed command line or a pending mark has those abandoned rather than\n"
"handed to whoever ran it.\n"
"\n"
"From outside, --keys is the same thing, and --cmd is the : line:\n"
"\n"
"    rv --keys 10jv8l6ja --render fig.png survey.tif\n"
"    rv --cmd \"pan down 10\" --cmd \"auto 5 95\" --render fig.png survey.tif\n"
"\n"
"Both are repeatable and run in the order given, before the first frame.\n"
"\n"
"--print is the answering half: it writes what the viewer would have shown\n"
"as words rather than as a picture.\n"
"\n"
"    rv --print status --zoom 1 --cmd \"goto 27.5S 147.5E\" survey.tif\n"
"\n"
"So a program driving this one can set the view up, ask what is there, and\n"
"look at the picture -- act, ask and see, none of which needs a terminal.\n"
"See :h options.\n"
"\n"
"Counts multiply and `.` repeats, everywhere, in both spellings: 10j and\n"
":pan down 10 are the same instruction.  See :h count.\n"},

{"commands", 3, "The command line",
"`:` opens it.  Enter runs, Escape abandons, Backspace on an empty line\n"
"leaves.  Tab completes.\n"
"\n"
"Commands abbreviate the way vim's do: every command declares how few\n"
"characters may stand for it, so :w is always write and never something\n"
"added later.  Type fewer than that and the program lists what you might\n"
"have meant rather than guessing.\n"
"\n"
"@COMMANDS@\n"
"The abbreviation is the first few characters shown in bold above; :ban is\n"
"band and :bar is bar, because three characters are needed to tell them\n"
"apart.\n"},

{"options", 1, "Command-line options",
"    rv [options] FILE...\n"
"\n"
"Several files open together; tab moves between them.  A file is opened by\n"
"what is inside it rather than by what it is called.\n"
"\n"
"    --band N            band of a multi-band dataset, counting from one\n"
"    --cmap NAME         initial colormap\n"
"    --mode KIND         what sort of survey it is: generic,\n"
"                        radiometric, magnetic, gravity  (:h modes)\n"
"    --colors N          colours to ask the terminal for: true, 256\n"
"                        or 16  (:h terminal)\n"
"    --zoom SCALE        raster samples per screen pixel; the default is\n"
"                        to fit the dataset to the window\n"
"    --goto X,Y          open centred there; 27.3S,147.3E works too\n"
"    --swipe             start with two datasets split by a line\n"
"    --diff              start showing the first dataset minus the second\n"
"    --ternary           start with the first three datasets composed as\n"
"                        one radiometric image  (:h ternary)\n"
"    --hillshade         start with the surface lit from a low sun\n"
"                        (:h hillshade)\n"
"    --cache MB          tile cache budget, default 256, at least 1\n"
"    --workers N         tile reader threads, default 2; 0 reads on the\n"
"                        main thread, which is only useful for debugging;\n"
"                        more than 32 is more than helps and is capped\n"
"    --gfx BACKEND       sixel, iterm, sextant, quadrant or ansi\n"
"    --cell WxH          pixels per character cell, when the terminal\n"
"                        reports it wrongly\n"
"    --cmd COMMAND       run a : command before the first frame; may be\n"
"                        given more than once\n"
"    --keys KEYS         press keys before the first frame; the same thing\n"
"                        as --cmd \"normal KEYS\", and repeatable too\n"
"    --print WHAT        write an answer to standard output and exit;\n"
"                        value, position, level, status, info, stats or\n"
"                        messages, and repeatable\n"
"    --render FILE.png   write one frame and exit; no terminal needed\n"
"    --size WxH          pixel size for --render, default 1200x800; at\n"
"                        least 8x8 and at most 268 megapixels\n"
"    --help [TOPIC]      print this manual, or one topic of it, and exit\n"
"    --version           what this is, on one line, and exit\n"
"\n"
"--render is what makes this usable from a script: it draws the same frame\n"
"the screen would show, through the same code, and writes it as a PNG\n"
"without needing a terminal at all.\n"
"\n"
"The same command line writes the same bytes.  That is worth relying on: a\n"
"picture can be cached on the command line that made it, and two runs can\n"
"be compared byte for byte to see whether anything has changed.  It holds\n"
"whatever --workers is set to, so the answer never depends on how many\n"
"threads happened to read the tiles.\n"
"\n"
"It stops holding in one case, and rv says so when it happens: a tile\n"
"cache too small to hold what the view needs at once.  Every tile drawn\n"
"then evicts one still wanted, so the picture is assembled out of whichever\n"
"substitutes survived and a second run assembles a different one.  The\n"
"message names --cache, which is the remedy.\n"
"\n"
"    rv --render survey.png --size 1600x1000 --cmap magma survey.tif\n"
"    rv --render detail.png --goto 27.5S,147.5E --zoom 1 survey.tif\n"
"    rv --render compare.png --swipe 2019.tif 2024.tif\n"
"\n"
"--cmd runs anything the `:` line accepts, which is what stops --render\n"
"needing an option per feature.  Whatever the viewer can show, a script can\n"
"write out:\n"
"\n"
"    rv --render fig.png --cmd \"auto 5 95\" --cmd \"hist on\" survey.tif\n"
"    rv --render fig.png --cmd \"range 0 250\" --cmd \"bar on\" survey.tif\n"
"\n"
"--print is the other direction: it asks the viewer a question instead of\n"
"giving it an instruction, and writes the answer as text.  With --cmd and\n"
"--keys to set the view up, a program driving this one can both act and\n"
"look:\n"
"\n"
"    rv --print value --zoom 1 --cmd \"goto 27.5S 147.5E\" survey.tif\n"
"    47.4344\n"
"\n"
"Keys and questions compose, so measuring an area needs no option of\n"
"its own: put a selection up with --keys, then ask for the line it\n"
"changes.\n"
"\n"
"    rv --keys v10j20l --print status survey.rvr\n"
"    -- REGION --  2048x1024  min 6.293  mean 42.586  max 73.377\n"
"    n=16384  102.4 x 51.2 km   a z o v\n"
"\n"
"value, position and level are one answer with no sentence around them,\n"
"which is what something parsing the output wants.  A place with no value\n"
"reads as a word rather than a number -- \"nodata\" for a hole, \"--\" for\n"
"outside the raster -- so an answer can never be mistaken for a reading.\n"
"\n"
"    rv --print status ...             the whole readout line\n"
"    rv --print status ... after v     a selection's statistics\n"
"    rv --print info survey.tif        size, tiling, nodata, CRS, extent\n"
"    rv --print stats survey.tif       cache, terminal, frames\n"
"    rv --print messages ...           what the status line said and lost\n"
"\n"
"Questions are answered in the order they are asked, and after\n"
"--render has drawn.  That matters for stats, which reports on the\n"
"cache and has nothing to report until something has read from it:\n"
"\n"
"    rv --render out.png --print stats survey.rvr\n"
"    rv --print value --print stats survey.rvr\n"
"\n"
"A picture that cannot be written still lets the questions be\n"
"answered; the failure is reported afterwards.\n"
"\n"
":probe COL ROW asks about a raster position whether or not it is on\n"
"screen, so a value can be read without arranging the view around it.\n"
"\n"
"`--zoom 1` matters when a value is what is wanted: at any other scale the\n"
"readout reports the pyramid level it is drawing, which is an average of\n"
"the samples rather than one of them.  The level is always named -- L0 is\n"
"the data, L3 is not -- so a printed line never claims more than it knows.\n"
"\n"
"Asking for words means asking for an answer rather than a session, so\n"
"--print exits when it has printed.\n"
"\n"
"--help prints to standard output, so the manual is available to anything\n"
"that can run a program and read its output:\n"
"\n"
"    rv --help              the index\n"
"    rv --help motion       one topic\n"
"    rv --help all          every topic, end to end\n"
"\n"
"It is coloured for a terminal and plain for a pipe.  NO_COLOR forces\n"
"the plain form and CLICOLOR_FORCE the coloured one  (:h terminal).\n"
"\n"
"What the exit status means, since a program driving this one has\n"
"nothing else to go on:\n"
"\n"
"    0     it did what was asked\n"
"    2     the command line was wrong -- an unknown option, an unknown\n"
"          value, no dataset named\n"
"    1     the command line was fine and the work failed -- the file\n"
"          would not open, the picture would not write, a --cmd was\n"
"          refused\n"
"\n"
"--cmd and --keys differ here, deliberately.  A --cmd is an instruction:\n"
"one that fails stops the run, names itself and exits 1.  Keys are\n"
"typing, and typing something wrong is not a failure -- the complaint\n"
"goes where a complaint goes on screen, and --print messages fetches it.\n"
"\n"
"    rv --cmd \"cmap nosuch\" survey.rvr\n"
"    rv: --cmd cmap nosuch: unknown colormap: nosuch -- try gray, ...\n"
"    exit status 1\n"
"\n"
"    rv --keys :cmap nosuch<CR> --print messages survey.rvr\n"
"    unknown colormap: nosuch -- try gray, viridis, magma, turbo ...\n"
"    exit status 0\n"
"\n"
"A --cmd that answers rather than sets writes its answer there too.  The\n"
"status line is cleared before the first frame -- a startup option is not\n"
"a message -- but nothing is lost: every message is kept.\n"
"\n"
"    rv --cmd cell --print messages survey.rvr\n"
"    cell 22x43 (from the terminal)\n"},

{"formats", 1, "What it opens",
"Every one of them told apart by what is inside the file rather than by\n"
"what it is called.\n"
"\n"
".rvr is this program's own format: a dull container with a fixed\n"
"header, a level table and tiled samples.  It exists so that the viewer\n"
"could be finished before file-format complexity arrived.  mkraster makes\n"
"them, including ones far larger than memory.\n"
"\n"
"TIFF and BigTIFF, including GeoTIFF: tiled or stripped, either byte\n"
"order, 8/16/32/64-bit integer or floating point, uncompressed or\n"
"compressed with Deflate or LZW, either predictor, and the overviews GDAL\n"
"writes used as the pyramid.  Nothing was linked in to do it.\n"
"\n"
"ERS, the ER Mapper pair, which is how a great deal of radiometric\n"
"data is delivered: a text header beside a headerless binary file.  All\n"
"eight of its cell types, either byte order, any number of bands, band\n"
"interleaved by line, and the channel names -- so `I` says the third band\n"
"is thorium rather than that it is the third.\n"
"\n"
"The header is the half to open.  The samples live beside it under the\n"
"same name without the .ers, and because only one of the two files has a\n"
"name anybody recognises, it is the other one that gets left behind by a\n"
"copy.  Both mistakes are named rather than described:\n"
"\n"
"    rv: survey.ers: this is only the header -- the samples live in a\n"
"    separate file, and survey: no such file.  Copy survey alongside it\n"
"\n"
"    rv: survey: this is the data half of an ER Mapper pair -- open\n"
"    survey.ers instead, which says what these bytes are\n"
"\n"
"The same extension also names an ER Mapper *algorithm*, which is not a\n"
"raster and is refused as itself rather than as a bad file.  There is\n"
"nowhere in the format to put an overview, so a large ERS is worth\n"
"converting -- see below.\n"
"\n"
".gdb, a Geosoft Oasis montaj database, which is what a survey looks\n"
"like before anybody grids it: flight lines down one axis and channels\n"
"across the other, holding the readings as they were flown.  All three of\n"
"its compression settings are read -- None, Size and Speed -- along with\n"
"every scalar channel type, string channels, and the coordinate system it\n"
"spells out in its parameter registry.\n"
"\n"
"Nothing in one is on a grid, so opening it grids it: readings are binned\n"
"into cells at the survey's own along-line sample spacing, cells holding\n"
"more than one reading are averaged, and cells holding none take the\n"
"nearest reading within four cells.  Past that they stay empty, because\n"
"empty is what they are.  That is a quick look and a way to read values\n"
"off the lines; it is not a gridding anybody should contour, and nothing\n"
"here pretends otherwise.  I says what cell size was chosen.\n"
"\n"
"Which columns hold position comes from the file where its registry names\n"
"them, and from their names where it does not: x, easting, longitude and\n"
"the matching northings and latitudes.  Every other numeric channel\n"
"becomes a band, named, so I says the band is mag rather than that it is\n"
"the second.  Array channels -- a 256-window spectrum held in one column\n"
"-- are left out, because there is no single value in one to grid.\n"
"\n"
"A database that cannot be drawn says which kind it is:\n"
"\n"
"    rv: survey.gdb: no position channels -- it holds ramp, noise, and\n"
"    none of those is named as x/y by the file or looks like a\n"
"    coordinate.  A database has to say where its readings were taken\n"
"    before they can be drawn\n"
"\n"
"    rv: line.gdb: X and Y are the only numeric channels, so there is\n"
"    nothing to draw but the flight path\n"
"\n"
"The format is undocumented and none of this came from Geosoft.  It was\n"
"worked out by comparing files whose contents were known; docs/GDB.md\n"
"says which parts are certain and which are inference.\n"
"\n"
"Samples are read as float32 whatever they are stored as, and the file's\n"
"real type is carried alongside so the status line can say uint16 rather\n"
"than pretending.  NaN always means no value.\n"
"\n"
"A file cut short is refused rather than opened.  Every reader works out\n"
"where the data has to end and compare that with the file, and say how\n"
"much never arrived:\n"
"\n"
"    rv: survey.rvr: truncated -- 4096x4096 float32 in 5 levels needs\n"
"    85.3 MB and the file has 40.0 MB, so 45.3 MB never arrived\n"
"\n"
"This is worth refusing rather than working around.  The header and the\n"
"directory live at the front of a file and survive being cut, so a\n"
"truncated raster looks perfectly well formed; every read past the end\n"
"then fails, and a failed read is drawn as nodata.  An interrupted\n"
"download would show as a survey with a hole in it -- a claim about the\n"
"ground made out of a fact about the file.  Copy it again.\n"
"\n"
"A file that is neither is refused by what is inside it rather than by what\n"
"it is called, and the message says what it appears to be: a Surfer grid, an\n"
"ESRI ASCII grid, HDF5, a zip that wants unpacking first, or the HTML error\n"
"page a failed download leaves behind under the name of the dataset it did\n"
"not fetch.  Where converting would help, it names the command with the file\n"
"already in it.\n"
"\n"
"For a file this cannot open -- a JPEG or ZSTD GeoTIFF today -- GDAL is a\n"
"companion program, not a dependency:\n"
"\n"
"    gdal_translate -co TILED=YES -co COMPRESS=DEFLATE in.tif out.tif\n"
"    gdaladdo -r average out.tif 2 4 8 16\n"
"\n"
"The second line is worth running on anything large.  Without overviews the\n"
"viewer has to read full-resolution data to draw a zoomed-out view, and it\n"
"will be slower for it -- measurably: 149 ms against 3.8 ms on one survey.\n"},

/* Four, not one: `ternary` arrived and `t`, `te` and `ter` stopped
   naming one topic.  Vim resolves an ambiguous abbreviation by
   refusing rather than by guessing, and so does this. */
{"terminal", 4, "Terminals and graphics",
"At startup the program asks the terminal what it can do and picks a way to\n"
"draw.  An advertised capability wins over a claim about identity.\n"
"\n"
"Two questions are asked, and both are answered by the terminal itself\n"
"rather than by the environment:\n"
"\n"
"    device attributes   is Sixel offered on the way out?\n"
"    XTVERSION           what does it call itself?\n"
"\n"
"XTVERSION matters most where there is least to go on.  TERM_PROGRAM is an\n"
"environment variable, so it is inherited by every child process and says\n"
"what terminal you *were* in -- and it does not cross an ssh connection at\n"
"all.  A name that arrives in answer to a question does.  `:stats` shows\n"
"both, the terminal\'s own answer first.\n"
"\n"
"    sixel     Sixel; how Windows Terminal is driven\n"
"    iterm     the iTerm2 inline image protocol; how WezTerm is driven\n"
"    sextant   2x3 pixels per cell, in text; not everywhere\n"
"    quadrant  2x2 per cell; the fallback, drawn everywhere, and what\n"
"              mintty gets -- it implements no pixel protocol this\n"
"              program can reach\n"
"    ansi      half blocks, 1x2 per cell, exact colour\n"
"\n"
"`:gfx NAME` or `--gfx NAME` overrides the choice and is never second\n"
"guessed -- but it is checked.  If what the terminal said means the named\n"
"backend cannot draw here, the status line says so and names one that can:\n"
"\n"
"    iterm may not draw: mintty has no iTerm2 images -- :gfx quadrant\n"
"\n"
"That is a warning and not a refusal.  The evidence is a device-attributes\n"
"reply and an environment variable, and either can be wrong -- but a blank\n"
"window with a working status line looks exactly like a broken program, so\n"
"it is worth a line.  Nothing is said when the terminal answered nothing,\n"
"because silence teaches nothing.\n"
"\n"
"On Windows the output does not reach the terminal directly: it passes\n"
"through ConPTY, which understands the stream and re-emits it, dropping\n"
"sequence classes it does not handle.  Measured on the path to WezTerm,\n"
"that removes Sixel (DCS) even though the terminal implements it, and\n"
"APC with it -- which is why there is no Kitty graphics backend here at\n"
"all: it drew nothing in any terminal this program supports.  Unrecognised\n"
"OSC is forwarded, which is why the iTerm2 protocol is the one that gets\n"
"through, and why it is what WezTerm is driven with.\n"
"\n"
"Be careful reading a reply as proof the terminal sent it.  Several of\n"
"these queries are answered by ConPTY itself, from its own screen model,\n"
"without ever reaching the terminal -- the device attributes everywhere,\n"
"the pixel size under Windows Terminal, and any question about whether a\n"
"private mode is set.  Those replies come back in under a millisecond,\n"
"against fifteen to forty for one that travelled, so the time tells you\n"
"which happened.  tools/passthru.exe reports both.\n"
"\n"
"It matters for what to believe about a terminal.  mintty implements\n"
"Sixel and the attributes say it does not, because the attributes are\n"
"ConPTY's; the picture still does not draw, because the Sixel itself is\n"
"dropped on the way out.  Same outcome, different reason, and the reason\n"
"is what decides where a bug report should go.\n"
"\n"
"If no pixel protocol survives, the fallback is quadrant: 2x2 pixels per\n"
"cell, the four sharing two colours.  On colourmapped data that loss is\n"
"hard to see, and it is cheaper than half blocks rather than dearer --\n"
"74 KB and 0.49 ms a frame against 145 KB and 0.65 at the same cell grid,\n"
"because quantising a cell to two colours makes long runs where exact\n"
"per-subpixel colour makes none.\n"
"\n"
"sextant is half again as much detail, 2x3 to a cell, and is not chosen\n"
"automatically: no terminal can be asked whether it has the glyphs, and\n"
"they are not universal.  WezTerm draws them.  Windows Terminal does not,\n"
"and shows a replacement character in every cell -- so if `:gfx sextant`\n"
"gives a grid of boxes, that is what has happened, and `:gfx quadrant`\n"
"is the answer.  The quadrants are Block Elements from Unicode 1.0 and\n"
"both terminals draw them.\n"
"\n"
"ansi is the only text backend that keeps colour exactly: one cell is one\n"
"pixel wide and two tall, each with its own colour.  Worth reaching for\n"
"to tell a colour problem from a protocol problem.\n"
"\n"
"How many colours to ask for is read from COLORTERM and TERM, because\n"
"there is no query for it -- no terminal answers a question about its own\n"
"colour depth.  COLORTERM saying truecolor or 24bit means twenty-four bit;\n"
"a TERM naming 256color means the xterm palette; a TERM that mentions no\n"
"colour at all is assumed to have the sixteen every terminal has had since\n"
"the 1980s.  No TERM is the ordinary Windows console, which has done\n"
"truecolour for as long as it has understood escapes at all.\n"
"\n"
"Who the terminal says it is counts as well, because several have been\n"
"twenty-four bit for a decade and still hand a program TERM=xterm and no\n"
"COLORTERM.  mintty is the one that made this necessary: read from the\n"
"environment alone it drew a viridis ramp as three blocks of grey, teal\n"
"and yellow.  So a name -- from TERM_PROGRAM, or from the terminal's own\n"
"answer to XTVERSION, which crosses ssh where TERM_PROGRAM does not --\n"
"raises the guess to twenty-four bit for the terminals known to deserve\n"
"it.  It can only raise it, and never over :colors.\n"
"\n"
"    :col[ors]           say which is in force\n"
"    :stats              and where it came from, with everything else\n"
"    :colors true        twenty-four bit\n"
"    :colors 256         the xterm palette\n"
"    :colors 16          the basic sixteen\n"
"    rv --colors 256 survey.tif\n"
"\n"
"Worth knowing because the guess is sometimes wrong in a way that looks\n"
"like a broken program: tmux without RGB in its terminal-overrides passes\n"
"a twenty-four bit escape through mangled, and a 256-colour terminal at\n"
"the far end of an ssh session shows the wrong colour rather than none.\n"
"\n"
"At sixteen, ask for a grey colormap.  A hue ramp has nowhere to land --\n"
"viridis collapses onto four unrelated hues and the structure goes with\n"
"it -- while a grey ramp lands on the four greys the terminal has and\n"
"still reads as data.  The program says so when it detects sixteen.\n"
"\n"
"While the view is moving the picture may be drawn at half detail and\n"
"scaled back up, then redrawn sharp about a fifth of a second after the\n"
"keys stop.  A quarter of the pixels is a quarter of the colouring, a\n"
"quarter to encode and a quarter to write, which is most of what a frame\n"
"costs -- so panning stays responsive on a window where a full frame\n"
"cannot.\n"
"\n"
"It only happens where it is worth it, and worth it is measured rather\n"
"than assumed: nothing is given up until a full frame has actually taken\n"
"longer than about a fortieth of a second.  A small window, a fast\n"
"machine or a text backend never reaches that and never loses a pixel.\n"
"A single key press is not a movement either, so a tap draws sharp\n"
"straight away rather than flashing soft first.  :stats says so when it\n"
"is happening, because a picture that is soft on purpose looks exactly\n"
"like one that is soft by accident.\n"
"\n"
"    drawn 1320x709 into 2640x1419 -- half detail while moving\n"
"\n"
"All of that is about the picture, where the colour is the data.  The\n"
"manual is not: it is text, printed to standard output, and it follows\n"
"the conventions other command-line programs use.  Colour for a\n"
"terminal, plain for a pipe, so nothing has to strip escapes out of\n"
"--help.  NO_COLOR set to anything turns it off, for the people and\n"
"the terminals that colour leaves worse off rather than better.\n"
"CLICOLOR_FORCE turns it back on for when the pipe is not the end of\n"
"the line, which rv --help all | less -R is and no terminal test can\n"
"tell.  Set both and NO_COLOR wins, on the grounds that a\n"
"contradiction means one of them was inherited by accident.  Neither\n"
"touches the raster.\n"
"\n"
"If the picture looks softer than the screen can show, the cell size that\n"
"came back is wrong.  In Windows Terminal it is a nominal 10x20 whatever\n"
"font is in use -- shrink the font and the grid grows while the reported\n"
"cell does not move -- so the frame is built for a smaller window than the\n"
"real one and is then scaled up by exactly the ratio it was out by.  The\n"
"picture still fills the window and still lands where it should; only the\n"
"detail is lost.  `:cell` says what is in use, and says so when the number\n"
"is that nominal one.\n"
"\n"
"Worth knowing before reporting it anywhere: the answer is not Windows\n"
"Terminal's.  Timed from the query going out, the reply comes back in\n"
"0.1 ms, which is far too fast to have reached a terminal at all -- the\n"
"same query answered by WezTerm takes 25 to 38 ms and by mintty 15.  It is\n"
"being answered on the way out, from a screen model that has a notional\n"
"cell in it and no font.\n"
"\n"
"There is nothing to fix there, and `:cell WxH` with the real numbers makes\n"
"it worse.  The frame gets bigger, the terminal scales it by the same ratio\n"
"anyway, and the result runs off the right and the bottom of the window:\n"
"sharper, and most of the dataset no longer on screen.  Photographed both\n"
"ways to be sure.\n"
"\n"
"`:cell WxH` is for the opposite case -- a picture that does *not* fill the\n"
"window, or one drawn at the wrong shape, which means the reported cell is\n"
"wrong in a way the terminal does not compensate for.  Divide the window\'s\n"
"pixel width by its columns, and its height by its rows.\n"
"\n"
"    termcheck    an interactive check of the whole terminal layer\n"
"    passthru     what survives the pipe, measured rather than guessed\n"},

{"logging", 1, "Logging and debugging",
"Nothing can be printed while the alternate screen is up, so anything worth\n"
"knowing about a run goes to a log file instead.\n"
"\n"
"    set SCINTILLA_LOG=rv.log     (cmd)\n"
"    $env:SCINTILLA_LOG=\"rv.log\"  (PowerShell)\n"
"    rv survey.rvr\n"
"\n"
"or from inside the program:\n"
"\n"
"    :log             say where diagnostics are going, if anywhere\n"
"    :log rv.log      start writing them there\n"
"    :mes[sages]      every status message so far, scrollable\n"
"    :st[ats]         what the cache, terminal and frames are doing\n"
"\n"
"One symptom is worth naming, because it looks like a slow machine and is\n"
"not.  If the tile cache cannot hold what the viewport needs at once,\n"
"every frame drawn evicts tiles the next frame wants, they are read\n"
"again, they land again, and the viewer redraws for ever without the\n"
"picture improving -- the same picture, assembled out of different pieces\n"
"each time, at full tilt with the fan on.  rv notices and stops:\n"
"\n"
"    the cache cannot hold this view -- it will not sharpen; raise --cache MB\n"
"\n"
"Panning again clears it, because the next view may fit where that one\n"
"did not.  :stats shows the evictions that give it away: a viewport still\n"
"loading takes misses and evicts nothing, while one too big for the cache\n"
"evicts on every frame.\n"
"\n"
":stats is the screen to open first when something is slow or looks\n"
"wrong.  It says which backend was chosen and what the terminal\n"
"answered, the cell and framebuffer size, the scale and pyramid level\n"
"being drawn, how full the tile cache is and how often it is hitting,\n"
"how many tiles are still coming, and the minimum, mean and maximum of\n"
"the last thirty-two frames -- a mean on its own hides the one bad\n"
"frame, which is usually the interesting one.\n"
"\n"
"It also says where a frame went, which is the part worth having when\n"
"one is slow.  A frame is three things in a row -- colouring the\n"
"samples, encoding that into whatever the terminal speaks, and writing\n"
"the bytes -- and they are nowhere near equal.  The write is the one\n"
"nobody suspects, because it does not show up in a profiler and it is\n"
"the whole reason a big terminal cell costs so much:\n"
"\n"
"    render 9.6  encode 16.6  write 48.1   (4881 KB to the terminal)\n"
"\n"
"A pixel backend sends the whole picture every frame, so the bytes\n"
"scale with the framebuffer, and the framebuffer is the window in\n"
"cells times the cell in pixels.  A terminal reporting a 22x43 cell\n"
"over 120x34 cells is a 2640x1419 frame and about five megabytes of\n"
"writing.  If that is where the time is, a smaller font, a smaller\n"
"window, or a text backend  (:gfx sextant)  are the three things that\n"
"change it.  The same numbers go to the log for any frame over two\n"
"frame times, so a slow one can be read afterwards rather than caught\n"
"in the act.\n"
"\n"
"The status line shows one message and loses it on the next keystroke, which\n"
"is exactly the wrong behaviour for the message you did not finish reading.\n"
":messages keeps the last sixty-four and scrolls with the same keys as the\n"
"manual.  It opens at the end, where the newest are.\n"
"\n"
"The log records every command as it was typed, which is what makes a\n"
"session reproducible -- and --keys arrives as one `normal ...` line, so\n"
"a scripted run is recorded whole.  Then: what the terminal answered\n"
"when asked what it supports,\n"
"which backend was chosen and every input to that decision, what each file\n"
"turned out to be -- size, type, tiling, levels, nodata, CRS -- the geometry\n"
"of each new frame, any frame that took longer than two frame times and what\n"
"it was drawing at the time, and every status message.  Each line carries a\n"
"timestamp in milliseconds since the program started.\n"
"\n"
"When something looks wrong on screen, the log plus `:i` plus `--render` of\n"
"the same view is usually enough to tell whether the fault is in the data,\n"
"the drawing or the terminal.\n"
"\n"
"    rv --workers 0 survey.tif    read tiles on the main thread; slower,\n"
"                                 but takes threading out of the picture\n"
"    rv --render out.png ...      the same frame, without any terminal\n"},

{"agent", 5, "Driving rv from a program",
"This topic is for programs driving rv rather than for people reading\n"
"at a keyboard, which is why it is not in the topic list.  It is about\n"
"getting answers and pictures out of a program that normally draws to\n"
"a terminal, when there is no terminal to draw to.\n"
"\n"
"  The shape of a run\n"
"\n"
"Every run is one shot.  Options set a view up, rv answers what was\n"
"asked, writes what was asked for, and exits.  There is no session.\n"
"\n"
"Without --print or --render rv wants a terminal and says so rather than\n"
"drawing nothing:\n"
"\n"
"    rv: standard output is a file rather than a terminal, so there is\n"
"        nowhere to draw -- run rv in a terminal, or ask it a question\n"
"        instead: --print WHAT writes an answer and --render FILE.png\n"
"        writes a picture\n"
"\n"
"  Exit status\n"
"\n"
"    0   it did what was asked\n"
"    1   the command line was fine and the work failed: the file would\n"
"        not open, the picture would not write, a --cmd was refused\n"
"    2   the command line was wrong: an unknown option or value, or no\n"
"        dataset named\n"
"\n"
"  Setting the view up\n"
"\n"
"--cmd runs one : command before the first frame, and may be given more\n"
"than once.  Several can share one --cmd, separated by a bar.  A --cmd\n"
"that fails stops the run, names itself, and exits 1.\n"
"\n"
"    rv --cmd \"cmap magma\" --cmd \"auto 5 95\" --render fig.png survey.rvr\n"
"    rv --cmd \"cmap magma | auto 5 95\" --render fig.png survey.rvr\n"
"\n"
"    rv --cmd \"cmap nosuch\" survey.rvr\n"
"    rv: --cmd cmap nosuch: unknown colormap: nosuch -- try gray, viridis\n"
"    exit status 1\n"
"\n"
"--keys presses keys instead.  Typing something wrong is not a failure:\n"
"the complaint goes where a complaint goes, and --print messages fetches\n"
"it afterwards.\n"
"\n"
"    rv --keys 10j5l --render fig.png survey.rvr\n"
"    rv --keys xv8l6j --print status survey.rvr\n"
"\n"
"  Asking\n"
"\n"
"--print writes one answer to standard output.  It may be given more than\n"
"once, the answers come in the order asked, and they come after --render\n"
"has drawn.\n"
"\n"
"    value      one number, or a word: nodata, or -- for outside\n"
"    position   two numbers, in the file own units\n"
"    level      the pyramid level drawn; 0 is the data itself\n"
"    status     the whole readout line\n"
"    info       size, tiling, nodata, CRS, extent\n"
"    stats      cache, terminal, frames\n"
"    messages   what the status line said and lost\n"
"\n"
"    rv --zoom 1 --cmd \"goto 602400 6897600\" --print value survey.rvr\n"
"    36.9316\n"
"\n"
"    rv --zoom 1 --cmd \"goto 602400 6897600\" --print position survey.rvr\n"
"    602400.00 6897600.00\n"
"\n"
"    rv --zoom 1 --cmd \"goto 0 0\" --print value survey.rvr\n"
"    nodata\n"
"\n"
"value, position and level are one answer with no sentence around them,\n"
"which is what something parsing the output wants.  A place with no value\n"
"reads as a word rather than a number, so an answer can never be mistaken\n"
"for a reading.\n"
"\n"
"  Drawing\n"
"\n"
"    rv --render out.png --size 1600x1000 survey.rvr\n"
"\n"
"The same command line writes the same bytes, whatever --workers is set\n"
"to.  So a picture can be cached on the command line that made it, and\n"
"two runs compared byte for byte to see whether anything changed.  The\n"
"one exception says so on standard error: a tile cache too small to hold\n"
"the view never settles, and a larger --cache is the remedy.\n"
"\n"
"  Reading a value rather than an average\n"
"\n"
"--zoom 1 matters whenever a value is wanted.  At any other scale the\n"
"readout comes from a pyramid level, which is an average of samples\n"
"rather than one of them.  The level is always named, so a printed line\n"
"never claims more than it knows.\n"
"\n"
"    rv --zoom 1 --cmd \"probe 100 200\" --print value --print level survey.rvr\n"
"\n"
":probe COL ROW asks about a raster position whether or not it is on\n"
"screen, so a value can be read without arranging the view around it.\n"
"\n"
"  Recipes\n"
"\n"
"A figure with a stretch and a colour bar:\n"
"\n"
"    rv --render fig.png --cmd \"cmap magma | auto 5 95 | bar on\" survey.rvr\n"
"\n"
"Two dates, split by a line or subtracted:\n"
"\n"
"    rv --render change.png --swipe 2019.tif 2024.tif\n"
"    rv --render change.png --diff 2019.tif 2024.tif\n"
"\n"
"A radiometric ternary from three channels:\n"
"\n"
"    rv --render tern.png --ternary k.rvr th.rvr u.rvr\n"
"\n"
"Shaded relief, lit from the northwest:\n"
"\n"
"    rv --render sun.png --cmd \"hillshade grey | hillshade az 315\" survey.rvr\n"
"\n"
"Contours over the colours, every fifth line heavier:\n"
"\n"
"    rv --render c.png --cmd \"contour 10 | contour index 5\" survey.rvr\n"
"\n"
"A labelled grid in the file own units:\n"
"\n"
"    rv --render g.png --cmd \"grid 20000 | grid labels\" survey.rvr\n"
"\n"
"The statistics of a rectangle, with no picture at all:\n"
"\n"
"    rv --keys v10j20l --print status survey.rvr\n"
"\n"
"Everything the file says about itself:\n"
"\n"
"    rv --print info survey.tif\n"
"\n"
"Where a frame went, for every frame rather than the slow ones:\n"
"\n"
"    set SCINTILLA_LOG=rv.log\n"
"    set SCINTILLA_FRAME_LOG_MS=0\n"
"\n"
"  What catches programs out\n"
"\n"
"A file is recognised by what is inside it and not by its name.  An .rvr\n"
"called .tif opens; a text file called .rvr is refused, and the refusal\n"
"says what it looks like instead.\n"
"\n"
"A dataset with no coordinate system says so rather than inventing one,\n"
"and a position outside the raster prints two dashes rather than a\n"
"number.\n"
"\n"
"--print stats reports on the cache and the frames, and has nothing to\n"
"report until something has been drawn.  Ask for a picture first, or\n"
"expect zeros.\n"
"\n"
"--colors applies to the text backends only.  A pixel backend sends real\n"
"colour whatever it is set to.\n"
"\n"
"The status line sheds fields to fit the window it is drawn in.  Ask for\n"
"--print status, which composes at full width, rather than reading a\n"
"photograph of a terminal.\n"
"\n"
"Messages are kept even when the status line has moved on, so a run that\n"
"did something surprising can be asked what it said:\n"
"\n"
"    rv --keys :cmap nosuch --print messages survey.rvr\n"
"\n"
"  Every command\n"
"\n"
"@COMMANDS@\n"
"  Every key\n"
"\n"
"@KEYS@\n", 1},
};

/* ------------------------------------------------------------- resolving */

static int prefix_of(const char *typed, const char *name)
{
    while (*typed) {
        if (*typed != *name) return 0;
        typed++;
        name++;
    }
    return 1;
}

/* One rule, used for commands and for topics: an exact name wins, otherwise
   a prefix at least `least` characters long that matches exactly one thing.
   The two tables are different types with the same two leading fields, so the
   offsets are passed in rather than assumed -- it is a little clerical, and
   it is what keeps one rule instead of two copies that drift. */
static int resolve(const char *typed, const void *base, size_t stride, int n,
                   size_t name_off, size_t least_off,
                   const char **amb, int *namb, int maxamb)
{
    int    i, found = -1, count = 0;
    size_t len = strlen(typed);

    if (namb) *namb = 0;
    if (!len) return -1;

    for (i = 0; i < n; i++) {
        const char *row   = (const char *)base + (size_t)i * stride;
        const char *name  = *(const char *const *)(row + name_off);
        int         least = *(const int *)(row + least_off);

        if (strcmp(typed, name) == 0) {
            if (namb) *namb = 0;
            return i;
        }
        if ((int)len >= least && prefix_of(typed, name)) {
            if (amb && count < maxamb) amb[count] = name;
            found = i;
            count++;
        }
    }
    if (count == 1) {
        if (namb) *namb = 1;
        return found;
    }

    /* Nothing qualified, or several did.  Either way the caller is about to
       tell the user off, and "unknown command: ba" is a worse thing to say
       than "ba is ambiguous: bar, band" -- so when the typed text is too
       short for anything, gather what it is short *of*. */
    if (count == 0) {
        for (i = 0; i < n; i++) {
            const char *row  = (const char *)base + (size_t)i * stride;
            const char *name = *(const char *const *)(row + name_off);

            if (!prefix_of(typed, name)) continue;
            if (amb && count < maxamb) amb[count] = name;
            count++;
        }
    }
    if (namb) *namb = count;
    return -1;
}

const sc_cmd_doc *sc_cmd_table(int *n)
{
    if (n) *n = (int)(sizeof CMDS / sizeof CMDS[0]);
    return CMDS;
}

const sc_help_topic *sc_help_table(int *n)
{
    if (n) *n = (int)(sizeof TOPICS / sizeof TOPICS[0]);
    return TOPICS;
}

const sc_key_doc *sc_key_table(int *n)
{
    if (n) *n = (int)(sizeof KEYS / sizeof KEYS[0]);
    return KEYS;
}

const sc_cmd_doc *sc_cmd_resolve(const char *verb, const char **amb,
                                 int *namb, int maxamb)
{
    int i = resolve(verb, CMDS, sizeof CMDS[0],
                    (int)(sizeof CMDS / sizeof CMDS[0]),
                    offsetof(sc_cmd_doc, name), offsetof(sc_cmd_doc, least),
                    amb, namb, maxamb);
    return i < 0 ? NULL : &CMDS[i];
}

void sc_help_ambiguity(char *out, int outsz, const char *typed,
                       const char **amb, int namb)
{
    int i, k;

    if (outsz < 1) return;
    k = snprintf(out, (size_t)outsz, "%s is ambiguous: ", typed);
    if (k < 0 || k >= outsz) { out[outsz - 1] = 0; return; }
    for (i = 0; i < namb && k < outsz - 1; i++)
        k += snprintf(out + k, (size_t)(outsz - k), "%s%s",
                      i ? ", " : "", amb[i]);
}

const sc_help_topic *sc_help_resolve(const char *name, const char **amb,
                                     int *namb, int maxamb)
{
    int i = resolve(name, TOPICS, sizeof TOPICS[0],
                    (int)(sizeof TOPICS / sizeof TOPICS[0]),
                    offsetof(sc_help_topic, name),
                    offsetof(sc_help_topic, least),
                    amb, namb, maxamb);
    return i < 0 ? NULL : &TOPICS[i];
}

int sc_cmd_complete(char *buf, int bufsz, const char **amb, int maxamb)
{
    int    i, n = (int)(sizeof CMDS / sizeof CMDS[0]), count = 0;
    size_t len = strlen(buf), common = 0;
    const char *first = NULL;

    for (i = 0; i < n; i++) {
        if (!prefix_of(buf, CMDS[i].name)) continue;
        if (amb && count < maxamb) amb[count] = CMDS[i].name;
        if (!first) {
            first = CMDS[i].name;
            common = strlen(first);
        } else {
            size_t k = 0;
            while (k < common && first[k] && CMDS[i].name[k] == first[k]) k++;
            common = k;
        }
        count++;
    }
    if (count == 0) return 0;

    /* Extend to the longest common prefix.  With one candidate that is the
       whole name; with several it is as far as they agree, which is what a
       second Tab has to work with. */
    if (common > len && (int)common < bufsz - 1) {
        memcpy(buf, first, common);
        buf[common] = 0;
    }
    return count;
}

/* ------------------------------------------------------------- rendering */

void sc_help_render_keys(sc_buf *out)
{
    int i, n;
    const sc_key_doc *k = sc_key_table(&n);

    for (i = 0; i < n; i++)
        sc_buf_printf(out, "    %-12s %s\n", k[i].keys, k[i].summary);
}

void sc_help_render_commands(sc_buf *out)
{
    int i, n;
    const sc_cmd_doc *c = sc_cmd_table(&n);

    for (i = 0; i < n; i++) {
        char spelled[48];
        int  len = (int)strlen(c[i].name);

        /* :ba[nd] -- the part that may be left off shown in brackets, which
           is how vim's own help spells an abbreviation. */
        if (c[i].least >= len)
            snprintf(spelled, sizeof spelled, ":%s", c[i].name);
        else
            snprintf(spelled, sizeof spelled, ":%.*s[%s]", c[i].least,
                     c[i].name, c[i].name + c[i].least);

        sc_buf_printf(out, "    %-14s %-13s %s\n", spelled, c[i].args,
                      c[i].summary);
        if (c[i].example)
            sc_buf_printf(out, "    %-14s %s\n", "", c[i].example);
    }
}

void sc_help_render_index(sc_buf *out, int for_panel)
{
    int i, n;
    const sc_help_topic *t = sc_help_table(&n);

    sc_buf_printf(out, "  scintilla -- a terminal raster viewer\n\n");
    if (for_panel) {
        sc_buf_printf(out, "  :h TOPIC   opens one of these; the letters "
                           "before\n             the bracket are enough\n\n");
    } else {
        /* Printed into a shell rather than drawn in a panel, so it says how
           to run the program and how to read a topic from out here.  It used
           to say "q or Escape closes this", to somebody with nothing open. */
        sc_buf_printf(out, "      rv [options] FILE...\n\n");
        sc_buf_printf(out, "  rv --help TOPIC   prints one of these; the "
                           "letters before\n                    the bracket "
                           "are enough\n\n");
    }
    for (i = 0; i < n; i++) {
        char spelled[40];
        int  len = (int)strlen(t[i].name);

        if (t[i].hidden) continue;
        if (t[i].least >= len)
            snprintf(spelled, sizeof spelled, "%s", t[i].name);
        else
            snprintf(spelled, sizeof spelled, "%.*s[%s]", t[i].least,
                     t[i].name, t[i].name + t[i].least);
        sc_buf_printf(out, "    %-14s %s\n", spelled, t[i].title);
    }
    if (for_panel)
        sc_buf_printf(out, "\n  q or Escape closes this.  j k scroll, "
                           "Ctrl-F Ctrl-B page.\n");
    else
        sc_buf_printf(out, "\n  rv --help all prints every topic at once.  "
                           "Inside the viewer, :h\n  opens this list and "
                           ":h TOPIC opens one.\n");
        /* Said out here and not in the panel.  Somebody reading the manual
           at a keyboard is looking for how to move around a raster; a
           program running --help from a shell is looking for how to be
           driven, and this is the one line that tells it where that is. */
        sc_buf_printf(out, "\n  rv --help agent   a reference for programs "
                           "driving rv, with examples\n");
}

/* Bodies carry @KEYS@ and @COMMANDS@ where a generated table belongs, so the
   prose and the table cannot disagree about what exists. */
void sc_help_render(const sc_help_topic *t, sc_buf *out)
{
    const char *p = t->body;

    sc_buf_printf(out, "  %s\n\n", t->title);

    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t      len = nl ? (size_t)(nl - p) : strlen(p);

        if (len == 6 && memcmp(p, "@KEYS@", 6) == 0) {
            sc_help_render_keys(out);
        } else if (len == 10 && memcmp(p, "@COMMANDS@", 10) == 0) {
            sc_help_render_commands(out);
        } else if (len == 0) {
            sc_buf_printf(out, "\n");    /* no indent on a blank line */
        } else {
            sc_buf_printf(out, "  %.*s\n", (int)len, p);
        }
        if (!nl) break;
        p = nl + 1;
    }
}

/* ------------------------------------------------------------- colouring */

/* Four hues, not four greys.  The manual is read by somebody hunting for a
   key they half remember, and the eye finds a colour before it reads a word.
 *
 * Chosen to stay legible on a dark background, which is what a terminal
 * running a raster viewer is, and to be distinguishable from each other by
 * hue alone rather than by brightness -- brightness is what a colour-blind
 * reader has least of, and what a badly configured palette flattens first. */
static const uint8_t C_TITLE[3] = { 255, 198,  92 };   /* amber   */
static const uint8_t C_KEY[3]   = { 138, 226, 138 };   /* green   */
static const uint8_t C_CMD[3]   = { 124, 190, 255 };   /* blue    */
static const uint8_t C_ARG[3]   = { 224, 160, 224 };   /* magenta */

/* Every character an upper-case letter or a digit or one of the few
   punctuation marks a placeholder uses.  FILE.png is one; "The" is not. */
static int all_upper(const char *s, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        char c = s[i];
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '.' || c == '_' || c == '[' || c == ']' || c == '|')
            continue;
        return 0;
    }
    return 1;
}

static void ink(sc_buf *out, const uint8_t c[3], int colour)
{
    if (colour) sc_term_fg(out, c[0], c[1], c[2]);
}

static void ink_off(sc_buf *out, int colour)
{
    if (colour) sc_term_reset_style(out);
}

static size_t token_end(const char *line, size_t len, size_t i)
{
    while (i < len && line[i] != ' ' && line[i] != ',' && line[i] != ';' &&
           line[i] != ')' && line[i] != '"')
        i++;
    return i;
}

void sc_help_write_line(sc_buf *out, const char *line, size_t len,
                        int title, int colour)
{
    size_t i = 0, indent = 0, term_end = 0;

    if (title) {
        ink(out, C_TITLE, colour);
        sc_buf_append(out, line, len);
        ink_off(out, colour);
        return;
    }

    while (indent < len && line[indent] == ' ') indent++;

    /* An indented line is an example or a table row: what stands before two
       or more spaces is the thing being named, and gets the colour of its
       kind.  This is what puts the generated key and command tables in their
       own colours without either table knowing about colour. */
    if (indent >= 4 && indent < len) {
        size_t j = indent;
        int    found = 0;

        while (j + 1 < len) {
            if (line[j] == ' ' && line[j + 1] == ' ') { found = 1; break; }
            j++;
        }
        /* Both conditions earn their place.  Without `found`, a line with no
           run of spaces in it -- a wrapped continuation, or a parenthesis --
           has its whole length treated as the thing being named and comes out
           entirely in the key colour.  Without the width limit, a long first
           column swallows the sentence after it. */
        if (found && j - indent <= 24) term_end = j;
    }

    while (i < len) {
        size_t j;

        if (line[i] == ' ') { sc_buf_append(out, line + i, 1); i++; continue; }

        /* Backticks already mark keys in the prose; they are markup, so they
           are consumed rather than shown. */
        if (line[i] == '`') {
            size_t close = i + 1;
            while (close < len && line[close] != '`') close++;
            if (close < len) {
                ink(out, C_KEY, colour);
                sc_buf_append(out, line + i + 1, close - i - 1);
                ink_off(out, colour);
                i = close + 1;
                continue;
            }
        }

        j = token_end(line, len, i);
        /* A separator is its own token of one character.  Without this the
           scanner stops dead on the first comma in the manual: token_end
           returns where it started, nothing is written, and nothing
           advances. */
        if (j == i) {
            ink_off(out, colour);
            sc_buf_append(out, line + i, 1);
            i++;
            continue;
        }

        if (line[i] == ':' && j > i + 1) {
            ink(out, C_CMD, colour);
        } else if (i + 1 < len && line[i] == '-' && line[i + 1] == '-' &&
                   j > i + 2) {
            ink(out, C_CMD, colour);
        } else if (term_end && i < term_end) {
            /* The named thing in a table row: a command if it looks like
               one, a key otherwise. */
            ink(out, C_KEY, colour);
        } else if (j > i && line[i] >= 'A' && line[i] <= 'Z' &&
                   j - i > 1 && all_upper(line + i, j - i)) {
            /* FILE.png, WHAT, COL ROW: the placeholders in a usage line. */
            ink(out, C_ARG, colour);
        } else {
            ink_off(out, colour);
        }

        sc_buf_append(out, line + i, j - i);
        ink_off(out, colour);
        i = j;
    }
}
