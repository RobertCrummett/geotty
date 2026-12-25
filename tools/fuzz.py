"""fuzz.py -- damaged TIFF, ERS and Geosoft grid files, through the real program.

A reader is allowed to refuse a file, which is exit 1, or to open it, which
is exit 0.  It is not allowed to crash, to hang, or to exit with anything
else.  This makes several thousand damaged files and asks geotty three questions
of each.

    python tools\\fuzz.py                 250 mutants of every seed
    python tools\\fuzz.py 40              fewer, for a quick look
    python tools\\fuzz.py 250 build-gcc\\geotty.exe

It is not part of tools\\check.ps1, for two reasons that are both worth
keeping in view.  It needs gdal_translate to make its seeds, and GDAL is a
companion this project does not require -- a check that needed it would be
skipped on exactly the machines where nobody has looked.  And it takes four
or five minutes, most of which is spent learning nothing new.  It is for
running after a reader changes.

Three things about the verdict, each of which was got wrong once.

It refuses to give one from nothing.  With no gdal_translate there are no
TIFF or ERS seeds, and "0 bad" over the two grids that are simply copied
would read as four readers passing.

It prints what it exercised, not only what went wrong.  "0 bad" from a
fuzzer is the result to distrust: the first fuzz of the Geosoft database
made 250 mutants and every run was refused by the same sentence, which is
one `if` tested 750 times.  So the last lines are a histogram of exit
statuses per reader and the number of *distinct* refusals, and a reader
with one or two distinct refusals has not been fuzzed whatever the count
says.  The database has its own tool, fuzzgdb.py, for that reason.

And it found something that was not a crash.  A refusal that quotes the
file it refuses is quoting bytes somebody else wrote; a damaged ERS header
came back in geotty's own error message, and one written on purpose cleared the
screen.  docs/TESTING.md has it.  A fuzzer's findings are whatever turns up
in its output, not only the rows marked BAD -- read the refusals.
"""
import os
import random
import shutil
import subprocess
import sys
import tempfile
import time

N = int(sys.argv[1]) if len(sys.argv) > 1 else 250
GEOTTY = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else 'build/geotty.exe')
SRC = 'data/examples/terrain_tile_z9.tif'
GRIDS = ('data/abitibi/Abitibi_QC_ON_50m_mag_res_mask.GRD',
         'data/geodawn/22103_area1_grids/22103_k_a1.grd')

if not os.path.exists(GEOTTY):
    sys.exit('%s not built -- run .\\build.ps1 first' % GEOTTY)
TRANSLATE = shutil.which('gdal_translate')
ADDO = shutil.which('gdaladdo')
if not TRANSLATE:
    sys.exit('gdal_translate is not on PATH, and it is what makes the TIFF '
             'and ERS seeds.\nWithout it this would fuzz two grids and '
             'report on four readers.')
if not os.path.exists(SRC):
    sys.exit('%s not found -- it is the one raster every TIFF seed is made '
             'from' % SRC)

# The same damage every run, so a finding can be made again.
random.seed(20261115)
OUT = tempfile.mkdtemp(prefix='geotty-fuzz-')


def gdal(tool, *args):
    return subprocess.run([tool] + list(args), capture_output=True).returncode


seeds = []      # (kind, path, the other half of a pair or None)

