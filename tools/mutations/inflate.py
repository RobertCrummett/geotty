"""util/inflate.c -- the decoder every compressed raster arrives through.

A GeoTIFF strip, a Geosoft channel and a Geosoft grid are all zlib, so a
defect here is not a refusal, it is wrong numbers on screen that look exactly
like right ones.  The stream is hostile input by definition: it comes from
somebody else's encoder and may be damaged on the way.

Since the two zlib entry points became one, finding the end of the stream is
on the path every caller takes rather than only the Geosoft ones, so the
byte-alignment and give-back mutations below are now live for GeoTIFF too.
"""
SOURCE = 'src/util/inflate.c'
MUTATIONS = [
    ('a stored block does not give back the buffered bytes',
     '''            b.acc >>= (b.nbits & 7);
            b.nbits -= (b.nbits & 7);
            b.pos -= (size_t)(b.nbits / 8);''',
     '''            b.acc >>= (b.nbits & 7);
            b.nbits -= (b.nbits & 7);'''),
    ('the stored block length complement not checked',
     'if ((len ^ 0xffffu) != nlen) return -1;', ''),
    ('a stored block allowed to overrun the destination',
     'if (o.len + len > o.cap) return -1;', ''),
    # The one guard here a plain run cannot see gone.  Removing it reads past
    # the stream but the Adler-32 then fails on the garbage, so the answer is
    # -1 either way; only the allocation boundary knows the difference.
    # Verified by hand: tools\check.ps1 -Asan, or build.ps1 -Asan and run
    # build-asan\tests.exe -- heap-buffer-overflow, in the exactly-sized
    # fixture test_inflate.c builds for this and nothing else.
    ('a stored block allowed to read past the input',
     'if (b.pos + len > b.len) return -1;', '',
     'the outcome is -1 either way, because the checksum catches the garbage; '
     'the sanitizer build catches it as a heap-buffer-overflow'),
    ('the reserved block type accepted as something',
     '''        } else {
            return -1;                         /* reserved block type */
        }''',
     '''        } else {
            (void)0;
        }'''),
    ('only the first block decoded, whatever BFINAL says',
     '    } while (!final);', '    } while (0 && !final);'),
    ('the end of the stream reported without the give-back',
     'if (used) *used = b.pos - (size_t)(b.nbits / 8);',
     'if (used) *used = b.pos;'),
    ('the zlib compression method not checked',
     'if ((p[0] & 0x0f) != 8) return -1;', ''),
    ('the zlib header check bytes not verified',
     'if (((uint32_t)p[0] << 8 | p[1]) % 31u != 0) return -1;', ''),
    ('a preset dictionary we do not have accepted anyway',
     'if (p[1] & 0x20) return -1;', ''),
    ('the Adler-32 not verified',
     'if (gty_adler32(dst, (size_t)n) != want) return -1;', ''),
    ('the checksum read from past the end of the buffer',
     'if (2 + used + 4 > srclen) return -1;', ''),
    ('the Adler-32 sums not reduced, so they are allowed to wrap',
     '''        a += p[i];
        if (a >= 65521u) a -= 65521u;
        b += a;
        if (b >= 65521u) b -= 65521u;''',
     '''        a += p[i];
        b += a;'''),
]
