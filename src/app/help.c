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
   surprising somebody a month later.
 *
   Where several commands share a front, the shared letters belong to one of
   them, chosen: the resolver only offers a command once the typed length
   reaches its own least, so :b is bar because bar says 1 and band says 3 --
   precedence by the more used command, not refusal.  Every single letter
   that begins any command resolves to something. */
static const gty_cmd_doc CMDS[] = {
{"help",  1, "[TOPIC]",     "the manual: a topic, or what mentions a word",
                            ":h motion"},
{"quit",  1, "[!]",         "leave; ! discards an unwritten session",
                            ":q"},
{"write", 1, "[FILE]",      "the session; FILE.png, the picture",
                            ":w day2.geotty"},
{"wq",    2, "[FILE]",      "write the session and leave  (:h session)",
                            ":wq day2.geotty"},
{"info",  1, "",            "everything the file says about itself",
                            ":i"},
{"next",  1, "",            "show the next open dataset",             ":n"},
{"prev",  1, "",            "show the previous open dataset",         ":p"},
{"ds",    1, "N|NAME|#",    "show dataset N, the one called NAME, or #",
                            ":ds2"},
{"open",  1, "FILE",        "open another dataset and show it",
                            ":o survey2.tif"},
{"close", 2, "",            "close the one being shown",              ":cl"},
{"edit",  1, "FILE",        "a new buffer from a file -- vim's :e",
                            ":e day2.geotty"},
{"buffer", 2, "N|NAME|next|prev|#", "switch buffer -- B flips  (:h buffers)",
                            ":bu2"},
{"ls",    2, "",            "the buffer list",                        ":ls"},
{"bdelete", 2, "[!]",       "close this buffer; ! discards its session",
                            ":bd"},
{"spread", 2, "[NAME]",     "how the range is spread over the colors",
                            ":spread equal"},
{"undo",  1, "[N]",         "put back what the last key or command changed",
                            ":undo"},
{"redo",  3, "[N]",         "do again what undo put back",            ":redo"},
{"range", 1, "[MIN MAX]",   "set the color range by value",
                            ":range 0 250"},
{"auto",  1, "[LOW HIGH]",  "stretch to percentiles of what is visible",
                            ":auto 2 98"},
{"zoom",  1, "[SCALE|N:1]", "raster samples per screen pixel",
                            ":zoom 3:1"},
{"swipe", 1, "[on|off|F]",  "compare two datasets across a line",
                            ":swipe 0.5"},
{"blink", 2, "[on|off|SECS]", "two datasets taking turns in place -- f",
                            ":blink 0.3"},
{"diff",  2, "[on|off]",    "show one dataset minus the next",        ":diff"},
{"ternary", 1, "[on|off]",  "three datasets as one color image",
                            ":ter on"},
{"rgb",   3, "[on|off]",    "three bands as red, green and blue",
                            ":rgb on"},
{"layers", 2, "[SETTING]",  "every dataset drawn, stacked  (:h layers)",
                            ":la on"},
{"hillshade", 3, "[on|off|gray]",
                            "light the surface from a low sun -- s",
                            ":hil az 45"},
{"goto",  1, "X Y",         "center on a position, degrees or file units",
                            ":goto 27.3S 147.3E"},
{"gfx",   2, "[BACKEND]",   "which backend draws; auto goes back to the\n                             chosen one",
                            ":gfx quadrant"},
{"full",  2, "",            "color range back to the dataset's own",
                            ":full"},
{"fit",   1, "",            "frame the whole dataset",                ":fit"},
{"colors", 3, "[true|256|16]", "how many colors to ask the terminal for",
                            ":col 256"},
{"cmap",  1, "[NAME]",      "colormap by name -- c cycles  (:h display)",
                            ":cmap viridis"},
{"crs",   2, "[latlon|file]", "the file's system, or the readout's",
                            ":crs latlon"},
/* Three, not two: swipe got here first and owns s and sw.  Same rule the
   contour/contrast pair below follows -- the resolver offers a command only
   once the typed length reaches that command's own minimum, so :swa takes
   this and leaves :s and :sw meaning swipe. */
{"swapxy", 3, "",           "x and y the other way round  (:h formats)",
                            ":swapxy"},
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
{"bar",   1, "[on|off]",    "the color scale down the side",
                            ":nobar"},
{"border", 2, "[on|off]",  "the white line round the data and its holes",
                            ":bo off"},
{"hist",  2, "[on|off]",    "the distribution of what is on screen",  ":hist"},
{"curve", 2, "[on|off]",   "every band's value under the readout -- P",
                            ":curve"},
{"wiggle", 2, "[on|off|PCT]", "survey lines drawn as traces -- W",
                            ":wiggle 20"},
{"band",  3, "N|NAME|next|prev",
                            "band of a multi-band file -- Ctrl-N/P",
                            ":ban next"},
{"line",  2, "[on|off|X0 Y0 X1 Y1]", "the selection line -- V  (:h region)",
                            ":li on"},
{"log",   1, "[FILE]",      "where diagnostics go, or start writing them",
                            ":log geotty.log"},
{"mode",  2, "[NAME]",      "what the keys mean; r, L, v and V enter them",
                            ":mode look"},
{"syntax", 2, "[KIND]",    "survey kind: radiometric, magnetic, gravity",
                            ":sy magnetic"},
{"messages", 2, "",        "every status message so far, scrollable",
                            ":mes"},
{"stats", 2, "",           "what the cache and the terminal are doing",
                            ":st"},

/* The long forms.  Each is the key beside it, spelled out: same behavior,
   two spellings, one implementation.  A script and a reader get the sentence;
   the hands get the letter. */
{"normal", 2, "KEYS",      "run a key sequence as though it were typed",
                            ":nor 10jv5l5ja"},
{"pan",   2, "DIR [N]",    "left, down, up or right -- h j k l",
                            ":pa right 10"},
{"invert", 3, "[on|off]",  "invert the colormap -- i",       ":inv"},
{"contrast", 3, "WHAT [N]", "narrow, widen, down or up -- [ ] { }",
                            ":con narrow 3"},
{"mark",  1, "KEY",        "set a mark here -- m{key}",      ":m a"},
{"jump",  1, "KEY",        "go to a mark -- '{key}",         ":j a"},
{"marks", 5, "",           "where the marks are",            ":marks"},
{"region", 2, "[on|off|X0 Y0 X1 Y1]", "the selection box -- v",
                            ":re 500000 7000000 520000 6980000"},
{"probe", 3, "center|COL ROW", "where the value readout points -- x",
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
/* No check keeps this table honest, and that is a decision rather than an
 * oversight.
 *
 * check.ps1 compares the CMDS table against every strcmp(verb, "...") in
 * app.c, which works because a command is a lowercase name in both places.
 * A key is not: this table documents groups -- "h j k l", "Ctrl-F/B",
 * "m{key}", "[  ]" -- and app.c dispatches single characters across several
 * switches, only one of which holds keys a user is told about.  A checker
 * would have to parse the prose in the left column and know which switch is
 * which, and the comment on the command check says what that is worth: "a
 * checker whose inputs are wrong is worse than none, because it fails loudly
 * at something that is not a fault."
 *
 * So it is checked by hand instead, and last was on 26 August 2026: all
 * thirty-eight cases in handle_char map to an entry here, with f and n
 * arriving as Ctrl-F and Ctrl-N and g as gg.  If a key is added, add its
 * row; nothing else will notice.
 */
static const gty_key_doc KEYS[] = {
{"h j k l",     "pan one step; the arrow keys do the same"},
{"5j  12l",     "a count repeats a motion"},
{".",           "repeat the last action; a count on the . wins"},
{"Ctrl-F/B",    "one page down or up; PgDn/PgUp and shift-arrow too"},
{"Ctrl-N/P",    "next, previous band of a multi-band dataset"},
{"''",          "back to where you were before the last jump"},
{"L",           "look mode: hjkl work the color range"},
{"u",           "undo the last thing that changed the picture"},
{"Ctrl-R",      "redo it"},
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
{"s",           "hillshade: off, into the colors, alone in gray"},
{"S",           "turn the light 45 degrees; 2S turns it 90"},
{"b",           "the color scale on or off"},
{"d",           "the distribution of the values on screen"},
{"I",           "everything the file says about itself"},
{"p",           "position in degrees, or the file's own coordinates"},
{"x",           "put the value readout back on the center"},
{"v",           "select a box to act on         (:h region)"},
{"V",           "select a line, and profile along it"},
{"tab",         "next dataset; shift-tab for the previous"},
{"r",           "reorder: j and k carry the layer through the stack"},
{"B",           "the alternate buffer; 2B is buffer 2  (:h buffers)"},
{"w",           "swipe: two datasets split by a line"},
{"<  >",        "move the swipe line"},
{"f",           "blink: two datasets taking turns in place"},
{"P",           "a curve of every band's value under the readout"},
{"W",           "flight lines drawn as traces, like a seismogram"},
{"?",           "says where the manual is; :h opens it"},
{":",           "the command line"},
{"Ctrl-L",      "redraw"},
{"q",           "close what is open; :q quits"},
};

/* -------------------------------------------------------------- options */

/* Ordered as the options topic lists them, so a reader comparing the two is
   comparing like with like. */
static const gty_opt_doc OPTS[] = {
    { "--band",    1 },
    { "--cmap",    1 },
    { "--syntax",  1 },
    { "--colors",  1 },
    { "--zoom",    1 },
    { "--goto",    1 },
    { "--swipe",   0 },
    { "--diff",    0 },
    { "--ternary", 0 },
    { "--rgb",     0 },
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

const gty_opt_doc *gty_option_table(int *n)
{
    *n = (int)(sizeof OPTS / sizeof OPTS[0]);
    return OPTS;
}

/* --------------------------------------------------------------- topics */

static const gty_help_topic TOPICS[] = {
{"intro", 3, "What this is",
"geotty shows spatial data in a terminal -- grids, and the points and lines\n"
"of a survey before anybody gridded it -- and tries to make looking at\n"
"it fast and quiet.  It is keyboard-first: the mouse works, but nothing\n"
"needs it.\n"
"\n"
"The model is small enough to hold in your head.  A dataset is a grid of\n"
"samples with a position on the ground.  A view is a window onto that grid:\n"
"a center, and a scale in raster samples per screen pixel.  Everything you\n"
"press moves the view, changes how values become colors, or asks a\n"
"question about what is under the cursor.\n"
"\n"
"Nothing is ever loaded whole.  A 21 GB file opens as fast as a small one,\n"
"because only the tiles the view needs are read, on a background thread, and\n"
"a coarse version from the overview pyramid is shown until they land.\n"
"\n"
"    :h tutor      a first lesson, to do rather than read\n"
"    :h keys       every key\n"
"    :h commands   every command\n"
"    :h options    every command-line option\n"
"    :h shell      working with other programs\n"},

{"tutor", 2, "A first lesson",
"A lesson to do rather than to read.  Open any grid or survey of your own\n"
"and keep this beside it:\n"
"\n"
"    geotty survey.tif\n"
"\n"
"Nothing here can change the file, because nothing in geotty can  (:h\n"
"limits).  Each step says what to press and what you should see; the\n"
"topic named at the end of a step is where to go when you do not see it.\n"
"\n"
"  1  Moving\n"
"\n"
"    l l l       pan right, a tenth of the window at a time\n"
"    10j         a count: ten steps down, which is one whole screen\n"
"    .           the last action again\n"
"    =  -        zoom in, zoom out\n"
"    G           1:1, one sample to one screen pixel\n"
"    gg          the whole dataset again, however lost you are\n"
"\n"
"The line at the foot of the screen follows you: the value under the\n"
"center, its column and row, where that is on the ground, and the scale.\n"
"Move the mouse over the picture and it reads from there instead; x puts\n"
"it back on the center.  (:h motion  :h inspect)\n"
"\n"
"  2  Color\n"
"\n"
"    c  C        the next colormap, and the one before\n"
"    b           the color scale, so the colors have numbers on them\n"
"    a           stretch the colors to what is on screen\n"
"    A           back to the dataset's whole range\n"
"    [  ]        narrow the range, widen it\n"
"    {  }        slide it down, up\n"
"    d           the distribution of what is on screen\n"
"\n"
"a is the one to keep.  Zoom into somewhere that looks flat and press it:\n"
"the range that was spread over the whole survey is now spent on what you\n"
"are looking at.  (:h display)\n"
"\n"
"  3  Selecting, then acting\n"
"\n"
"    v           start a box at the readout\n"
"    5l 5j       size it; the status line now measures what is inside\n"
"    a           stretch the colors to the box, not to the screen\n"
"    z           zoom to it\n"
"    Escape      let it go\n"
"\n"
"    V           a line instead, with its profile drawn along the top\n"
"\n"
"Select, then operate: every key you already know means the same thing,\n"
"aimed at the selection.  (:h region)\n"
"\n"
"  4  Coming back\n"
"\n"
"    ma          mark this place and this zoom as a\n"
"    gg          go somewhere else\n"
"    'a          and back\n"
"    ''          flick between the last two places\n"
"    u           undo the last thing that changed the picture\n"
"    Ctrl-R      redo it\n"
"\n"
"(:h marks  :h undo)\n"
"\n"
"  5  The command line\n"
"\n"
"    :cmap magma         a colormap by name\n"
"    :c vi<Tab>          abbreviations, and Tab finishes the word\n"
"    :range 0 250        the color range by value\n"
"    :full               and the dataset's own range again\n"
"    :zoom 3:1           three screen pixels to a sample\n"
"    :contour            contour lines; :contour off removes them\n"
"    :h contour          the manual, at one topic\n"
"    :h stretch          or at any word you can think of\n"
"\n"
"Every key is also a command and every command can be typed, which is\n"
"what makes what you did by hand repeatable.  (:h commands  :h language)\n"
"\n"
"  6  What the file is\n"
"\n"
"    I           everything it says about itself\n"
"    j k         move the cursor through that panel\n"
"    y           copy the line under it to the clipboard\n"
"    q           close the panel\n"
"    p           positions in degrees, and back to the file's units\n"
"\n"
"(:h inspect  :h crs)\n"
"\n"
"  7  More than one\n"
"\n"
"    geotty 2019.tif 2024.tif\n"
"\n"
"    tab         the other dataset, over the same ground at the same scale\n"
"    w           both at once, split by a line; < and > move the line\n"
"    f           each in turn, in the same place; f again stops\n"
"    :diff       one minus the other\n"
"\n"
"(:h datasets  :h layers  :h ternary)\n"
"\n"
"  8  Leaving, and finding it again\n"
"\n"
"    :w day2.geotty  write the arrangement -- paths and settings, no data\n"
"    :q          leave\n"
"\n"
"    geotty day2.geotty\n"
"\n"
"and you are where you were.  The file is plain text, a list of the\n"
"commands above, so it can be read and edited like any other.\n"
"(:h session)\n"
"\n"
"  9  Without the keyboard\n"
"\n"
"    geotty --render fig.png --cmap magma survey.tif\n"
"    geotty --zoom 1 --print value survey.tif\n"
"\n"
"The first writes the picture you would have seen; the second answers a\n"
"question and exits.  From there geotty is one stage in a pipeline, and the\n"
"other stages are whatever programs you already use.  (:h shell)\n"
"\n"
"That is all of it.  :h lists the topics -- j to a row and Enter opens\n"
"it, Ctrl-O comes back, and / finds a word in whatever you are\n"
"reading -- and :h keys is the card to keep open until your hands\n"
"know it.\n"},

{"keys", 1, "Keys",
"Every binding, with the rule they follow underneath.\n"
"\n"
"@KEYS@\n"
"Shift changes what a key does; it never means the same thing with a bigger\n"
"number in it.  That is why there is no H, J or K: distance is a count,\n"
"10j, and `.` repeats -- and L is taken, but for look mode, not for a\n"
"bigger l.  Where shift is bound it does something else --  c\n"
"and C go opposite ways through the colormaps, a and A are two different\n"
"ways to choose a contrast range, and shift-arrow moves by a page, which is\n"
"a unit rather than a multiple.\n"
"\n"
"q closes whatever is open -- a panel, a selection -- and does not\n"
"leave.  :q does that, spelled out -- and asks first if the arrangement\n"
"has changed since it was written, because the arrangement is the one\n"
"thing here worth keeping: :w writes it as a session, :q! leaves\n"
"without it (:h session).  Ctrl-C still works, being the terminal's\n"
"way out rather than this program's.\n"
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
"the image, and the center of the view otherwise.\n"
"\n"
"gg frames the whole dataset; so does Home.  G goes to 1:1, one raster\n"
"sample per screen pixel, which is the scale at which you are seeing the\n"
"real data rather than a resampling of it.\n"
"\n"
"The status line names the scale the way everybody writes one: 4:1 is four\n"
"screen pixels to a sample, 1:44.5 is forty-four samples to a pixel.  The\n"
"first number is worth a glance when magnified.  A whole one -- 2:1, 3:1,\n"
"4:1 -- draws every sample exactly the same size; anything else cannot,\n"
"and gives some samples a pixel more than their neighbors in proportion\n"
"to the fraction.  1.41:1 is the worst there is and 2:1 is perfect, and\n"
"they are one press of = apart.  :zoom takes that form too, so :zoom 2:1\n"
"lands on it exactly and :zoom 3:1 is a third, which is not a number\n"
"anybody types accurately.  Which N draws every sample the same size\n"
"depends on the shape of a subpixel; :gfx says the one for yours.\n"
"\n"
"The view is bounded: pan as far as you like and the dataset stays at least\n"
"partly on screen.  Zooming out stops once the dataset is an eighth of the\n"
"window, because a speck in the middle of an empty screen helps nobody.\n"
"\n"
"    :goto 27.3S 147.3E     center on a position in degrees\n"
"    :goto 512300 7233100   or in the file's own coordinates\n"
"    :zoom 1                the same scale G gives\n"
"    :zoom 3:1              three screen pixels to a sample\n"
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
"an intention is not a useful thing for a program to do.\n"
"\n"
"See also  :h motion  :h keys\n"},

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
"as long as the program does, and a session keeps them  (:h session).\n"
"\n"
"Any printable key can name a mark, which is more than anyone uses.  A mark\n"
"that has not been set says so rather than jumping somewhere arbitrary.\n"
"\n"
":marks lists them, with where each one is and how far in it was left.\n"
"That is the question an hour later: three marks were set on three\n"
"anomalies and the letters alone do not say which was which.\n"
"\n"
"The mark named by a quote is written for you, by anything that moves the\n"
"view somewhere else in one step -- gg, G, :goto, jumping to another mark,\n"
"zooming to a selection.  So '' comes back, and '' again returns,\n"
"which makes it a way of flicking between two places.  A pan or a zoom\n"
"step does not set it: those are how you look around from where you are,\n"
"and if they did, '' would take you back one keystroke rather\n"
"than to where you were before you left.\n"},

{"display", 3, "Color and contrast",
"A raster is numbers; what you see is a choice about how numbers become\n"
"colors.  Three things make that choice: a colormap, a range, and how\n"
"the range is spread between the ends of the map.\n"
"\n"
"c and C step forward and back through the colormaps and i inverts\n"
"whichever is current.  :cmap names one directly.\n"
"\n"
"    gray viridis magma turbo coolwarm     the usual ones\n"
"    cet-l1                                gray, done properly\n"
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
"backward -- which is why it draws boundaries that are not in the data.\n"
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
"\n"
"`a` decides where the colors end.  :spread decides how they are spread\n"
"between those ends.  Neither touches the file.\n"
"\n"
"    :spread linear    equal steps of value take equal steps of color\n"
"    :spread equal     equal *amounts of ground* take equal steps of color\n"
"    :spread log       the low end of the range gets most of the colors\n"
"    :spread           says which is in force\n"
"\n"
"Equal-area is the one to reach for when a picture looks flat.  Survey\n"
"values crowd into part of their range -- most of a magnetic grid sits near\n"
"the background field, and the anomaly is the part you cannot see -- and\n"
"equalizing spends the colors where the readings are:\n"
"\n"
"    geotty --cmd \"auto 1 99 | spread equal\" survey.gty\n"
"\n"
"Logarithmic suits counts, where the structure is near the bottom and a\n"
"linear ramp spends most of its colors on a handful of hot pixels.  Three\n"
"decades.\n"
"\n"
"Equal-area is built from what is on screen when you ask for it, once, and\n"
"then stays -- exactly as `a` stretches to what is visible and stays put.\n"
"A table rebuilt every frame would make the colors change as you pan,\n"
"which is the one thing a legend must not do.  Ask again after moving and\n"
"it is rebuilt for where you are now.  The color bar goes through the same\n"
"table, so under :spread equal it shows the middle color where it really\n"
"falls, which is not the middle value.\n"
"\n"
"Each dataset keeps its own, as it keeps its own colormap and range.\n"
"    A               back to the dataset's full range\n"
"    [  ]            narrow, widen the window about its center\n"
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
"b turns the color scale on and off.  It is labeled with the ends of the\n"
"current range, so a screenshot says what it means.\n"
"\n"
"d turns on the distribution of the values on screen, in the top-right\n"
"corner.  Each bar is drawn in the color the picture is giving that value,\n"
"and bars outside the display range are gray -- so it shows at a glance how\n"
"much data is being flattened onto the ends of the ramp, which is the\n"
"question [ ] { } are being pressed to answer.  With a region up it shows\n"
"the distribution inside the region instead.\n"
"\n"
"The bars are square-rooted, not linear.  A radiometric channel is mostly\n"
"background: on a linear axis it draws one spike and sixty empty bins, and\n"
"the tail -- the part being looked at -- is invisible.\n"
"\n"
"Nodata is never colored as if it were a value.  It draws in black, the\n"
"same black as ground no survey covers, and it is never averaged into a\n"
"neighboring sample when the view is resampled.\n"
"\n"
"Where the data stops is drawn as a line instead: white, one pixel wide,\n"
"round the outside of a survey and round every hole in it.  The two used\n"
"to be two dark grays six values apart, which the eye reports as a smudge\n"
"rather than as an edge.  A line can be seen.\n"},

{"inspect", 3, "Reading values and positions",
"The status line always says what is under the probe: the value there, the\n"
"raster column and row, and the position on the ground.\n"
"\n"
"The probe follows the mouse when the mouse is over the image, and sits at\n"
"the center of the view otherwise.  x puts it back on the center.\n"
"\n"
"The position given is the center of the cell whose value is shown, not\n"
"wherever the mouse is inside that cell, so it steps a cell at a time\n"
"rather than gliding.  That is deliberate: the two numbers on the line\n"
"describe one cell, and the position can be written down beside the\n"
"value or pasted into :goto and read back the same number.  Zoomed out,\n"
"a cell is several samples wide and the step is correspondingly larger --\n"
"which is the resolution you are actually looking at.\n"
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
"The raster is never reprojected: it stays in the grid it was written in,\n"
"and only the number in the status line is translated.\n"
"\n"
"  Every band at once\n"
"\n"
"P draws a curve across the top of the picture: every band's value at the\n"
"readout, first band on the left, last on the right, with a line down it at\n"
"the band the map is showing.  For a file of time steps that is a history,\n"
"for depths a sounding, for a satellite image a spectrum, and for a survey\n"
"the channels of the nearest reading.  It has its own vertical scale, whose\n"
"ends are written on it, and a band with no value is a gap.\n"
"\n"
"    :curve          on; :curve off, or P again\n"
"    :band 40        moves the line, and the map with it\n"
"\n"
"The curve is read behind the picture and fills in from the left when there\n"
"are hundreds of bands.  Like the readout it answers from the level being\n"
"drawn, so `:zoom 1` for the stored numbers.  From a script, a line a band:\n"
"\n"
"    geotty --zoom 1 --print curve survey.gty\n"
"\n"
"  Taking the text away\n"
"\n"
"I, and :i, open everything the file says about itself.  It is a pager\n"
"with a cursor, and so is every other panel -- the manual, :ls, :layers,\n"
"the marks, :messages, :stats -- because what is on them is often wanted\n"
"somewhere else: an extent to paste into :goto, a projection to put in a\n"
"report, a command you are about to type.\n"
"\n"
"    h j k l         move; w b by word, 0 ^ $ along the line\n"
"    g G  H M L      the ends of the text, and of the window\n"
"    Ctrl-F Ctrl-B   a page; Ctrl-D Ctrl-U half of one\n"
"    Enter           go to the :h TOPIC the cursor is on, or before\n"
"    Ctrl-O          and back, to the line you left\n"
"    /WORD           find a word in this text, from the cursor on\n"
"    n  N            the next place it is said, and the one before\n"
"    v               start selecting; V selects whole lines\n"
"    y               copy the selection, or this line if there is none\n"
"    Y               copy this whole line whatever the column\n"
"    q               clear the selection, then close the panel\n"
"\n"
"The copy goes to the system clipboard, and geotty says how much went.\n"
"Lines are the ones on the screen: text that wrapped is copied wrapped,\n"
"because a copy of what you read should be what you read.\n"
"\n"
"Enter is how the manual is walked rather than read from the top.  A\n"
"topic ends by naming its neighbors, and in the list :h opens -- or\n"
"the list of topics a word turned up -- each row is a topic, so the\n"
"whole way from a word to the paragraph about it is :h stretch, j,\n"
"Enter.  Ctrl-O retraces up to eight steps, and closing the panel\n"
"forgets them.\n"
"\n"
"/ is for when you want a word and not the page.  It opens a prompt on\n"
"the bottom row; type the word, press Enter, and the cursor goes to the\n"
"next place the text says it.  The status line answers `/zoom  3 of 7`,\n"
"so you know whether to keep pressing n.  Past the last one it starts\n"
"again from the top and says so.\n"
"\n"
"    /zoom           the next \"zoom\", \"Zoom\" or \"ZOOM\"\n"
"    /Zoom           a capital anywhere means the capitals are meant\n"
"    /               the last word again; Up at the prompt recalls it\n"
"\n"
"The word is kept when you follow a reference or open another panel,\n"
"so n works in the topic you arrive at.  It looks along the lines as\n"
"they are on the screen: two words the window wrapped apart are not\n"
"found together, and the rarer of the two is the one to look for.\n"
":h WORD is the other search -- every topic, by name and by content --\n"
"and / is the one inside the text that turned up.\n"
"\n"
"The panels are read-only.  Nothing here edits, and none of these keys\n"
"reaches the dataset behind the panel.\n"
"\n"
"What a file says about itself is shown as the file says it, with one\n"
"exception.  A control character in a name -- a band, a channel, a\n"
"system, or the piece of a damaged header quoted in a refusal -- is\n"
"drawn as ?, here and in every message and every --print answer.\n"
"A file is somebody else's bytes, and an escape sequence in a band's\n"
"name would otherwise be an instruction to your terminal.\n"
"\n"
"A survey flown in 1974 is as worth looking at as one flown last year\n"
"and arrives in whatever grid its country used then, so the list is\n"
"long: 651 systems by EPSG code, and any system a file spells out in\n"
"GeoTIFF keys, WKT or a PROJ string.  Grids in feet, in chains and with\n"
"their axes running west and south are read in the units and the\n"
"direction the file states.  What cannot be computed is refused by name\n"
"rather than guessed, and no datum shift is applied.\n"
"\n"
":h crs is that whole subject -- what the numbers are, how to tell\n"
"whether they are the ones you wanted, and what to do when they are\n"
"not.  :h projections is the methods and the grid families.\n"
"\n"
"    :crs            what system the file says it is in\n"
"    :crs latlon     read positions in degrees\n"
"    :crs file       read them in the file's own units\n"
"\n"
"I opens everything the file says about itself: size, type, bands, tiling,\n"
"pyramid levels, nodata, coordinate system, origin, pixel size, extent in\n"
"both systems, and the range currently being shown.  q closes it -- it used\n"
"to be any key at all, which is no longer true and was never a good idea on\n"
"a panel you might want to read twice.\n"
"\n"
"A position printed in degrees can be pasted straight back into :goto, in\n"
"this program or another copy of it.\n"
"\n"
"In a window too narrow for the whole line, whole fields are dropped\n"
"rather than the line being cut, and a > at the end says that some\n"
"were.  The frame time goes first, then the color range, then the size\n"
"and type of the file, then its name; the zoom and the readout are the\n"
"last to go, and I shows everything the line had to leave out.  A\n"
"coordinate or a value is never shown with its end cut off, because\n"
"602400.00 6897600. reads exactly like a position and is not one.\n"},

{"metadata", 2, "What the file says about itself",
"I, or :i, opens everything known about a dataset: its size, its place, how\n"
"it is stored, and then, under \"In its own words\", what whoever made it\n"
"wrote down -- a title, a survey's dates, who flew it, an instrument, how it\n"
"was processed.  Scroll with j and k; / finds a word in it.\n"
"\n"
"    geotty --print info survey.tif     all of it\n"
"    geotty --print meta survey.tif     only the file's own words\n"
"\n"
"Each line is `key: value`, with the key as the file spells it, so a script\n"
"can look for one.  Where the metadata comes from:\n"
"\n"
"  the file        tags, attributes, header fields, comments\n"
"  FILE.xml        beside it: FGDC, ISO 19139, ESRI and Geosoft records\n"
"  FILE.aux.xml    GDAL's\n"
"  NAME.xml        for NAME.tif, as the USGS ships them\n"
"\n"
"A band's unit is shown after the value on the status line and at the end\n"
"of the color bar.  `--print value` stays a bare number.\n"
"\n"
"A shape's text columns are not bands, there being no color for a name.\n"
"Point at one and the status line says them, and :info gives them in full:\n"
"\n"
"    geotty --print feature flight.shp\n"
"\n"
"A value longer than a thousand characters is cut and ends in `...`.  An\n"
"image inside the text, a thumbnail say, is left out.  Nothing is\n"
"interpreted: if a file gives the wrong unit, the wrong unit is shown.\n"
"\n"
"See also  :h inspect  :h formats  :h crs\n"},

{"crs", 2, "Coordinate systems",
"What the numbers in the status line are, how to find out whether they\n"
"are the ones you wanted, and what to do when they are not.\n"
"\n"
"The long version -- the history, the conventions, the traps and the\n"
"arithmetic -- is in docs/CRS.md.  This is what to do at the keyboard.\n"
"\n"
"    :crs            what system the file says it is in\n"
"    :crs latlon     read positions in degrees; p toggles it\n"
"    :crs file       read them in the file's own units\n"
"    :i              everything the file says about itself\n"
"\n"
"  What geotty does with it\n"
"\n"
"Three things: it names the system, it turns a position on screen into\n"
"degrees, and it reads degrees back for :goto.  That is all.\n"
"\n"
"The raster is never reprojected.  It stays in the grid it was written\n"
"in, and only the number in the status line is translated.  Two datasets\n"
"are compared by sampling each through its own geotransform at the same\n"
"place on the ground, which is a different and much cheaper thing.\n"
"\n"
"No datum shift is applied, and that is a deliberate refusal rather than\n"
"a gap  (:h limits).  A position is computed on the ellipsoid the file\n"
"names and reported there.\n"
"\n"
"A system that cannot be computed is refused by name.  The picture, the\n"
"colors, the profile and the statistics are unaffected -- they are\n"
"properties of the array, not of the ground -- and the degrees readout\n"
"is withheld loudly:\n"
"\n"
"    cannot show degrees: EPSG:5514 is not a system this knows\n"
"\n"
"Guessing would produce a coordinate that looks exactly like a right one.\n"
"\n"
"  Four words that are not the same word\n"
"\n"
"An ellipsoid is a shape: two numbers.  ESRI's WKT calls it a spheroid.\n"
"\n"
"A datum is an ellipsoid plus how it is pinned to the Earth.  NAD27 and\n"
"NAD83 both describe North America and put the same ground in two\n"
"different places.\n"
"\n"
"A projection, or method, is the formula: transverse Mercator, Lambert\n"
"conformal conic, Albers  (:h projections).\n"
"\n"
"A coordinate reference system is the whole of it -- datum, method,\n"
"parameters, units, axis order and axis direction.  \"EPSG:32607\" names\n"
"one.  \"UTM zone 7\" does not: it says nothing about the datum, and UTM\n"
"zone 7 on NAD27 and on WGS 84 put the same ground over two hundred\n"
"meters apart in Alaska.\n"
"\n"
"  Is it the right system\n"
"\n"
"Check the extent, not the label.  :i prints it in the file's own units\n"
"and again in degrees, and if the degrees are not where the survey was\n"
"flown then the label is wrong however confident it looks.\n"
"\n"
"    geotty --print info survey.tif\n"
"\n"
"Where each format keeps its answer: GeoTIFF in its GeoKeys or a WKT\n"
"citation; ER Mapper in the plain-text .ers header, where SUTM07 means\n"
"UTM zone 7 south; Geosoft .grd in the .gi file beside it; a shapefile\n"
"in the .prj beside it; and delimited text nowhere at all, ever.\n"
"\n"
"When geotty cannot place it, these are more articulate:\n"
"\n"
"    gdalsrsinfo -o wkt2 survey.tif    the system, spelled out\n"
"    listgeo survey.tif                raw GeoTIFF keys, nothing inferred\n"
"    projinfo EPSG:32607               what a code actually is\n"
"\n"
"  How far out a datum leaves you\n"
"\n"
"Large enough to be read as data, which is the reason for the table.\n"
"\n"
"    AGD66/AGD84 to GDA94    Australia          200 m, to the north-east\n"
"    GDA94 to GDA2020        Australia          1.8 m, to the north-east\n"
"    NAD27 to NAD83          lower 48           10 to 100 m\n"
"    NAD27 to NAD83          Alaska             over 200 m\n"
"    ED50 to WGS 84          western Europe     100 m east, 200 m north\n"
"    Cape to Hartebeesthoek  South Africa       300 m in the southing\n"
"    OSGB36 to WGS 84        Great Britain      up to 120 m\n"
"\n"
"Two overlapping Australian surveys, one on AGD66 and one on GDA94, sit\n"
"five cells apart on a 40 m grid.  Leveled together untransformed, the\n"
"join is a step, and a step in a magnetic grid reads as a fault.\n"
"\n"
"The 1.8 m between GDA94 and GDA2020 is plate motion rather than error:\n"
"Australia moves about seven centimeters a year to the north-east, and\n"
"the national coordinates were moved in 2017 to catch up.\n"
"\n"
"cs2cs is what moves a coordinate between datums, gdalwarp a grid:\n"
"\n"
"    echo 441520 7163440 | cs2cs EPSG:32607 EPSG:4326\n"
"    gdalwarp -s_srs EPSG:20255 -t_srs EPSG:28355 in.tif out.tif\n"
"\n"
"  Units, axis order, axis direction\n"
"\n"
"None of these is the projection and each will move a survey anyway.\n"
"\n"
"The geotransform is in the file's own units, so a grid in feet read as\n"
"meters is out by a factor of 3.28.  Two feet are in circulation: the\n"
"international foot, exactly 0.3048 m, and the US survey foot, exactly\n"
"1200/3937 m.  They differ by two parts per million -- about an eighth\n"
"of an inch in a mile -- and every NAD27 State Plane grid ever made is\n"
"in the second, which NIST deprecated at the end of 2022 and which is\n"
"not going anywhere.  Older Indian and British colonial data can be in\n"
"chains.\n"
"\n"
"EPSG defines a geographic system as latitude then longitude; nearly all\n"
"software, and every PROJ string, writes longitude then latitude.  That\n"
"is the commonest way to land a survey in the wrong hemisphere.  The\n"
"readout prints a hemisphere letter rather than a sign -- 63.96403N\n"
"143.39022W -- so it cannot be read backward, and :goto takes it back\n"
"in any of those spellings.\n"
"\n"
"Most grids run east and north.  The South African Lo belts run west and\n"
"south, and a southing there is a positive number several million meters\n"
"large.  geotty honors what the file says.\n"
"\n"
"  Grid north is not true north\n"
"\n"
"The angle between them is the grid convergence, and it is zero only on\n"
"the central meridian.  It grows away from it as, to a first order, the\n"
"longitude difference times the sine of the latitude: at 60 degrees of\n"
"latitude, three degrees of longitude out, that is 2.6 degrees.  More\n"
"nearer the pole, and more again in a wide zone.\n"
"\n"
"It is worth knowing because survey lines are flown on a true bearing\n"
"and stored in a grid.  A block flown due north sits a degree or two off\n"
"vertical in its own grid, and the tie lines with it.  That is the data\n"
"being right, not the picture being wrong.  Nothing here computes the\n"
"convergence; :h grid sets a local frame turned by an angle you give it,\n"
"which is how a survey grid with its own bearing is drawn square.\n"
"\n"
"  If the file says nothing\n"
"\n"
"A great deal of geophysical data carries no coordinate system at all.\n"
"It is drawn in its own coordinates, degrees are refused, and :i says\n"
"no CRS.  If you know what it should be, stamp a copy -- the original\n"
"is never touched:\n"
"\n"
"    gdal_translate -a_srs EPSG:28354 in.tif out.tif\n"
"\n"
"-a_srs labels and does not transform.  It is right when the numbers are\n"
"already in that system and only the label is missing, and wrong for\n"
"everything else; gdalwarp -t_srs is the one that moves data.\n"
"\n"
"See also  :h projections  :h limits  :h inspect  :h formats\n"},

{"projections", 1, "Projections and grid families",
"Which projections geotty computes, which grid families a survey arrives\n"
"in, and where each of them will catch you out.  How to tell a system\n"
"from its label is :h crs; the long version of all of it is docs/CRS.md.\n"
"\n"
"651 systems are known by EPSG code, whole zone families included.  A\n"
"code is not the only way in: a file that spells its projection out is\n"
"read from that instead -- GeoTIFF keys, the WKT in an ESRI .prj or in\n"
"the .xml Geosoft writes beside a grid, or a PROJ string -- which is\n"
"what data older than the register it would have been listed in needs.\n"
"\n"
"  The methods\n"
"\n"
"Named as PROJ names them, since that is what a +proj= string says.\n"
"\n"
"    tmerc     transverse Mercator.  UTM, MGA, AMG, Gauss-Kruger and\n"
"              nearly every national grid.  Conformal, so the shape of\n"
"              an anomaly holds; narrow zones, because distortion grows\n"
"              east and west of the central meridian\n"
"    lcc       Lambert conformal conic, one or two standard parallels.\n"
"              The mirror image: accurate in a band of latitude, so it\n"
"              is what wide countries and continental compilations use\n"
"    aea       Albers equal area, two parallels.  Areas right, shapes\n"
"              wrong -- national compilations meant to be measured on\n"
"    merc      Mercator.  Marine work, where a constant compass bearing\n"
"              is a straight line\n"
"    webmerc   web Mercator, EPSG:3857.  WGS 84 angles through spherical\n"
"              formulas: not conformal, not a geodetic system, and some\n"
"              30 km from a true Mercator northing at 45 degrees.  Draw\n"
"              a map on it; do not measure or grid on it\n"
"    stere     stereographic, polar and oblique.  The Arctic and\n"
"              Antarctic standard, where UTM zones grow too narrow\n"
"    sterea    oblique stereographic alternative, the double or\n"
"              Schreiber projection.  The Netherlands, New Brunswick.\n"
"              A different projection from stere, not a spelling of it\n"
"    laea      Lambert azimuthal equal area.  ETRS89-LAEA, EASE-Grid\n"
"    cass      Cassini-Soldner.  Equidistant rather than conformal, and\n"
"              the oldest here still met: colonial cadastral survey,\n"
"              and legacy ground work in Malaysia and East Africa\n"
"    eqc       equidistant cylindrical, plate carree at the equator.\n"
"              What a latitude-longitude array becomes when it is\n"
"              treated as an image\n"
"    sinu      sinusoidal.  MODIS and other global tiled products\n"
"    cea       cylindrical equal area.  The global EASE-Grid\n"
"    omerc     Hotine oblique Mercator.  True scale along a line at an\n"
"              angle, for ground that is long, narrow and diagonal --\n"
"              the Alaska panhandle, the Malaysian peninsula, Michigan\n"
"    somerc    Swiss oblique Mercator.  Switzerland and Hungary\n"
"    longlat   geographic.  Not a projection: the angles themselves,\n"
"              and a cell in degrees is not square on the ground\n"
"\n"
"The two oblique Mercator variants differ by a constant offset and not\n"
"by rounding.  Variant A, EPSG method 9812, measures from where the\n"
"center line crosses the aposphere's equator; variant B, method 9815,\n"
"from the projection center.  PROJ spells the first +no_uoff.  It is\n"
"carried rather than guessed, because it cannot be recovered from the\n"
"other parameters, and reading one as the other lands the survey a long\n"
"way from where it belongs.\n"
"\n"
"  Grid families, and what each one does to you\n"
"\n"
"Australia.  AGD66/AGD84 AMG and GDA94/GDA2020 MGA are all UTM.  The\n"
"trap is the datum, not the projection: 200 m between AGD and GDA, then\n"
"1.8 m between GDA94 and GDA2020  (:h crs).\n"
"\n"
"North America.  NAD27 and NAD83 UTM zones, the Canadian MTM and the\n"
"Albers and Lambert compilations, and State Plane -- which is transverse\n"
"Mercator for tall states, Lambert conformal conic for wide ones and\n"
"oblique Mercator for the Alaska panhandle.  The ten Alaska zones are\n"
"known by code on both datums; any other State Plane zone is read from\n"
"the projection the file spells out, which is how a GeoTIFF carries it\n"
"anyway.  NAD27 zones are in US survey feet; NAD83 zones exist in meters\n"
"and in feet, and both are in daily use.\n"
"\n"
"The former Soviet Union, and everywhere that copied it.  Pulkovo 1942\n"
"Gauss-Kruger on the Krassowsky 1940 ellipsoid, and the one way to be\n"
"wrong by exactly four million meters: a 6-degree belt carries its zone\n"
"number in the false easting, so zone 4 is 4500000 and zone 11 is\n"
"11500000.  EPSG publishes both forms of the same projection --\n"
"\n"
"    EPSG:28404   central meridian 21E   false easting 4500000\n"
"    EPSG:2494    central meridian 21E   false easting  500000\n"
"\n"
"-- and they are otherwise identical.  A survey plotting several million\n"
"meters east of where it should is this pair.  Chinese Beijing 1954 and\n"
"Xian 1980 grids follow the same convention.\n"
"\n"
"Europe.  ED50 and ETRS89 UTM, ETRS89-LAEA for pan-European rasters, and\n"
"a national grid nearly everywhere: British National Grid, RD New,\n"
"Lambert-93, the German Gauss-Kruger belts, the Swiss LV03 and LV95.\n"
"OSGB36 is not related to WGS 84 by any simple shift that holds across\n"
"Great Britain -- Ordnance Survey publishes a correction grid for that,\n"
"and seven parameters are good only to a few meters.\n"
"\n"
"Africa and the Middle East.  UTM on WGS 84 and on Arc 1960, Adindan and\n"
"Ain el Abd, the Egypt 1907 colored belts, Merchich in Morocco, and the\n"
"South African Lo belts: Gauss conformal in 2-degree belts on the odd\n"
"meridians Lo15 to Lo33, with the axes running west and south, on the\n"
"Cape datum and on Hartebeesthoek94.  A Witwatersrand or Bushveld survey\n"
"arrives in one.\n"
"\n"
"Asia and the Pacific.  Japan Plane Rectangular CS I to XIX on JGD2000\n"
"and JGD2011, Malaysian and Bornean RSO, Indian 1975 and Timbalai on\n"
"Everest ellipsoids -- of which there are several, differing by tens of\n"
"meters, so \"Everest\" unqualified is ambiguous -- and New Zealand\n"
"Transverse Mercator.\n"
"\n"
"Polar.  Antarctic (3031), NSIDC sea ice north and south (3413, 3976),\n"
"Arctic (3995) and IBCAO (3996) polar stereographic.  Arctic and\n"
"Antarctic aeromagnetic compilations are almost always one of these,\n"
"because UTM zones converge to uselessness above about 80 degrees.\n"
"\n"
"  What is not computed\n"
"\n"
"Five systems are refused by name, and are listed so the gap is on the\n"
"record rather than a surprise: Krovak, the Czech and Slovak grid, an\n"
"oblique conic conformal on an intermediate sphere; the New Zealand Map\n"
"Grid, a sixth-order polynomial fitted to New Zealand and superseded in\n"
"2000 by New Zealand Transverse Mercator, which is computed; the\n"
"polyconic, the USGS quadrangle standard for most of the twentieth\n"
"century; and geocentric XYZ, which is not a map projection at all.\n"
"\n"
"A file naming a method without the numbers that make it is refused for\n"
"the same reason: guessing a central meridian is guessing where the\n"
"survey is.\n"
"\n"
"    gdalwarp -s_srs EPSG:27200 -t_srs EPSG:2193 in.tif out.tif\n"
"\n"
"See also  :h crs  :h limits  :h formats  :h grid\n"},

{"datasets", 3, "Several datasets at once",
"Name more than one file on the command line and they all open together.\n"
"\n"
"    geotty 2019.tif 2024.tif\n"
"\n"
"    :o[pen] FILE    open another one and show it\n"
"    :cl[ose]        close the one being shown\n"
"\n"
"A file opened this way arrives with its own contrast, found from its own\n"
"data, rather than inheriting the range of whatever was open before.  The\n"
"last one cannot be closed -- :q is what leaves.\n"
"\n"
":lay[ers] lists what is open in this buffer -- the number :ds wants, the\n"
"name, the colors, the range, and % against the one being shown.  It is\n"
"the same list :ls gives for buffers, one level down, and it is called\n"
"layers because the same list decides what covers what when they are\n"
"stacked:\n"
"\n"
"    :layers\n"
"       2   22103_rtp_a1.grd   viridis  -681.217 .. 918.307\n"
"       1 % 22103_k_a1.grd     viridis  1.57837 .. 3.83489\n"
"\n"
"tab moves to the next, shift-tab to the previous, and :ds goes to one by\n"
"number or by name -- `:ds equiv_u` where two channels of a survey are\n"
"eagle_rad_equiv_u and eagle_rad_equiv_th, since what tells two files\n"
"apart is rarely at the front of the name.  Exactly first, then any\n"
"unambiguous part of one, which is how :band and :buffer take a name\n"
"too.  The view is shared and translated through each file's own\n"
"geotransform on the way, so the next dataset arrives showing the same\n"
"ground at the same scale -- which is what makes flipping between them a\n"
"comparison rather than two separate pictures.\n"
"\n"
"An argument needs no space in front of it when it cannot be part of a\n"
"command's name, which is vim's rule: `:ds2` is dataset two.  And `:ds#`\n"
"is the one you were on before, whichever way you left it, which is the\n"
"flip a comparison is actually made of -- tab walks all of them and stops\n"
"being a flip as soon as three are open:\n"
"\n"
"    :ds2   :ds#   :ds2   :ds#\n"
"\n"
":bu# is the same thing one level up, and the # against a row of :ls is\n"
"what it goes to.\n"
"\n"
"Where it can.  A dataset that does not reach the ground you were\n"
"looking at cannot show it, so the view stops at the nearest edge of\n"
"that one -- and says so, because a survey whole and a survey covering\n"
"a corner of it can be eighty kilometers apart, and the number you read\n"
"off the screen next would be from ground you did not ask about.\n"
"\n"
"Colormap, contrast, band and readout mode stay with their own dataset, so\n"
"two surveys can be stretched differently without one undoing the other.\n"
"\n"
"A band is not a dataset, and the stretch does not follow one.  Stepping\n"
"through the channels of a database takes each band at its own full\n"
"range, and stepping back takes it at that range again rather than at\n"
"the stretch you had -- a contrast measured on a corrected field says\n"
"nothing about a raw count, and the two are not in the same units.  The\n"
"colormap does follow, being a choice rather than a measurement.\n"
"\n"
"So `a` after each step is the habit, and it costs nothing to learn:\n"
":auto remembers the percentiles it was last given, so one `:auto 5 95`\n"
"makes every channel after it a five-to-ninety-five stretch of itself.\n"
"\n"
"w puts two of them side by side, split by a vertical line that < and >\n"
"move.  The readout answers for whichever side the cursor is on, so moving\n"
"the mouse across the line reads first one file and then the other at the\n"
"same place on the ground.\n"
"\n"
"    :swipe          on or off\n"
"    :swipe 0.25     put the line a quarter of the way across\n"
"\n"
"f makes the same two take turns instead, in the same place and the whole\n"
"width of the window.  The eye is caught by what moves, so a flicker finds\n"
"what a split screen leaves you to hunt for: a line that was leveled, a\n"
"grid half a cell out, a building that was not there.  Each comes with its\n"
"own colors, scale bar and readout, as tab would show it.  The keys go on\n"
"working on the one you were on, and it holds still while you type a\n"
"command, read a panel or have a box up:\n"
"\n"
"    :blink          every half second\n"
"    :blink 0.3      seconds each, 0.2 to 10\n"
"    :blink off      or f again\n"
"\n"
"Full-screen flicker troubles some people, and can bring on a seizure in a\n"
"few.  It stops at five changes a second for that reason.\n"
"\n"
":diff shows one dataset minus the next instead of either of them.  Both are\n"
"resampled through the same view and translated into each file\'s own pixels\n"
"on the way, so a pixel of the result is one place on the ground in both\n"
"surveys whatever grids they were flown on.  Where either side has no value\n"
"the difference has none -- a difference against nothing is not zero.\n"
"\n"
"Both sides have to be grids: a difference samples every pixel of each,\n"
"and a survey read as readings has nothing to sample.  It is refused by\n"
"name, and :swipe is what compares two surveys of points.\n"
"\n"
"It switches to a diverging colormap and a range symmetric about zero, so\n"
"the middle color is no change and the two ends are the two signs.  `a`\n"
"re-stretches it, still symmetric.  The readout gives both values and the\n"
"difference between them.  Turning it off puts the dataset\'s own colormap\n"
"and range back.\n"
"\n"
"At most sixteen datasets open at once.\n"
"\n"
"  While you are looking at them\n"
"\n"
"A file is watched, not just read  (:h live).  Write it again from\n"
"another program and the picture follows within a second, keeping the\n"
"colormap, the contrast, the band and where you were:\n"
"\n"
"    gdal_translate -of GTiff -co COMPRESS=DEFLATE in.tif survey.tif\n"
"\n"
"A file caught halfway through being written is not shown.  The reload waits\n"
"for the writing to stop, and a file shorter than its own header claims is\n"
"refused -- what was on screen stays, and the message says so.  The next\n"
"change to the file is tried again.\n"
"\n"
"Deleting it does not take the picture away either: geotty says it has\n"
"gone and carries on with what it had read.  And nothing here stops\n"
"another program writing, renaming or deleting a file geotty has open.  A\n"
"viewer that held its own data hostage would be worse than one that\n"
"missed a change.\n"},

{"imagery", 2, "Satellite and aerial imagery",
"A satellite scene arrives as one file to a band, and a picture of the\n"
"ground is three of them at once.\n"
"\n"
"    geotty --rgb red.tif green.tif blue.tif\n"
"    :rgb                on or off\n"
"\n"
"The first three datasets are drawn as red, green and blue, in the order\n"
"they were opened.  Press a.  A band of reflectance uses a small part of\n"
"its range and is nearly black until it is stretched; a stretches each of\n"
"the three to what is on screen, and tab picks one for [ ] { }, exactly\n"
"as in a ternary image  (:h ternary).\n"
"\n"
"The order is the picture, and any three bands will do.  Near infrared\n"
"first is the false color that shows vegetation red:\n"
"\n"
"    geotty --rgb nir.tif red.tif green.tif\n"
"\n"
"An aerial photograph, or a scene's ready-made true color, is three\n"
"bands in one file, and one name is enough:\n"
"\n"
"    geotty --rgb photo.tif\n"
"\n"
"It is opened three times, a band each  (:h datasets).  Bytes are drawn\n"
"as they are, 0 to 255, and not stretched: somebody already chose those\n"
"colors.  A fourth band -- near infrared, in most aerial surveys -- is\n"
"there to be turned to: tab to the dataset, then :band 4.\n"
"\n"
"  What the numbers are\n"
"\n"
"A band is stored as a count.  When the file says how to read it -- the\n"
"scale and offset GDAL keeps -- geotty shows the value, and I says so:\n"
"\n"
"    values are stored x 0.0001 - 0.1, as the file says to read them\n"
"\n"
"Sentinel-2 and Landsat publish that pair beside the file rather than in\n"
"it, so their readouts are counts.  gdal_translate will write it in,\n"
"or read it as it is and remember the 0.0001:\n"
"\n"
"    gdal_translate -a_scale 0.0001 -a_offset -0.1 B04.tif red.tif\n"
"\n"
"Nodata is tested on the count, before the scale, because that is what\n"
"the file wrote it in.\n"
"\n"
"  What opens, and what is one step away\n"
"\n"
"Sentinel-2 and Landsat bands, NAIP photographs, the Copernicus\n"
"elevation model and the drone surveys on OpenAerialMap are GeoTIFF as\n"
"published and open as they are -- the last of those with its tiles\n"
"stored as JPEG, which is how a photograph is usually delivered.\n"
"NetCDF and HDF5 open too.  JPEG 2000 is one converter away  (:h shell):\n"
"\n"
"    gdal_translate -q -of GTiff B04.jp2 /vsistdout/ | geotty -\n"
"\n"
"So is the older HDF4.  Where each product is, what it measured to and\n"
"what was tried is in docs/IMAGERY.md.\n"
"\n"
"See also  :h ternary  :h datasets  :h formats\n"},

{"ternary", 4, "Ternary radiometric images",
"A radiometric survey is three counts of the same ground -- potassium,\n"
"thorium and uranium -- and the question asked of them is which of the\n"
"three dominates where.  A ternary image answers it by drawing all three at\n"
"once, one per color, instead of three pictures side by side.\n"
"\n"
"    geotty k.gty th.gty u.gty --ternary\n"
"    :ternary            on or off; :ter will do\n"
"\n"
"The channels are the first three datasets in the order they were opened.\n"
"Nothing guesses which file is which mineral: a program that read that off\n"
"a filename would be right most of the time and silently wrong the rest.\n"
"\n"
"A survey that ships its three channels as three bands of one file -- which\n"
"is how most radiometric grids arrive, and how a ready-made ternary image\n"
"arrives as well -- is opened three times, and each copy is turned to its\n"
"own band.  A band belongs to its dataset  (:h datasets), so the same file\n"
"three times is three channels rather than one shown thrice:\n"
"\n"
"    geotty ternary.tif ternary.tif ternary.tif\n"
"    :ds 2 | :band 2      then :ds 3 | :band 3, and :ternary on\n"
"\n"
"Three bands that are light rather than counts -- a photograph, a\n"
"satellite scene -- want :rgb instead, which is this picture in plain\n"
"red, green and blue and does the opening itself  (:h imagery).\n"
"\n"
"The status line says which file has which color, and the readout gives\n"
"all three values at the probe rather than one of them.\n"
"\n"
"The three ramps are not red, green and blue.  The eye is not equally\n"
"sensitive to the primaries -- in CIELAB their lightnesses are 53, 88 and\n"
"32 -- so a unit of thorium on a green channel arrives looking nearly three\n"
"times as strong as the same unit of uranium on a blue one, and which\n"
"mineral appears to dominate depends partly on which channel it was given.\n"
"These are Kovesi\'s basis colors for ternary images: they reach lightness\n"
"50, 46 and 44, within six of each other, so the picture says what the data\n"
"says.  (:h display, for the rest of his maps.)\n"
"\n"
"Each channel keeps its own color range, because three counts of different\n"
"minerals in different units share no scale.  So a command that measures\n"
"does all three and a command that adjusts does the one tab is on:\n"
"\n"
"    a, :auto 2 98       stretch every channel to its own percentiles\n"
"    :full               every channel to its own full range\n"
"    v, a box, then a    every channel to the box; A for its full range\n"
"    tab, then [ ] { }   widen or shift that channel alone\n"
"    :range LO HI        that channel alone; the numbers are in its\n"
"                        own units and mean nothing in the other two\n"
"\n"
"The status line names the channel [ ] { } and :range are working on.\n"
"One channel of three stretched alone is what a ternary looks wrong for:\n"
"the Eagle survey with potassium stretched and the other two at their full\n"
"extent is blue and pink everywhere, and is the ordinary greens and\n"
"oranges of a radiometric map once a has been pressed.\n"
"\n"
"A pixel needs a value in all three.  Two counts and a hole is not a\n"
"ternary color, and drawing it as though the missing one read zero would\n"
"invent a deficit the survey never measured -- so it draws as nodata, for\n"
"the same reason a difference against nothing is not zero.\n"
"\n"
"And the three have to be grids.  A ternary image samples every pixel of\n"
"all three, and a survey read as readings has nothing to sample -- its\n"
"readout comes from the nearest reading rather than from a tile.  Asked\n"
"for anyway it is refused by name.  :layers and :swipe draw each dataset\n"
"through its own renderer, so readings appear in both, and they are what\n"
"to compare surveys of points with.\n"
"\n"
"There is no color scale in this mode.  Three ramps have no single bar,\n"
"and a bar showing whichever map happened to be current would be a legend\n"
"for a picture that is not on screen.  The distance scale still applies and\n"
"is still drawn.\n"
"\n"
"Ternary, the swipe and the difference are three answers to the same\n"
"question and one picture can only be one of them, so turning any of them\n"
"on turns the others off.\n"},

{"contour", 5, "Contour lines",
"Lines along constant value, drawn over the colors rather than instead\n"
"of them.  Color says roughly how much and a contour says exactly where\n"
"a level is, which is why maps have carried both for two hundred years.\n"
"\n"
"    :conto[ur]          contours on; :nocontour off\n"
"    :contour 25         every 25, and on\n"
"    :contour interval 25   the same, spelled out\n"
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
"It aims at about fifteen levels, which is a map of a surface that\n"
"changes smoothly.  A noisy field is not that.  A magnetic residual\n"
"crosses every level many times in a short distance, so fifteen levels\n"
"of one arrive as stipple rather than as lines, and the picture they\n"
"were drawn over is lost behind them.  Name a coarser interval: on a\n"
"residual spanning about eleven hundred nT the automatic choice is 50\n"
"and the anomalies read at 500.\n"
"\n"
"The lines are not a color, and cannot be set to one.  No single tone is\n"
"legible over every colormap -- black disappears into the dark end of\n"
"viridis and white into the light end of gray -- so each line pushes the\n"
"pixels it covers away from what they already are, darker where the\n"
"picture is light and lighter where it is dark.\n"
"\n"
"The lines are curves through the samples, not steps around them.  A\n"
"level is found where it crosses between one reading and the next and\n"
"the crossings are joined, so a contour cuts the corner of four\n"
"samples the way a contour should.  That needs room: under about\n"
"three screen pixels per sample there is nowhere to put the curve, the\n"
"lines land on each other and cover the colors they were drawn to\n"
"annotate, so they are not drawn at all and the status line says\n"
"\"contours need a closer view\".  Zooming in is the remedy.\n"
"\n"
"An interval finer than the screen can show is refused rather than drawn\n"
"as a solid block, and the status line says so while it is refused.  Zoom\n"
"in, or name a wider interval; :contour auto always names one that works.\n"
"\n"
"Contours follow one surface, so they are not drawn on a ternary image,\n"
"either side of a swipe, or stacked layers: more than one surface at\n"
"once, and a line over them would belong to none in particular.  The\n"
"status line says \"contours need one surface\" for as long as that is\n"
"why there are none, whichever of the two commands was typed first.  A\n"
"difference is one surface and is contoured.\n"
"\n"
"And the surface has to be a grid.  Contours are traced through sampled\n"
"values, and a survey read as readings has none to trace, so :contour\n"
"is refused by name on one -- the same answer :ternary and :diff give\n"
"to the same question.  gdal_grid is what makes a grid from readings\n"
"(:h limits).\n"
"\n"
"    geotty --render fig.png --zoom 0.2 --cmd \"contour 10\" survey.gty\n"
"    geotty --render fig.png --zoom 0.2 --cmd \"contour index 5\" survey.gty\n"
"\n"},

{"grid",  2, "A coordinate grid",
"Straight lines at a chosen spacing, drawn over the picture and labeled\n"
"at the edge, so a position can be read off the map instead of off the\n"
"status line one point at a time.\n"
"\n"
"    :gr[id]             the grid on; :nogrid off\n"
"    :grid 1000          every 1000, and on\n"
"    :grid spacing 500 200   lines 500 apart, stations 200\n"
"    :grid origin 0 0    a line runs through here\n"
"    :grid labels        the numbers at the edge; labels off\n"
"                        takes them away\n"
"\n"
"The units are whatever the file is in -- meters for a projected raster,\n"
"degrees for a geographic one -- unless a local frame is set, and then\n"
"they are the frame.\n"
"\n"
"A label is left out where the color scale would be written over it --\n"
"the line is still drawn, and the ones above it say what it was  (:h\n"
"colormap).\n"
"\n"
"    A local frame\n"
"\n"
"Survey data is routinely worked in a system that is not the one the file\n"
"is written in: a mine grid with its own origin, a set of lines flown on\n"
"a bearing, meters east and north of a peg somebody drove in.  A frame is\n"
"that system -- an origin and a rotation, which is the whole of what a\n"
"rigid local grid is.\n"
"\n"
"    :fr[ame]                    say what is set\n"
"    :frame origin 500000 7000000    put the local zero there\n"
"    :frame rot 30               turn the axes 30 degrees counterclockwise\n"
"    :frame bearing 30           the same, said as grid north\n"
"    :frame off                  back to the file's own coordinates\n"
"\n"
"Two ways of saying the angle, because there are two conventions and the\n"
"sign is the thing that gets got wrong.  rot is degrees counterclockwise\n"
"from the file's own x axis, which for a north-up raster is east.  bearing\n"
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
"    geotty --render fig.png --cmd \"grid 20000\" survey.gty\n"
"    geotty --render fig.png --cmd \"frame bearing 30 | grid 10000\" survey.gty\n"
"\n"},

{"traces", 2, "Survey lines drawn as traces",
"A flight line is a string of readings, and color alone hides its shape.  W\n"
"draws each line as a trace, the way a seismogram is: the readings leave\n"
"the track they were flown on by as much as they differ from the middle of\n"
"the color range, so an anomaly is a bump and a spike is a spike.\n"
"\n"
"    geotty --cmd \"wiggle 20\" flight.shp\n"
"\n"
"    W               on, and off again\n"
"    :wiggle 20      the color range covers 20% of the window's height;\n"
"                    10 to begin with, 0.5 to 200\n"
"    a               stretch the range, and so the traces, to the screen\n"
"    {  }            slide the traces along, off their tracks and back\n"
"\n"
"What it is for is telling one line from four.  A feature in the ground\n"
"crosses neighboring lines and its bumps stack up; a leveling error lifts\n"
"one whole trace off its fellows; a spike stands alone.  A grid smooths\n"
"all three into the same soft patch.\n"
"\n"
"High values lean up, or to the right on lines that run north, whichever\n"
"way the aircraft was going.  The thin gray line is the track.  Nothing is\n"
"averaged or left out, and a value beyond the range goes on past it, which\n"
"is how a spike shows.  A reading with no value breaks the trace.\n"
"\n"
"The readout still answers from the track, where the reading was taken,\n"
"not from the trace.  Zoom in to where the lines have room; a whole survey\n"
"at once is a texture.  Loose stations have no line to be drawn along, and\n"
"a grid has no readings.\n"
"\n"
"See also  :h region  :h display  :h datasets\n"},

{"hillshade", 3, "Shaded relief",
"The surface lit from a low sun, so that shape is read as shape instead of\n"
"being inferred from color.  It works on anything that varies smoothly\n"
"across the ground, which is most potential-field and radiometric data.\n"
"\n"
"    s               off, then lit color, then the light alone in gray\n"
"    S               turn the light 45 degrees; 2S turns it 90\n"
"    45s             a count on s sets the bearing instead: from the NE\n"
"    :hillshade      the same three states; :hil will do\n"
"    :hil gray       the light alone\n"
"    :hil az 45      the sun's azimuth: where the light comes from,\n"
"                    in degrees clockwise from north\n"
"    :hil alt 30     how high it is above the horizon\n"
"    :hil z 2        vertical exaggeration; :hil z auto measures one\n"
"    geotty --hillshade survey.gty\n"
"\n"
"  Lit color, or the light alone\n"
"\n"
"Blended keeps the colors: the value is still readable off the picture,\n"
"darkened where the ground faces away from the light.  Gray throws the\n"
"values away and shows only the shape, which is what to reach for when the\n"
"question is about texture, fabric, or which way a lineament runs.\n"
"\n"
"  Turning the light\n"
"\n"
"This is the control worth pressing repeatedly.  A feature running along\n"
"the light disappears in it, and that is a property of the lighting rather\n"
"than of the ground.  So a lineament seen at one bearing and not at\n"
"another is a lineament, and one seen at every bearing is a feature.\n"
"Nothing else tells the two apart.\n"
"\n"
"  Vertical exaggeration\n"
"\n"
"z is the ratio of the value's units to the ground's.  For elevation in\n"
"meters on a meter grid it is 1, and the slope on screen is the real\n"
"slope.  For counts per second against meters there is no such number --\n"
"relief is a metaphor here -- so unless you name one it is measured: the\n"
"value that puts the steepest tenth of what is on screen at 45 degrees.\n"
"The status line shows it, with a star when geotty chose it rather than\n"
"you.\n"
"\n"
"    shade 315/45 z229* per meter\n"
"\n"
"A measured z is taken again when the zoom crosses into another overview\n"
"level, and not while panning: relief that breathed as the view moved\n"
"would be a picture changing while the data did not.\n"
"\n"
"A geotransform in degrees is converted to meters first, at the latitude\n"
"in the middle of the view, and the status line says so.  A file with no\n"
"geotransform has no ground and no north: the gradient is per sample, the\n"
"status line says \"per sample\", and up the screen is taken to be north so\n"
"the default light still arrives from the top left.\n"
"\n"
"  What the relief is of\n"
"\n"
"The gradient is taken across the picture, at the overview level the view\n"
"is drawn from, and not across the file.  Zoomed out that is the relief of\n"
"the averaged surface: gentler slopes than the ground's, and small\n"
"features missing because they are not on screen either.  `G`, one sample\n"
"per pixel, is where the shading is of the data itself.  It sharpens as\n"
"the tiles land, with the picture.  Why it is done that way, and what\n"
"happens at a magnification that is not a whole number of samples, is in\n"
"docs/ARCHITECTURE.md.\n"
"\n"
"A ternary, a swipe and stacked layers are several surfaces at once, so\n"
"the shading is not drawn over them and the status line says \"shading\n"
"needs one surface\" while that is why.  A difference is one surface and\n"
"is shaded.\n"
"\n"
"A sample with no value is not shaded and keeps the nodata color -- a\n"
"hole is not a flat plain -- and does not enter its neighbors' gradients\n"
"either.  The edge of the raster is the same case as the edge of a hole,\n"
"so neither draws a rim that is not in the data.\n"
"\n"
"  What it does not do\n"
"\n"
"The color bar describes level ground only.  Once the light is blended in\n"
"a color is a value and a slope together and the bar cannot say which:\n"
"read exact values off the readout, or press s again.  In gray there is no\n"
"color bar at all, because there are no values on screen for it to be a\n"
"legend for.  The distance scale stays in both.\n"
"\n"
"It is not drawn across a swipe or under a ternary image, which compose\n"
"their pixels from two and three datasets.  :diff is one surface and can\n"
"be shaded, and the relief is then the relief of the difference.\n"
"\n"
"And the surface has to be a grid.  Shading is the slope between one\n"
"sample and the next, and a survey read as readings has no next\n"
"sample, so :hillshade is refused by name on one  (:h contour, for the\n"
"other overlay with this requirement).\n"
"\n"
"See also  :h display  :h syntax  :h inspect\n"},

{"mouse", 3, "The mouse",
"Optional, but it works.\n"
"\n"
"    move        the value readout follows the pointer\n"
"    drag        pan\n"
"    wheel       zoom about the pointer, not about the center\n"
"\n"
"Zooming about the pointer is the one place the mouse does something the\n"
"keyboard does differently: = and - zoom about the center unless the\n"
"pointer is already over the image.  x takes the readout back to the\n"
"center when you are done pointing at things.\n"},

{"modes", 3, "Modes: what the keys mean",
"A mode changes what the keys do.  There are five, and hjkl is the reason\n"
"for all of them -- they are the best keys on the board, and what you want\n"
"them for depends on what you are doing.\n"
"\n"
"    move      hjkl pan, = and - zoom          the plain one\n"
"    look      hjkl work the range, D spreads it   L enters\n"
"    region    hjkl size a box                 v enters\n"
"    line      hjkl move the far end of a line V enters\n"
"    layers    j and k carry a layer up and down  r enters\n"
"\n"
"    :mode                 say which one you are in\n"
"    :mode look            enter one by name\n"
"\n"
"Escape leaves any of them.  So does the key that entered it.\n"
"\n"
"Look mode is the newest and the one to try: tuning a picture used to mean\n"
"reaching for [ ] { }, four keys nobody has under their fingers.\n"
"\n"
"    L           into look mode\n"
"    h  l        narrow, widen the range\n"
"    j  k        shift it down, up\n"
"    D           cycle linear, equal-area, logarithmic\n"
"    L           back to moving\n"
"\n"
"Only those five keys are taken.  c, C, i, a, A, s and : fall through and\n"
"do what they always do, because a mode that captures keys it has no\n"
"meaning for is a mode you have to leave in order to work.  vim's visual\n"
"mode is the same shape.\n"
"\n"
"Layer mode is the same shape one level up: the motions move the active\n"
"layer through the draw order instead of moving you through the ground,\n"
"and counts compose as they do everywhere else.\n"
"\n"
"    r           into layer mode; the layer list comes up with it\n"
"    j  k        the active layer down, up one place\n"
"    2k          up two -- 5j, 3k, any count\n"
"    r           back to moving, and the list goes with it\n"
"\n"
"The list is live, so each move is watched happening.  Reordering is\n"
"structural and empties the undo stacks  (:h undo).\n"
"\n"
"The readout stays visible in look mode, deliberately: the point of it is\n"
"watching the numbers while the colors move.  A selection replaces the\n"
"readout instead, because what is wanted then is the statistics over what\n"
"is selected.\n"
"\n"
"What is *not* a mode: the kind of survey being looked at.  That is a\n"
"property of the file, not of your fingers -- see :h syntax.  Nor is the\n"
"`:` line, which is not a state you navigate from: it takes every key\n"
"until Enter or Escape and then hands them all back.\n"
"\n"
"See also  :h region  :h display  :h syntax  :h layers\n"},

{"syntax", 3, "Syntax: what kind of survey this is",
"Not a mode.  A mode is a state your fingers are in and this is a property\n"
"of the file -- vim would call it a filetype, and it does the same job: it\n"
"says what the numbers mean so the program can stop guessing.\n"
"\n"
"    :sy[ntax]               say which one is in force\n"
"    :syntax generic         no assumptions -- the default\n"
"    :syntax radiometric     counts: potassium, thorium, uranium\n"
"    :syntax magnetic        a signed residual field -- TMI, RTP\n"
"    :syntax gravity         a signed anomaly\n"
"\n"
"    geotty --syntax magnetic rtp.tif\n"
"\n"
"It was :mode until it was pointed out that it is not one, and the topic\n"
"said so itself in its first line for as long as it was called that.  :mode\n"
"now means what it means everywhere else -- see :h modes.\n"
"\n"
"Today it chooses how values become colors, and that is worth having on its\n"
"own.  A magnetic residual and a gravity anomaly are signed, read against\n"
"zero: they want a diverging ramp with zero in the middle, and shown through\n"
"a sequential one stretched to percentiles -- which is right for counts --\n"
"the sign stops being visible at all, when the sign is the thing being\n"
"looked for.\n"
"\n"
"The defaults are applied on the way in rather than held as a rule.  Once a\n"
"syntax is set the colormap and the range are yours again, and changing them\n"
"does not quietly put it back.\n"
"\n"
"It belongs to its dataset, so two files open together can be two different\n"
"kinds of survey.  It is named in the status line when it is not generic,\n"
"and always in :i.\n"
"\n"
"Nothing guesses.  A filename with \"mag\" in it means nothing reliable, and a\n"
"wrong assumption about what a number means is worse than no assumption --\n"
"the same reason an unrecognized coordinate system is reported rather than\n"
"guessed at.  Say which it is, or leave it generic.\n"
"\n"
"This is also where per-kind keys will attach when there is a reason for\n"
"them: a gravity dataset and a radiometric one want different questions\n"
"asked, and the place to hang the difference is the data rather than the key\n"
"handler.  Nothing does that yet.\n"},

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
"in the colors the map is giving them, so a feature on the profile and the\n"
"same feature on the map can be found by eye.  The profile has its own\n"
"vertical scale, labeled at both ends -- a transect is read for the shape\n"
"of the variation along it, and squeezing that into whatever the picture is\n"
"stretched to would flatten the shape.  The distribution overlay gives way\n"
"to it, since both want the top of the frame and the profile is the more\n"
"specific answer.\n"
"\n"
"The status line reports the length in samples and on the ground, and the\n"
"count, minimum, mean and maximum along it.\n"
"\n"
"Those two ends need not be the plot's two ends.  The statistics take\n"
"one point per reading the line crosses, because the count has to be a\n"
"count of readings; the plot takes one per screen column, because that\n"
"is what a curve wants.  Where the window is wider than the transect is\n"
"long the plot is the finer of the two and resolves a little more of\n"
"the range -- 112 and -109.8 drawn against 110.55 and -109.62\n"
"reported, for a 195-sample line in a 900-column window.\n"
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
"The count is of readings: one for each sample the selection covers at\n"
"the level it is read from.  The size beside it is in level-0 samples,\n"
"so a much smaller count is a zoomed-out view rather than missing data.\n"
"A line of N samples touches N+1 of them, the way N fence panels need\n"
"N+1 posts.\n"
"\n"
"Unless the file has no overviews, and then there is only one level to\n"
"read from and the count cannot drop that way: a short one there is\n"
"missing data.  :info says which a file is.\n"
"\n"
"A box is read on a grid of at most a hundred and twenty-eight each\n"
"way.  Wider than that and its minimum and maximum are the extremes of\n"
"what was sampled rather than of the box, and lie inside the true ones;\n"
"zoom in, or draw a smaller box, to read every sample.  The cap is what\n"
"keeps a selection over a whole survey from being read again on every\n"
"frame of a drag.\n"
"\n"
"A line drawn past the edge of the data keeps its length and stops\n"
"gaining readings, and the two numbers together are how you see that: 387\n"
"samples with n=141 is a line two thirds of which is off the survey.\n"
"\n"
"Nodata is left out of every number.\n"
"\n"
"A selection can be said as well as drawn, which is what lets a session\n"
"carry one:\n"
"\n"
"    :region 500000 7000000 520000 6980000    two corners\n"
"    :region 27.3S 147.3E 27.1S 147.6E        or two positions\n"
"    :line   500000 7000000 520000 6980000    the same for a line\n"
"\n"
"The same two spellings :goto takes, so a position read off one screen\n"
"pastes into another.  :w writes whichever is up, and reopening the\n"
"session brings the box back with its statistics.\n"
"\n"
"A corner may run past the edge of the data -- boxing a feature at the\n"
"edge does -- but not by more than the survey is wide, and one that\n"
"does is refused with the extent, so the numbers to correct it are on\n"
"the screen that refused it.  A coordinate from a different survey is\n"
"the usual way in.\n"
"\n"
"    :region 1e9 1e9 2e9 2e9\n"
"    region is off survey.gty, which covers 500000..704800,\n"
"    6795200..7000000\n"
"\n"
"Both readouts are the status line, so a program can have them without\n"
"a terminal: set the selection up with --keys and ask for it.\n"
"\n"
"    geotty --keys v10j20l --print status survey.gty    a box\n"
"    geotty --keys V20l10j --print status survey.gty    a line\n"},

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
"    x                :probe center   or   :probe COL ROW\n"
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
"    geotty --keys 10jv8l6ja --render fig.png survey.tif\n"
"    geotty --cmd \"pan down 10\" --cmd \"auto 5 95\" --render fig.png survey.tif\n"
"\n"
"Both are repeatable and run in the order given, before the first frame.\n"
"\n"
"--print is the answering half: it writes what the viewer would have shown\n"
"as words rather than as a picture.\n"
"\n"
"    geotty --print status --zoom 1 --cmd \"goto 27.5S 147.5E\" survey.tif\n"
"\n"
"So a program driving this one can set the view up, ask what is there, and\n"
"look at the picture -- act, ask and see, none of which needs a terminal.\n"
"See :h options.\n"
"\n"
"Counts multiply and `.` repeats, everywhere, in both spellings: 10j and\n"
":pan down 10 are the same instruction.  See :h count.\n"},

{"undo", 1, "Going back",
"`u` puts back whatever the last key or command changed; Ctrl-R does it\n"
"again.  :undo and :redo are the same, and both take a count:\n"
"\n"
"    :cmap magma\n"
"    :auto 5 95\n"
"    u              the contrast is back\n"
"    :undo          and so is the colormap\n"
"    :redo 2        forward again, both of them\n"
"\n"
"Thirty-two steps are kept, and a drag with the mouse is one step rather\n"
"than one per report.  Anything that changed nothing -- a refused command,\n"
"a key that does not apply here -- takes no step at all, so u always\n"
"reaches the last thing that did change the picture.\n"
"\n"
"What it covers is the view and the way it is drawn: where you are, the\n"
"zoom, the color scale, the overlays, which dataset is showing.  What it\n"
"does not cover is the datasets themselves -- :open, :close and :band are\n"
"structural, each owning a reader and a cache, and putting one back is not\n"
"a matter of remembering numbers, and :layers up and friends -- r's j and\n"
"k with them -- renumber them, which empties the stacks the same way.\n"
"Session machinery -- :cell, :gfx, :colors, :log -- is not the picture\n"
"and is not covered either.  Nothing undoes :q.\n"},

{"layers", 3, "Layers: datasets stacked in one picture",
"Datasets in a buffer usually take turns -- tab flips, swipe and diff\n"
"compare two.  :layers draws them all at once instead, stacked bottom\n"
"to top, each through its own colormap, range, spread and inversion,\n"
"each contributing only where it has a reading -- outside a survey and\n"
"in its nodata holes, the layers beneath show through.\n"
"\n"
"    :la on              stack every dataset; :la off, one at a time\n"
"    tab                 pick the active layer, exactly as always\n"
"    :la up  :la down    move the active layer through the draw order\n"
"    :la top :la bottom  send it to either end\n"
"    r                   layer mode: j lowers the layer, k raises it,\n"
"                        2k raises it two; r or Escape leaves\n"
"    :la hide  :la show  keep a layer without drawing it\n"
"    :layers             the list: order, colors, % marks the active\n"
"\n"
"The active layer is the current dataset -- one idea, not two.  The\n"
"status line names it, the readout answers from it, the color bar and\n"
"histogram describe it, and every color command works on it, which is\n"
"how one layer is restyled inside the stack.  The draw order is the\n"
"dataset order, so :ds numbers, the list, and the stack always agree,\n"
"and a session file carries the order in its open lines.\n"
"\n"
"Hiding one does not stop it being active -- setting a layer up before\n"
"showing it is most of what :la hide is for -- so the line goes on\n"
"describing a layer that is not drawn.  It says which:\n"
"\n"
"    survey_k.ers (hidden)  2/2  ...  = 1.174  [0.95,1.98] cet-l4\n"
"\n"
"The color bar is not drawn while it would be a legend for a layer\n"
"that is not on screen -- the same answer ternary and gray shading\n"
"give to the same question  (:h ternary).  A PNG has no status line to\n"
"carry the note above, so a figure written with the active layer\n"
"hidden gets no bar rather than the wrong one.\n"
"\n"
"Everything stacked shares the buffer's one coordinate system, which is\n"
"what makes a pixel the same ground in every layer  (:h buffers).  A\n"
"raster that names no system at all is admitted anyway, and a layer\n"
"that turns out to sit nowhere near the first is counted when the\n"
"stack goes on: nothing of it will be drawn, and a stack that quietly\n"
"drew one survey would read as a broken stack rather than as two\n"
"surveys a thousand kilometers apart.\n"
"\n"
"Contours and hillshade stay off while stacked -- n layers are n\n"
"surfaces, the same rule as ternary -- and reordering clears the undo\n"
"stacks, since their snapshots pair settings with positions.\n"
"\n"
"    geotty --render fig.png --cmd \"layers on\" k.gty th.gty u.gty\n"},

{"buffers", 1, "Buffers: several sessions at once",
"A buffer is a session alive: one arrangement of datasets, view,\n"
"colors, overlays and marks, with its own name to :w to.  Several are\n"
"open at once and one is shown -- vim's model, spelled the same way:\n"
"\n"
"    :e FILE         a new buffer from a dataset or a session file\n"
"    B               back to the buffer you were in; 2B is buffer 2\n"
"    :bu 2           switch by number\n"
"    :bu day2        or by name -- what :ls shows, which is the session\n"
"                    it was written to, or the file in it\n"
"    :bu next        :bu prev walks the other way\n"
"    :ls             the list: what each buffer holds, its system,\n"
"                    how many datasets.  % is this one, # the\n"
"                    alternate, + has an unwritten session\n"
"    :bd             close this buffer; :bd! discards its session\n"
"    geotty a.geotty b.geotty    several sessions from the command line\n"
"\n"
"Datasets and buffers answer different questions.  Datasets share one\n"
"buffer when they share one ground -- tab flips between surveys of the\n"
"same place, and swipe, difference and ternary compare them.  Buffers\n"
"are for different grounds: another project, another area, another\n"
"coordinate system.\n"
"\n"
"That last one is a rule, not a habit: a buffer's coordinate system is\n"
"fixed by the first dataset that declares one, and a dataset in a\n"
"different system is refused with directions to :e -- every comparison\n"
"in a buffer assumes one shared ground, and comparing across systems\n"
"would quietly compare nothing.  A dataset with no system at all is\n"
"admitted anywhere; it has nothing to disagree with.\n"
"\n"
":ls shows each buffer's system and what is in it -- the session's name\n"
"once one has been written, and until then the dataset's, because a list\n"
"whose every row reads the same tells you nothing:\n"
"\n"
"    1    survey.gty +1        EPSG:32755              2 datasets\n"
"    2    flight.shp           EPSG:32750              1 dataset\n"
"    3 #  22103_mag_a1.gdb     WGS 84 / UTM zone 11N   1 dataset\n"
"    4 %+ africa.xyz           EPSG:4326               1 dataset\n"
"\n"
"Switching is built to be quick without hoarding memory: a parked\n"
"buffer keeps its files open -- a database that took seconds to grid is\n"
"not gridded again -- but only the shown buffer holds a tile cache, so\n"
"the first frame after a switch arrives coarse and sharpens, exactly as\n"
"a fresh open does.  :q asks about every buffer's unwritten session,\n"
"not just this one's  (:h session).\n"
"\n"
"A new buffer starts as geotty starts, not as the buffer you left.  The\n"
"colormap, the spread, the stretch, the overlays, the marks and the\n"
"frame are all back to their defaults, and so is anything --cmap,\n"
"--syntax or --zoom asked for: a fresh arrangement has no colors in\n"
"force yet, and a zoom or a syntax chosen for one survey is a claim\n"
"about that survey.\n"
"\n"
"What describes the screen does carry, because it is not the buffer's:\n"
"--gfx, --cell and --colors belong to the terminal, and the window\n"
"stays the size it was.\n"},

{"session", 3, "Sessions: keeping where you were",
"A session file holds where the data is and how it is arranged -- the\n"
"paths, the view, the colors, the overlays, the marks -- and none of the\n"
"data itself.  Writing one never touches a dataset.\n"
"\n"
"    :w day2.geotty      write the session; the name sticks\n"
"    :w                  write it again, to the same name\n"
"    :wq                 write and leave\n"
"    :q                  leave -- but asks first if the session has\n"
"                        changed since it was written\n"
"    :q!                 leave and discard the unwritten session\n"
"    geotty day2.geotty  reopen it, exactly where you were\n"
"\n"
"The file is plain text, and every line of it is a command from this\n"
"manual -- open, cmap, range, goto -- replayed in order when the file is\n"
"opened.  So a session can be read, edited, or written from scratch by\n"
"hand, and there is nothing in it this manual does not already document:\n"
"\n"
"    # geotty session\n"
"    open survey.gty\n"
"    cmap magma\n"
"    range 12.5 88.25\n"
"    zoom 2\n"
"    goto 602400 6897600\n"
"\n"
"A session is recognized by that first line, not by its name, like\n"
"everything else geotty opens.  Paths are written as they were opened, so a\n"
"session written over relative paths reopens from the same directory.\n"
"Edit it while geotty has it open and geotty follows  (:h live).\n"
"\n"
"It names its own files, so it is opened alone; its lines run before\n"
"any --cmd, which is how to override one:\n"
"\n"
"    geotty --render fig.png day2.geotty\n"
"    geotty --cmd \"cmap viridis\" day2.geotty\n"
"\n"
":q guards exactly what :w preserves, in every buffer -- several\n"
"sessions can be alive at once, and :e opens another  (:h buffers).\n"
"\n"
"An overlay you turned off keeps the setting you gave it.  A grid at\n"
"five kilometers, switched off to see the data plainly, is written as\n"
"the two commands that rebuild it -- grid 5000 and then grid off -- so\n"
"the next :grid in the reloaded session comes back at five kilometers\n"
"rather than at the default.  Nothing is written for an overlay nobody\n"
"ever set.  (:frame off is different, and keeps nothing: it clears the\n"
"origin and the rotation outright, so there is no setting to carry.)\n"
"\n"
"How it is being drawn is kept too, where you chose it: :gfx, :cell,\n"
":colors and :log are written when they were set by hand and left out\n"
"when they were measured.  A backend the terminal chose for itself is\n"
"chosen again the same way on the same terminal, and forcing it would\n"
"only break the session somewhere else -- iterm draws in WezTerm and\n"
"nothing at all in Windows Terminal  (:h terminal).  One you typed is\n"
"a decision, so it is kept, and still says so if it cannot draw where\n"
"the session lands.\n"
"\n"
"The percentiles `a` stretches to are kept as well, since :auto is\n"
"asked to remember them and a reload that forgot handed back 2 and\n"
"98.  They are written as the :auto line that set them.\n"
"\n"
"The selection is carried too, as the two corners that rebuild it,\n"
"in the file's own units like every other position in here.  It\n"
"could not be until :region and :line took coordinates, since a\n"
"file can only say what there is a command to say.\n"
"\n"
"Two things reload measured rather than copied: an equal-area\n"
"spread is re-measured, and the view lands within rounding of the\n"
"transforms it traveled through -- under a pixel.  The spread is\n"
"the last line in the file, after the range and the view, because\n"
"that is what it measures against; written any earlier it built a\n"
"ramp for a range and a place the file was not describing, and\n"
"the picture came back flat while :spread still answered equal.  A\n"
"view that was framing the whole dataset is written as `fit` and frames\n"
"it again wherever it lands; a chosen zoom is samples per screen pixel\n"
"and reloads exactly, though a smaller window clamps it the way it\n"
"always does.\n"},

{"live", 3, "Beside an editor: following what changes",
"geotty watches what it has open.  Change it from another window and the\n"
"picture follows within a second, so one tab can hold geotty and the next\n"
"an editor, a script or GDAL.  geotty still writes nothing to a dataset;\n"
"it looks again when somebody else has.\n"
"\n"
"  A dataset\n"
"\n"
"Written again, it is read again.  The colormap, range, band, place and\n"
":swapxy stay.  The files beside it count too: the data of an\n"
".ers, the .dbf and .prj of a shapefile, the .gi and .xml of a .grd.\n"
"\n"
"    gdal_calc -A mag.tif --calc=\"A-52000\" --outfile=res.tif --overwrite\n"
"\n"
"Nothing is read until the writing has stopped, and a file that will not\n"
"open leaves the picture as it was.\n"
"\n"
"  The layers\n"
"\n"
"A session file is a list of : commands  (:h session), so the way to\n"
"arrange layers from outside is to edit it.  Write one with :w, or by\n"
"hand, and open it in both places:\n"
"\n"
"    # geotty session\n"
"    open mag.grd\n"
"    cmap cet-r2\n"
"    open flight_lines.shp\n"
"    layers on\n"
"\n"
"Each time you write it geotty replays it.  You stay where you were\n"
"looking, unless what changed was the place.  A line geotty will not run\n"
"is named on the status line, the reason is in :messages, and nothing on\n"
"screen moves.\n"
"\n"
"A shell can do the same, one line at a time -- cmd, Git Bash or\n"
"PowerShell 7, since Windows PowerShell 5 appends in UTF-16:\n"
"\n"
"    echo open gravity.grd >> day.geotty\n"
"\n"
"The file wins.  Colors you changed here and did not :w are replaced by\n"
"what it says, and the message tells you that happened.  Marks and :undo\n"
"start again from the file.  While you are typing a : line it waits.\n"
"\n"
"Only the buffer on screen is followed.  Another catches up when you\n"
"switch to it.\n"},

{"commands", 3, "The command line",
"`:` opens it.  Enter runs, Escape abandons, Backspace on an empty line\n"
"leaves.  Tab completes.\n"
"\n"
"Pasting works: a terminal sends pasted text as though it were typed, so\n"
"whichever key it pastes with -- shift-insert in most -- reaches the\n"
"prompt, which is what a survey path four directories down is for.  The\n"
"line holds 511 characters and says so when it is full, rather than\n"
"quietly dropping what will not fit.\n"
"\n"
"Tab completes the command before the first space, and the argument after\n"
"it.  Both extend as far as the candidates agree and then list what you\n"
"might have meant, rather than choosing one.\n"
"\n"
"    :ban<Tab>              gives :band\n"
"    :cmap ce<Tab>          gives :cmap cet- and lists the four\n"
"    :c cet-r<Tab>          the same, through the abbreviation\n"
"    :h mot<Tab>            gives :h motion\n"
"    :spread eq<Tab>        gives :spread equal\n"
"\n"
"An argument is completed where its words are a list geotty can name: the\n"
"colormaps, the help topics, the spreads, the graphics backends, the\n"
"modes, the survey kinds, the two words :crs takes, and the datasets,\n"
"buffers and bands that are open.  A file for :e, :open, :w, :wq and\n"
"the log -- a directory completes with its separator, so the next key is\n"
"the name rather than a second Tab, and either separator divides a path.\n"
"\n"
"Anywhere else Tab says so rather than going quiet, because a key that\n"
"does nothing reads as a key that is broken:\n"
"\n"
"    :zoom 2<Tab>           Tab has no names for :zoom\n"
"    :cmap zz<Tab>          no colormap starts with zz\n"
"\n"
"    :e data/ab<Tab>        gives :e data/abitibi/\n"
"    :e data/abitibi/A<Tab> the three names that start with A\n"
"\n"
"Up and Down walk what you have typed before, newest first, and they walk\n"
"only the lines that start with what is on the line already:\n"
"\n"
"    :cmap magma          run it\n"
"    :bar on              and this\n"
"    :cmap<Up>            gives :cmap magma, not :bar on\n"
"    :<Up>                with nothing typed, gives :bar on\n"
"\n"
"Editing the recalled line starts the search again from what is now on it.\n"
"The history is this run's only: it is not one of the four things geotty\n"
"writes  (:h limits).\n"
"\n"
"A setting that is on or off takes vim's forms.  Bare turns it on,\n"
"`on` and `off` say which, `no` in front turns it off, and a `?` on the\n"
"end asks instead of telling:\n"
"\n"
"    :bar  :bar on        the color scale on; the same thing twice\n"
"    :bar off  :nobar     off; the same thing twice\n"
"    :bar?                say which it is, and change nothing\n"
"\n"
"None of those means anything different the second time it is typed,\n"
"which is the point: a command you can repeat is one you can put in a\n"
"session or a --cmd without knowing what came before it, and one you\n"
"can type again when you are not sure the first landed.  Flipping is\n"
"what the keys are for -- b, i and d -- because a keystroke is undone\n"
"by pressing it again.\n"
"\n"
"The `no` form only reads as one when the word is not a command in its\n"
"own right, so `:normal` keeps its abbreviation and `:nozoom` is a\n"
"misspelling of `:zoom` rather than an instruction.  A command that\n"
"is not a switch says what it is when asked with no argument at all,\n"
"which is the same question spelled the older way: `:cmap`, `:zoom`,\n"
"`:cell`, `:gfx`, `:mode`, `:range`.\n"
"\n"
"Commands abbreviate the way vim's do: every command declares how few\n"
"characters may stand for it, so :w is always write and never something\n"
"added later.  Type fewer than that and the program lists what you might\n"
"have meant rather than guessing.\n"
"\n"
"@COMMANDS@\n"
"The brackets mark what may be left off: :ba[nd] means :ban is enough.\n"
"Where two commands share a front the shared letters belong to one of\n"
"them -- :b is bar, and :band spells its three -- chosen once, in the\n"
"table, so an abbreviation never changes meaning when a command lands.\n"},

{"options", 1, "Command-line options",
"    geotty [options] FILE...\n"
"\n"
"Several files open together; tab moves between them.  A file is opened by\n"
"what is inside it rather than by what it is called, and - is standard\n"
"input, for a dataset arriving down a pipe  (:h shell).\n"
"\n"
"    --band N            band of a multi-band dataset, counting from one\n"
"    --cmap NAME         initial colormap\n"
"    --syntax KIND       what sort of survey it is: generic,\n"
"                        radiometric, magnetic, gravity  (:h syntax)\n"
"    --colors N          colors to ask the terminal for: true, 256\n"
"                        or 16  (:h terminal)\n"
"    --zoom SCALE        raster samples per screen pixel; the default is\n"
"                        to fit the dataset to the window\n"
"    --goto X,Y          open centered there; 27.3S,147.3E works too\n"
"    --swipe             start with two datasets split by a line\n"
"    --diff              start showing the first dataset minus the second\n"
"    --ternary           start with the first three datasets composed as\n"
"                        one radiometric image  (:h ternary)\n"
"    --rgb               start with three bands drawn as red, green and\n"
"                        blue: one file with three, or the first three\n"
"                        files  (:h imagery)\n"
"    --hillshade         start with the surface lit from a low sun\n"
"                        (:h hillshade)\n"
"    --cache MB          tile cache budget, default 256, at least 1;\n"
"                        never fewer than eight tiles, so a budget under\n"
"                        2 MB is rounded up to one\n"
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
"                        value, position, level, evenzoom, status, info,\n"
"                        meta, curve, feature, crs, extent, region,\n"
"                        stats, buffers, layers or messages, repeatable\n"
"    --render FILE.png   write one frame and exit; no terminal needed\n"
"    --size WxH          pixel size for --render, default 1200x800; at\n"
"                        least 8x8 and at most 268 megapixels\n"
"    --help [TOPIC]      print this manual, or one topic of it, and exit;\n"
"                        -h is the same\n"
"    --version           what this is, on one line, and exit\n"
"\n"
"  From a script\n"
"\n"
"--render draws the same picture the screen would show, through the same\n"
"code, and writes it as a PNG with no terminal involved.  --cmd sets the\n"
"view up first, so a script can ask for whatever the viewer can show\n"
"without needing an option per feature.\n"
"\n"
"The picture and everything drawn over it -- the color bar, the scale,\n"
"the grid, contours, the histogram, the selection -- and none of the\n"
"terminal's furniture: the status line and the panels are not in the\n"
"file.  A figure wants neither, and they are written to the terminal\n"
"rather than into the framebuffer the PNG is made from, so --render and\n"
":w FILE.png both leave them out.\n"
"\n"
"    geotty --render survey.png --size 1600x1000 --cmap magma survey.tif\n"
"    geotty --render detail.png --goto 27.5S,147.5E --zoom 1 survey.tif\n"
"    geotty --render compare.png --swipe 2019.tif 2024.tif\n"
"    geotty --render fig.png --cmd \"range 0 250\" --cmd \"bar on\" survey.tif\n"
"\n"
"The same command line writes the same bytes, whatever --workers is set\n"
"to, so two runs can be compared to see whether anything has changed.\n"
"One case breaks that and says so: a tile cache too small to hold the\n"
"view.  The message names --cache, which is the remedy.\n"
"\n"
"--print asks a question instead of giving an instruction, and writes the\n"
"answer as text, so a program driving this one can look as well as act:\n"
"\n"
"    geotty --print value --zoom 1 --cmd \"goto 27.5S 147.5E\" survey.tif\n"
"    47.4343681\n"
"\n"
"    geotty --keys v10j20l --print status survey.gty\n"
"    -- REGION --  2048x1024  min 6.3683  mean 42.559  max 73.054\n"
"    n=8192  102.4 x 51.2 km   a z o v\n"
"\n"
"--print evenzoom answers the one question about the picture rather than\n"
"the data: the smallest N of N:1 at which every sample is drawn the same\n"
"height, and multiples of it are even too.  It is the number the status\n"
"line names when a text backend is chosen, and a program that set the\n"
"backend on the command line never saw that message:\n"
"\n"
"    geotty --cell 10x20 --gfx sextant --print evenzoom survey.gty\n"
"    4\n"
"\n"
"So 8:1 is as clean as 4:1.  The answer depends on the shape of a\n"
"subpixel and so differs between backends on one font: the same cell gives\n"
"1 for ansi and 2 for quadrant.  A pixel backend answers 1 -- it is sent a\n"
"frame the exact size of the cell grid, so one framebuffer pixel is one\n"
"screen pixel and every whole ratio is even.\n"
"\n"
"--zoom 1 matters when a value is what is wanted: at any other scale the\n"
"readout reports the pyramid level it is drawing, which is an average of\n"
"the samples rather than one of them.  The level is always named -- L0 is\n"
"the data, L3 is not -- so a printed line never claims more than it knows.\n"
"\n"
"  Exit status\n"
"\n"
"    0     it did what was asked\n"
"    1     the command line was fine and the work failed -- the file\n"
"          would not open, the picture would not write, a --cmd or an\n"
"          option was refused\n"
"    2     the command line was wrong -- an unknown option, an unknown\n"
"          value, no dataset named\n"
"\n"
"A --cmd is an instruction, and one that fails stops the run, names\n"
"itself, and exits 1.  Keys are typing, and typing something wrong is not\n"
"a failure: the complaint goes where a complaint goes on screen, and\n"
"--print messages fetches it afterward.\n"
"\n"
"  The manual itself\n"
"\n"
"    geotty --help          the index\n"
"    geotty --help motion   one topic\n"
"    geotty --help all      every topic, end to end\n"
"    geotty --help agent    the whole of the above, for a program\n"
"\n"
"It prints to standard output, colored for a terminal and plain for a\n"
"pipe  (:h terminal).\n"},

{"shell", 2, "Other programs: pipes, Vim, GDAL and PROJ",
"geotty does one thing, which is show spatial data, and leaves everything\n"
"else to the programs that already do it well.  What it owes them is\n"
"ordinary command-line manners: it reads standard input, it answers on\n"
"standard output one fact to a line, its exit status means something\n"
"(:h options), and nothing it prints for a program needs taking apart.\n"
"\n"
"  In: a file, or a pipe\n"
"\n"
"    geotty survey.tif\n"
"    ogr2ogr -f GeoJSON /vsistdout/ wells.tab | geotty -\n"
"    gdal_translate -q -of GTiff model.grib2 /vsistdout/ | geotty -\n"
"\n"
"- is standard input.  What arrives is told apart by what is inside it,\n"
"the same as a file  (:h formats), so a format geotty does not read is one\n"
"converter away and no temporary file is left behind.  The keyboard still\n"
"works: the keys come from the terminal, not from the pipe.\n"
"\n"
"A pipe cannot be read backward, so what comes down it is held in\n"
"memory.  That is the one place geotty holds a dataset whole.  Past 1024 MB\n"
"it is refused, and the remedy is a file, which has no limit.\n"
"\n"
"  Out: one answer to a line\n"
"\n"
"    geotty --print crs survey.tif      EPSG:32755\n"
"    geotty --print extent survey.tif   xmin ymin xmax ymax\n"
"    geotty --print region day2.geotty  the box you drew, the same shape\n"
"    geotty --zoom 1 --print value survey.tif\n"
"    geotty --zoom 1 --print position survey.tif\n"
"\n"
"Each is the argument another program takes, so $( ) is all the glue\n"
"there is.  Where the readout is, in degrees, by way of PROJ:\n"
"\n"
"    geotty --zoom 1 --print position survey.tif |\n"
"        cs2cs $(geotty --print crs survey.tif) EPSG:4326\n"
"\n"
"Cut out what you selected.  Draw the box with v, :w day2.geotty, and GDAL\n"
"does the cutting -- geotty chose the numbers and wrote nothing:\n"
"\n"
"    gdalwarp -te $(geotty --print region day2.geotty) survey.tif crop.tif\n"
"\n"
"The readings of another file that fall inside this one:\n"
"\n"
"    ogr2ogr -spat $(geotty --print extent survey.tif) inside.shp wells.shp\n"
"\n"
"crs answers none for a file that records no system, and region answers\n"
"none where no box is drawn -- words, so that neither can be taken for a\n"
"value.  A system the file names in words and that has no code comes\n"
"back as that name.\n"
"\n"
"--render is the same bargain for a picture: the same command line\n"
"writes the same bytes, so a figure belongs in a makefile like any other\n"
"build product.\n"
"\n"
"    geotty --render fig.png --cmap magma --cmd \"auto 2 98\" survey.tif\n"
"\n"
"  Vim\n"
"\n"
"geotty is to a raster what Vim is to text, and the two meet at the command\n"
"line rather than inside each other.  From Vim:\n"
"\n"
"    :!geotty %                              look at the file being edited\n"
"    :r !geotty --print info survey.tif      what geotty says, as text\n"
"    :r !geotty --print extent survey.tif    or one line of it\n"
"\n"
"A session  (:h session)  is a text file of geotty commands, so Vim is\n"
"its editor: :w day2.geotty in geotty, change a colormap or a path in\n"
"Vim, and geotty day2.geotty opens the result.  And the manual is plain\n"
"text when it is not going to a terminal:\n"
"\n"
"    geotty --help all | vim -\n"
"\n"
"Going the other way, y in any geotty panel copies what the cursor is on to\n"
"the system clipboard  (:h inspect), where \"+p in Vim finds it.\n"
"\n"
"  Which shell\n"
"\n"
"A table of text survives every shell.  A raster is bytes, and Windows\n"
"PowerShell 5 re-encodes whatever passes between two programs, which\n"
"ruins it; geotty says so when it sees one arrive that way.  PowerShell 7.4\n"
"and later, cmd and Git Bash pass bytes through untouched.\n"
"\n"
"In Git Bash, /vsistdout/ looks like a path and is rewritten into one.\n"
"MSYS_NO_PATHCONV=1 in front of the command stops that.\n"
"\n"
"  Naming a command rather than running it\n"
"\n"
"geotty never starts another program.  Where the answer to a refusal is\n"
"one, the message spells the command out with your file's name in it,\n"
"ready to copy  (:h limits).\n"
"\n"
"See also  :h options  :h session  :h formats  :h limits\n"},

{"formats", 1, "What it opens",
"Every one of them told apart by what is inside the file rather than by\n"
"what it is called.\n"
"\n"
"  Its own format\n"
"\n"
".gty is a dull container with a fixed header, a level table and tiled\n"
"samples.  It exists so that the viewer could be finished before\n"
"file-format complexity arrived.  mkraster makes them, including ones far\n"
"larger than memory.\n"
"\n"
"  TIFF, BigTIFF and GeoTIFF\n"
"\n"
"Tiled or stripped, either byte order, integers of 1 to 64 bits and\n"
"floating point of 16, 32 or 64, uncompressed or compressed with Deflate,\n"
"LZW, PackBits, JPEG, ZSTD or LERC, and either predictor.  Nothing was\n"
"linked in to do it.\n"
"\n"
"The overviews GDAL writes are the pyramid, whether they are inside the\n"
"file or in a FILE.ovr beside it.  A .ovr that does not fit the image is\n"
"left alone, and I says so.\n"
"\n"
"  ERS, the ER Mapper pair\n"
"\n"
"Which is how a great deal of radiometric data is delivered: a text\n"
"header beside a headerless binary file.  All eight of its cell types,\n"
"either byte order, any number of bands, band interleaved by line, and\n"
"the channel names -- so `I` says the third band is thorium rather than\n"
"that it is the third.\n"
"\n"
"The header is the half to open.  The samples live beside it under the\n"
"same name without the .ers, and because only one of the two files has a\n"
"name anybody recognizes, it is the other one that gets left behind by a\n"
"copy.  Both mistakes are named rather than described:\n"
"\n"
"    geotty: survey.ers: this is only the header -- the samples live in a\n"
"    separate file, and survey: no such file.  Copy survey alongside it\n"
"\n"
"    geotty: survey: this is the data half of an ER Mapper pair -- open\n"
"    survey.ers instead, which says what these bytes are\n"
"\n"
"The same extension also names an ER Mapper *algorithm*, which is not a\n"
"raster and is refused as itself rather than as a bad file.  There is\n"
"nowhere in the format to put an overview, so a large ERS is worth\n"
"converting -- see below.\n"
"\n"
"  GDB, a Geosoft Oasis montaj database\n"
"\n"
"Which is what a survey looks like before anybody grids it: flight lines\n"
"down one axis and channels across the other, holding the readings as\n"
"they were flown.  All three of its compression settings are read --\n"
"None, Size and Speed -- along with every scalar channel type, string\n"
"channels, and the coordinate system it spells out in its parameter\n"
"registry.\n"
"\n"
"Nothing in one is on a grid, so opening it grids it: readings are binned\n"
"into cells at the survey's own along-line sample spacing, cells holding\n"
"more than one reading are averaged, and cells holding none take the\n"
"mean of their neighbors within four cells, nearest ring first.  Past\n"
"that they stay empty, because empty is what they are.  That is a quick\n"
"look and a way to read values off the lines; it is not a gridding\n"
"anybody should contour, and nothing here pretends otherwise.  `I` says\n"
"what cell size was chosen.\n"
"\n"
"Which columns hold position comes from the file where its registry names\n"
"them, and from their names where it does not: x, easting, longitude and\n"
"the matching northings and latitudes.  Every other numeric channel\n"
"becomes a band, named, so `I` says the band is mag rather than that it\n"
"is the second, and `:band mag` picks it without counting.  Array\n"
"channels -- a 256-window spectrum in one column -- are left out,\n"
"because there is no single value in one to grid.\n"
"\n"
"`I` lists every channel, which is the answer to a database with two\n"
"dozen of them: 22103_mag_a1.gdb opens on Line, its first five channels\n"
"are navigation, and what anybody wants is final_mag, the twenty-\n"
"fourth.  A name is matched exactly first and then as any unambiguous\n"
"part of one, so `:band fin` reaches it, `:band base` means base and\n"
"not filtered_base, and `:band mag` says it named six rather than\n"
"choosing one of them.  Part rather than beginning because what tells\n"
"two channels apart is usually in the middle: raw_mag against\n"
"comp_mag.  :ds and :buffer take a name the same way.\n"
"\n"
"A database that cannot be drawn says which kind it is:\n"
"\n"
"    geotty: survey.gdb: no position channels -- it holds ramp, noise, and\n"
"    none of those is named as x/y by the file or looks like a\n"
"    coordinate.  A database has to say where its readings were taken\n"
"    before they can be drawn\n"
"\n"
"    geotty: line.gdb: X and Y are the only numeric channels, so there is\n"
"    nothing to draw but the flight path\n"
"\n"
"The format is undocumented and none of this came from Geosoft.  It was\n"
"worked out by comparing files whose contents were known; docs/GDB.md\n"
"says which parts are certain and which are inference.\n"
"\n"
"  GRD, a Geosoft binary grid\n"
"\n"
"Which is the same survey after somebody has gridded it: a fixed\n"
"512-byte header, then the samples row by row from the south, either\n"
"flat or in deflate blocks of whole rows.  It is what the national\n"
"compilations are published as.\n"
"\n"
"Grids of 4-byte IEEE samples are read.  Any other form of the format\n"
"-- scaled samples, columns for vectors, a turned grid -- says which\n"
"one it is and is refused, because none of them has been checked\n"
"against a file that uses it:\n"
"\n"
"    geotty: k.grd: samples are 2 bytes of type 1; only 4-byte IEEE\n"
"    floats (ES 4, SF 2) have been checked against a real grid\n"
"\n"
"There is no magic number to recognize -- the first field is a size,\n"
"so a compressed 4-byte grid begins 04 04 00 00 -- and no coordinate\n"
"system in the header either.  That travels beside the file, and the .gi\n"
"is the one read: its projection object holds the system's name, which\n"
"is what :crs and :i report.\n"
"\n"
"A .xml often sits there too and is not read.  On a national compilation\n"
"it commonly holds the whole projection spelled out -- the standard\n"
"parallels, the central meridian, the ellipsoid -- which is exactly what\n"
"the name in the .gi lacks and what placing a position in degrees needs.\n"
"Reading it would mean parsing a projection out of somebody's metadata\n"
"document, which is GDAL's job: gdal_translate -a_srs, or gdalsrsinfo on\n"
"the .xml to find the code to stamp.  docs/GRD.md says what was checked\n"
"and what was not.\n"
"\n"
"  NetCDF and HDF5\n"
"\n"
"NetCDF of every kind -- classic, 64-bit and NetCDF-4 -- and plain HDF5.\n"
"Each variable that is a picture is a band, and so is each step of its\n"
"time or level, by name: :band picks t2m time=3 the way it picks a\n"
"channel.  Positions, packing, missing values and the coordinate system\n"
"come from the CF attributes, and GMT's grids open as they are.\n"
"\n"
"A grid whose spacing is uneven, or whose positions are arrays, as a\n"
"satellite swath's are, is drawn without coordinates, and I says why.\n"
"\n"
"  Plain arrays: ENVI, Esri, SRTM, Surfer\n"
"\n"
"ENVI with its .hdr, in any interleave.  Esri's .bil, .bip, .bsq and .flt\n"
"with theirs, and the ASCII grid.  SRTM's .hgt, which is placed by its\n"
"name and by nothing inside it.  Surfer's grids, text and binary.  Where\n"
"there are two files, open either.\n"
"\n"
"  What a value is\n"
"\n"
"Samples are read as float32 whatever they are stored as, and the file's\n"
"real type is carried alongside so the status line can say uint16 rather\n"
"than pretending.  NaN always means no value.\n"
"\n"
"  A file cut short\n"
"\n"
"It is refused rather than opened.  Every reader works out where the data\n"
"has to end, compares that with the file, and says how much never\n"
"arrived:\n"
"\n"
"    geotty: survey.gty: truncated -- 4096x4096 float32 in 5 levels needs\n"
"    85.3 MB and the file has 40.0 MB, so 45.3 MB never arrived\n"
"\n"
"This is worth refusing rather than working around.  The header and the\n"
"directory live at the front of a file and survive being cut, so a\n"
"truncated raster looks perfectly well formed; every read past the end\n"
"then fails, and a failed read is drawn as nodata.  An interrupted\n"
"download would show as a survey with a hole in it -- a claim about the\n"
"ground made out of a fact about the file.  Copy it again.\n"
"\n"
"  Points and lines\n"
"\n"
"Not every survey is a grid, and the grid is not the measurement.  Flight\n"
"lines, gravity stations and soil samples are drawn where they were taken,\n"
"one mark per reading, through the same color ramp the grids use.  Nothing\n"
"is interpolated: between two flight lines there is no reading, and the gap\n"
"stays a gap.\n"
"\n"
"An ESRI shapefile opens by its .shp.  The .dbf beside it supplies the\n"
"attributes and the .prj the coordinate system; both are optional.  Points,\n"
"multipoints, polylines and polygons are read, including their Z and M\n"
"variants.  Each numeric column of the .dbf is a band, so :band picks the\n"
"channel and :info names it, exactly as for a multi-band grid.\n"
"\n"
"    geotty flight.shp             the lines, colored by the first field\n"
"    geotty --cmd \"band 2\" flight.shp   colored by the second\n"
"\n"
"  GeoPackage\n"
"\n"
"Every layer with shapes in it.  survey.gpkg opens the first, and\n"
"survey.gpkg:roads the one called roads, anywhere a file is named; I\n"
"lists them.  What another program has written and not yet merged is read\n"
"too, so a layer being edited in QGIS is current.\n"
"\n"
"  GeoJSON, KML, KMZ and GPX\n"
"\n"
"Every kind of point, line and polygon, with each number a feature\n"
"carries as a band.  A polygon is drawn as its outline.\n"
"\n"
"  LAS and ASEG-GDF2\n"
"\n"
"LAS point clouds: elevation, intensity, class, return, time and color as\n"
"bands.  Past two million points every Nth is taken, and I says which N.\n"
"LAZ is compressed LAS and is refused with the command that unpacks it.\n"
"\n"
"ASEG-GDF2 is survey lines as a .dfn that describes a .dat; open either.\n"
"\n"
"  Delimited text -- CSV, XYZ, whatever it is called\n"
"\n"
"Comma, tab, semicolon, bar or whitespace, with a header or without one.\n"
"Which columns hold the coordinates is worked out from the numbers, not\n"
"from their names and not from their order, because in practice neither can\n"
"be relied on -- the same survey arrives as X,Y or EASTING,NORTHING or E,N\n"
"or nothing at all, in any order.\n"
"\n"
"What it looks for, and why it works:\n"
"\n"
"  Plot two channels of a survey against each other and you get a curve --\n"
"  both are smooth functions of where the aircraft was, so the pair leaves\n"
"  most of the plane empty.  Plot the coordinates against each other and\n"
"  you get the survey, which reaches nearly everywhere.  So the coordinate\n"
"  pair is the one that fills its own bounding box.\n"
"\n"
"  Where two pairs fill it equally -- and they do, since the easting is as\n"
"  constant along a north-south line as the line number is -- the one whose\n"
"  two ranges are closest in size wins.  That is a statement about units:\n"
"  eastings and northings are both meters, line numbers are neither.\n"
"\n"
"  A column that climbs by the same step every row is a fiducial or a\n"
"  record number, never a coordinate, however well it correlates with one.\n"
"\n"
"  A column that holds one value for a long run of readings and then\n"
"  another is a candidate for the line number, which is what groups the\n"
"  file into flight lines.  Without one the readings are drawn as loose\n"
"  points.\n"
"\n"
"  It has to group them into something line-shaped, though, or it is a\n"
"  survey year, a batch or a job number -- all of which repeat the same\n"
"  way and none of which is a line.  So each run is measured across its\n"
"  own long axis: a flight line is thin whichever way it was flown, and\n"
"  a year of gravity stations covers the survey.  A published survey of\n"
"  168 stations whose Year held three values was drawn as three flight\n"
"  lines before this, joining stations hundreds of kilometers apart.\n"
"\n"
"Every remaining numeric column is a band.  What it decided is in :info and\n"
"is worth a glance the first time a file is opened:\n"
"\n"
"    stored as text, 16000 readings on 40 lines, x=X y=Y (projected)\n"
"\n"
"The word in brackets is how it knew: degrees where the pair is a bounded\n"
"longitude and latitude, in which case the coordinate system is taken to be\n"
"EPSG:4326; projected where the numbers are large; spread where it fell\n"
"back on which pair covers the most ground.\n"
"\n"
"Which of the pair is east and which is north is a separate question, and\n"
"the numbers answer it only sometimes: a value past ninety cannot be a\n"
"latitude, so a survey wider than that settles itself.  Inside ninety, a\n"
"name settles it; with no header there is nothing left, the file's order\n"
"stands, and the brackets say so rather than letting a survey drawn on\n"
"its side look as certain as one drawn right:\n"
"\n"
"    stored as text, 14559 readings, x=column 1 y=column 2\n"
"    (degrees, order guessed)\n"
"\n"
"And it says so when the file opens, rather than waiting to be asked:\n"
"`:info` is the one place somebody who does not already suspect a\n"
"problem will not look.\n"
"\n"
"    x and y were guessed; :swapxy if the survey is on its side\n"
"\n"
"`:swapxy` is the remedy, and it is the only thing that can be: no rule\n"
"read off the file settles which column is which, so the answer has to\n"
"come from the person looking at the picture.  It exchanges the two\n"
"columns of the survey already open, re-frames it, and says which way\n"
"round it now is; typing it again puts the file back the way it has\n"
"them.  Nothing is written -- the readings are the ones already in\n"
"memory, read the other way round.\n"
"\n"
"    geotty survey.csv             the columns as the file has them\n"
"    geotty --cmd swapxy survey.csv    the other way round\n"
"\n"
"Marks and any selection are dropped, because both are positions and\n"
"every one of them would now name a different reading.  A session\n"
"records it, so a survey put right stays right.  On a grid it refuses:\n"
"a grid's axes are in its geotransform and are not a guess.\n"
"\n"
"A header in the file is the better remedy, and it need only name one\n"
"of the two.\n"
"\n"
"    geotty survey.csv             the readings, colored by the first\n"
"                                  channel that is not a counter\n"
"    geotty --cmd \"auto 2 98\" survey.csv    stretched to the readings in view\n"
"\n"
"`a` stretches the color range to the readings on screen, the way it does\n"
"to the samples on screen for a grid, and `:hist` counts those same\n"
"readings -- which is where one hot line shows itself, and the reason to\n"
"reach for either.  A selection narrows both.  The readout answers from\n"
"the nearest reading within three screen pixels of the cursor, and says\n"
"-- beyond that, which between two lines is the honest answer.\n"
"\n"
"`:contour` and `:hillshade` are the two that cannot follow, and say so\n"
"by name: one traces a sampled grid and the other differentiates it, and\n"
"readings are neither  (:h contour).\n"
"\n"
"One thing to know about color here, which does not arise for a grid: the\n"
"background between readings means there is no reading, so a reading\n"
"drawn the color of the background cannot be seen.  gray starts at black\n"
"and magma within four of it, so under either the coldest line of a\n"
"survey disappears and the survey looks as though it has a gap in it.\n"
"viridis, turbo and coolwarm start well clear; so does gray inverted.\n"
"The color is the value and geotty will not nudge it, so this is a note\n"
"rather than a fix.\n"
"\n"
"Text with numbers in it but no table is refused, and the refusal says\n"
"the shape it found: a compilation delivered as one reading a line is\n"
"\"1 column of 510000 rows\", which is not something geotty can draw -- one\n"
"column cannot say where a reading is -- but is not an empty file\n"
"either, and the two are worth telling apart before you go looking for\n"
"a corrupt download.\n"
"\n"
"A column of geometry written as WKT -- POINT (3 4), LINESTRING and the\n"
"rest, which is what PostGIS and ogr2ogr write -- is read as the shapes\n"
"it spells, and the search above is not needed.\n"
"\n"
"  Standard input\n"
"\n"
"- in place of a file name is standard input, and whatever arrives is\n"
"told apart the same way as a file.  It is held in memory, so it is for\n"
"what fits; a format with a second file beside it -- an ERS pair, a\n"
"shapefile's attributes -- has nowhere to find the other half.\n"
"\n"
"    ogr2ogr -f GeoJSON /vsistdout/ wells.tab | geotty -\n"
"\n"
"  Something else entirely\n"
"\n"
"A file that is none of the above is refused by what is inside it rather\n"
"than by what it is called, and the message says what it appears to be: a\n"
"PNG, a GRIB file, a zip that wants unpacking first, or the HTML error\n"
"page a failed download leaves behind under the name of the dataset it\n"
"did not fetch.  Where converting would help, it names the command\n"
"with the file already in it.\n"
"\n"
"  When GDAL is the answer\n"
"\n"
"For a file this cannot open -- JPEG 2000, GRIB, ECW, MrSID, MapInfo, an\n"
"Esri geodatabase -- GDAL is a companion program, not a dependency:\n"
"\n"
"    gdal_translate -co TILED=YES -co COMPRESS=DEFLATE in.tif out.tif\n"
"    gdaladdo -r average out.tif 2 4 8 16\n"
"\n"
"The second line is worth running on anything large.  Without overviews\n"
"the viewer has to read full-resolution data to draw a zoomed-out view,\n"
"and it will be slower for it -- measurably: 149 ms against 3.8 ms on one\n"
"survey.\n"},

/* Four, not one: `ternary` arrived and `t`, `te` and `ter` stopped
   naming one topic.  Vim resolves an ambiguous abbreviation by
   refusing rather than by guessing, and so does this. */
{"terminal", 4, "Terminals and graphics",
"At startup geotty asks the terminal what it can do and picks a way to\n"
"draw.  An answer from the terminal beats a claim in the environment.\n"
"\n"
"  Backends\n"
"\n"
"    sixel     how Windows Terminal is driven\n"
"    iterm     the iTerm2 inline image protocol; how WezTerm is driven\n"
"    quadrant  2x2 pixels per cell, in text; drawn everywhere, and what\n"
"              mintty gets\n"
"    sextant   2x3 per cell, so half again the detail -- and half again\n"
"              the color error, since a cell carries two colors\n"
"              whatever its size.  Not every font has the glyphs, so it\n"
"              is never chosen automatically, and its 2x3 grid wants a\n"
"              cell divisible by two and by three\n"
"    ansi      half blocks, 1x2 per cell.  The coarsest grid and the\n"
"              only exact one: one subpixel takes the foreground and\n"
"              one the background, so nothing is averaged away\n"
"\n"
"    :gfx                        which one is drawing, and why\n"
"    :gfx sextant                try it\n"
"    :gfx auto                   back to the one geotty would choose\n"
"    geotty --gfx ansi survey.tif    from the command line\n"
"\n"
"An override is obeyed and never second guessed.  If what the terminal\n"
"said means it cannot draw, the status line says so and names one that\n"
"can:\n"
"\n"
"    iterm may not draw: mintty has no iTerm2 images -- :gfx quadrant\n"
"\n"
"That is a warning rather than a refusal, because the evidence can be\n"
"wrong -- but a blank window with a working status line looks exactly\n"
"like a broken program, so it is worth a line.\n"
"\n"
"  A terminal geotty has never met\n"
"\n"
"Nothing is decided by which terminal this is believed to be when the\n"
"terminal can be asked.  One that lists Sixel in its device attributes\n"
"is sent Sixel; one that names itself WezTerm or iTerm2 is sent that\n"
"protocol; anything else is drawn in characters, which every terminal\n"
"has.  So an unfamiliar terminal gets a picture, and the worst it gets\n"
"is a coarser one than it could have drawn -- :gfx sixel is how to\n"
"find out, and :gfx auto is the way back.\n"
"\n"
"What geotty does with the replies of some two dozen terminals is a table\n"
"in its tests.  Four of them were captured here; the rest are written\n"
"from each terminal's documentation and say so, so that table is what\n"
"to correct when one of them turns out to answer differently\n"
"(docs/TERMINALS.md).\n"
"\n"
"  A terminal that answers late\n"
"\n"
"The questions above are asked once at startup and waited on for a\n"
"quarter of a second.  Over ssh, or on a terminal that is slow to\n"
"answer, the reply lands after that -- and geotty now takes it when it\n"
"arrives, changes the backend if the answer changes the choice, and says\n"
"so:\n"
"\n"
"    WezTerm answered late; drawing with iterm now\n"
"\n"
"Until it did, a terminal that answered a moment too slowly drew blocks\n"
"for the rest of the session with \"terminal did not answer\" on the\n"
"status line, and nothing but restarting geotty recovered it.  A backend\n"
"you named yourself is never replaced this way: --gfx and :gfx are\n"
"instructions, and an instruction does not expire because a reply turned\n"
"up.\n"
"\n"
"  When the picture looks wrong\n"
"\n"
"    a grid of boxes         sextant glyphs this font lacks; :gfx quadrant\n"
"    a subtly uneven grid    the character cell does not divide by the\n"
"                            backend's own grid, so the terminal rounds\n"
"                            and one row or column is a pixel short in\n"
"                            every cell, at every zoom.  A 10x20 cell\n"
"                            gives sextant rows of 7/7/6 -- the short\n"
"                            band is a seventh under its neighbors --\n"
"                            and a 9x21 gives quadrants uneven rows\n"
"                            *and* columns.  geotty names the sizes when\n"
"                            you choose a backend:\n"
"\n"
"                              sextant: a 10x20 cell gives rows 7/7/6,\n"
"                              not thirds\n"
"\n"
"                            The remedy is a font size whose cell the\n"
"                            grid divides -- for sextants an even width\n"
"                            and a height that is a multiple of three,\n"
"                            and then the bands are exactly equal and\n"
"                            none of this can arise.  Measured in\n"
"                            WezTerm by photographing one row of each\n"
"                            single-band glyph and counting the ink:\n"
"\n"
"                              height  18 24 39     even\n"
"                                      20 22 28 43  7/7/6, 8/7/7,\n"
"                                                   10/9/9, 15/14/14\n"
"                              width   10 12 14     even\n"
"                                       9 11        5/4, 6/5\n"
"\n"
"                            font_size 12 gave a 12x24 cell there,\n"
"                            which divides on both axes.  :stats says\n"
"                            what your own cell is, and geotty names the\n"
"                            sizes when you choose the backend\n"
"    a few cells sitting     a cell with a vertical edge through it is\n"
"    half a cell sideways    drawn as a left or right half block, and\n"
"                            those two are the only glyphs sextant\n"
"                            borrows from Block Elements -- the other\n"
"                            sixty come from Legacy Computing.  A\n"
"                            terminal that drew the two families to\n"
"                            different metrics would put those cells\n"
"                            half a cell out.  WezTerm does not: forty\n"
"                            of each glyph then a bar, photographed,\n"
"                            put every bar in the same column.  So this\n"
"                            is a thing to rule out rather than the\n"
"                            answer -- a font supplying its own Legacy\n"
"                            Computing glyphs, or custom_block_glyphs\n"
"                            turned off, is how the two come apart.\n"
"                            tools\\glyphcheck.ps1 shows it in your own\n"
"                            terminal; :gfx quadrant takes every glyph\n"
"                            from one family and cannot show it at all\n"
"    rows of unequal         between magnifications the samples cannot\n"
"    thickness, changing     all be the same size: at 1.5 screen pixels\n"
"    with the zoom           per sample half of them get one pixel and\n"
"                            half get two, which is twice the thickness\n"
"                            of its neighbor for every other row.  It\n"
"                            is worst just magnified from 1:1 and fades\n"
"                            as the zoom grows -- 100% at 1.5 pixels per\n"
"                            sample, 50% at 2.5, 33% at 3.3, 12% at 8.\n"
"                            At a whole number of pixels per sample it\n"
"                            is not there at all: measured, every run\n"
"                            exactly equal at 2, 4, 5 and 8.  So\n"
"                            :zoom 0.5, :zoom 0.25 and :zoom 0.125 are\n"
"                            clean, and from :zoom 1 two presses of =\n"
"                            get there -- to within a rounding, since\n"
"                            the key steps by 1/sqrt(2) and squaring\n"
"                            that is not exactly a half, but the runs\n"
"                            it draws are all one length.  Nearest\n"
"                            neighbor is what makes this unavoidable\n"
"                            and is not negotiable: smoothing it away\n"
"                            would draw values the data does not have.\n"
"                            This and the uneven grid above compound,\n"
"                            and the pair is worse than either: on a\n"
"                            20-pixel cell at 1.5 rows per sample,\n"
"                            neighboring samples come out 6 and 14\n"
"                            screen pixels tall.  Every sample is the\n"
"                            same size when a sample covers a whole\n"
"                            number of subpixel rows, and either the\n"
"                            cell divides by the backend's grid or\n"
"                            those rows are a whole number of cells.\n"
"                            The second needs no change of font: a\n"
"                            sample covering a whole cell takes every\n"
"                            band exactly once however uneven they\n"
"                            are.\n"
"\n"
"                            Which zoom that is depends on the shape\n"
"                            of a subpixel and not just on the grid,\n"
"                            so it is worked out for you and named in\n"
"                            the same message:\n"
"\n"
"                              sextant: a 10x20 cell gives rows 7/7/6;\n"
"                              :zoom 4:1 is even\n"
"\n"
"                            Four rather than three, because a sextant\n"
"                            subpixel on that cell is 5 wide and 6.67\n"
"                            tall, so N:1 across is 0.75N down.\n"
"                            Photographed both: 3:1 drew runs of 13,\n"
"                            14 and 20 pixels and 4:1 drew every one\n"
"                            of them 20.  Reach for that first -- it\n"
"                            is one command and no change of font.\n"
"\n"
"                            Some cells have no even zoom worth\n"
"                            going to, and then it says so instead:\n"
"                            9x21 wants 14:1 for a sextant grid,\n"
"                            which is eleven samples across an\n"
"                            eighty-column window, and the font size\n"
"                            is the only lever left\n"
"    nothing at all          :gfx quadrant, which draws everywhere\n"
"    three or four colors   sixteen-color terminal; see Colors below\n"
"    softer than the screen  see Cell size below\n"
"\n"
"Why one protocol reaches a terminal and another does not is measured in\n"
"docs/TERMINALS.md; tools/passthru.exe measures it on your machine.\n"
"\n"
"  Colors\n"
"\n"
"No terminal answers a question about its own color depth, so it is read\n"
"from COLORTERM and TERM, raised for terminals known to be truecolor,\n"
"and never raised over what you asked for.\n"
"\n"
"    :col[ors]                   what is in force\n"
"    :colors true                twenty-four bit\n"
"    :colors 256                 the xterm palette\n"
"    :colors 16                  the basic sixteen\n"
"    :stats                      and where the guess came from\n"
"    geotty --colors 256 survey.tif\n"
"\n"
"The guess is sometimes wrong in a way that looks like a broken program:\n"
"tmux without RGB in its terminal-overrides mangles a twenty-four bit\n"
"escape, and a 256-color terminal at the far end of an ssh session shows\n"
"the wrong color rather than none.\n"
"\n"
"At sixteen, ask for a gray colormap.  A hue ramp has nowhere to land --\n"
"viridis collapses onto four unrelated hues and the structure goes with\n"
"it -- while a gray ramp lands on the four grays the terminal has and\n"
"still reads as data.  geotty says so when it detects sixteen.\n"
"\n"
"The manual is text rather than picture, and follows the conventions\n"
"other command-line programs use: color for a terminal, plain for a\n"
"pipe, NO_COLOR off, CLICOLOR_FORCE back on for the case a pipe is not\n"
"the end of the line, as in geotty --help all | less -R.  Set both and\n"
"NO_COLOR wins.  Neither touches the raster.\n"
"\n"
"  Detail while moving\n"
"\n"
"While the view is moving the picture may be drawn at half detail and\n"
"scaled back up, then redrawn sharp about a fifth of a second after the\n"
"keys stop.  A quarter of the pixels is a quarter of the work, so panning\n"
"stays responsive on a window where a full frame cannot.\n"
"\n"
"It only happens once a full frame has actually been measured too slow,\n"
"so a small window, a fast machine or a text backend never loses a pixel,\n"
"and a single key press draws sharp straight away.  :stats says when it\n"
"is happening, because a picture soft on purpose looks exactly like one\n"
"soft by accident.\n"
"\n"
"    drawn 1320x709 into 2640x1419 -- half detail while moving\n"
"\n"
"  What a frame costs\n"
"\n"
"Thirty frames of a magnetic survey, the same 200x50 window each\n"
"time, drawn by gtybench:\n"
"\n"
"    iterm     1800x850 pixels   7.1 ms\n"
"    sixel     1800x850          7.2\n"
"    sextant    400x150          1.1\n"
"    quadrant   400x100          1.0\n"
"    ansi       200x100          1.0\n"
"\n"
"A pixel backend draws twenty times the pixels for six times the\n"
"cost, which is the whole of the trade: a picture with detail in it\n"
"against one that arrives sooner.\n"
"\n"
"None of that is what a real terminal spends, because drawing the\n"
"frame is not the expensive part of showing it.  At 1760x989 through\n"
"iterm a frame costs about 34 ms, of which 11 is drawing, 4 is\n"
"encoding and 19 is writing two megabytes down the pipe.  A window\n"
"half the size costs a quarter as much on every line of that.\n"
"\n"
"  Cell size\n"
"\n"
"    :ce[ll]                     the cell size in use\n"
"    :cell 8x17                  set it by hand\n"
"\n"
"The terminal is asked how large a character cell is, and the frame is\n"
"built to fit the window that implies.  Windows Terminal answers a\n"
"nominal 10x20 whatever font is loaded, so on a smaller font the frame is\n"
"built too small and the terminal scales it up: it still fills the window\n"
"and still lands where it should, and only the detail is lost.  Setting\n"
"the real numbers there makes it worse rather than better -- the frame\n"
"grows, the same scaling is applied anyway, and the picture runs off the\n"
"window.  Measured and photographed both ways in docs/TERMINALS.md.\n"
"\n"
"`:cell WxH` is for the opposite case: a picture that does not fill the\n"
"window, or one drawn at the wrong shape, which means the reported cell\n"
"is wrong in a way the terminal does not compensate for.  Divide the\n"
"window's pixel width by its columns, and its height by its rows.\n"
"\n"
"  Tools\n"
"\n"
"    termcheck    an interactive check of the whole terminal layer\n"
"    passthru     what survives the pipe, measured rather than guessed\n"},

{"logging", 1, "Logging and debugging",
"Nothing can be printed while the alternate screen is up, so anything\n"
"worth knowing about a run goes to a log file instead.\n"
"\n"
"    set GEOTTY_LOG=geotty.log     (cmd)\n"
"    $env:GEOTTY_LOG=\"geotty.log\"  (PowerShell)\n"
"\n"
"    :log             say where diagnostics are going, if anywhere\n"
"    :log geotty.log  start writing them there\n"
"    :mes[sages]      every status message so far, scrollable\n"
"    :st[ats]         what the cache, terminal and frames are doing\n"
"\n"
"  Start with :stats\n"
"\n"
"It is the screen to open first when something is slow or looks wrong.\n"
"It says which backend was chosen and what the terminal answered, the\n"
"cell and framebuffer size, the scale and pyramid level being drawn, how\n"
"full the tile cache is and how often it is hitting, how many tiles are\n"
"still coming, and the smallest, mean and largest of the last thirty-two\n"
"frames -- a mean on its own hides the one bad frame, which is usually\n"
"the interesting one.\n"
"\n"
"  Where a frame goes\n"
"\n"
"    render 9.6  encode 16.6  write 48.1   (4881 KB to the terminal)\n"
"\n"
"Coloring the samples, encoding that into whatever the terminal speaks,\n"
"and writing the bytes.  The write is the one nobody suspects: it does\n"
"not show up in a profiler, and it is the whole reason a big terminal\n"
"cell costs so much.  A pixel backend sends the whole picture every\n"
"frame, so the bytes scale with the framebuffer, and the framebuffer is\n"
"the window in cells times the cell in pixels.  A terminal reporting a\n"
"22x43 cell over 120x34 cells is a 2640x1419 frame and about five\n"
"megabytes of writing.\n"
"\n"
"If that is where the time is, three things change it: a smaller font, a\n"
"smaller window, or a text backend  (:gfx sextant).\n"
"\n"
"The same numbers go to the log for any frame over two frame times, so a\n"
"slow one can be read afterward rather than caught in the act.\n"
"\n"
"  A cache too small for the view\n"
"\n"
"This looks like a slow machine and is not.  If the tile cache cannot\n"
"hold what the viewport needs at once, every frame drawn evicts tiles the\n"
"next frame wants, they are read again, they land again, and the viewer\n"
"redraws for ever without the picture improving -- the same picture,\n"
"assembled out of different pieces each time, at full tilt with the fan\n"
"on.  geotty notices and stops:\n"
"\n"
"    the cache cannot hold this view -- it will not sharpen; raise --cache MB\n"
"\n"
"Panning again clears it, because the next view may fit where that one\n"
"did not.  :stats shows the evictions that give it away: a viewport still\n"
"loading takes misses and evicts nothing, while one too big for the cache\n"
"evicts on every frame.\n"
"\n"
"  Messages you did not finish reading\n"
"\n"
"The status line shows one message and loses it on the next keystroke,\n"
"which is exactly the wrong behavior for the one you were still reading.\n"
":messages keeps the last sixty-four, scrolls with the same keys as the\n"
"manual, and opens at the end where the newest are.\n"
"\n"
"  What the log holds\n"
"\n"
"    every command as it was typed, which is what makes a session\n"
"      reproducible -- and --keys arrives as one normal line, so a\n"
"      scripted run is recorded whole\n"
"    what the terminal answered when asked what it supports\n"
"    which backend was chosen, and every input to that decision\n"
"    what each file turned out to be: size, type, tiling, levels,\n"
"      nodata, CRS\n"
"    the geometry of each new frame\n"
"    any frame over two frame times, and what it was drawing\n"
"    every status message\n"
"\n"
"Each line carries a timestamp in milliseconds since the program started.\n"
"\n"
"  Narrowing it down\n"
"\n"
"The log, plus :i, plus --render of the same view, is usually enough to\n"
"say whether the fault is in the data, the drawing or the terminal.\n"
"\n"
"    geotty --workers 0 survey.tif    read tiles on the main thread; slower,\n"
"                                 but takes threading out of the picture\n"
"    geotty --render out.png ...  the same frame, without any terminal\n"},

{"limits", 3, "What geotty does not do",
"geotty is a viewer.  It never writes to a dataset, never converts one,\n"
"and never produces spatial output of any kind: a file it has opened is\n"
"opened for reading and is left exactly as it was found.\n"
"\n"
"That is not a gap waiting to be filled.  A viewer that edits is two\n"
"programs, and the second one needs an undo model, a way to write changes\n"
"back, a conflict model and a much larger claim on your trust.  Refusing\n"
"all of it is what keeps this one small enough to be correct.\n"
"\n"
"Four things are written, and all four are pictures of a session rather\n"
"than data: a PNG of what is on screen, a diagnostic log, a session file\n"
"of paths and settings  (:h session), and text on the clipboard when you\n"
"press y in a panel  (:h inspect) -- the characters already on the\n"
"screen, and nothing the panel does not show.\n"
"\n"
"So the answer to most of what follows is another program, and geotty's\n"
"part is to name it rather than to run it -- and to be easy to put beside\n"
"it in a pipeline  (:h shell):\n"
"\n"
"    gdalwarp          reproject, warp, resample to disk\n"
"    gdal_translate    convert between formats\n"
"    gdaldem           slope, aspect, terrain products\n"
"    cs2cs             transform coordinates\n"
"    ogr2ogr           convert points, lines and polygons\n"
"\n"
"Datums are the sharpest edge of that.  A position is computed on the\n"
"ellipsoid the file names and reported there, and no shift between one\n"
"datum and another is applied -- so a grid on AGD66 reads some two\n"
"hundred meters from where the same ground reads on WGS 84, and a\n"
"NAD27 grid about thirty.  That is a real disagreement and it is not\n"
"rounding.  Doing better needs the shift parameters, the grid files\n"
"that refine them, and a policy for which of several to use, all of\n"
"which is what PROJ is; cs2cs is the tool.  Six hundred and fifty\n"
"systems can be placed on their own ellipsoid  (:h inspect), and none\n"
"of them is moved onto another.\n"
"\n"
"Processing is not here either, and is not planned: leveling and\n"
"micro-leveling, tie-line adjustment, despike and decorrugation filters,\n"
"IGRF and diurnal correction, upward and downward continuation, reduction\n"
"to the pole and pseudogravity, derivatives and analytic signal, Euler\n"
"deconvolution, filtering, gridding and decimation.  A survey arrives\n"
"already processed and this looks at it; Geosoft, Oasis montaj and GDAL\n"
"are where that work is done.\n"
"\n"
"Nor is it a GIS, a layer manager or a text editor.  Vim and Neovim remain\n"
"the tools for text and this is the visualization counterpart; the two\n"
"cooperate through a command line rather than by growing into each other.\n"
"\n"
"See also  :h session  :h formats  :h intro\n"},

{"agent", 5, "Driving geotty from a program",
"This topic is for programs driving geotty rather than for people reading\n"
"at a keyboard, which is why it is not in the topic list.  It is about\n"
"getting answers and pictures out of a program that normally draws to\n"
"a terminal, when there is no terminal to draw to.\n"
"\n"
"  The shape of a run\n"
"\n"
"Every run is one shot.  Options set a view up, geotty answers what was\n"
"asked, writes what was asked for, and exits.  There is no session.\n"
"\n"
"A dataset may arrive on standard input, named - where a file would be.\n"
"It is read to its end and then behaves as a file in every way; all the\n"
"answers and the picture are the same as the file's would be.\n"
"\n"
"    gdal_translate -q -of GTiff m.grib2 /vsistdout/ | geotty --print crs -\n"
"\n"
"An empty pipe is refused with exit status 1 and the words standard\n"
"input was empty, which is what a failed command upstream looks like\n"
"from here.  More than 1024 MB is refused too: a pipe is held in memory\n"
"and a file is not.\n"
"\n"
"Without --print or --render geotty wants a terminal and says so rather\n"
"than drawing nothing:\n"
"\n"
"    geotty: standard output is a file rather than a terminal, so there is\n"
"        nowhere to draw -- run geotty in a terminal, or ask it a question\n"
"        instead: --print WHAT writes an answer and --render FILE.png\n"
"        writes a picture\n"
"\n"
"The wording names the stream it found -- redirect input as well and it\n"
"says so of both -- but every variant names --print and --render, which\n"
"is the part a program should match on if it must.\n"
"\n"
"  Exit status\n"
"\n"
"    0   it did what was asked\n"
"    1   the command line was fine and the work failed: the file would\n"
"        not open, the picture would not write, a --cmd was refused, or\n"
"        an option could not be honored -- --ternary with two files\n"
"    2   the command line was wrong: an unknown option or value, or no\n"
"        dataset named\n"
"\n"
"  Setting the view up\n"
"\n"
"--cmd runs one : command before the first frame, and may be given more\n"
"than once.  Several can share one --cmd, separated by a bar.  A --cmd\n"
"that fails stops the run, names itself, and exits 1.\n"
"\n"
"    geotty --cmd \"cmap magma\" --cmd \"auto 5 95\" --render fig.png survey.gty\n"
"    geotty --cmd \"cmap magma | auto 5 95\" --render fig.png survey.gty\n"
"\n"
"    geotty --cmd \"cmap nosuch\" survey.gty\n"
"    geotty: --cmd cmap nosuch: unknown colormap: nosuch -- try gray, viridis\n"
"    exit status 1\n"
"\n"
"--keys presses keys instead.  Typing something wrong is not a failure:\n"
"the complaint goes where a complaint goes, and --print messages fetches\n"
"it afterward.\n"
"\n"
"    geotty --keys 10j5l --render fig.png survey.gty\n"
"    geotty --keys xv8l6j --print status survey.gty\n"
"\n"
"  Asking\n"
"\n"
"--print writes one answer to standard output.  It may be given more than\n"
"once, the answers come in the order asked, and they come after --render\n"
"has drawn.\n"
"\n"
"    value      one number, or a word: nodata, or -- for outside\n"
"    position   two numbers, in the file's own units\n"
"    level      the pyramid level drawn; 0 is the data itself\n"
"    curve      every band there: number, value, name, a line a band\n"
"    status     the whole readout line\n"
"    info       size, tiling, nodata, CRS, extent, and all of meta\n"
"    feature    the text columns of the shape there: `NAME=Ohio  ID=39`\n"
"    meta       what the file says of itself, `key: value`, one a line\n"
"    crs        the system as EPSG:N; a name if it has no code, or none\n"
"    extent     xmin ymin xmax ymax, in the file's own units\n"
"    region     the selection box in the same shape, or none\n"
"    stats      cache, terminal, frames\n"
"    buffers    the buffer list, as :ls draws it\n"
"    layers     the stack, top first, and which of them are hidden\n"
"    messages   what the status line said and lost\n"
"    evenzoom   the N of N:1 at which samples draw evenly  (:h options)\n"
"\n"
"    geotty --zoom 1 --cmd \"goto 602400 6897600\" --print value survey.gty\n"
"    36.9315567\n"
"\n"
"    geotty --zoom 1 --cmd \"goto 602400 6897600\" --print position survey.gty\n"
"    602425.00 6897575.00\n"
"\n"
"    geotty --zoom 1 --cmd \"goto 500025 6999975\" --print value survey.gty\n"
"    nodata\n"
"\n"
"    geotty --zoom 1 --cmd \"goto 0 0\" --print value survey.gty\n"
"    --\n"
"\n"
"crs, extent and region are each one line shaped as another program's\n"
"argument, so no answer needs taking apart  (:h shell):\n"
"\n"
"    geotty --print crs survey.gty\n"
"    EPSG:32755\n"
"\n"
"    geotty --print extent survey.gty\n"
"    500000 6795200 704800 7000000\n"
"\n"
"    geotty --keys v10j20l --print region survey.gty\n"
"    602400 6846400 704800 6897600\n"
"\n"
"extent and region are xmin ymin xmax ymax in the file's own units, the\n"
"order gdalwarp -te and ogr2ogr -spat take.  crs is EPSG:N wherever the\n"
"file gives a code or names a system that has one; a system with no\n"
"code comes back as its name, and a file that records none answers the\n"
"word none.  region answers none when no box is drawn, a line included.\n"
"\n"
"Every --cmd and --keys runs before any answer is printed, wherever on\n"
"the command line it was written.  One run answers about one view, so\n"
"two places are two runs -- which costs little, since nothing is read\n"
"but the tiles the answer needs.\n"
"\n"
"buffers is :ls without a terminal to draw it in -- the same rows from\n"
"the same code, so a program can see which buffer it is in and what the\n"
"others hold.  One row a buffer, % on the one being shown, # on the one\n"
"B flips back to, + on one whose session is unwritten:\n"
"\n"
"    geotty --print buffers a.geotty b.geotty\n"
"\n"
"layers is the same for a stack, top first, and it is the only way to\n"
"ask which of them are hidden: the status line names the active dataset\n"
"and no other, so a session reloaded with a layer hidden reads exactly\n"
"like one with none hidden.\n"
"\n"
"    geotty --print layers --cmd \"layers on\" k.gty th.gty u.gty\n"
"\n"
"nodata is a reading the survey did not take; -- is outside the survey\n"
"altogether.\n"
"\n"
"A name that came out of the file -- a band, a system -- has any control\n"
"character in it replaced by ?, in an answer and in a refusal alike, so\n"
"nothing a dataset contains can reach a terminal as an escape sequence by\n"
"way of geotty.  Newlines and tabs in geotty's own layout are kept.\n"
"\n"
"value, position and level are one answer with no sentence around them,\n"
"which is what something parsing the output wants.  A place with no value\n"
"reads as a word rather than a number, so an answer can never be mistaken\n"
"for a reading.  The position names the center of the sample that\n"
"answered, not the point that was asked about -- which is why the answer\n"
"above does not echo the goto.\n"
"\n"
"  Drawing\n"
"\n"
"    geotty --render out.png --size 1600x1000 survey.gty\n"
"\n"
"The same command line writes the same bytes, whatever --workers is set\n"
"to.  So a picture can be cached on the command line that made it, and\n"
"two runs compared byte for byte to see whether anything changed.  The\n"
"one exception says so on standard error: a tile cache too small to hold\n"
"the view never settles, and a larger --cache is the remedy.\n"
"\n"
"A selection is measured against the frame that was drawn, so --render\n"
"with --print status gives the same statistics whatever --workers is\n"
"set to, as the picture does.  Without --render no frame is drawn and\n"
"the numbers are whatever the keys left behind, which can be read from\n"
"tiles that had not arrived yet: ask for both if you want them to\n"
"agree run to run.\n"
"\n"
"When the picture is written, its path is echoed to standard output --\n"
"after any --print answers -- so a script can pick up exactly the file\n"
"it asked for.\n"
"\n"
"An overlay that was asked for and could not be drawn also says so on\n"
"standard error, naming the file it is missing from and the remedy.  A\n"
"person watching the status line is told at once; without this a program\n"
"asked for contours, got a picture with none, and had no way to tell that\n"
"from a viewer whose contours do not work:\n"
"\n"
"    geotty --render fig.png --cmd \"contour on\" survey.gty\n"
"    geotty: fig.png has no contours: the view is too far out to place\n"
"    them -- zoom in, or --zoom with a closer ratio\n"
"\n"
"A session file (:h session) is the other end of the same bargain: a\n"
"person writes their arrangement with :w, and a program renders exactly\n"
"what they were looking at.  Its lines run before any --cmd, so a --cmd\n"
"overrides the file:\n"
"\n"
"    geotty --render fig.png day2.geotty\n"
"    geotty --render fig.png --cmd \"cmap gray | bar off\" day2.geotty\n"
"\n"
"  Reading a value rather than an average\n"
"\n"
"--zoom 1 matters whenever a value is wanted.  At any other scale the\n"
"readout comes from a pyramid level, which is an average of samples\n"
"rather than one of them.  The level is always named, so a printed line\n"
"never claims more than it knows.\n"
"\n"
"    geotty --zoom 1 --cmd \"probe 100 200\" --print value --print level k.gty\n"
"\n"
":probe COL ROW asks about a raster position whether or not it is on\n"
"screen, so a value can be read without arranging the view around it.\n"
"\n"
"  Recipes\n"
"\n"
"A figure with a stretch and a color bar:\n"
"\n"
"    geotty --render fig.png --cmd \"cmap magma|auto 5 95|bar on\" survey.gty\n"
"\n"
"Two dates, split by a line or subtracted:\n"
"\n"
"    geotty --render change.png --swipe 2019.tif 2024.tif\n"
"    geotty --render change.png --diff 2019.tif 2024.tif\n"
"\n"
"A radiometric ternary from three channels:\n"
"\n"
"    geotty --render tern.png --ternary k.gty th.gty u.gty\n"
"\n"
"Shaded relief, lit from the northwest:\n"
"\n"
"    geotty --render sun.png --cmd \"hillshade gray|hillshade az 315\" k.gty\n"
"\n"
"Contours over the colors, every fifth line heavier.  The zoom is not\n"
"decoration: contours need about three screen pixels per sample before\n"
"there is room to draw a curve, and a fitted view of a large survey has\n"
"fewer  (:h contour).\n"
"\n"
"    geotty --render c.png --cmd \"zoom 0.2|contour 10|contour index 5\" k.gty\n"
"\n"
"A labeled grid in the file's own units -- labels come on with the\n"
"grid, and `grid labels off` takes them away:\n"
"\n"
"    geotty --render g.png --cmd \"grid 20000\" survey.gty\n"
"\n"
"The statistics of a rectangle, with no picture at all:\n"
"\n"
"    geotty --keys v10j20l --print status survey.gty\n"
"\n"
"Everything the file says about itself:\n"
"\n"
"    geotty --print info survey.tif\n"
"\n"
"Where a frame went, for every frame rather than the slow ones:\n"
"\n"
"    set GEOTTY_LOG=geotty.log\n"
"    set GEOTTY_FRAME_LOG_MS=0\n"
"\n"
"  What catches programs out\n"
"\n"
"A file is recognized by what is inside it and not by its name.  A .gty\n"
"called .tif opens; a text file called .gty is refused, and the refusal\n"
"says what it looks like instead.\n"
"\n"
"A --render or --print run reads its files once and exits, so nothing\n"
"reloads underneath it.  An interactive session is the opposite: it\n"
"watches every open file and follows a rewrite within half a second,\n"
"which is worth knowing if a script writes a file somebody is looking\n"
"at.  A file caught mid-write is not shown -- the reload waits for the\n"
"writing to stop, and refuses one shorter than its own header claims.\n"
"\n"
"A dataset with no coordinate system says so rather than inventing one.\n"
"Outside the raster, --print value answers `--` and --print position\n"
"still answers coordinates -- a place with no reading is still a place.\n"
"\n"
"--print stats reports on the cache and the frames, and has nothing to\n"
"report until something has been drawn.  Ask for a picture first, or\n"
"expect zeros.\n"
"\n"
"Part of --print status is the same, and it is the part worth having.\n"
"The hillshade z that was measured, and whether the contours or the grid\n"
"came out too fine to draw, are known only to a frame that was drawn:\n"
"\n"
"    geotty --cmd \"hillshade on\" --print status survey.gty\n"
"    ...  shade 315/45 z auto  ...\n"
"\n"
"    geotty --cmd \"hillshade on\" --render fig.png --print status survey.gty\n"
"    ...  shade 315/45 z242* per meter  ...\n"
"\n"
"A warning behaves the same way and matters more, because it is absent\n"
"rather than approximate: ask for contours too fine to draw and, without\n"
"a rendered frame, nothing says so.  Absent reads as nothing wrong,\n"
"which is the wrong thing to conclude when the overlay just asked for is\n"
"not on the picture.  The rest of the line -- the position, the value,\n"
"the range, the colormap, the shape of the file -- is known without\n"
"drawing anything.\n"
"\n"
"--colors applies to the text backends only.  A pixel backend sends real\n"
"color whatever it is set to.\n"
"\n"
"The status line sheds fields to fit the window it is drawn in.  Ask for\n"
"--print status, which composes at full width, rather than reading a\n"
"photograph of a terminal.\n"
"\n"
"Messages are kept even when the status line has moved on, so a run that\n"
"did something surprising can be asked what it said.  The \\r matters: a\n"
"typed `:` line runs on Enter, and a sequence that ends before Enter is\n"
"abandoned, exactly as it would be at the keyboard:\n"
"\n"
"    geotty --keys \":cmap nosuch\\r\" --print messages survey.gty\n"
"\n"
"The same ring answers a question as readily as a complaint, which is how\n"
"a program reads the state back.  A `?` on a switch asks instead of\n"
"setting, several commands share one --cmd, and every answer is kept:\n"
"\n"
"    geotty --cmd \"contour?|grid?|bar?|border?\" --print messages survey.gty\n"
"    contour off\n"
"    grid off\n"
"    bar on\n"
"    border on\n"
"\n"
"Each answers in its own words, so a switch with more to say says it --\n"
"`grid every 20000` rather than `grid on`.  Asking changes nothing and\n"
"cannot stop a run: a question about a command that is not a switch says\n"
"so and still exits 0, and only a name that is not a command at all\n"
"fails.\n"
"\n"
"    geotty --cmd \"fit?\" --print messages survey.gty\n"
"    fit is not a setting to ask about\n"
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

const gty_cmd_doc *gty_cmd_table(int *n)
{
    if (n) *n = (int)(sizeof CMDS / sizeof CMDS[0]);
    return CMDS;
}

const gty_help_topic *gty_help_table(int *n)
{
    if (n) *n = (int)(sizeof TOPICS / sizeof TOPICS[0]);
    return TOPICS;
}

const gty_key_doc *gty_key_table(int *n)
{
    if (n) *n = (int)(sizeof KEYS / sizeof KEYS[0]);
    return KEYS;
}

const gty_cmd_doc *gty_cmd_resolve(const char *verb, const char **amb,
                                 int *namb, int maxamb)
{
    int i = resolve(verb, CMDS, sizeof CMDS[0],
                    (int)(sizeof CMDS / sizeof CMDS[0]),
                    offsetof(gty_cmd_doc, name), offsetof(gty_cmd_doc, least),
                    amb, namb, maxamb);
    return i < 0 ? NULL : &CMDS[i];
}

void gty_help_ambiguity(char *out, int outsz, const char *typed,
                       const char **amb, int namb)
{
    int i, k;

    if (outsz < 1) return;
    /* One candidate is not an ambiguity, it is an abbreviation cut too
       short: "t is ambiguous: ternary" told the user two things and both
       were wrong.  Say what it is short of and how much is enough. */
    if (namb == 1) {
        snprintf(out, (size_t)outsz, "%s is short for %s -- more letters",
                 typed, amb[0]);
        return;
    }
    k = snprintf(out, (size_t)outsz, "%s is ambiguous: ", typed);
    if (k < 0 || k >= outsz) { out[outsz - 1] = 0; return; }
    for (i = 0; i < namb && k < outsz - 1; i++)
        k += snprintf(out + k, (size_t)(outsz - k), "%s%s",
                      i ? ", " : "", amb[i]);
}

const char *gty_help_nearest(const char *word)
{
    const char *names[192];
    const gty_help_topic *t;
    const gty_cmd_doc    *c;
    int i, nt, nc, k = 0;
    const int cap = (int)(sizeof names / sizeof names[0]);

    t = gty_help_table(&nt);
    c = gty_cmd_table(&nc);
    /* Hidden topics left out.  A suggestion is an advertisement, and they
       answer only to their exact name on purpose -- so the panel, which
       built this list itself and did not know that, was offering `agent`
       to anybody who mistyped a five-letter word. */
    for (i = 0; i < nt && k < cap; i++)
        if (!t[i].hidden) names[k++] = t[i].name;
    for (i = 0; i < nc && k < cap; i++) names[k++] = c[i].name;
    return gty_nearest_name(word, names, k);
}

const gty_help_topic *gty_help_resolve(const char *name, const char **amb,
                                     int *namb, int maxamb)
{
    int i = resolve(name, TOPICS, sizeof TOPICS[0],
                    (int)(sizeof TOPICS / sizeof TOPICS[0]),
                    offsetof(gty_help_topic, name),
                    offsetof(gty_help_topic, least),
                    amb, namb, maxamb);
    return i < 0 ? NULL : &TOPICS[i];
}

int gty_cmd_complete(char *buf, int bufsz, const char **amb, int maxamb)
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

/* Static: the @KEYS@ substitution below is the only caller, here or in the
   tests.  Its sibling gty_help_render_commands is not, because a test asks it
   whether every command reaches the manual -- a key has no abbreviation to
   get wrong, so the same question about keys is the table read back to
   itself.  Same rule shade_text was made static under: nothing belongs in a
   header because it looks symmetric with something that is used. */
static void gty_help_render_keys(gty_buf *out)
{
    int i, n;
    const gty_key_doc *k = gty_key_table(&n);

    for (i = 0; i < n; i++)
        gty_buf_printf(out, "    %-12s %s\n", k[i].keys, k[i].summary);
}

void gty_help_render_commands(gty_buf *out)
{
    int i, n;
    const gty_cmd_doc *c = gty_cmd_table(&n);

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

        gty_buf_printf(out, "    %-14s %-13s %s\n", spelled, c[i].args,
                      c[i].summary);
        if (c[i].example)
            gty_buf_printf(out, "    %-14s %s\n", "", c[i].example);
    }
}

/* Case-blind substring, ASCII.  The manual is written in English and the
   topic names are lowercase Latin; a reader typing "Color" means the same
   thing as one typing "color".  Folded here rather than with tolower()
   because that one reads the locale, and which letters are the same letter
   is not a thing this should ask the environment about. */
static int ascii_lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* Anchored to the start of a word, searching `hay` from `from` onward.
 *
 * An unanchored substring is not a search, it is a coincidence.  `:h om`
 * answered "in 27 topics" and ranked agent first with thirty-nine hits,
 * terminal second with thirty-five -- because "om" is inside from, some,
 * compute and comment, and what that list ordered by was how much
 * ordinary English each topic contains.  Every word of two or three
 * letters did the same.
 *
 * Only the start is anchored, not the end.  A reader who types "line"
 * means "lines" and "linear" too, and demanding both ends would throw
 * away the plurals the stem fall-back was added to catch.  The start of
 * `hay` counts as a word start; `from` on its own does not, or a second
 * pass over a body would take every position it happened to resume at
 * for a boundary. */
static const char *scan_ci(const char *hay, const char *from,
                           const char *needle)
{
    size_t n = strlen(needle);
    const char *p;

    if (!n) return NULL;
    for (p = from; *p; p++) {
        size_t k = 0;

        if (p > hay) {
            int c = ascii_lower((unsigned char)p[-1]);
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) continue;
        }
        while (k < n && p[k] &&
               ascii_lower((unsigned char)p[k]) ==
               ascii_lower((unsigned char)needle[k])) k++;
        if (k == n) return p;
    }
    return NULL;
}

