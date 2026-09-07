"""What the manual's colouring actually does, token by token.

`rv_help_write_line` gives four hues to four kinds of thing, and the rule for
the placeholder colour is per *token*: a token gets it when it starts with a
capital and every character is upper-case, a digit, or one of `._[]|`.  A name
made of several words therefore comes apart in the middle -- `WGS 84 / UTM
zone 11N` colours `WGS` and `UTM` and leaves the rest plain -- which is what
this was written to find and to keep found.

Two modes:

    python tools\\inkcheck.py split      every place a coloured token is
                                        followed by a plainer one, which is a
                                        name that came apart
    python tools\\inkcheck.py diff A B   what changed between two captures,
                                        by token, so a rule that was meant to
                                        join two names can be shown not to
                                        have recoloured the prose

A capture is made by running every topic with colour forced:

    for t in $(topics); do echo "=== $t"; CLICOLOR_FORCE=1 rv --help $t; done

The colours are matched by their exact SGR strings rather than by name,
because that is what a terminal receives; if help.c's palette changes this
says `?` and the numbers, which is a visible failure rather than a quiet
reclassification.
"""
import io
import re
import sys

ESC = chr(27)
SGR = re.compile(re.escape(ESC) + r'\[([0-9;]*)m')

# The four hues, as rv_term_fg writes them, and the reset.
NAMES = {
    '38;2;255;198;92':  'TITLE',
    '38;2;138;226;138': 'KEY',
    '38;2;124;190;255': 'CMD',
    '38;2;224;160;224': 'ARG',
    '0':                'plain',
}


def runs(line):
    """The line as (colour, text) pieces, in order."""
    out, cur, i, buf = [], 'plain', 0, ''
    while i < len(line):
        m = SGR.match(line, i)
        if m:
            if buf:
                out.append((cur, buf))
                buf = ''
            cur = NAMES.get(m.group(1), '?' + m.group(1))
            i = m.end()
            continue
        buf += line[i]
        i += 1
    if buf:
        out.append((cur, buf))
    return out


def words(line):
    """Every word of the line with the colour it is drawn in.

    A word is a run of non-space characters; where one is split across two
    colours -- which is what a partly-coloured name looks like -- the pieces
    come back separately, and that is the thing worth seeing."""
    out = []
    col, buf = None, ''
    for c, txt in runs(line):
        for ch in txt:
            if ch == ' ':
                if buf:
                    out.append((col, buf))
                    buf = ''
                col = None
            else:
                if buf and col != c:
                    out.append((col, buf))
                    buf = ''
                col = c
                buf += ch
        if buf and col is None:
            col = c
    if buf:
        out.append((col, buf))
    return out


def load(path):
    """A capture as {topic: [line, ...]}, escapes intact."""
    text = io.open(path, encoding='utf-8', errors='replace').read()
    out, topic = {}, None
    for line in text.replace('\r', '').split('\n'):
        if line.startswith('=== '):
            topic = line[4:].strip()
            out[topic] = []
        elif topic is not None:
            out[topic].append(line)
    return out


def is_name_part(w):
    """A word that looks like part of a name rather than prose.

    Upper-case or a digit somewhere, and nothing lower-case-only about it:
    `WGS`, `84`, `11N`, `NAD27`, `EPSG:32611`.  Deliberately not `zone`."""
    return bool(re.search(r'[A-Z0-9]', w)) and not re.fullmatch(r'[a-z]+', w)


def split_report(path):
    """Names that came apart: a coloured word beside a plain one that is
    itself part of the same name."""
    topics = load(path)
    seen, n = set(), 0
    for topic, lines in topics.items():
        for line in lines:
            ws = words(line)
            for i in range(len(ws) - 1):
                col, w = ws[i]
                ncol, nw = ws[i + 1]
                if col in (None, 'plain', 'TITLE'):
                    continue
                if ncol == col:
                    continue
                if not is_name_part(nw):
                    continue
                n += 1
                key = (w, nw)
                if key in seen:
                    continue
                seen.add(key)
                bare = SGR.sub('', line).strip()
                print('  %-10s %-5s %-12s | next %-5s %-12s | %s'
                      % (topic, col, w, ncol or 'plain', nw, bare[:46]))
    print('%d split names, %d distinct pairs' % (n, len(seen)))
    return n


def diff_report(a_path, b_path):
    """Every word whose colour changed between two captures."""
    a, b = load(a_path), load(b_path)
    changed, same, gained, lost = 0, 0, 0, 0
    for topic in sorted(set(a) | set(b)):
        la, lb = a.get(topic, []), b.get(topic, [])
        if len(la) != len(lb):
            print('  %s: %d lines -> %d, the text itself changed'
                  % (topic, len(la), len(lb)))
            continue
        for line_a, line_b in zip(la, lb):
            wa, wb = words(line_a), words(line_b)
            if [w for _, w in wa] != [w for _, w in wb]:
                print('  %s: words differ, not just colour' % topic)
                print('    %s' % SGR.sub('', line_a).strip()[:70])
                changed += 1
                continue
            for (ca, w), (cb, _) in zip(wa, wb):
                if ca == cb:
                    same += 1
                    continue
                changed += 1
                if ca in (None, 'plain'):
                    gained += 1
                else:
                    lost += 1
                print('  %-10s %-12s %-5s -> %-5s | %s'
                      % (topic, w, ca or 'plain', cb or 'plain',
                         SGR.sub('', line_a).strip()[:40]))
    print('%d words recoloured (%d gained a colour, %d lost one), '
          '%d unchanged' % (changed, gained, lost, same))
    return changed


def same_report(coloured, plain):
    """Colour must not change the text.

    The one invariant a colouring rule can break outright, and the one worth
    a check: rv_help_write_line copies the line out in pieces, and a rule
    that joins pieces into runs decides where those pieces end.  An off-by-one
    there drops a character or writes one twice -- invisible in a diff of
    colours, and a manual that has quietly lost a letter.

    So the coloured render with its escapes stripped has to be the plain
    render, byte for byte."""
    a = SGR.sub('', io.open(coloured, encoding='utf-8',
                            errors='replace').read())
    b = io.open(plain, encoding='utf-8', errors='replace').read()
    if a == b:
        print('ok -- colour changes no text: %d bytes either way' % len(b))
        return 0
    # Say where, rather than that they differ.
    la, lb = a.split('\n'), b.split('\n')
    shown = 0
    for i in range(max(len(la), len(lb))):
        x = la[i] if i < len(la) else '<missing>'
        y = lb[i] if i < len(lb) else '<missing>'
        if x != y:
            print('  line %d differs' % (i + 1))
            print('    coloured, stripped: %r' % x[:70])
            print('    plain:              %r' % y[:70])
            shown += 1
            if shown == 5:
                break
    print('the coloured render does not strip back to the plain one')
    return 1


def main():
    if len(sys.argv) >= 3 and sys.argv[1] == 'split':
        split_report(sys.argv[2])
    elif len(sys.argv) >= 4 and sys.argv[1] == 'diff':
        diff_report(sys.argv[2], sys.argv[3])
    elif len(sys.argv) >= 4 and sys.argv[1] == 'same':
        sys.exit(same_report(sys.argv[2], sys.argv[3]))
    else:
        print(__doc__)
        sys.exit(2)


if __name__ == '__main__':
    main()
