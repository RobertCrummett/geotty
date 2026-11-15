"""jpeg.c -- baseline JPEG, checked against what libjpeg decodes.

Each of these is a decoder that still produces a picture.  That is what
makes them worth breaking on purpose: a wrong bit in the entropy decoding
gives noise and is obvious, but a transform that is slightly off, a restart
that keeps the old prediction, or chroma read from the wrong place gives
something that looks like a photograph.
"""
SOURCE = 'src/util/jpeg.c'
MUTATIONS = [
    # The sign of a value is its top bit.
    ('every coefficient taken as positive',
     '    if (v < (1 << (n - 1))) v -= (1 << n) - 1;',
     '    if (0) v -= (1 << n) - 1;'),

    # Sixteen zeros, not fifteen.
    ('a run of sixteen zeros counted as fifteen',
     '            k += 15;                        /* sixteen zeros */',
     '            k += 14;                        /* sixteen zeros */'),

    ('the first coefficient not carried from block to block',
     '    c->pred += receive(b, t);',
     '    c->pred = receive(b, t);'),

    ('coefficients put down in the order they arrive',
     '        co[ZZ[k]] = (float)receive(b, s) * (float)q[k];',
     '        co[k] = (float)receive(b, s) * (float)q[k];'),

    ('a coefficient left unmultiplied',
     '        co[ZZ[k]] = (float)receive(b, s) * (float)q[k];',
     '        co[ZZ[k]] = (float)receive(b, s);'),

    # A stuffed zero after FF is not data.
    ('the zero stuffed after FF read as a byte',
     '''                c = 0xff;
                b->p += 2;''',
     '''                c = 0xff;
                b->p += 1;'''),

    # The restart is what the marker is for.
    ('the prediction kept across a restart',
     '''                for (i = 0; i < j->ncomp; i++) j->c[i].pred = 0;
                left = j->restart;''',
     '''                left = j->restart;'''),

    ('the restart marker left unread',
     '''                    b.p += 2;
                    b.marker = 0;''',
     '''                    b.marker = 0;'''),

    # Flat blocks are most of a subsampled chroma plane.
    ('a flat block drawn without its level',
     '        float f = co[0] / 8.0f + 128.5f;',
     '        float f = co[0] / 8.0f + 0.5f;'),

    ('the transform without its level shift',
     '            s += 128.5;',
     '            s += 0.5;'),

    ('the first coefficient weighted like the rest',
     '            double s = tmp[x] * 0.35355339059327373;',
     '            double s = tmp[x] * 0.5;'),

    # Chroma at half size is read at half the coordinate.
    ('subsampled chroma read at full coordinates',
     '                    o[(size_t)x * comps] = row[x * c->hs / j->hmax];',
     '                    o[(size_t)x * comps] = row[x];'),

    ('subsampled chroma read from the wrong row',
     '                                 (size_t)(y * c->vs / j->vmax) * c->pw;',
     '                                 (size_t)y * c->pw;'),

    # The size is the caller's.
    ('a stream of another size decoded into the buffer anyway',
     '            if (j->w != w || j->h != h || j->ncomp != comps) return -1;',
     '            if (j->ncomp != comps) return -1;'),

    ('a stream with another number of components decoded anyway',
     '            if (j->w != w || j->h != h || j->ncomp != comps) return -1;',
     '            if (j->w != w || j->h != h) return -1;'),

    ('progressive JPEG decoded as though it were sequential',
     '        } else if (m == 0xc0 || m == 0xc1) {        /* the frame */',
     '        } else if (m >= 0xc0 && m <= 0xc2) {        /* the frame */'),

    ('a scan decoded with tables nobody supplied',
     '''                if (c->td > 3 || c->ta > 3 || !j->dc[c->td].set ||
                    !j->ac[c->ta].set || !j->qset[c->tq])
                    return -1;''',
     '''                if (c->td > 3 || c->ta > 3)
                    return -1;'''),

    ('blue differences added to red',
     '        double r = yy + 1.402 * cr + 0.5;',
     '        double r = yy + 1.402 * cb + 0.5;'),

    ('green left as the luma',
     '        double g = yy - 0.344136 * cb - 0.714136 * cr + 0.5;',
     '        double g = yy + 0.5;'),
]
