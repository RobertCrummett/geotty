/* test_meta.c -- what a file says about itself, on its way to being read.
 *
 * The readers' own suites say which facts each of them finds.  This is the
 * part they share: that a fact arrives as one safe line, that a companion
 * file's XML comes out under names a person can read, and that all of it is
 * where :info, --print and the readout show it.
 */
#include "test.h"

#include <stdlib.h>
#include <string.h>

#include "app/app.h"
#include "app/help.h"
#include "app/internal.h"
#include "data/meta.h"
#include "data/vector.h"
#include "platform/platform.h"
#include "util/util.h"

static const char *get(const gty_meta *m, const char *key)
{
    int i;

    for (i = 0; i < gty_meta_count(m); i++)
        if (strcmp(gty_meta_key(m, i), key) == 0) return gty_meta_value(m, i);
    return "(not there)";
}

#define SAYS(m, key, want) do {                                              \
        if (strcmp(get(m, key), want) != 0)                                  \
            printf("  %s is \"%s\"\n", key, get(m, key));                    \
        CHECK(strcmp(get(m, key), want) == 0);                               \
    } while (0)

static void put_file(const char *path, const char *s, size_t n)
{
    gty_file *f = gty_file_create(path);

    CHECK(f != NULL);
    if (!f) return;
    CHECK(gty_file_pwrite(f, s, n, 0) == 0);
    gty_file_close(f);
}

static void test_one_line(void)
{
    gty_meta *m = NULL;
    char      big[3000], key[32];
    int       i;

    gty_test_group("a fact is one safe line");
    gty_meta_add(&m, "nothing", "");
    gty_meta_add(&m, "nothing", " \r\n\t ");
    gty_meta_add(&m, "", "something");
    gty_meta_add(&m, "nothing", NULL);
    CHECK(gty_meta_count(m) == 0);

    gty_meta_add(&m, "a", "  flown\r\n\r\n  low\tand slow \n");
    SAYS(m, "a", "flown low and slow");
    gty_meta_add(&m, "b", "x \x1b[2J y \x07");
    SAYS(m, "b", "x ?[2J y ?");
    gty_meta_add(&m, "c\x1b]", "z");
    SAYS(m, "c?]", "z");
    gty_meta_add(&m, "d", "<DIV STYLE=\"x\"><P>Grid</P><P>of</P></DIV> a < b <3");
    SAYS(m, "d", "Grid of a < b <3");
    gty_meta_add(&m, "d4", "<p>2 < 3 and 5 > 4</p>");
    SAYS(m, "d4", "2 < 3 and 5 > 4");
    gty_meta_add(&m, "d3", "1968 & 1969 <late>");
    SAYS(m, "d3", "1968 & 1969 <late>");
    gty_meta_add(&m, "d2", "2 < 3 and 5 > 4");
    SAYS(m, "d2", "2 < 3 and 5 > 4");
    gty_meta_addn(&m, "e", "12345678", 3);
    SAYS(m, "e", "123");
    gty_meta_addf(&m, "f", "%d of %s", 3, "four");
    SAYS(m, "f", "3 of four");

    /* The same twice is once; another value under the same key is kept. */
    i = gty_meta_count(m);
    gty_meta_add(&m, "a", "flown low and slow");
    CHECK(gty_meta_count(m) == i);
    gty_meta_add(&m, "a", "again");
    CHECK(gty_meta_count(m) == i + 1);

    /* Too long is cut, on a character, and says so. */
    memset(big, 0, sizeof big);
    for (i = 0; i + 3 < 2900; i += 4) memcpy(big + i, "\xc3\xa9 z", 4);
    gty_meta_add(&m, "long", big);
    {
        const char *v = get(m, "long");
        size_t      n = strlen(v);

        CHECK(n > 900 && n < GTY_META_MAXVALUE + 5);
        CHECK(strcmp(v + n - 4, " ...") == 0);
        CHECK((unsigned char)v[n - 5] != 0xc3);
    }
    /* A picture in base 64 is nobody's reading. */
    memset(big, 'A', 2900);
    i = gty_meta_count(m);
    gty_meta_add(&m, "thumbnail", big);
    CHECK(gty_meta_count(m) == i);

    for (i = 0; i < GTY_META_MAXENTRIES + 50; i++) {
        snprintf(key, sizeof key, "k%d", i);
        gty_meta_add(&m, key, "v");
    }
    CHECK(gty_meta_count(m) == GTY_META_MAXENTRIES);
    CHECK(gty_meta_dropped(m) > 50);
    gty_meta_free(m);
    gty_meta_free(NULL);
}

