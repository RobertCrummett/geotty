"""view.c -- zooming about a point, at the ends of the zoom range.

The bug this covers was a clamp in the wrong place: gty_view_zoom_at multiplied
the scale, computed the center from the multiplied scale, and left the caller
to clamp.  At either limit the center then belonged to a scale the view did
not keep.  Reported from the ansi backend, where a screen pixel is a whole
character cell and the error is therefore visible.
"""
SOURCE = 'src/ui/view.c'
MUTATIONS = [
    ('the clamp back outside, where the caller used to do it',
     '''    v->scale *= factor;
    gty_view_clamp_scale(v, rw, rh);''',
     '''    v->scale *= factor;'''),
    ('the clamp after the center rather than before it',
     '''    gty_view_clamp_scale(v, rw, rh);
    v->cx = rx - (sx - v->w * 0.5) * v->scale;
    v->cy = ry - (sy - v->h * 0.5) * gty_view_scale_y(v);''',
     '''    v->cx = rx - (sx - v->w * 0.5) * v->scale;
    v->cy = ry - (sy - v->h * 0.5) * gty_view_scale_y(v);
    gty_view_clamp_scale(v, rw, rh);'''),
    # The floor and the ceiling are separate clamps in gty_view_clamp_scale,
    # and a test that only ever drove one of them would pass with the other
    # gone.
    ('no floor on the scale',
     'if (!isfinite(v->scale) || v->scale < GTY_SCALE_MIN) v->scale = GTY_SCALE_MIN;\n    if (v->scale > smax) v->scale = smax;',
     'if (!isfinite(v->scale)) v->scale = GTY_SCALE_MIN;\n    if (v->scale > smax) v->scale = smax;'),
    ('no ceiling on the scale',
     'if (v->scale > smax) v->scale = smax;\n}',
     '}'),
]