static const char *find_ci(const char *hay, const char *needle)
{
    return scan_ci(hay, hay, needle);
}

/* Words a reader arrives with that this manual does not use.
 *
 * Not typos -- gty_nearest_name answers those -- and not fuzzy matches.
 * "dummy" is not a misspelling of "nodata"; it is what Geosoft calls the
 * same thing, and this program reads Geosoft grids, so somebody opening
 * one already has that word and no reason to guess ours.  It is the
 * argument the color distribution is named for: the people who need a
 * thing already have a word for it, and theirs is the one to answer to.
 *
 * Every row was measured, not guessed: a hundred and eleven words somebody
 * would plausibly type at a viewer for this kind of data were run through
 * `geotty --help` and the ones with no answer are what is here.  Add a row the
 * same way.  Guessing produces rows for words nobody types, which cost
 * nothing to carry and teach the next reader that guessing is how this is
 * done.
 *
 * It may grow, and tools\synonymcheck.py is what makes that safe.  A row
 * goes wrong in two ways and both are silent.  The target can stop being
 * in the manual, and then the row points at nothing.  Or the typed word
 * can *start* being in it -- a new topic, a new command, a paragraph that
 * happens to use it -- and then the row is at best redundant and at worst
 * a redirection away from the very thing the reader wanted.  The check
 * catches the second by asking the program: if `geotty --help mask` ever stops
 * saying "not a word this manual uses", the manual now uses it and this
 * row has to go.
 *
 * Deliberately absent, and the reason is the same for all of them:
 * "leveling", "reduction to pole" and the rest of processing, which geotty
 * does not do; "opacity" and "transparency", which layers do not have;
 * "northarrow" and "median", which are not drawn or computed.  A link
 * would be a confident answer to a question this program cannot answer,
 * and that is worse than "no help for that".
 *
 * Measured a second time with sixty-two more words, drawn from what the
 * GIS and image-processing tools beside this one call the same things.
 * Thirty-one had no answer; the twenty below name something geotty does and
 * are here.  The other eleven do not and are not: "gamma", "normalize"
 * and "classify" are stretches geotty has no form of; "interpolation",
 * "gridding" and "vertex" are making data rather than looking at it;
 * "basemap", "dose", "tieline" and "query" name nothing in here.  Same
 * rule as the paragraph above, applied to a longer list. */
