"""fuzzgdb.py -- a whole Geosoft database, damaged where its reader looks.

    python tools\\fuzzgdb.py                      200 mutants
    python tools\\fuzzgdb.py 50 survey.gdb        fewer, of another file

Separate from fuzz.py because nothing here can make a database: the seed is
a real one, as delivered, and the only one in reach is 635 MB.  So it is
copied once to a temporary directory and each mutant is a few bytes written
into the copy and put back afterward.  The original is opened for reading
and nothing else.  About twenty minutes for the default.

This is the third version, and the first two are why it looks like this.
The first mutated a truncated copy and every run was refused by the same
sentence.  The second wrote random bytes into the first four megabytes of
the whole file and every one of 240 mutants opened, exit 0, no refusal --
which measured the mutations, not the reader.  docs/GDB.md says why: the
reader does not walk an index, it scans the whole file for pages starting
cc cc 00 ff and reads fields at fixed offsets from each.  Random bytes in a
635 MB file almost never land on one.

So the pages are found the way the reader finds them, and the fields it
relies on are the ones written over: the symbol id at +12, the sizes at +24
and +28, the row count and type code after the 1.0, the compression word,
and the start of the payload.  Plus the one header field it cannot do
without, the channel capacity at 92, and the descriptor records.
"""
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import time

N = int(sys.argv[1]) if len(sys.argv) > 1 else 200
SRC = sys.argv[2] if len(sys.argv) > 2 else 'data/geodawn/22103_mag_a1.gdb'
GEOTTY = os.path.abspath(sys.argv[3] if len(sys.argv) > 3 else 'build/geotty.exe')
if not os.path.exists(GEOTTY):
    sys.exit('%s not built -- run .\\build.ps1 first' % GEOTTY)
if not os.path.exists(SRC):
    sys.exit('%s not found -- name a Geosoft database as the second '
             'argument' % SRC)
random.seed(92)
OUT = tempfile.mkdtemp(prefix='geotty-fuzzgdb-')
q = os.path.join(OUT, 'whole.gdb')
shutil.copy(SRC, q)
n = os.path.getsize(q)

# Pages, found the way the reader finds them.
MAGIC = b'\xcc\xcc\x00\xff'
pages = []
with open(q, 'rb') as f:
    off = 0
    carry = b''
    while True:
        chunk = f.read(8 << 20)
        if not chunk:
            break
        buf = carry + chunk
        base = off - len(carry)
        i = buf.find(MAGIC)
        while i >= 0:
            pages.append(base + i)
            i = buf.find(MAGIC, i + 1)
        carry = buf[-3:]
        off += len(chunk)
pages = sorted(set(pages))
print('%d pages found in %d bytes' % (len(pages), n))
if len(pages) < 10:
    shutil.rmtree(OUT, ignore_errors=True)
    sys.exit('too few pages to aim at -- this is not a database the reader '
             'would have found blocks in either')

base = subprocess.run([GEOTTY, '--print', 'info', q], capture_output=True)
base_val = subprocess.run([GEOTTY, '--zoom', '1', '--print', 'value', q], capture_output=True)
print('baseline exit', base.returncode, 'value', base_val.stdout.strip())
if base.returncode != 0:
    shutil.rmtree(OUT, ignore_errors=True)
    sys.exit('the database does not open undamaged, so damaging it would '
             'test nothing')