static void test_units(void)
{
    static const char *const NOT[] = { "", " ", "1", "None", "UNKNOWN", "n/a" };
    gty_meta *m = NULL, *n = NULL;
    int       i;

    gty_test_group("the unit of a band");
    CHECK(gty_meta_unit_of(NULL, 0) == NULL);
    for (i = 0; i < 6; i++) gty_meta_unit(&m, 0, NOT[i]);
    CHECK(gty_meta_unit_of(m, 0) == NULL);
    gty_meta_unit(&m, 3, " nT ");
    CHECK(strcmp(gty_meta_unit_of(m, 3), "nT") == 0);
    CHECK(gty_meta_unit_of(m, 2) == NULL && gty_meta_unit_of(m, 4) == NULL);
    CHECK(gty_meta_unit_of(m, -1) == NULL);
    gty_meta_unit(&m, -1, "m");
    gty_meta_unit(&m, 0x7fffffff, "m");

    gty_meta_add(&m, "a", "1");
    gty_meta_unit(&n, 1, "K");
    gty_meta_add(&n, "b", "2");
    gty_meta_join(&n, m);
    CHECK(gty_meta_count(n) == 2);
    CHECK(strcmp(gty_meta_unit_of(n, 3), "nT") == 0);
    CHECK(strcmp(gty_meta_unit_of(n, 1), "K") == 0);
    gty_meta_free(n);
}

static const char ISO[] =
    "\xef\xbb\xbf<?xml version=\"1.0\"?>\n"
    "<gmd:MD_Metadata xmlns:gmd=\"http://x\" xsi:schemaLocation=\"y\">\n"
    " <gmd:identificationInfo><gmd:MD_DataIdentification><gmd:citation>\n"
    "  <gmd:CI_Citation><gmd:title><gco:CharacterString>K &amp; Th&#176;"
    "&#x2013;&#xD800;</gco:CharacterString></gmd:title></gmd:CI_Citation>\n"
    " </gmd:citation></gmd:MD_DataIdentification></gmd:identificationInfo>\n"
    " <projection><units name=\"m\" unit_scale='1' xmlns=\"z\"/></projection>\n"
    " <process user=\"crew\" date=\"1974-05-01\"><parameter name=\"GRID::CELL\" value=\"50\"/></process>\n"
    " <a><b><c><d><e><f>deep</f></e></d></c></b></a>\n"
    " <Item name=\"SENSOR\" sample=\"0\">spectrometer</Item>\n"
    " <MDI key=\"WHEN\"><![CDATA[1974 <spring>]]></MDI>\n"
    " <empty/>\n"
    "</gmd:MD_Metadata>\n";

