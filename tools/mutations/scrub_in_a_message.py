"""app.c -- a status message quoting a file.

A refusal inside the viewer lands on the status line, and a refusal quotes
what it refuses: `:open` on a header whose cell type is an escape sequence
says "CellType ... is not one of", with the sequence in the middle of it.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('a message written to the status line as the file spelled it',
     '    gty_text_scrub(a->status, strlen(a->status));\n',
     ''),
]