/* How many topic rows a word search prints before it says how many more.
   Eight leaves the commands and the keys visible under it on a
   twenty-four row terminal, and those are the precise answers. */
enum { GTY_HELP_TOPIC_ROWS = 8 };

static const struct { const char *typed, *means; } SYNONYM[] = {
    /* A sample with no reading.  "dummy" is Geosoft's, and .gdb and .grd
       are read here, so it arrives with the file. */
    { "dummy",     "nodata"  },
    { "mask",      "nodata"  },
    { "null",      "nodata"  },
    { "novalue",   "nodata"  },

    /* Three rows stood here and all three have gone the same way.  "datum"
       went first, when :h inspect and :h limits started using the word --
       a datum is a thing this deliberately does not shift, and saying so
       needs the word.  "spheroid" and "geodetic" followed when :h crs was
       written: it explains that a spheroid is ESRI's name for an
       ellipsoid, which is a better answer than a redirection, and the
       search now lands on the topic that says it.  A row is worth having
       only while the manual is silent. */

    /* Spellings the manual writes another way.  "WGS 84" carries a space
       and "PROJ string" does not carry the 4, so neither of the two forms
       a user actually types is a word in here.  Micro-leveling is
       hyphenated here and at least as often written solid in the
       literature, and a hyphen is a word boundary to the search, so the
       solid spelling matches neither half. */
    { "microleveling", "leveling" },
    { "microlevel",     "leveling" },
    { "microlevelling", "leveling" },
    { "levelling",      "leveling" },
    { "wgs84",     "crs"     },
    { "proj4",     "crs"     },

    /* Color. */
    { "greyscale", "gray"    },
    { "grayscale", "gray"    },
    { "grey",      "gray"    },
    { "colourmap", "cmap"    },
    { "colour",    "color"   },
    { "colours",   "color"   },
    { "brightness", "contrast" },

    /* The rectangle the data covers. */
    { "bounds",    "extent"  },
    { "bbox",      "extent"  },
    { "envelope",  "extent"  },

    /* geotty's own word for what :swapxy did, which the manual writes as "the
       other way round".  A reader arrives with this one having just been
       handed it by the status line -- "x and y swapped" -- and typing back
       the word the program used is the first thing anybody tries. */
    { "swapped",   "swapxy"  },

    /* Doing things. */
    { "export",    "write"   },
    { "save",      "write"   },
    { "import",    "open"    },
    { "locate",    "goto"    },
    { "rotate",    "frame"   },

    /* Survey shapes. */
    { "section",   "profile" },
    { "traverse",  "line"    },

    /* The other spelling. */
    { "metre",     "meter"   },
    { "metres",    "meter"   },
    { "scalebar",  "scale"   },

    /* What image processing and GIS call the three things :cmap, :auto
       and :spread do.  Equal-area spreading is histogram equalization
       under its own name, and a range set at percentiles is a clip. */
    { "equalisation", "spread"     },
    { "equalization", "spread"     },
    /* `clip` is not here any more, and the synonym check is what noticed.
       The word arrived in a topic the day the panels learned to copy --
       "the system clipboard" -- so a row sending it to :percentile now
       redirects a reader away from the thing they actually typed it for.
       `clipping` still means only the contrast sense and still redirects. */
    { "clipping",     "percentile" },
    { "symbology",    "cmap"       },
    { "lut",          "cmap"       },

    /* The overlays, by their cartographic names. */
    { "graticule",    "grid"       },
    { "isoline",      "contour"    },
    /* "azimuth" was here and is gone: the hillshade topic spells the word
       out now rather than only abbreviating it to az, so the search finds
       the thing itself.  It also finds the azimuthal projections, which is
       a fair second answer to the same word. */
    { "illumination", "hillshade"  },

    /* Where you were, and how two pictures are compared.  A bookmark is
       a mark, a workspace is a session, and several viewers call a swipe
       a curtain. */
    { "bookmark",     "mark"       },
    { "workspace",    "session"    },
    { "refresh",      "live"       },
    { "curtain",      "swipe"      },

    /* Reading one sample.  Identify is the tool that does it elsewhere. */
    { "identify",     "probe"      },
    { "crosshair",    "readout"    },

    /* What is in the file.  DEM, DTM and DSM all land on shaded relief,
       which is what a viewer does with elevation. */
    { "multiband",    "band"       },
    { "spectrometer", "radiometric"},
    { "dem",          "elevation"  },
    { "dtm",          "elevation"  },
    { "dsm",          "elevation"  },
    { "downsample",   "resample"   },
};