static void test_xml(void)
{
    gty_meta *m = NULL;
    gty_buf   b;
    size_t    i;

    gty_test_group("metadata out of XML");
    gty_meta_xml(&m, ISO, sizeof ISO - 1);
    SAYS(m, "identificationInfo/citation/title",
         "K & Th\xc2\xb0\xe2\x80\x93&#xD800;");
    SAYS(m, "projection/units", "name=m unit_scale=1");
    SAYS(m, "GRID::CELL", "50");
    SAYS(m, "c/d/e/f", "deep");
    SAYS(m, "SENSOR", "spectrometer");
    SAYS(m, "WHEN", "1974 <spring>");
    SAYS(m, "process", "user=crew date=1974-05-01");
    CHECK(gty_meta_count(m) == 7);
    gty_meta_free(m);

    /* An element with both says both. */
    m = NULL;
    gty_meta_xml(&m, "<r><size unit='m'>50</size></r>", 31);
    CHECK(gty_meta_count(m) == 2);
    SAYS(m, "size", "50");
    CHECK(strcmp(gty_meta_value(m, 1), "unit=m") == 0);
    gty_meta_free(m);

    /* GDAL's companion: units to their bands, no histogram. */
    {
        static const char PAM[] =
            "<PAMDataset><PAMRasterBand band=\"1\"><UnitType>nT</UnitType>"
            "<Metadata><MDI key=\"STATISTICS_MEAN\">4</MDI></Metadata>"
            "</PAMRasterBand><PAMRasterBand band=\"2\"><Histograms><HistItem>"
            "<HistMin>0</HistMin><HistCounts>1|2|3</HistCounts></HistItem>"
            "</Histograms><UnitType>ppm</UnitType><Metadata>"
            "<MDI key=\"STATISTICS_MEAN\">5</MDI></Metadata></PAMRasterBand>"
            "<UnitType>9</UnitType></PAMDataset>";

        m = NULL;
        gty_meta_xml(&m, PAM, sizeof PAM - 1);
        SAYS(m, "STATISTICS_MEAN", "4");
        SAYS(m, "band 2/STATISTICS_MEAN", "5");
        SAYS(m, "UnitType", "9");
        CHECK(gty_meta_count(m) == 3);
        CHECK(gty_meta_unit_of(m, 0) && strcmp(gty_meta_unit_of(m, 0), "nT") == 0);
        CHECK(gty_meta_unit_of(m, 1) && strcmp(gty_meta_unit_of(m, 1), "ppm") == 0);
        gty_meta_free(m);
    }

    /* Cut anywhere, it says what it had got to and does not fall over. */
    for (i = 0; i < sizeof ISO; i++) {
        m = NULL;
        gty_meta_xml(&m, ISO, i);
        CHECK(gty_meta_count(m) <= 7);
        gty_meta_free(m);
    }
    m = NULL;
    gty_meta_xml(&m, "</a></b><c>1</c>", 16);
    gty_meta_free(m);

    /* Deeper than anything kept, and back out again. */
    memset(&b, 0, sizeof b);
    for (i = 0; i < 5000; i++) gty_buf_puts(&b, "<n>");
    gty_buf_puts(&b, "x");
    for (i = 0; i < 4999; i++) gty_buf_puts(&b, "</n>");
    gty_buf_puts(&b, "<after>1</after></n>");
    m = NULL;
    gty_meta_xml(&m, b.data, b.len);
    SAYS(m, "after", "1");
    gty_meta_free(m);

    /* A whole abstract, and not its first 255 bytes. */
    gty_buf_clear(&b);
    gty_buf_puts(&b, "<m><abstract>");
    for (i = 0; i < 100; i++) gty_buf_puts(&b, "words ");
    gty_buf_puts(&b, "end</abstract></m>");
    m = NULL;
    gty_meta_xml(&m, b.data, b.len);
    CHECK(strlen(get(m, "abstract")) == 603);
    gty_meta_free(m);
    gty_buf_free(&b);
}

/* Three lines of forty readings: line 2's twentieth is 219 at 500190. */
static void put_survey(const char *path)
{
    gty_buf b;
    int     i, k;

    memset(&b, 0, sizeof b);
    gty_buf_puts(&b, "x,y,line,mag\n");
    for (k = 0; k < 3; k++)
        for (i = 0; i < 40; i++)
            gty_buf_printf(&b, "%d,%d,%d,%d\n", 500000 + i * 10,
                           7000000 + k * 100 + i % 3, k + 1,
                           (k + 1) * 100 + i);
    put_file(path, b.data, b.len);
    gty_buf_free(&b);
}

static int start(gty_app *a, const char *path)
{
    gty_app_config cfg;
    char           err[256];

    memset(&cfg, 0, sizeof cfg);
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 8u << 20;
    cfg.workers = -1;
    cfg.paths[0] = path;
    cfg.npaths = 1;
    if (gty_app_open(a, &cfg, err, sizeof err) == 0) return 0;
    printf("  FAIL open %s: %s\n", path, err);
    gty_test_fails++;
    return -1;
}

static const char *ask(gty_app *a, const char *what, gty_buf *t)
{
    gty_buf_clear(t);
    CHECK(gty_app_print(a, what, t) == 0);
    gty_buf_append(t, "", 1);
    return t->data;
}

