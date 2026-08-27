/* help.h -- the command vocabulary and the manual, in one place.
 *
 * The tables here are the single source of truth for what a user can type.
 * The `:` parser resolves abbreviations through the command table, the help
 * screen is printed from it, and `rv --help TOPIC` prints the same text to
 * standard output -- so a command cannot exist without documentation, and a
 * reader with no terminal (a script, or an agent) gets exactly what a person
 * sitting in front of the program gets.
 *
 * Abbreviation follows vim's rule rather than "shortest unique prefix":
 * every command declares how few characters may stand for it, so `:w` stays
 * `write` even after a `:wipe` is added one day.
 */
#ifndef SC_HELP_H
#define SC_HELP_H

#include "util/util.h"

typedef struct {
    const char *name;      /* canonical spelling                        */
    int         least;     /* fewest characters that may stand for it   */
    const char *args;      /* argument sketch, "" when it takes none    */
    const char *summary;   /* one line, present tense                   */
    const char *example;   /* may be NULL                               */
} sc_cmd_doc;

typedef struct {
    const char *keys;      /* as the user types it                      */
    const char *summary;
} sc_key_doc;

typedef struct {
    const char *name;
    int         least;
    const char *title;
    const char *body;      /* newline-separated, wrapped to 72 columns  */
    /* Kept out of the index, and reachable by name.  For text written for
       programs rather than for people: an agent driving rv wants every
       example there is, and a person reading the manual wants a short list
       of topics that are about looking at a raster.  Serving both from one
       index serves neither.  Omitted from every ordinary topic, which C
       zero-fills, so adding one costs nothing anywhere else. */
    int         hidden;
} sc_help_topic;

const sc_cmd_doc    *sc_cmd_table(int *n);
const sc_help_topic *sc_help_table(int *n);

/* Resolves what the user typed to one command.  An exact name always wins;
   otherwise the typed text must be a prefix of the name and at least `least`
   characters long.  Returns NULL when nothing or more than one thing matches,
   filling `amb` with up to `maxamb` candidate names so the caller can say
   what it could have meant. */
const sc_cmd_doc *sc_cmd_resolve(const char *verb, const char **amb,
                                 int *namb, int maxamb);

/* The same rule over help topics. */
const sc_help_topic *sc_help_resolve(const char *name, const char **amb,
                                     int *namb, int maxamb);

/* The sentence to print when one of the two above returned NULL with
   candidates: "ter is ambiguous: ternary, terminal".
 *
 * Here rather than at each caller because there are two of them -- the
 * command line and the status line -- and they had already drifted: one said
 * the prefix was ambiguous and named the candidates, the other said there was
 * no help for it and then named them anyway, which reads as "that is not a
 * topic" about a prefix that is two of them. */
void sc_help_ambiguity(char *out, int outsz, const char *typed,
                       const char **amb, int namb);

/* The near miss for a word that names nothing: "cmpa" -> "cmap", or NULL
   when nothing is close enough to be worth guessing at.
 *
 * Here for the same reason as the sentence above, and the drift was the same
 * shape.  The shell and the panel each built their own list of names, and the
 * two disagreed twice over: the panel offered hidden topics, which answer
 * only to their exact name on purpose because a suggestion is an
 * advertisement, and neither offered a command name -- so `hilshade` was told
 * about hillshade while `contrst` and `cmpa`, typos of commands that :h
 * searches and finds, were dead ends.  Topics before commands, so a tie goes
 * to the longer piece of writing. */
const char *sc_help_nearest(const char *word);

/* Completes a partially typed command line in place: extends `buf` to the
   longest common prefix of everything it could become.  Returns the number of
   candidates -- 1 when it completed to a single command, 0 when nothing
   matches, more when the caller should list them. */
int sc_cmd_complete(char *buf, int bufsz, const char **amb, int maxamb);

/* Renders one topic as plain text, one line per call to the callback.  Used
   by the help panel (which draws lines) and by --help (which prints them). */
void sc_help_render(const sc_help_topic *t, sc_buf *out);

/* The index: what topics exist, one per line. */
/* The list of topics.  `for_panel` decides which of two audiences it is
   addressed to: the panel inside the viewer, where the useful advice is which
   keys close and scroll it, or a shell, where it is how to run the program
   and how to read a topic without starting it. */
void sc_help_render_index(sc_buf *out, int for_panel);

/* Every topic that mentions `word`, most mentions first, written into
   `out`.  Returns how many topics matched.
 *
   The manual is a set of topics with names, and until this existed the
   only way in was to know the name: `:h colour` answered "no help for
   colour" while the topic called `display` is about nothing else.  A word
   is the thing a reader has -- they know what they want to do and not what
   this program decided to call it -- so the word is what to look up.
   Hidden topics are searched too: `agent` is not in the index because it
   is written for programs, but a program's author is entitled to find it.

   There is deliberately no way to ask for this when the word *is* a topic
   name -- `:h grid` opens the grid topic and there is no spelling that
   says "the other places grid comes up".  `:h!` was written and taken out
   again: ! means "discard the unwritten session" here, and giving one
   piece of punctuation a second meaning costs more than the case is
   worth.  The case that matters is the word that names no topic, and that
   one needs no new spelling at all. */
int sc_help_search(sc_buf *out, const char *word);

/* Every command, formatted as the `commands` topic shows them. */
void sc_help_render_commands(sc_buf *out);

/* Every key. */
void sc_help_render_keys(sc_buf *out);

const sc_key_doc *sc_key_table(int *n);

/* Every command-line option, and whether a value follows it.
 *
 * One list, in the manual, used by the parser -- rather than the parser
 * keeping its own and the manual describing it from memory.  That is how
 * --colors and --mode came to be accepted by one and missing from the other
 * while the index promised "every option". */
typedef struct {
    const char *name;          /* "--gfx", with the dashes */
    int         takes_value;   /* a value follows it       */
} sc_opt_doc;

const sc_opt_doc *sc_option_table(int *n);

/* Writes one line of the manual, coloured by what its parts are: the title,
   the keys, the commands and options, and the prose around them.
 *
 * A page of undifferentiated grey text is a page nobody reads twice.  The
 * colours are chosen to be four obviously different hues rather than four
 * shades, because the point is to be able to find the key you half remember
 * without reading the sentence it is in.
 *
 * `len` is the line without its newline; pass `title` for the heading.  With
 * `colour` zero it writes the same characters and no escapes, which is what
 * a pipe gets. */
void sc_help_write_line(sc_buf *out, const char *line, size_t len,
                        int title, int colour);

#endif /* SC_HELP_H */