static const char *synonym_of(const char *word)
{
    size_t i;

    for (i = 0; i < sizeof SYNONYM / sizeof SYNONYM[0]; i++)
        if (find_ci(word, SYNONYM[i].typed) &&
            strlen(word) == strlen(SYNONYM[i].typed))
            return SYNONYM[i].means;
    return NULL;
}

/* A plural the manual does not spell, cut back to the word it does.
 *
 * Substring search is directional, which is easy to miss until it bites:
 * a typed word longer than the manual's word can never match it.  So
 * "radiometric" found seven topics and "radiometrics" found nothing at
 * all -- in a viewer written for radiometric data, whose own subject
 * pluralized was a dead end.  "magnetics" was the same, and so is every
 * plural of every term in the manual.
 *
 * Only the trailing s.  "boxes" cut to "boxe" finds nothing, which is
 * what it found before, so the English is not worth writing: the whole
 * value is in the one rule that covers nearly every case.  Four letters
 * least, so "crs" and "gis" are left alone.  Tried after the thesaurus,
 * so a curated row like "bounds" keeps its own answer.
 */
/* The `which`th ending this word might be wearing, or NULL past the last.
 *
 * A last resort, reached only once the word itself has found nothing, so a
 * stem that is not a word costs nothing: the search fails either way.  That
 * is why the doubled-consonant gerunds are not here -- "gridding" would want
 * "grid" and gets "gridd" -- and why it does not matter, since the manual
 * says "gridding" and the word is found before this is asked.
 *
 * The three that earn their place, measured by typing at it: plurals were
 * already here; "stretching" and "contouring" found nothing at all, which
 * are two of the half-dozen words a geophysicist is likeliest to reach for.
 * The third candidate puts back the `e` an -ing drops -- "shading" wants
 * "shade" and not "shad" -- and is tried after the plain cut rather than
 * instead of it. */