static void test_beside(void)
{
    static const char A[] = "<m><title>one</title></m>";
    static const char B[] = "<PAMDataset><MDI key=\"MEAN\">2</MDI></PAMDataset>";
    static const char C[] = "<m><idinfo><origin>USGS</origin></idinfo></m>";
    gty_raster *r;
    char        err[256];

    gty_test_group("the description beside a file");
    put_survey("mt_s.csv");
    r = gty_raster_open("mt_s.csv", err, sizeof err);
    CHECK(r != NULL);
    if (!r) return;
    CHECK(strcmp(get(r->meta, "described in"), "(not there)") == 0);
    gty_raster_close(r);

    put_file("mt_s.csv.xml", A, sizeof A - 1);
    put_file("mt_s.csv.aux.xml", B, sizeof B - 1);
    put_file("mt_s.xml", C, sizeof C - 1);
    r = gty_raster_open("mt_s.csv", err, sizeof err);
    CHECK(r != NULL);
    if (!r) return;
    SAYS(r->meta, "title", "one");
    SAYS(r->meta, "MEAN", "2");
    SAYS(r->meta, "idinfo/origin", "USGS");
    SAYS(r->meta, "described in", "mt_s.csv.xml");
    gty_raster_close(r);

    /* Something else by that name is not a description, and not a reason to
       refuse the data. */
    put_file("mt_s.csv.xml", "not xml at all", 14);
    r = gty_raster_open("mt_s.csv", err, sizeof err);
    CHECK(r != NULL);
    if (!r) return;
    SAYS(r->meta, "described in", "mt_s.csv.aux.xml");
    gty_raster_close(r);
    remove("mt_s.csv.xml");
    remove("mt_s.csv.aux.xml");
    remove("mt_s.xml");
}

static void test_shown(void)
{
    gty_app     a;
    gty_buf     t;
    gty_vector *v;
    const char *s;
    char        line[1024], long_one[600];
    uint8_t    *plain;
    size_t      n;
    int         wide;

    gty_test_group("metadata where it is shown");
    put_survey("mt_s.csv");
    if (start(&a, "mt_s.csv") != 0) return;
    memset(&t, 0, sizeof t);
    v = gty_raster_vector(a.raster);
    CHECK(v != NULL && v->nfeat == 3);
    if (!v) return;

    /* A survey's own extent, and nothing about pixels it has not got. */
    s = ask(&a, "info", &t);
    CHECK(strstr(s, "120 readings in 3 lines") != NULL);
    CHECK(strstr(s, "extent 500000.0000 .. 500390.0000, "
                    "7000000.0000 .. 7000202.0000") != NULL);
    CHECK(strstr(s, "pyramid") == NULL && strstr(s, "pixel") == NULL);
    CHECK(strstr(s, "In its own words") == NULL);

    CHECK(gty_app_command(&a, "goto 500190 7000101") == 0);
    CHECK(strcmp(ask(&a, "value", &t), "219\n") == 0);
    CHECK(strcmp(ask(&a, "feature", &t), "--\n") == 0);
    gty_image_resize(&a.img, 600, 400);
    gty_view_resize(&a.view, 600, 400);
    gty_app_render(&a);
    n = (size_t)a.img.w * a.img.h * 3;
    plain = malloc(n);
    memcpy(plain, a.img.rgb, n);

    gty_meta_unit(&a.raster->meta, 0, "nT");
    gty_meta_add(&a.raster->meta, "operator", "a crew");
    s = ask(&a, "meta", &t);
    CHECK(strcmp(s, "operator: a crew\n") == 0);
    s = ask(&a, "info", &t);
    CHECK(strstr(s, "In its own words\n\n  operator: a crew\n") != NULL);
    CHECK(strstr(s, "] nT through") != NULL);
    /* In the panel each fact keeps its line, and a long one is folded. */
    gty_meta_add(&a.raster->meta, "abstract", "one two three four five six "
                 "seven eight nine ten eleven twelve thirteen fourteen "
                 "fifteen sixteen seventeen eighteen nineteen");
    a.term.cols = 60;
    CHECK(gty_app_command(&a, "info") == 0);
    render_help(&a);
    gty_buf_append(&a.help, "", 1);
    a.help.len--;
    CHECK(strstr(a.help.data, "\n  operator: a crew\n  abstract: one") != NULL);
    CHECK(strstr(a.help.data, "\n      ") != NULL);
    for (wide = 0, s = a.help.data; *s; s++) {
        wide = *s == '\n' ? 0 : wide + 1;
        if (wide > 58) break;
    }
    CHECK(!*s);
    gty_app_handle_input(&a, "q", 1);
    status_text(&a, line, sizeof line, 1, 0);
    CHECK(strstr(line, "= 219 nT") != NULL);
    CHECK(strcmp(ask(&a, "value", &t), "219\n") == 0);     /* for arithmetic */
    /* Nothing there has no unit. */
    CHECK(gty_app_command(&a, "goto 0 0") == 0);
    a.status[0] = 0;                       /* "does not cover", in the way */
    status_text(&a, line, sizeof line, 1, 0);
    CHECK(strstr(line, "nT") == NULL);
    CHECK(gty_app_command(&a, "goto 500190 7000101") == 0);
    gty_app_render(&a);
    CHECK(memcmp(plain, a.img.rgb, n) != 0);              /* on the bar */
    /* A unit the bar's font cannot write is left off it, whole. */
    gty_meta_unit(&a.raster->meta, 0, "\xc2\xb5T");
    gty_app_render(&a);
    CHECK(memcmp(plain, a.img.rgb, n) == 0);
    gty_meta_unit(&a.raster->meta, 0, "nT");
    free(plain);

    /* A name on each line; the one pointed at is the one said. */
    gty_vector_say(v, 0, "NAME", "first");
    gty_vector_say(v, 1, "NAME", " second \n");
    gty_vector_say(v, 1, "CREW", "B");
    gty_vector_say(v, 1, "EMPTY", "  ");
    gty_vector_say(v, 2, "NAME", "third");
    gty_vector_say(v, 3, "NAME", "none such");
    gty_vector_say(v, -1, "NAME", "none such");
    CHECK(strcmp(ask(&a, "feature", &t), "NAME=second  CREW=B\n") == 0);
    CHECK(strcmp(gty_vector_said_at(v, 0), "NAME=first") == 0);
    CHECK(strcmp(gty_vector_said_at(v, 39), "NAME=first") == 0);
    CHECK(strcmp(gty_vector_said_at(v, 40), "NAME=second  CREW=B") == 0);
    CHECK(strcmp(gty_vector_said_at(v, 119), "NAME=third") == 0);
    CHECK(gty_vector_said_at(v, 120) == NULL && gty_vector_said_at(v, -1) == NULL);
    status_text(&a, line, sizeof line, 1, 0);
    CHECK(strstr(line, "NAME=second") != NULL);
    CHECK(strstr(ask(&a, "info", &t), "pointing at NAME=second") != NULL);

    /* Bounded, whatever a file puts in a column. */
    memset(long_one, 'x', sizeof long_one - 1);
    long_one[sizeof long_one - 1] = 0;
    for (n = 0; n < 50; n++) gty_vector_say(v, 0, "NOTE", long_one);
    CHECK(strlen(gty_vector_said_at(v, 0)) < 420);
    CHECK(gty_app_command(&a, "goto 500000 7000000") == 0);
    status_text(&a, line, sizeof line, 1, 0);
    CHECK(strstr(line, "...") != NULL && strlen(line) < 300);

    gty_buf_free(&t);
    gty_app_close(&a);
    remove("mt_s.csv");
}

