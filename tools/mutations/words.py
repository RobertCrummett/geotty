"""help.c -- a word somebody has, finding its short answer."""
SOURCE = 'src/app/help.c'
SUITE = 'meta'
MUTATIONS = [
    ('an extension with its dot not known', "if (*word == '.') word++;", ''),
    ('the other names never looked at',
     'if (!*p && own) { p = w[i].also; own = 0; }', ''),
    ('the start of a name taken for the name',
     'if (k == len && j == k) return &w[i];', 'if (j == len) return &w[i];'),
    ('a reference hidden by its bracket',
     "if (line[i] == '(' && i + 1 < len && line[i + 1] == ':') {",
     'if (0) {'),
    ('a reference colored without its topic',
     'j = token_end(line, len, j + 1);', ';'),
    ('a translated word not answered',
     '        gty_help_render(&gty_help_word_for(also)->topic, out);\n', ''),
    ('a near miss never offered an entry',
     'for (i = 0; i < nw && k < cap; i++) names[k++] = w[i].topic.name;', ''),
]
