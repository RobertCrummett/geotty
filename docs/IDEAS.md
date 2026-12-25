# Ideas from other trades

Other people also stare at grids of numbers for a living. This is what they
have that would help somebody reading a survey.

## Taken

Built on 24 December 2026, each because geotty already had the parts:

- **The curve under the cursor** (`P`, `:curve`), from hyperspectral imaging
  and oceanography: every band's value at one place. What does this pixel do
  through time, depth or wavelength?
- **Stacked traces** (`W`, `:wiggle`), from seismic sections: each flight line
  drawn along its own track. Is that anomaly on one line or on four?
- **Blink** (`f`, `:blink`), from astronomy, where it found Pluto: two datasets
  alternating in place. What moved?

## Not built

Nothing below is a promise: each one still has to argue its way in. In order.

| | Idea | Where it is routine | What it would answer here |
|---|---|---|---|
| 1 | **Crossplot, with brushing.** Two bands against each other as a density cloud; box a cluster and see where it lies on the map | well logging, flow cytometry, remote sensing | Which ground has high thorium and low potassium? A ternary image shows it and cannot isolate it |
| 2 | **Cine.** Play through the bands | radiology, weather radar | Where does the plume go? Only worth having once time-series files are common here |
| 3 | **A section along a line.** Distance across, band down, value as color | microscopy ("kymograph"), meteorology ("Hovmöller"), geophysics (conductivity-depth) | The curve under the cursor, along the whole of `:line`. It is how airborne EM is read |
| 4 | **Named windows.** One key for a range that suits a purpose | radiology, where bone and lung are two presets of one scan | `:syntax magnetic` is halfway to this. It lacks fixed ranges, so two surveys can be compared by eye |
| 5 | **Asinh stretch** | astronomy | Faint and bright together, and unlike `:spread log` it takes negative values, which a magnetic field has |
| 6 | **Matched displays.** Two datasets locked to one range as well as one place | astronomy, change detection | A fair side-by-side: today each keeps its own range |

## Left out on purpose

- **Derivative filters** (tilt angle, vertical derivative, analytic signal,
  reduction to the pole). They are how potential-field maps are interpreted,
  and they make new data. That belongs to the program that makes the grid;
  geotty follows the file when it is rewritten, so a script and `:h live` is
  already a workbench. `:hillshade` is as far as this goes.
- **3D surfaces and volumes.** A terminal turns them into a picture that
  cannot be measured from.
- **Base maps and web tiles.** They need a network, and a viewer that opens a
  confidential survey should have no reason to.

## Where this came from

Practice in each field as generally described, checked in places against
[SAOImage DS9](https://ds9.si.edu/doc/ref/) (blinking, matched frames, scale
functions) and [ImageJ](https://imagej.net/tutorials/generate-and-exploit-kymographs)
(kymographs). No users were asked. That is the obvious thing missing.