/* A word somebody has, answered: tools/wordcheck.py reads every entry, and
   this is the finding of them. */
static void test_words(void)
{
    static const char *const SAME[] = { "shapefile", "shp", ".shp", "SHP",
                                        ".Dbf" };
    const gty_help_topic *t, *n;
    gty_app a;
    gty_buf b;
    int     i, namb = 0;

    gty_test_group("a word with an answer of its own");
    t = &gty_help_word_for("shapefile")->topic;
    for (i = 0; i < 5; i++)
        CHECK(gty_help_resolve(SAME[i], NULL, NULL, 0) == t);
    CHECK(gty_help_word_for("") == NULL && gty_help_word_for(".") == NULL);
    CHECK(gty_help_word_for("shapefil") == NULL);
    CHECK(gty_help_word_for("shapefiles") == NULL);
    CHECK(gty_help_word_for("shp dbf") == NULL);
    /* A topic keeps its name, and its abbreviations where no file has it. */
    n = gty_help_resolve("traces", NULL, NULL, 0);
    CHECK(n && strcmp(n->name, "traces") == 0);
    n = gty_help_resolve("la", NULL, &namb, 0);
    CHECK(n && strcmp(n->name, "language") == 0);
    n = gty_help_resolve("las", NULL, &namb, 0);
    CHECK(n && strcmp(n->name, "las") == 0 && namb == 1);
    CHECK(strcmp(gty_help_nearest("shapfile"), "shapefile") == 0);

    /* A reference is the color of one, bracket or not, and loses nothing. */
    {
        static const char L[] = "  its columns  (:h feature).  Then :h KEY";
        gty_buf c;

        memset(&b, 0, sizeof b);
        memset(&c, 0, sizeof c);
        gty_help_write_line(&b, L, sizeof L - 1, 0, 1);
        gty_help_write_line(&c, L, sizeof L - 1, 0, 0);
        gty_buf_append(&b, "", 1);
        CHECK(strstr(b.data, "m:h feature\x1b") != NULL);
        CHECK(c.len == sizeof L - 1 && memcmp(c.data, L, c.len) == 0);
        gty_buf_free(&b);
        gty_buf_free(&c);
    }

    /* Another program's word for one of these gets the answer itself. */
    memset(&b, 0, sizeof b);
    CHECK(gty_help_search(&b, "dummy") > 0);
    gty_buf_append(&b, "", 1);
    CHECK(strstr(b.data, "where there is no reading") != NULL);
    gty_buf_free(&b);

    put_survey("mt_s.csv");
    if (start(&a, "mt_s.csv") != 0) return;
    memset(&b, 0, sizeof b);
    CHECK(strstr(ask(&a, "info", &b), "about the format  :h csv\n") != NULL);
    /* Enter on a row of :h words opens it, digits and all. */
    a.term.rows = 60;
    a.term.cols = 100;
    CHECK(gty_app_command(&a, "h words") == 0);
    for (i = 0; i < 12; i++) {
        gty_app_handle_input(&a, "j", 1);
        if (i < 11) continue;
        gty_app_handle_input(&a, "\r", 1);
    }
    t = a.help_which;
    CHECK(t && strcmp(t->name, "hdf5") == 0);
    gty_buf_free(&b);
    gty_app_close(&a);
    remove("mt_s.csv");
}