#define GTY_NSTEMS 3

static const char *stem_of(const char *word, int which, char *buf, size_t sz)
{
    size_t n = word ? strlen(word) : 0;
    int    ing;

    if (n < 4 || n + 1 >= sz) return NULL;
    ing = n >= 6 && (word[n - 3] | 32) == 'i' && (word[n - 2] | 32) == 'n' &&
          (word[n - 1] | 32) == 'g';

    switch (which) {
    case 0:
        if (word[n - 1] != 's' && word[n - 1] != 'S') return NULL;
        memcpy(buf, word, n - 1);
        buf[n - 1] = 0;
        return buf;
    case 1:
        if (!ing) return NULL;
        memcpy(buf, word, n - 3);
        buf[n - 3] = 0;
        return buf;
    case 2:
        if (!ing) return NULL;
        memcpy(buf, word, n - 3);
        buf[n - 3] = 'e';
        buf[n - 2] = 0;
        return buf;
    default:
        return NULL;
    }
}

/* Does the manual use this word, whole?
 *
 * scan_ci anchors the start of a match at a word boundary and leaves the end
 * open, which is what a search wants: "contour" should find "contours".  It
 * is not what quoting a word back at somebody wants.  A stem is a guess, and
 * an -ing cut leaves guesses that are prefixes of real words -- "swip" of
 * "swipe", "hillshad" of "hillshade" -- so the search found the right topics
 * and the sentence above them read "swiping is not a word this manual uses
 * -- swip is".  Which is true of no manual.
 *
 * So a stem has to earn the sentence by being a word, and this is that test:
 * the same scan with the far end closed as well. */
