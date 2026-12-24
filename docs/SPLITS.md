# A second pane: what would break

`AGENTS.md` records the rule that a second pane waits until Phase D, "and then
only after writing down what breaks in `app.c` when a second one appears".
This is that write-up. It is an analysis, not a plan: the conclusion at the
end is that the pane is not yet worth its cost, and what would change that.

## What already exists, and what it is not

Three things already put two datasets in front of a user, and none of them is
a second pane:

| | what it does | how many views |
|---|---|---|
| `tab` | flips between datasets in place | one, translated between files |
| `w` (swipe) | two datasets, one line between them | one, windowed into two bands |
| `:diff` | one dataset minus another | one |

All three share a single `gty_view`, and that is deliberate: two surveys of the
same ground are only being *compared* if the second arrives showing the same
place at the same size. A second pane is the case those three do not cover --
**two views that move independently**: an overview beside a detail, or two
distant parts of one survey.

## What is per-pane, and what is not

Every field of `gty_app`, sorted by where it would have to live.

**Per pane.** The view itself, and everything that answers a question about
"what is on this screen":

    view                    center, scale, pixel aspect
    visual, anchor_*, cur_* the region is drawn in one pane's coordinates
    vstats                  and measured over that pane's view
    probe_sx, probe_sy      the readout points inside one pane
    probe_from_mouse
    drag_active, drag_col/row  a drag belongs to the pane it started in
    img                     each pane composes its own framebuffer band
    dbuf, dtmp, dcap        a difference is per pane, not per program
    diff, swipe, swipe_at   so are the comparison modes

**Per dataset, already.** Settled by the dataset work and needing no change:
`cmap`, `vmin`, `vmax`, `invert`, `readout_latlon`, `proj`, `clip_lo/hi`,
`raster`, `cache`. These live in `gty_dataset` and are copied in and out of the
live fields on a switch.

**Per program.** Genuinely global, and would stay where they are: `term`,
`gfx`, `out`, `input`, `quit`, `dirty`, `cmdline`, `status`, `msg`, `nmsg`,
`panel` and the whole `help_*` group, `colorbar`, `hist`, `cache_bytes`,
`workers`, `cfg_cell_*`, `count`, `pending_op`, `rep_*`.

**Ambiguous, and this is the interesting part.** `marks` and `cur`.

- `cur` -- which dataset is showing -- is per pane by definition, since the
  point of two panes is often two files. But `gty_dataset` is a working set:
  the *live* copy of dataset state lives directly in `gty_app`, and two panes
  showing two datasets means two live copies. That is the single largest
  change.
- `marks` are positions and zooms. Per pane makes each pane's marks useless in
  the other; global means `'a` in the right pane jumps the right pane to a
  position recorded in the left. The second is probably right, and it is not
  obvious.

## The three costs, in order of size

**1. The working set stops working.** Today `a->raster`, `a->cache`, `a->cmap`
and the rest are the current dataset's fields, hoisted into `gty_app` so that
two hundred call sites can say `a->vmin` rather than `a->ds[a->cur].vmin`.
That trick is what kept the dataset work small, and it assumes one current
dataset. Two panes showing different files breaks the assumption outright.

The honest fix is a `gty_pane` struct holding the view and a dataset index, and
every site that reads live state becoming `pane->` something. That is the two
hundred call sites the working set was introduced to avoid -- except this time
there is a real reason for them, which is the argument for doing it *when*
there is a real reason and not before.

**2. Every geometry calculation gains a pane origin.** `draw_status` and the
mouse handler convert between screen pixels and raster coordinates using
`a->view.w` and the full framebuffer. With two panes, a mouse at column 90 is
in the right-hand pane at *its* local x, and the readout has to say so. This is
the same translation `render_band` already does for the swipe, applied to
input rather than output -- so the primitive exists, but every caller needs it.

**3. Focus becomes a mode in all but name.** Which pane do `hjkl` move? Vim's
answer is a focused window and `Ctrl-W` to change it, and that is probably the
right answer here too. But it means every key handler is implicitly scoped, the
status line has to say which pane is focused, and a reader of the code can no
longer tell what `a->view` means without knowing the focus. That last one is
the cost that does not show up in a diff.

## What would *not* break

Worth recording, because it is why this is a day of work rather than a week:

- **The renderer needs nothing.** `render_band` already draws a dataset into a
  vertical band through a sub-view. Two bands with two views is a split; the
  swipe is the same primitive with one view.
- **The drawing/state split holds.** `draw.c` reads state and writes pixels.
  Panes multiply the state it reads; they do not change the direction.
- **`gty_view` needs nothing.** It is pure arithmetic over a viewport size, and
  a pane is a viewport.
- **The terminal, graphics and data layers need nothing at all.** Nothing
  below `app/` knows how many views exist, which is the dependency direction
  doing its job.

## The judgment

**Not yet.** The cost is concentrated in exactly one place -- unwinding the
working set -- and the benefit is one use case, an overview beside a detail,
which nothing today asks for. Three cheaper things already cover comparing two
surveys, and the third of them, `:diff`, arrived after this document was first
outlined and covers more of the real need than a split would.

The rule for reversing this: **build it when something concrete wants two
views moving independently.** Marks and `:goto` cover "look over there and come
back"; a locator map is the case that would not, and no one has asked for one.

If that day comes, the order is: `gty_pane` holding a view and a dataset index;
`a->pane[]` with a focused index; the live dataset fields moving behind an
accessor before anything else changes, so the two hundred call sites are one
mechanical commit with the tests green throughout; then focus, then layout,
then input scoping. The renderer is last and smallest, which is the reverse of
how it looks from the outside.