HOSTILE = [0, 1, -1, 0x7fffffff, -0x80000000, 0x40000000, 65536, 3, 255, 1 << 20]
hist, says, bad = {}, {}, []
changed = 0
t0 = time.time()
slowest = 0.0
for k in range(N):
    how = random.choice(['symbol', 'usize', 'csize', 'rows', 'type', 'kind',
                         'payload', 'sentinel', 'capacity', 'many', 'magic',
                         'header'])
    edits = []
    pg = random.choice(pages)

    def word(off, v):
        edits.append((off, struct.pack('<i', v)))

    if how == 'symbol':
        word(pg + 12, random.choice(HOSTILE + [random.randrange(0, 100000)]))
    elif how == 'usize':
        word(pg + 24, random.choice(HOSTILE))
    elif how == 'csize':
        word(pg + 28, random.choice(HOSTILE))
    elif how == 'rows':
        word(pg + 48, random.choice(HOSTILE))
    elif how == 'type':
        word(pg + 52, random.choice(HOSTILE + list(range(-3, 16))))
    elif how == 'kind':
        word(pg + 68, random.choice([0, 1, 2, 3, -1, 99]))
    elif how == 'sentinel':
        edits.append((pg + 56, bytes(random.randrange(256) for _ in range(8))))
    elif how == 'payload':
        edits.append((pg + 72 + random.randrange(0, 64),
                      bytes(random.randrange(256) for _ in range(random.randrange(1, 32)))))
    elif how == 'capacity':
        word(92, random.choice(HOSTILE + [7, 1000, 100000]))
    elif how == 'magic':
        # A page that stops being one: everything after it is found as
        # before, and whatever this one held is simply missing.
        edits.append((pg, b'\x00\x00\x00\x00'))
    elif how == 'header':
        word(random.choice([88, 92, 100, 120]), random.choice(HOSTILE))
    elif how == 'many':
        # The same field on fifty pages at once: one wrong block is a hole
        # in a line, fifty is a different survey.
        fld = random.choice([12, 24, 28, 48, 52])
        v = random.choice(HOSTILE)
        for p2 in random.sample(pages, min(50, len(pages))):
            word(p2 + fld, v)

    edits = [(o, d) for o, d in edits if 0 <= o and o + len(d) <= n]
    saved = []
    with open(q, 'r+b') as f:
        for o, d in edits:
            f.seek(o)
            saved.append((o, f.read(len(d))))
            f.seek(o)
            f.write(d)
    for args in (['--print', 'info'], ['--zoom', '1', '--print', 'value']):
        t = time.time()
        try:
            r = subprocess.run([GEOTTY] + args + [q], capture_output=True, timeout=180)
            code = r.returncode
        except subprocess.TimeoutExpired:
            code = 'HANG'
            r = None
        slowest = max(slowest, time.time() - t)
        hist[(how, code)] = hist.get((how, code), 0) + 1
        if r is not None and args[1] == 'info':
            if code == 0 and r.stdout != base.stdout:
                changed += 1
            if code == 1:
                m = ' '.join((r.stderr or b'').decode('ascii', 'replace').split())
                m = m.split('.gdb: ', 1)[-1][:64]
                says[m] = says.get(m, 0) + 1
        if code not in (0, 1):
            bad.append((how, ' '.join(args), code, edits[0][0] if edits else -1,
                        len(edits)))
            print('BAD', bad[-1], flush=True)
    with open(q, 'r+b') as f:
        for o, d in reversed(saved):
            f.seek(o)
            f.write(d)

again = subprocess.run([GEOTTY, '--print', 'info', q], capture_output=True)
print('restored' if again.stdout == base.stdout else 'NOT RESTORED -- the copy is damaged')
print('%d mutants, %d runs, %.0f s, slowest %.1f s' % (N, N * 2, time.time() - t0, slowest))
print('%d of the mutants that opened said something different about the file' % changed)
for key in sorted(hist, key=str):
    print('  %-10s exit %-5s %d' % (key[0], key[1], hist[key]))
print(len(says), 'distinct refusals')
for v, m in sorted(((v, m) for m, v in says.items()), reverse=True)[:12]:
    print('   %4d  %s' % (v, m))
shutil.rmtree(OUT, ignore_errors=True)
if bad:
    print('%d of %d runs crashed, hung or exited with something else'
          % (len(bad), N * 2))
    sys.exit(1)
# A run in which no mutant changed anything geotty says and none was refused
# did not reach the reader, whatever it did not crash.
if changed == 0 and not says:
    print('NOT A VERDICT: no mutant changed what geotty reports and none was '
          'refused, so the damage did not reach the reader')
    sys.exit(2)
print('ok -- %d runs, every one refused or opened' % (N * 2))