static int manual_uses_word(const gty_help_topic *t, int n, const char *word)
{
    size_t len = strlen(word);
    int    i;

    for (i = 0; i < n; i++) {
        const char *p = t[i].body;

        while (p && (p = scan_ci(t[i].body, p, word)) != NULL) {
            int c = (unsigned char)p[len];

            if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
                !(c >= '0' && c <= '9'))
                return 1;
            p++;
        }
    }
    return 0;
}

/* Fills `hits` and returns how many topics mentioned `word`. */
static int count_hits(const gty_help_topic *t, int n, const char *word,
                      int *hits)
{
    int i, matched = 0;

    /* How often, not merely whether.  A word that appears once in passing
       and a word a whole topic is about should not be offered as equals,
       and the count is the cheapest thing that tells them apart. */
    for (i = 0; i < n; i++) {
        const char *body = t[i].body, *p = body;

        hits[i] = find_ci(t[i].name, word) || find_ci(t[i].title, word)
                ? 1 : 0;
        while (p && (p = scan_ci(body, p, word)) != NULL) { hits[i]++; p++; }
        if (hits[i]) matched++;
    }
    return matched;
}

/* A command is manual too: its name, what it takes and what it does. */
static int cmd_matches(const gty_cmd_doc *c, const char *word)
{
    /* One character is a key first, and its name is the only part of a
       command worth matching it against.  Against the summaries as well,
       `:h V` answered "and 7 commands" -- seven whose one-line description
       happens to contain a word beginning with v, which is not seven
       commands about V.  The name still matches, so `:h g` still finds
       goto, grid and gfx. */
    if (!word[1]) return find_ci(c->name, word) ? 1 : 0;
    return find_ci(c->name, word) || find_ci(c->summary, word) ||
           (c->args && find_ci(c->args, word)) ? 1 : 0;
}