# One small window, in every encoding the reader claims.
VARIANTS = {
    'strip':      [],
    'tile64':     ['-co', 'TILED=YES', '-co', 'BLOCKXSIZE=64',
                   '-co', 'BLOCKYSIZE=64'],
    'deflate':    ['-co', 'COMPRESS=DEFLATE', '-co', 'TILED=YES'],
    'deflate_p2': ['-co', 'COMPRESS=DEFLATE', '-co', 'PREDICTOR=2'],
    'lzw':        ['-co', 'COMPRESS=LZW'],
    'lzw_p2':     ['-co', 'COMPRESS=LZW', '-co', 'PREDICTOR=2',
                   '-co', 'TILED=YES'],
    'packbits':   ['-co', 'COMPRESS=PACKBITS'],
    'zstd':       ['-co', 'COMPRESS=ZSTD', '-co', 'TILED=YES'],
    'zstd_p2':    ['-co', 'COMPRESS=ZSTD', '-co', 'PREDICTOR=2'],
    'lerc':       ['-co', 'COMPRESS=LERC', '-co', 'TILED=YES'],
    'lerc_zstd':  ['-ot', 'Float32', '-co', 'COMPRESS=LERC_ZSTD'],
    'nbits':      ['-b', '1', '-ot', 'Byte', '-scale', '0', '255', '0', '15',
                   '-co', 'NBITS=4'],
    'bigtiff':    ['-co', 'BIGTIFF=YES', '-co', 'TILED=YES'],
    'float32':    ['-ot', 'Float32', '-co', 'COMPRESS=DEFLATE',
                   '-co', 'PREDICTOR=3', '-co', 'TILED=YES'],
    'int16':      ['-ot', 'Int16', '-b', '1'],
    'float64':    ['-ot', 'Float64', '-b', '1', '-co', 'TILED=YES'],
    'bigendian':  ['-b', '1', '-co', 'ENDIANNESS=BIG'],
    # JPEG, which is eight bits and so wants the band squeezed into a byte
    # first; and the same as three bands of luma and color differences,
    # which is how a photograph arrives.
    'jpeg':       ['-b', '1', '-ot', 'Byte', '-scale', '-co', 'COMPRESS=JPEG',
                   '-co', 'TILED=YES', '-co', 'BLOCKXSIZE=64',
                   '-co', 'BLOCKYSIZE=64'],
    'jpeg_ycc':   ['-b', '1', '-b', '1', '-b', '1', '-ot', 'Byte', '-scale',
                   '-co', 'COMPRESS=JPEG', '-co', 'PHOTOMETRIC=YCBCR'],
}
for name, opts in VARIANTS.items():
    p = os.path.join(OUT, 'seed_%s.tif' % name)
    if gdal(TRANSLATE, '-q', '-of', 'GTiff', '-srcwin', '0', '0', '200', '200',
            *opts, SRC, p) == 0 and os.path.exists(p):
        seeds.append(('tiff', p, None))
if ADDO:
    p = os.path.join(OUT, 'seed_ovr.tif')
    if gdal(TRANSLATE, '-q', '-of', 'GTiff', '-co', 'TILED=YES', SRC, p) == 0:
        gdal(ADDO, '-q', p, '2', '4')
        seeds.append(('tiff', p, None))

for stem, opts in (('seed_a', ['-b', '1']), ('seed_f', ['-ot', 'Float32'])):
    p = os.path.join(OUT, stem + '.ers')
    if gdal(TRANSLATE, '-q', '-of', 'ERS', '-srcwin', '0', '0', '200', '200',
            *opts, SRC, p) == 0 and os.path.exists(p):
        seeds.append(('ers', p, os.path.join(OUT, stem)))

for g in GRIDS:
    if os.path.exists(g) and os.path.getsize(g) < 8 << 20:
        q = os.path.join(OUT, 'seed_' + os.path.basename(g).lower())
        shutil.copy(g, q)
        seeds.append(('grd', q, None))

# Every seed has to open, or what follows is damage done to something that
# was never a file of that kind.
print('%d seeds in %s' % (len(seeds), OUT))
kinds = {}
for kind, p, side in seeds:
    r = subprocess.run([GEOTTY, '--print', 'info', p], capture_output=True)
    kinds[kind] = kinds.get(kind, 0) + 1
    if r.returncode != 0:
        sys.exit('the seed %s does not open (exit %d), so damaging it would '
                 'test nothing' % (os.path.basename(p), r.returncode))
for want in ('tiff', 'ers'):
    if not kinds.get(want):
        sys.exit('no %s seed was made -- gdal_translate ran and wrote '
                 'nothing usable' % want)


def mutate(data, how):
    b = bytearray(data)
    n = len(b)
    if n == 0:
        return bytes(b)
    if how == 'trunc':
        return bytes(b[:random.randrange(0, n)])
    if how == 'trunc_head':
        return bytes(b[:random.randrange(0, min(n, 2048))])
    if how == 'flip_head':
        for _ in range(random.randrange(1, 6)):
            b[random.randrange(0, min(n, 1024))] ^= 1 << random.randrange(8)
    elif how == 'flip_any':
        for _ in range(random.randrange(1, 12)):
            b[random.randrange(0, n)] = random.randrange(256)
    elif how == 'word':
        # A whole field set to something hostile, on an even boundary in
        # the first two kilobytes -- where the counts, the offsets and the
        # dimensions live.
        i = random.randrange(0, max(1, min(n - 8, 2048))) & ~1
        v = random.choice([0, 1, 0xff, 0xffff, 0x7fffffff, 0x80000000,
                           0xffffffff, 0xfffffffe, n, n - 1, n + 1])
        w = random.choice([2, 4, 8])
        b[i:i + w] = (v & ((1 << (8 * w)) - 1)).to_bytes(w, 'little')
    elif how == 'word_any':
        i = random.randrange(0, max(1, n - 8))
        v = random.choice([0, 0xffffffff, 0x7fffffff, n, n * 2])
        b[i:i + 4] = (v & 0xffffffff).to_bytes(4, 'little')
    elif how == 'zero_run':
        i = random.randrange(0, n)
        k = random.randrange(1, 4096)
        b[i:i + k] = bytes(min(k, n - i))
    elif how == 'dup':
        i = random.randrange(0, n)
        b[i:i] = b[i:i + random.randrange(1, 2048)]
    return bytes(b)