/* Many bands: the list does not bury what the file says, and a name may
   begin with a digit, as a wavelength and a date do. */
static void test_many(void)
{
    gty_app     a;
    gty_buf     b;
    const char *s, *words, *list;
    static char data[70 * 4];
    int         i;

    gty_test_group("a file of many bands");
    memset(&b, 0, sizeof b);
    gty_buf_puts(&b, "ENVI\nsamples = 2\nlines = 2\nbands = 70\n"
                 "data type = 1\ninterleave = bsq\nsensor type = PROBE\n"
                 "data units = nT\nband names = {");
    for (i = 0; i < 70; i++)
        gty_buf_printf(&b, "%s%d.5 nm", i ? ", " : "", 400 + i);
    gty_buf_puts(&b, "}\n");
    put_file("mt_e.hdr", b.data, b.len);
    for (i = 0; i < 280; i++) data[i] = (char)(i / 4 + i % 4);
    put_file("mt_e.img", data, sizeof data);
    if (start(&a, "mt_e.hdr") != 0) return;
    s = ask(&a, "info", &b);
    words = strstr(s, "In its own words");
    list = strstr(s, "469.5 nm");
    CHECK(words && list && words < list);
    CHECK(strstr(s, "PROBE") != NULL);
    CHECK(strstr(s, "unit of every band: nT") != NULL);
    CHECK(strstr(s, "unit of band") == NULL);
    /* One of them in something else breaks the run in three. */
    gty_meta_unit(&a.raster->meta, 9, "K");
    s = ask(&a, "meta", &b);
    CHECK(strstr(s, "unit of bands 1 to 9: nT\n") != NULL);
    CHECK(strstr(s, "unit of band 10, 409.5 nm: K\n") != NULL);
    CHECK(strstr(s, "unit of bands 11 to 70: nT\n") != NULL);

    CHECK(gty_app_command(&a, "band 405.5 nm") == 0 && a.raster->band == 5);
    {
        char line[512];

        a.status[0] = 0;
        status_text(&a, line, sizeof line, 1, 0);
        CHECK(strstr(line, "b6/70  405.5 nm") != NULL);
    }
    CHECK(gty_app_command(&a, "band 405.5") == 0 && a.raster->band == 5);
    CHECK(gty_app_command(&a, "band 40") == 0 && a.raster->band == 39);
    CHECK(gty_app_command(&a, "band 405") != 0);          /* a number */
    gty_buf_free(&b);
    gty_app_close(&a);
    remove("mt_e.hdr");
    remove("mt_e.img");
}

void gty_tests_meta(void)
{
    test_many();
    test_words();
    test_one_line();
    test_units();
    test_xml();
    test_beside();
    test_shown();
}
