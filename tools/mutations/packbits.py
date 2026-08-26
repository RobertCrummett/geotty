SOURCE = 'src/util/packbits.c'
MUTATIONS = [
    ('the no-operation byte read as a run of 129',
     'if (n == -128) continue;',
     '(void)0;'),
    ('a literal run counted one short',
     'run = (size_t)n + 1;',
     'run = (size_t)n;'),
    ('a repeat run counted one short',
     'run = (size_t)(1 - n);',
     'run = (size_t)(-n);'),
    ('a truncated literal read past the end of the input',
     'if (pos + run > srclen) return -1;',
     '(void)0;'),
    ('a run allowed to overrun the output',
     '''            if (run > dstcap - made) run = dstcap - made;
            memset(out + made, in[pos++], run);''',
     '''            memset(out + made, in[pos++], run);'''),
]