# 'word' twice: it is the one most likely to reach arithmetic.
HOWS = ['trunc', 'trunc_head', 'flip_head', 'flip_any', 'word', 'word',
        'word_any', 'zero_run', 'dup']
QUESTIONS = (['--print', 'info'],
             ['--zoom', '1', '--print', 'value', '--print', 'status'],
             ['--render', os.path.join(OUT, 'm.png'), '--size', '200x150'])
bad, hist, says = [], {}, {}
ran = slow = 0
t0 = time.time()
for kind, p, side in seeds:
    data = open(p, 'rb').read()
    side_data = open(side, 'rb').read() if side else None
    ext = os.path.splitext(p)[1]
    for k in range(N):
        how = random.choice(HOWS)
        q = os.path.join(OUT, 'm' + ext)
        qs = os.path.join(OUT, 'm')
        # For a pair, damage one half and leave the other whole, so the
        # reader gets past whichever is sound.
        if side and random.random() < 0.5:
            open(q, 'wb').write(data)
            open(qs, 'wb').write(mutate(side_data, how))
        else:
            open(q, 'wb').write(mutate(data, how))
            if side:
                open(qs, 'wb').write(side_data)
        for args in QUESTIONS:
            ran += 1
            t = time.time()
            r = None
            try:
                r = subprocess.run([GEOTTY] + args + [q], capture_output=True,
                                   timeout=30)
                code = r.returncode
            except subprocess.TimeoutExpired:
                code = 'HANG'
            if time.time() - t > 5:
                slow += 1
            hist[(kind, code)] = hist.get((kind, code), 0) + 1
            if r is not None and code == 1 and args[1] == 'info':
                # Printable ASCII only.  What geotty says is itself scrubbed of
                # control bytes now, but this prints to a terminal too.
                m = ''.join(c if ' ' <= c < '\x7f' else
                            ' ' if c in '\r\n\t' else '.'
                            for c in r.stderr.decode('latin-1'))
                m = ' '.join(m.split()).split(ext + ': ', 1)[-1][:46]
                says[(kind, m)] = says.get((kind, m), 0) + 1
            if code not in (0, 1):
                keep = os.path.join(OUT, 'bad_%03d_%s%s' % (len(bad), how, ext))
                shutil.copy(q, keep)
                if side:
                    shutil.copy(qs, keep[:-len(ext)])
                bad.append((kind, os.path.basename(p), how,
                            ' '.join(args[:3]), code, keep))

print('%d runs over %d seeds in %.0f s; %d took over 5 s'
      % (ran, len(seeds), time.time() - t0, slow))
thin = []
for kind in ('tiff', 'ers', 'grd'):
    if not kinds.get(kind):
        continue
    opened = hist.get((kind, 0), 0)
    refused = hist.get((kind, 1), 0)
    top = sorted(((v, m) for (kk, m), v in says.items() if kk == kind),
                 reverse=True)
    print('  %-5s %6d opened %6d refused  %4d distinct refusals'
          % (kind, opened, refused, len(top)))
    for v, m in top[:4]:
        print('          %5d  %s' % (v, m))
    # A reader that opens every mutant, or refuses them all one way, was
    # not reached.  Said rather than left to be noticed.
    if opened == 0 or refused == 0 or len(top) < 3:
        thin.append(kind)
for b in bad:
    print('  BAD  %s %s  %s  %s  -> %s\n       kept as %s' % b)
if thin:
    print('NOT A VERDICT for %s: every mutant went the same way, so the '
          'damage did not reach the reader' % ', '.join(thin))
if bad:
    print('%d of %d runs crashed, hung or exited with something else'
          % (len(bad), ran))
    sys.exit(1)
if thin:
    sys.exit(2)
shutil.rmtree(OUT, ignore_errors=True)
print('ok -- %d runs, every one refused or opened' % ran)