/* A key is manual too, and its case is its identity.
 *
 * Everything else in this file folds case, because a reader who types
 * "Color" means what one who types "color" means.  A key does not work
 * that way: v draws a box and V draws a line, and answering both with
 * both would be worse than answering neither.
 *
 * Matched as a whole key of the `keys` field, which holds a row's worth
 * -- "h j k l", "=  -", "Ctrl-F/B" -- so `j` finds the pan row and `g`
 * does not find `gg`, which is a different key.
 *
 * A key ends at a space, at the `{` of a placeholder or at the `/` between
 * two spellings of one row, because those are the three separators this
 * table uses: `m` is the mark key and the row spells it `m{key}`, and
 * `Ctrl-F` is a key that the row spells `Ctrl-F/B`.  Without them a reader
 * typing the key they actually press finds nothing.
 *
 * Only the keys, not the summary beside them: the words of a summary are
 * prose and the topic search already answers for those.
 */
static int key_matches(const gty_key_doc *k, const char *word)
{
    const char *p = k->keys;
    size_t n = strlen(word);

    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (strncmp(p, word, n) == 0 &&
            (p[n] == 0 || p[n] == ' ' || p[n] == '{' || p[n] == '/'))
            return 1;
        while (*p && *p != ' ') p++;
    }
    return 0;
}

