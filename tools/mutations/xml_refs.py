"""xml.c -- numbered references, and text of any length."""
SOURCE = 'src/data/xml.c'
SUITE = 'meta'
MUTATIONS = [
    ('half a surrogate pair written as UTF-8',
     '(c >= 0xd800 && c < 0xe000)) return 0;', '0) return 0;'),
    ('a hexadecimal reference read as decimal',
     "hex = s[1] == 'x' || s[1] == 'X';", 'hex = 0;'),
]
