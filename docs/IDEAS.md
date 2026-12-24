# Ideas from other trades

Other people also stare at grids of numbers for a living. This is what they
have that geotty does not, judged by whether it would help somebody reading a
survey. Nothing here is built, and nothing here is a promise: each one still
has to argue its way in.

The first column is ordered. The top three are cheap, because geotty already
has the parts, and each answers a question it cannot answer today.

| | Idea | Where it is routine | What it would answer here |
|---|---|---|---|
| 1 | **Depth plot under the cursor.** Every band's value at one place, drawn as a curve | hyperspectral imaging ("spectral profile"), oceanography | What does this pixel do through time, depth or wavelength? NetCDF and ENVI files arrive with hundreds of bands and `:band` shows one |
| 2 | **Stacked profiles.** Each flight line drawn as a wiggle along its own track | airborne geophysics, seismic sections | Is that anomaly on one line or on four? Gridding hides leveling errors and single-line spikes; the wiggles do not |
| 3 | **Blink.** Two datasets alternating in place at a steady rate | astronomy, where it found Pluto | What moved? The eye catches a flicker that `:swipe` and `:diff` leave it to hunt for. `#` already does one beat of it by hand |
| 4 | **Crossplot, with brushing.** Two bands against each other as a density cloud; box a cluster and see where it lies on the map | well logging, flow cytometry, remote sensing | Which ground has high thorium and low potassium? A ternary image shows it and cannot isolate it |
| 5 | **Cine.** Play through the bands | radiology, weather radar | Where does the plume go? Only worth having once time-series files are common here |
| 6 | **A section along a line.** Distance across, band down, value as color | microscopy ("kymograph"), meteorology ("Hovmöller"), geophysics (conductivity-depth) | The same drill as 1 along the whole of `:line`. It is how airborne EM is read |
| 7 | **Named windows.** One key for a range that suits a purpose | radiology, where bone and lung are two presets of one scan | `:syntax magnetic` is halfway to this. It lacks fixed ranges, so two surveys can be compared by eye |
| 8 | **Asinh stretch** | astronomy | Faint and bright together, and unlike `:spread log` it takes negative values, which a magnetic field has |
| 9 | **Matched displays.** Two datasets locked to one range as well as one place | astronomy, change detection | A fair side-by-side: today each keeps its own range |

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