static int count_keys(const char *word)
{
    int i, n, found = 0;
    const gty_key_doc *k = gty_key_table(&n);

    for (i = 0; i < n; i++) found += key_matches(&k[i], word);
    return found;
}

/* Is this word a command's whole name?
 *
 * cmd_matches takes a prefix, which is what search wants -- `:h g` finding
 * goto, grid and gfx is the point of it.  Quoting a word back does not want
 * a prefix: an -ing stem lands on one often, and "swip" is a prefix of the
 * swipe command as surely as "swipe" is, so the stem path called it a word
 * of this manual and printed "swiping is not a word this manual uses --
 * swip is".  A whole name earns the sentence; a prefix does not. */
static int is_command_name(const char *word)
{
    int i, n;
    const gty_cmd_doc *c = gty_cmd_table(&n);

    for (i = 0; i < n; i++) {
        const char *a = c[i].name, *b = word;

        while (*a && *b && ascii_lower((unsigned char)*a) ==
                           ascii_lower((unsigned char)*b)) { a++; b++; }
        if (!*a && !*b) return 1;
    }
    return 0;
}

static int count_cmds(const char *word)
{
    int i, n, found = 0;
    const gty_cmd_doc *c = gty_cmd_table(&n);

    for (i = 0; i < n; i++) found += cmd_matches(&c[i], word);
    return found;
}

int gty_help_search(gty_buf *out, const char *word)
{
    int i, n, matched, ncmd, nkey, order, one;
    const gty_help_topic *t = gty_help_table(&n);
    const char *also = NULL;
    char stem[64];
    int hits[64];

    if (!word || !*word || n > (int)(sizeof hits / sizeof hits[0])) return 0;

    /* One character is a key, not a word.
     *
     * This is a keyboard-first program and the keys were the one thing in
     * it that could not be looked up: `:h V` answered "in 25 topics",
     * because V begins Value and View and Vector and twenty-two other
     * words, and the row that says what V actually does was in no list at
     * all.  Nobody types a single letter at a manual hoping for prose.
     *
     * So a single character asks the key table and the command table and
     * skips the prose entirely, and anything longer behaves as before --
     * `:h gg` is two characters and gets both, which is right, because gg
     * is a key that the motion topic also explains. */
    one  = word[1] == 0;
    nkey = count_keys(word);
    matched = one ? 0 : count_hits(t, n, word, hits);
    ncmd = count_cmds(word);
    if (one) {
        for (i = 0; i < n; i++) hits[i] = 0;
        if (!nkey && !ncmd) return 0;
    }
    if (!matched && !ncmd && !nkey) {
        /* Nothing under that word.  Before giving up, the word this manual
           uses for the same idea -- and said out loud, because a reader who
           typed "dummy" and was shown topics about "nodata" without being
           told would learn nothing about what to type next time. */
        also = synonym_of(word);
        if (!also) {
            /* The stem, and then the stem in the thesaurus.  "nulls" is
               the plural of a word this manual does not use either, and
               stopping at "null" left it a dead end for want of one more
               line; the header names the word actually searched, so the
               reader is told the ending it arrives at either way. */
            const char *cut;
            int         k;

            /* Each ending in turn, and the first that leads anywhere wins.
               Stopping at the first cut would offer "shad" for "shading"
               and call the search finished.

               Every ending is asked even when an earlier one does not
               apply: a word wears at most one of them, so the plural cut
               returns nothing for "stretching" and the loop must go on
               rather than end.  Written the other way first, with the NULL
               as the loop's condition, and every -ing in the manual stayed
               unfound. */
            for (k = 0; !also && k < GTY_NSTEMS; k++) {
                cut = stem_of(word, k, stem, sizeof stem);
                if (!cut) continue;

                /* A plural may go on into the thesaurus: "nulls" is the
                   plural of a word this manual does not use either, and
                   stopping at "null" left it a dead end.
                 *
                   A gerund may not, and the difference is not arbitrary.
                   A thesaurus row is a word the manual deliberately does
                   not use, so translating a cut word into one is two
                   guesses stacked, and the case that says so is already
                   written down: "h masking" must not be answered with
                   topics about nodata, because "mask" is a row and
                   "masking" is not obviously the same question.  Cutting
                   -ing and then translating would answer it confidently.
                   Cutting -ing and requiring a word the manual really
                   says finds stretch, contour, swipe, hillshade and layer
                   and leaves masking alone. */
                if (k == 0) {
                    const char *syn = synonym_of(cut);
                    if (syn) { also = syn; break; }
                }
                /* A command name is a word of this manual whether or not
                   any topic's prose says it, which is what :h quit turns
                   on; prose has to say it whole. */
                if (is_command_name(cut) || manual_uses_word(t, n, cut))
                    also = cut;
            }
        }
        if (also) {
            matched = count_hits(t, n, also, hits);
            ncmd = count_cmds(also);
        }
    }
    if (!matched && !ncmd && !nkey) return 0;

    /* Four headers, because two things vary: whether the word had to be
       translated, and whether any topic said it at all.  `:h quit` is the
       second case -- `quit` is the name of the command for leaving and
       appears in no topic's prose anywhere. */
    if (also && matched)
        gty_buf_printf(out, "  \"%s\" is not a word this manual uses -- "
                           "\"%s\" is, in %d topic%s\n\n",
                      word, also, matched, matched == 1 ? "" : "s");
    else if (also)
        gty_buf_printf(out, "  \"%s\" is not a word this manual uses -- "
                           "\"%s\" is\n", word, also);
    else if (matched)
        gty_buf_printf(out, "  \"%s\" is in %d topic%s\n\n", word, matched,
                      matched == 1 ? "" : "s");
    else if (one)
        gty_buf_printf(out, "  \"%s\" as a key\n", word);
    else
        gty_buf_printf(out, "  \"%s\" is in no topic\n", word);

    /* Sorted by printing the busiest first and walking down, which needs no
       array to sort and no stable-sort question answered: the table is
       twenty-seven rows.
     *
       A hidden topic goes after every visible one, whatever its count.  It
       is left out of the index on purpose -- it answers to its name and is
       written for a program rather than a person -- and a topic nobody is
       meant to browse to should not head a search.  `:h zoom` put `agent`
       second of eighteen on ten mentions, above `motion`, which is the
       topic about moving around.

       And the list is cut.  Eighteen of thirty topics is not a search
       result, it is the manual with a column of numbers beside it -- and
       the answer a reader wants, the command below it, was under eighteen
       rows of prose that mention the word in passing.  What was dropped is
       said rather than silently left off: a list that stops without saying
       so reads as a list that ended. */
    for (order = 0; matched > 0; order++) {
        int best = -1;

        for (i = 0; i < n; i++) {
            if (hits[i] <= 0) continue;
            if (best < 0) { best = i; continue; }
            /* Visible beats hidden; then the busier of the two. */
            if (!t[i].hidden != !t[best].hidden) {
                if (!t[i].hidden) best = i;
            } else if (hits[i] > hits[best]) best = i;
        }
        if (best < 0) break;
        if (order >= GTY_HELP_TOPIC_ROWS) {
            /* "and 10 more" and nothing about them.  The first draft
               said "each mentioning it less often", which is false as
               soon as a tie or a hidden topic is among them: agent
               mentions zoom ten times, exactly as often as terminal,
               and is cut for being hidden rather than for being
               quieter.  A count is true; a reason has to be true of
               every one of them. */
            gty_buf_printf(out, "    ... and %d more\n", matched);
            break;
        }
        gty_buf_printf(out, "    %-10s %-42s %d\n",
                      t[best].name, t[best].title, hits[best]);
        hits[best] = 0;
        matched--;
    }
    /* And the commands, which are manual too.
     *
     * A reader searching for a word is usually asking "how do I do this",
     * and the answer is often a command rather than a paragraph: `:h
     * percentile` should say `:auto`, whose whole summary is "stretch to
     * percentiles of what is visible".  Listing the topics that mention
     * the word and not the command that performs it answers a question
     * next to the one asked.
     *
     * Measured before it was written: of seventy-three command names, two
     * -- `quit` and `bdelete` -- appeared nowhere in any topic, so `:h
     * quit` said nothing at all about the command for leaving.  The other
     * seventy-one were findable only because prose happens to mention
     * them, which is not a property to rely on: the next command added
     * would land in the same hole those two are in. */
    /* And the keys, first of the three, because a single character is a
       key before it is anything else and this is where the answer to `:h
       V` lives.  Not translated through the thesaurus: a key is a
       keystroke, not a word somebody might spell another way. */
    if (nkey) {
        int nk;
        const gty_key_doc *k = gty_key_table(&nk);

        /* The count line, unless the header just gave it: a single
           character says "as a key" up there, and "1 key" under it
           is the same sentence twice. */
        if (one) gty_buf_printf(out, "\n");
        else gty_buf_printf(out, "\n  %s%d key%s\n\n",
                           matched ? "and " : "",
                           nkey, nkey == 1 ? "" : "s");
        for (i = 0; i < nk; i++)
            if (key_matches(&k[i], word))
                gty_buf_printf(out, "    %-14s %s\n",
                              k[i].keys, k[i].summary);
    }
    {
        int nc;
        const gty_cmd_doc *c = gty_cmd_table(&nc);
        const char *w = also ? also : word;

        if (ncmd) {
            /* "and" only if something came before it.  `:h quit` finds
               no topic and no key -- it is the case this block was
               written for -- and answered "quit is in no topic" and
               then "and 1 command", which continues a list that was
               empty.  The keys block above has guarded this since it
               was written; this one had not been told. */
            gty_buf_printf(out, "\n  %s%d command%s\n\n",
                          (matched || nkey) ? "and " : "", ncmd,
                          ncmd == 1 ? "" : "s");
            for (i = 0; i < nc; i++) {
                char spelled[48];
                int  len;

                if (!cmd_matches(&c[i], w)) continue;
                len = (int)strlen(c[i].name);
                if (c[i].least >= len)
                    snprintf(spelled, sizeof spelled, ":%s", c[i].name);
                else
                    snprintf(spelled, sizeof spelled, ":%.*s[%s]",
                             c[i].least, c[i].name, c[i].name + c[i].least);
                gty_buf_printf(out, "    %-14s %-13s %s\n", spelled,
                              c[i].args, c[i].summary);
            }
        }
    }

    /* A key has no name to open, so an answer made only of keys
       points at the list of them instead. */
    if (nkey && !order && !ncmd)
        gty_buf_printf(out, "\n  :h keys lists every key\n");
    else
        gty_buf_printf(out, "\n  :h NAME opens one of these\n");
    /* Everything listed, not everything listed that was a topic.  Callers
       read this as "was there an answer", and returning the topic count
       alone made a commands-only answer look like no answer -- which is
       exactly the case this section was added for: `:h quit` found the
       command, printed it, and was then thrown away. */
    return order + ncmd + nkey;
}

void gty_help_render_index(gty_buf *out, int for_panel)
{
    int i, n;
    const gty_help_topic *t = gty_help_table(&n);

    gty_buf_printf(out, "  geotty -- spatial data, in a terminal\n\n");
    if (for_panel) {
        gty_buf_printf(out, "  :h TOPIC   opens one of these; the letters "
                           "before\n             the bracket are enough\n");
        gty_buf_printf(out, "  :h KEY     one character: what that key does."
                           "  Its case\n             is part of it -- :h v is the box, :h V the line\n");
        gty_buf_printf(out, "  :h WORD    any other word: the topics and the "
                           "commands that\n             mention it, the ones "
                           "that say most about it first.\n             Plurals, "
                           "and a few words this manual does not use,\n"
                           "             are understood -- :h dummy finds nodata\n\n");
    } else {
        /* Printed into a shell rather than drawn in a panel, so it says how
           to run the program and how to read a topic from out here.  It used
           to say "q or Escape closes this", to somebody with nothing open. */
        gty_buf_printf(out, "      geotty [options] FILE...\n\n");
        gty_buf_printf(out, "  geotty --help TOPIC   prints one of these; the "
                           "letters before\n                    the bracket "
                           "are enough\n");
        gty_buf_printf(out, "  geotty --help KEY     one character: what that key does;\n                    its case is part of it\n");
        gty_buf_printf(out, "  geotty --help WORD    any other word: the topics "
                           "that mention it,\n                    the ones "
                           "that say most about it first\n\n");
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
        gty_buf_printf(out, "    %-14s %s\n", spelled, t[i].title);
    }
    if (for_panel) {
        gty_buf_printf(out, "\n  q or Escape closes this.  j k move, "
                           "Enter opens the topic on a row,\n"
                           "  Ctrl-O comes back.\n");
    } else {
        gty_buf_printf(out, "\n  geotty --help all prints every topic at once.  "
                           "Inside the viewer, :h\n  opens this list and "
                           ":h TOPIC opens one.\n");
        /* Said out here and not in the panel.  Somebody reading the manual
           at a keyboard is looking for how to move around a raster; a
           program running --help from a shell is looking for how to be
           driven, and this is the one line that tells it where that is.
         *
           It was not: written without braces, indented as though it were
           part of the `else` and compiled as though it were not, so every
           :h index carried it too.  The braces are the fix rather than a
           re-indent, because this is the shape the mistake cannot recur in. */
        gty_buf_printf(out, "\n  geotty --help agent   a reference for programs "
                           "driving geotty, with examples\n");
    }
}

/* Bodies carry @KEYS@ and @COMMANDS@ where a generated table belongs, so the
   prose and the table cannot disagree about what exists. */
void gty_help_render(const gty_help_topic *t, gty_buf *out)
{
    const char *p = t->body;

    gty_buf_printf(out, "  %s\n\n", t->title);

    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t      len = nl ? (size_t)(nl - p) : strlen(p);

        if (len == 6 && memcmp(p, "@KEYS@", 6) == 0) {
            gty_help_render_keys(out);
        } else if (len == 10 && memcmp(p, "@COMMANDS@", 10) == 0) {
            gty_help_render_commands(out);
        } else if (len == 0) {
            gty_buf_printf(out, "\n");    /* no indent on a blank line */
        } else {
            gty_buf_printf(out, "  %.*s\n", (int)len, p);
        }
        if (!nl) break;
        p = nl + 1;
    }
}

/* ------------------------------------------------------------- coloring */

/* Four hues, not four grays.  The manual is read by somebody hunting for a
   key they half remember, and the eye finds a color before it reads a word.
 *
 * Chosen to stay legible on a dark background, which is what a terminal
 * running a raster viewer is, and to be distinguishable from each other by
 * hue alone rather than by brightness -- brightness is what a color-blind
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

static void ink(gty_buf *out, const uint8_t c[3], int color)
{
    if (color) gty_term_fg(out, c[0], c[1], c[2]);
}

static void ink_off(gty_buf *out, int color)
{
    if (color) gty_term_reset_style(out);
}

static size_t token_end(const char *line, size_t len, size_t i)
{
    while (i < len && line[i] != ' ' && line[i] != ',' && line[i] != ';' &&
           line[i] != ')' && line[i] != '"')
        i++;
    return i;
}

/* A name made of several words is one name.
 *
 * The rule below is per token, so `WGS 84` came out with WGS colored and 84
 * plain: a name lit at one end.  Reported as exactly that -- "Names with
 * several parts, like WGS 84, are not completely highlighted sometimes."  A
 * run continues through the next token when that token is made of the same
 * characters the first one is -- capitals, digits, and the few marks a
 * placeholder uses -- separated by exactly one space.
 *
 * Deliberately not through a lower-case word, and this is the measurement
 * rather than the opinion.  `UTM zone 11N` would read better joined, so the
 * rule was written that lets one lower-case word in when a name part follows
 * it -- and it was rendered over all thirty topics and compared token by
 * token with tools\inkcheck.py:
 *
 *     this rule            10 words gained a color, 0 lost one
 *     joining through one  26 gained, including `and` five times, `or`,
 *     lower-case word      `on` twice and `to`
 *     letting a name start 55 gained, including the coordinates in
 *     with a digit         `:region 27.3S 147.3E ...` and the `0.75N` in
 *                          a sentence about cell shape
 *
 * "COLORTERM and TERM", "GDA94 and GDA2020", "a ZSTD or LERC GeoTIFF" -- the
 * conjunction goes pink in every one of those.  Coloring a conjunction, or
 * a number in a sentence, is the worse fault: it makes the page look random,
 * where a name in two pieces only makes it look sparse.
 *
 * So `zone` stays plain, and the consequence is worth stating rather than
 * being found again: in `WGS 84 / UTM zone 11N` the `11N` is plain, while in
 * `UTM 11N` it is colored, because the run reaches it in one and not the
 * other.  That is the rule being consistent about runs rather than about
 * words, and the two alternatives above are what it buys. */
static size_t name_run(const char *line, size_t len, size_t j)
{
    while (j + 1 < len && line[j] == ' ') {
        size_t a = j + 1, b = token_end(line, len, a);

        if (b == a || !all_upper(line + a, b - a)) break;
        j = b;
    }
    return j;
}

void gty_help_write_line(gty_buf *out, const char *line, size_t len,
                        int title, int color)
{
    size_t i = 0, indent = 0, term_end = 0;

    if (title) {
        ink(out, C_TITLE, color);
        gty_buf_append(out, line, len);
        ink_off(out, color);
        return;
    }

    while (indent < len && line[indent] == ' ') indent++;

    /* An indented line is an example or a table row: what stands before two
       or more spaces is the thing being named, and gets the color of its
       kind.  This is what puts the generated key and command tables in their
       own colors without either table knowing about color. */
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
           entirely in the key color.  Without the width limit, a long first
           column swallows the sentence after it. */
        if (found && j - indent <= 24) term_end = j;
    }

    while (i < len) {
        size_t j;

        if (line[i] == ' ') { gty_buf_append(out, line + i, 1); i++; continue; }

        /* Backticks already mark keys in the prose; they are markup, so they
           are consumed rather than shown. */
        if (line[i] == '`') {
            size_t close = i + 1;
            while (close < len && line[close] != '`') close++;
            if (close < len) {
                ink(out, C_KEY, color);
                gty_buf_append(out, line + i + 1, close - i - 1);
                ink_off(out, color);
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
            ink_off(out, color);
            gty_buf_append(out, line + i, 1);
            i++;
            continue;
        }

        if (line[i] == ':' && j > i + 1) {
            ink(out, C_CMD, color);
        } else if (i + 1 < len && line[i] == '-' && line[i + 1] == '-' &&
                   j > i + 2) {
            ink(out, C_CMD, color);
        } else if (term_end && i < term_end) {
            /* The named thing in a table row: a command if it looks like
               one, a key otherwise. */
            ink(out, C_KEY, color);
        } else if (j > i && line[i] >= 'A' && line[i] <= 'Z' &&
                   j - i > 1 && all_upper(line + i, j - i)) {
            /* FILE.png, WHAT, COL ROW: the placeholders in a usage line --
               and the proper names that share their shape, which is why the
               run is taken whole.  See name_run. */
            j = name_run(line, len, j);
            ink(out, C_ARG, color);
        } else {
            ink_off(out, color);
        }

        gty_buf_append(out, line + i, j - i);
        ink_off(out, color);
        i = j;
    }
}
