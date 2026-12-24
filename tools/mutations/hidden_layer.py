"""draw.c -- the line says when the layer it describes is not drawn.

The readout, the range, the colormap, the color bar and the histogram all
describe the active layer -- "one idea, not two", which is what makes a
single layer restylable inside a stack -- and :la hide does not stop a
layer being active, because setting one up before showing it is most of
what hiding is for.

So the line then describes a picture that is not on screen.  That is the
exact fault the ternary topic gives as its reason for having no color bar
at all: "a bar showing whichever map happened to be current would be a
legend for a picture that is not on screen."  Ternary answers it by drawing
no bar.  Here the bar is wanted, so the line says which it is instead.

Measured on the Eagle survey -- eagle_residualmag under eagle_rad_pct_k,
stack on, K hidden.  The picture was the magnetic and the line read

    eagle_rad_pct_k.ers  2/2  ...  = 1.17395  [0.9516,1.981] cet-l4

a potassium value and a potassium ramp over a magnetic map, with nothing
to say so.

Both halves of the guard matter and are mutated separately: outside a
stack, hiding means nothing and the marker would report a state that is
not in force; and a hidden layer that is not the active one is not what
this line is describing.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('the marker dropped, so the line describes a layer that is not drawn',
     '    if (a->stack && !probe->shown) {\n'
     '        size_t n = strlen(name);\n'
     '        snprintf(name + n, sizeof name - n, " (hidden)");\n'
     '    }',
     '    if (0 && a->stack && !probe->shown) {\n'
     '        size_t n = strlen(name);\n'
     '        snprintf(name + n, sizeof name - n, " (hidden)");\n'
     '    }'),

    ('said outside a stack too, where hiding is not in force',
     '    if (a->stack && !probe->shown) {',
     '    if (!probe->shown) {'),

    ('said for any hidden layer, not the one the line is describing',
     '    if (a->stack && !probe->shown) {',
     '    if (a->stack && (!probe->shown || !a->ds[0].shown)) {'),

    ('the color bar drawn anyway, so a figure keeps a false legend',
     '    if (!a->ternary && a->shade != GTY_SHADE_GRAY &&\n'
     '        !(a->stack && !a->ds[a->cur].shown)) {',
     '    if (!a->ternary && a->shade != GTY_SHADE_GRAY) {'),

    ('the bar suppressed for any hidden layer, not the one it describes',
     '    if (!a->ternary && a->shade != GTY_SHADE_GRAY &&\n'
     '        !(a->stack && !a->ds[a->cur].shown)) {',
     '    if (!a->ternary && a->shade != GTY_SHADE_GRAY &&\n'
     '        !(a->stack && !a->ds[0].shown)) {'),
]
