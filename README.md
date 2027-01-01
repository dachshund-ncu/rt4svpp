# RT4SV++ — RT4 Spectra Visualizer

RT4SV++ is a C++ application designed for visualization and analysis of radio astronomical spectral observations obtained with the **32-m radio telescope operated by the Institute of Astronomy, Nicolaus Copernicus University (NCU), Toruń, Poland**.

The application provides both a graphical user interface (GUI) and a command-line interface (CLI), allowing interactive exploration of spectra as well as automated processing of observational data.

RT4SV++ is built using **Qt 6** and its in-tree **QPlotOverclocked (QPlotOC)** infrastructure for scientific plotting, with a shared OpenGL renderer and an independent software backend. FITS file handling is provided by [CCfits](https://heasarc.gsfc.nasa.gov/fitsio/CCfits/) and [CFITSIO](https://heasarc.gsfc.nasa.gov/docs/software/fitsio/fitsio.html).

## RT4SV++ 2.24 — Unter der Kurve

*Mehr als ein Peak.*

Follow integrated flux density, centroid, linewidth and peak velocity across epochs.
Read the [2.24 release notes](docs/release-2.24-notes.md) before comparing
velocity windows and exported timestamps with [2.20 Es ist gut](docs/release-2.20-notes.md).

## Features

### Graphical interface

- Interactive visualization of dynamic spectra
- Display and comparison of individual spectral observations
- Support for Stokes I, V, LHC and RHC polarization data
- RMS, system temperature and integrated flux density analysis
- Averaging over spectral channels and observation epochs
- Spectral integration and variability analysis
- Multi-panel light curves, profile measurements and per-cycle phase normalization
- Native Dynamic Spectrum tables across different velocity grids
- Observation flagging and exclusion
- Export of processed spectral data
- Dark and light interface themes

### Command-line interface

The CLI enables automated data processing without launching the graphical interface.

Supported features include:

- Loading individual FITS files, multiple files or observation lists
- Shell-expanded wildcard input
- Averaging over selected channels (`--aov`)
- Averaging over selected epochs (`--aot`)
- Automatic selection of complete data ranges using `all`
- Custom observation flagging files
- Multiple processing operations in a single invocation

## Intended audience

RT4SV++ was developed primarily for researchers and students at the NCU Institute of Astronomy working with single-dish radio spectroscopy observations.

Although its data handling is tailored to the NCU radio telescope, parts of the application may be useful for other radio astronomy projects using compatible observational formats.

## Installation

### Prebuilt packages

Download a prebuilt package for your distribution and release when one is available. [GitHub Releases](https://github.com/dachshund-ncu/rt4svpp/releases)

Install the downloaded `.deb` on Ubuntu or `.rpm` on Fedora. Run the corresponding command from the directory containing the download, substituting the actual filename for `PACKAGE`.

```bash
sudo apt install ./PACKAGE.deb    # Ubuntu
sudo dnf install ./PACKAGE.rpm    # Fedora
rt4sv++ --version
```

### Local builds

Use Podman to build native x86-64 packages for the Ubuntu and Fedora releases listed in the [packaging guide](README-PACKAGING.md), or [build the executable from source](#building-from-source).

## Usage

RT4SV++ can operate in two modes:

- **GUI mode:** launched without processing operations
- **CLI mode:** activated when data-processing operations are specified

### Graphical mode

Start the application:

```bash
rt4sv++
```

Open a single FITS file:

```bash
rt4sv++ observation.fits
```

Open multiple observations:

```bash
rt4sv++ --input observations/*.fits
```

### Dynamic Spectrum toolbar

The bottom toolbar stays on one row. Open **»** at its right edge for
groups that do not fit. Widening the window brings them back. The channel
step, rotation arrows and **Rotate** menu stay together. Use Tab to focus **»**, Space to open it and
the arrow keys and Enter to choose an action.

### Rotate an observation

In **Dynamic spectrum**, select an epoch and set the channel count (default 1).
**Rotate +** moves a sample toward lower channel numbers, wrapping at the
first channel. **Rotate −** moves it back. The channel grid and tuning stay
fixed. Even samples moved into the outermost 24 channels remain editable.
For example, +3 moves channel 100 to 97 even on a reversed velocity axis.
Hover over either arrow to check its direction, epoch, polarization and step.
The arrows act on the active epoch. To shift a group, open the **Rotate**
menu next to them and select **Rotate epoch range**. Set the inclusive
one-based endpoints and direction. Check the count, polarization and step
before accepting. Each observation wraps on its own native grid.

- **Undo rotation** reverses the last unsaved step of the active observation.
  Check the last signed step and polarization in the menu. Switching epochs
  or changing the tool settings leaves each stack intact. A group rotation
  adds one step per affected observation. Undo on B leaves A and C alone.
  Moving both hands together takes just one undo.
- **Undo all rotations** covers the **entire loaded dataset**. The confirmation
  counts each observation with unsaved rotations once, including observations
  outside the selected range or visible map. Files from different directories
  and sources are included regardless of their FITS OBJECT labels. Cancel
  leaves the samples, history and selection intact. Confirm to restore each
  observation to its own baseline, preserving saved changes, calibration,
  flags, selection and display settings. Reopening files starts a new session.

RT4SV++ Online uses the same scope for uploads. When you open data from the
Online archive, the prompt can name the archive source even if the collection
contains several OBJECT aliases. Undo applies only to the loaded collection
in that session and preserves session saves.

**Rotate L/RHC together** starts checked. Clear it to move just the displayed
polarization. FITS derives I = (LHC + RHC)/2 and V = (RHC − LHC)/2 after a
hand edit. Editing I or V independently freezes both Stokes rows. Recalculate
them explicitly from the hands before FITS write-back or calibration. This
discards their independent rotations from history. You can still undo the
hand shifts. AVR stores four independent rows.
After editing, add light curves again to analyze the changed samples.

Open **Rotate** for both save actions. Its counter shows the number of
edited files, with the exact total in the tooltip above 999.

**Save epoch N to original file** replaces the selected local file.
**Save all edited files** replaces every edited file. Both ask for confirmation.
The menu shows how many observations have unsaved edits. The reader masks
24 samples at each end. FITS keeps the original
physical edge cells and writes only the interior. AVR writes the 2,000
interior values of each row at its original precision. The application
verifies the entire decoded result against the final masked copy and adopts
that reread after publication. A cancelled save leaves edits in memory.
Replacement is atomic per file. After a partial batch failure, completed
files remain saved and the other edits are still available. Each successful
replacement ends undo for that file. A later rotation can be undone only
as far as the verified reread, including edge masking and AVR rounding.
Cancellation, failed files and exports to separate products preserve undo.

[RT4-117 verification, screenshots and measurements](docs/rt4-117.md)

### Desktop workspaces

The left navigation runs from Dynamic Spectrum through Single Spectrum, Light
Curve and 3D Spectrum to RMS section. Selecting an observation in Dynamic
Spectrum, 3D Spectrum or an RMS diagnostic updates the shared observation.
In RMS, **Plot settings → Choose observation…** can select duplicate timestamps
and observations with missing diagnostic values.

- **3D Spectrum** offers Waterfall and Surface views with physical velocity, MJD
  and amplitude axes. Left-drag orbits. Middle- or right-drag pans the camera.
  Ctrl+wheel zooms the camera. Select a physical **Navigation axis** and use
  the wheel to zoom or Shift+wheel or Shift+left-drag to pan it. Velocity and
  MJD synchronize with Dynamic Spectrum by default. **Use Dynamic Spectrum
  viewport** copies its bounds once when the views are independent.
- **Dynamic Spectrum → Observation gaps…** marks or masks separations longer
  than the threshold in days. Masking leaves blank intervals in the map and
  prevents connecting surfaces across those intervals in 3D.
- **Advanced → Spectral storage mode…** applies to the next load. **Exact Lazy**
  computes FITS Stokes I/V on demand, while **Exact Full** stores the same
  Float64 results. Both keep native circular precision and independent AVR
  rows. **Automatic** chooses an exact mode using the estimated memory needs.
- **Advanced → Sidelobe Analysis** estimates theoretical RT4 coupling for
  nearby maser candidates. In **Manage catalogues…**, add the local MaserDB
  **CH₃OH (II class)** and **H₂O** observation CSVs together or separately.
  Grouped-object CSVs are optional. Imported files are available offline, and
  each file can be replaced or removed individually. The model assumes a
  symmetric tapered aperture. Catalogue
  peaks and nominal coordinates support a conditional estimate. See the
  [release notes](docs/release-2.20-notes.md#new-scientific-analysis-capabilities)
  for interpretation and import details.

### Update notifications

By default, the desktop app checks GitHub Releases in the background on startup
if at least 24 hours have passed since its last attempt. Use **Advanced →
Automatically check for updates** to turn this off, or **Advanced → Check for
updates…** to check on demand. Manual checks report the outcome. Startup checks
only notify you when a newer stable release is available.

The notification lists the installed and available versions. **Open release page** opens GitHub in
your default browser. **Copy release URL** copies the address for manual use. **Skip this release** hides future startup notifications
for that version, and you can still find it with a manual check. RT4SV++ leaves
downloads and installation to you. Headless commands run without update checks.

### Welcome screen and recent sessions

Launching RT4SV++ without inputs opens the welcome screen, which displays the
Deathstaradder application icon. Use **Get started** to
select FITS files, open an observation list, or choose a directory and enter a
filename pattern. **Recent sessions** shows the last 20 successfully opened
datasets, including successful headless batches.

Double-click a recent session to read it again. Each session has a saved input
definition:

- **Dynamic pattern** matches the current files in its directory. New matches
  are included automatically, and removed files drop out.
- **Observation list** reads the current contents of the saved list file.
- **Fixed files** uses the recorded paths even if more observations are added to
  the directory.

A command-line selection that exactly matches every `*.fits` file in a single
directory is classified as a dynamic `*.fits` session by default. This is a
classification of the supplied paths. To keep the same files on later openings,
right-click the entry and choose **Keep the last resolved files fixed**. The
context menu also lets you edit the definition, change the input type, rename the
session, open its containing directory, or remove it from history. Use **Clear history…** to remove all entries.

Reopening uses the saved working directory for relative inputs, custom flag
files, and analysis exports. Paths within an observation list remain relative
to the list, default flags are found beside the first input, and ASCII spectra
are saved beside the observation files. Saved `--aov` and `--aot` operations
are rerun with the current dataset and write the same `.dat` files as a fresh
headless run. `--aot all` uses the full set of unflagged epochs at reopening.

Choose **File → Back to welcome screen** from any data view. **Resume current
session** returns to the previous view with its in-memory data and edits.
Opening a recent session reads from disk and prompts before discarding pending
spectrum edits. A failed opening leaves the active dataset available to resume.

Use **Advanced → Export settings…** to choose fixed-width text (`.txt`) or CSV (`.csv`) with a comma or semicolon delimiter. **Include ISO time** adds a timestamp column to velocity averages, extracted light curves, integrated flux, and dynamic spectrum exports. The application saves these settings. New GUI configurations default to fixed-width text. Headless averaging defaults to historical fixed-width `.dat` files and accepts explicit TXT/CSV export options independently of GUI preferences.

**Automatic export destination** is off by default. Individual exports open a
Save dialog at the generated path. Variability and **Export all of the above**
in RMS diagnostics show all three proposed filenames together. Choose a directory,
edit the filenames and confirm any replacements before saving. Cancelling the
group leaves existing files intact. If a write fails, the app lists the completed
files and the destination that failed. **Export all spectra** opens a directory
and filename-prefix form, and collected light curves retain their batch
directory chooser.

With **Automatic export destination** enabled, the generated paths are used
directly. The status bar reports completion for grouped diagnostic exports,
collected light curves and Time Series Analysis data and PNGs. Plotted Single
Spectrum exports use the epochs represented in the plot. **Export all spectra**
uses the complete loaded dataset.

Open **Help → Shortcuts** for keyboard shortcuts or **Help → About** for the application version.

### Comparing velocity coordinates across releases

Version 2.24 places the full-band tuning reference at channel 1,025 for
2,048 channels in increasing velocity order. Check previously saved physical
bounds against the [native velocity convention](docs/rt4-014.md) before
repeating an analysis. The same channel can have a different velocity in 2.20.

### Spectral feature diagnostics

In Dynamic Spectrum, **D/G** set the lower and upper velocity limits.
**L/P** set the first and last epochs. Pan and zoom preserve those limits.
**B**, **Reset map** and **Reset map and analysis range** restore both
axes, all epochs, all channels and full native velocity coverage. They
preserve edits, flags, rotation history and collected curves.

**Advanced → Integrate** starts from D/G or the full native range.
Standalone export and profile collection share the time range below.
**Copy viewport velocity** copies only the visible velocity limits once. **Reference channels** uses
one-based, inclusive channel centers on the chosen epoch to define a
physical interval. Native channel numbers can differ elsewhere. After
export or collection, open **Advanced → Last integration sampling… →
Show Details** to check each epoch. See [RT4-119 verification](docs/rt4-119.md).
**Include spectral feature diagnostics** starts unchecked. The adjacent
warning **(useless if multiple features integrated)** applies especially to
blends, whose linewidth and centroid can describe different components.

### Reduced spectra and noise

FITS and AVR ingestion preserve the native interior and zero exactly 24
channels at either edge. AOV and trapezoids use closed intervals on each
native grid. For 1205–1252 on one grid this gives 48 samples. A singleton
supports an arithmetic mean, with the original epoch noise.

The default `clipped` estimator (`mad3x5_pooled_within_region_std_v1`) uses
one-based channels 26–300 and N−299 through N−25 separately on every row.
Below 600 channels choose disjoint custom windows for a usable RMS. In each
window remove nonfinite samples, then retain values within three Gaussian
MAD scales of the median (factor 1.482602218505602). Recompute both on
survivors until stable or after five passes. At zero MAD keep the median.
Pool squared residuals from the two final regional means and divide by
the total survivor count minus two before taking the square root. Empty
regions or nonpositive degrees of freedom give NaN. RMS CSV includes window
bounds, counts, passes, threshold and estimator. Custom windows survive an
estimator change. Selecting pooled or legacy preserves the old estimators.
Native clipping runs in the bounded FITS decoder pool before publication.
The four stored results per observation are reused across views. Custom
windows and historical policies retain validation against the collection.

### Integrated errors (RT4-068, unreleased)

Choose **Noise estimation → Integral errors**. New sessions use **Auto**.
A single spectral HDU 1 card `RT4SMTH=HANN1FULL` confirms one Hanning pass
without decimation. Auto also applies the PI-confirmed historical RT4
convention to native AVR and the original RT4 2048-row Pol 1/Pol 2 tables
(including AVR conversions, MYLOVE if specified, full-band axis).
Exports identify this source as `rt4_native_pi_hanning_v1` with reason
`pi_confirmed_rt4_history`. No header edits or dataset settings are needed.
Conflicting declarations and incompatible smoothing, decimation or resampling
in either header block Hanning. Unknown history falls back to independent
errors in Auto. **Hanning ×1** assumes a single pass on such inputs.
**Independent** reproduces the old
calculation. Sessions saved before this setting existed load as Independent.

The integration dashboard and collected integrals reuse their stored errors
on a model change. Hover the dashboard with the crosshair on or inspect
the curve tooltip. Affected periodogram tabs close to avoid showing stale
weights. Reopen from the updated curve to refit and fold. Exports retain
their leading columns and append the model, per-epoch decision, channel
RMS and both errors. The Hanning alternative on inputs with unknown history is
conditional. Channel RMS keeps the amplitude unit. Both errors use
amplitude times km/s.

Single-pass covariance uses the measured channel variance and native
correlations 2/3 and 1/6 at lags one and two. The analytical model gives
zero noise weight to deterministic edges. The historical model keeps them.
Both include their samples in the flux. These statistical errors condition on
the fitted baseline and exclude calibration and profile errors.

### Spectral feature diagnostics

For an isolated feature, enabling the checkbox appends the emission threshold in RMS units and four values and a status each for
I, V, LHC and RHC, after any unit and velocity metadata. Existing integrated
fluxes and uncertainties are unchanged. Each polarization uses its own samples.

* **Peak flux** is the largest finite signed sample, in its declared amplitude
  unit (such as K or Jy). **Peak velocity** is that channel center. Equal
  maxima select the lowest physical velocity. No smoothing, fitting, baseline
  correction or unit conversion is applied. I, LHC and RHC need a positive
  native maximum at least five times the same polarization's RMS for any profile
  velocities or width. With zero noise, a positive peak still qualifies.
  A zero maximum over negative samples at zero noise yields `zero_signal`.
  V uses signed diagnostics without an emission test.
  Missing RMS and all-zero signals suppress all three diagnostics. Peak
  flux and signed area remain separately available.
* **FWHM** uses the nearest half-peak crossing on each side of a positive
  maximum. A crossing between centers uses linear interpolation. An exact
  half-height plateau uses its edge nearest the peak. A missing sample ends
  the search on that side. A nonpositive peak or missing crossing gives
  `NaN`, including for a feature cut off above half height.
* **Centroid** divides the trapezoidal integral of velocity times signed
  flux by the existing signed integral, using absolute adjacent velocity
  differences. It may fall outside the interval. A missing input, zero
  denominator or nonfinite result gives `NaN`. Signed Stokes V can cancel.

Velocities and widths are in km/s. The four diagnostics have no associated
error estimates. A single finite channel can have a peak and peak velocity. Its
integral, uncertainty, width and centroid are undefined. With no centers,
all diagnostics, the integral and its uncertainty are undefined. A truncated
profile can still have a peak and centroid over the available samples.

### Choosing light curve dates

Choose a time range when adding a single velocity to Light Curve, averaging
velocity intervals, integrating, extracting peaks or exporting directly.
The summary shows the actual UTC MJD endpoints, number of observations and
original one-based rows. Check it before confirming.

- **Current viewport** follows the horizontal Dynamic Spectrum axis.
  Partially visible time cells count, so a displayed endpoint can fall
  just outside the axis. Masked gaps contribute no observations.
- **Full time range** is the default and includes every loaded observation
  even after zooming or setting L/P.
- **Custom range** accepts inclusive start and end MJD UTC with decimal
  fractions. Equal dates can select a single observation. All observations
  at either boundary count, including duplicates. Invalid dates, reversed
  limits and empty ranges block the action.

Changing time leaves the spectral selection alone. Moving the map leaves
custom dates alone. Each collected curve keeps its own observations.
Read the curve number, quantity, spectral interval, polarization, units
and actual dates in the legend and list. Compact MJD ranges show five decimal
places (0.864 seconds), with extra digits when two distinct endpoints
would look identical. Hover for full precision. Custom input and scientific
exports retain their original precision. The observation
count includes missing measurements. The available count reports finite
values, so a missing FWHM leaves the date range intact.

Individual and batch exports use the saved rows. Subset filenames include
the original epoch limits. In a combined RMS/Tsys export the time choice
applies only to integrated flux. Periodogram and phase folding use the
selected curve, subject to their own time limits and validity checks.
Fewer than four distinct valid dates cannot support a scan. See the
[reset and time selection checks](docs/rt4-125.md).

### Collecting and analyzing spectral profiles

In **Advanced → Integrate**, choose velocity bounds or the full native
range. In the **Light Curve** panel, select any combination of integrated
flux density, velocity centroid, FWHM and peak velocity. Choose I, V, LHC
or RHC and an inclusive observation range. **Add to Light Curve** creates
one curve per selected quantity and leaves the form open for another
interval. It writes no files. The diagnostics checkbox in **Standalone
export** is independent. Reference channels remain available for export only.

The **RMS/Tsys** integral panel also offers **Add to Light Curve…** for
the displayed result. Apply any changed bounds before collecting.

In **Light Curve**, choose the plot group above the list. Centroid and
peak velocity share a position axis. FWHM, integrated flux density and
ordinary amplitudes each have separate axes. Each group remembers its zoom.
**Reset zoom** fits visible measurements and their applicable error bars.
Click the numbered key above any plot to choose a periodogram source.
The underline, selected row and number on **Periodogram** identify it.
The checkbox changes visibility independently. A hidden curve remains
selected. Removing it clears the selection. Existing analysis tabs keep
their snapshots. Curves without available samples cannot start a search.
The export section has separate periodogram, spectral window and
phase-folded data tables. **Export plots as PNG** saves the plots. The three velocity diagnostics
use unweighted analysis even with experimental intervals. Integrals
support weighting with propagated errors and optional relative calibration.

**Experimental intervals (RT4-069).** Right-click a centroid, FWHM or peak
velocity in the Light Curve list and choose **Experimental profile
intervals…**. Use Integrate to choose the covariance model. Select Fieller
and delta σ for the centroid, or Gaussian perturbation of the observed
samples for any profile. Select a nominal mass and, for simulation, a
replica count and seed. Confirm to compute, or select Off to remove the
intervals. Calculations run on a worker with progress and cancellation.
Only completed results are retained on the current snapshot. Changing the
model clears them. Restoring a session does not replay simulations.

For Monte Carlo FWHM, the bar is hidden when the measured width falls
outside the ordered interval beyond floating-point roundoff. The measured
point stays in the plot and in automatic scaling. Hover to inspect the
endpoints and the reason. The CSV keeps both endpoints, the estimator
status and a separate `measurement_outside_interval` flag. Hidden endpoints
do not expand the axes. Check for competing peaks and missing crossings.

Bars show absolute bounds in km/s. Hover for status and use curve export
for diagnostics. Percentiles condition on detection and validity. Adding
noise to measured samples tests sensitivity and has no guarantee of
nominal coverage. Unstable ratios and disconnected or unbounded sets have
no finite bar. The new interval columns are separate from the historical
uncertainty field. Divide each one-based peak channel count by detections
for the probability of selecting that channel. No channel spread does
not imply zero physical velocity error. Baseline, calibration and rest
frequency are held fixed.

Use **Export selected curve…** from the list context menu or export the
whole collection, including hidden curves. New tables include the original
observation identity, requested interval, actual native sampling, coverage,
method, units and uncertainty availability. An unavailable width or
centroid leaves the other measurements intact. Blends can move an apparent
peak or centroid without any physical acceleration. See the
[measurement rules and validation report](docs/rt4-046-profile-light-curves.md).

### Navigate the three panels in Dynamic Spectrum

Stay in **Dynamic Spectrum** for all three actions.

1. Click the map to select a native cell. The upper right plot shows that
   observation’s spectrum. The lower right plot shows the time series at
   the selected velocity.
2. Click a measurement in the lower right plot to change observation while
   keeping the exact requested velocity. The map and time-series markers,
   spectrum and readouts follow the observation. The nearest visible point
   must be within eight logical pixels. Empty space and ties between
   observations leave the selection unchanged.
3. Click inside the upper right axes to choose a new velocity at the same
   observation. The horizontal position sets the velocity, even between
   channels. The vertical line passes through the pink dot at the native
   channel center. The map crosshair, channel, velocity and amplitude
   describe that same sample. **ref** shows the requested velocity when
   it differs. Outside coverage the line stays at the requested velocity,
   the dot disappears and the readout shows **Unavailable**.

Selection changes on left-button release. The first click of a double-click
can select a sample before the double-click action runs.

Every valid click in any of the three panels refits **both previews**, even
when you select the same sample again. The spectrum follows the map’s visible
velocity range. The light curve follows its visible time range. Both amplitude
axes fit the displayed data. The map viewport, polarization, normalization
and analysis windows stay unchanged.

Drag or use the wheel to explore a preview. Neither gesture triggers a refit.
A click that misses a light-curve measurement also leaves the preview ranges
alone.

### Additional synchronization with standalone workspaces

Click a visible **Light Curve** measurement to select its observation while
keeping the current radio velocity. This works in each panel, on profile
measurements and on either copy of a folded or cycle-normalized curve. The
nearest sample must be within eight logical pixels. Empty space, missing values
and ties between different observations leave the selection unchanged.
The highlighted point follows changes from Dynamic Spectrum, RMS and 3D.

**Single Spectrum** shows the current native spectrum in teal when it is
not already in the trace list. This temporary preview stays out of comparisons
and collected-trace exports. Click inside the axes to set the radio velocity
and the local comparison reference. Editing the reference by hand affects only
Compare. A click on a collected trace can select that trace locally while
keeping the shared observation.

Return to **Dynamic Spectrum** to see both markers and the updated channel
light curve. Each epoch resolves its own native channel from the same
requested velocity, so changing grids cannot accumulate rounding errors.
Outside coverage the readout shows **Unavailable**. A click updates the
selection on release and keeps the active tab, standalone plot zoom, saved curves
and measurement windows.

### Comparing light curves on a shared MJD axis

In **Light Curve → Collected curves**, choose **Stacked** from **Layout**
to compare the scientific groups. **Side by side** puts the panels in a
row. **Grid** uses two columns and adds rows as needed. Scroll to reach
larger figures. **Single** is the default and keeps its own plot group
and zoom. Switching layouts preserves the selected periodogram source
and any open analysis tabs.

The automatic panels show flux density (single velocity and AOV),
integrated flux, line position (centroid and peak velocity) and line
width (FWHM), where available. Different declared units have separate
axes. Fully undeclared series share an explicitly undeclared scale in
their group. Conflicting or partial declarations get individual scales.
No units are assumed or converted.

To compare two integrals, collect both intervals and open **Manage panels…**.
Select the second **Curve**, choose **Split into new panel**, then
choose **Side by side**. Use **Up** and **Down** to order panels and
**Show panel** to hide other groups. You can edit a title, create a
blank panel or move a curve to an empty or compatible panel. Removing a
panel returns its curves to a compatible or newly created group.
**Automatic groups** rebuilds the grouping and refits the figure.
Curve checkboxes and source selection stay independent of these actions.

Use the wheel over an axis, box zoom or middle-drag. All panels follow
the same time range. Only the originating panel changes its vertical
scale. **Reset time** fits visible measurements across enabled panels,
**Reset Y** fits one panel including finite errors, and **Reset zoom**
fits the whole figure. Hover to inspect actual samples within eight
logical pixels of the cursor time. Check each reported MJD before
comparing measurements. Gaps can have no nearby sample.

Read each panel’s quantity and units in its heading. The coloured keys
identify checked curves by collection number, velocity selection and
polarization. Hover replaces the key with sample readings without moving
the plot. The top row shows decimal year and the bottom row shows MJD.
When the figure scrolls vertically, every panel shows MJD. In Single,
a long key scrolls separately above the data.

**Export figure…** saves the entire enabled layout with current scales
and styles as a double-resolution PNG or one-page vector PDF. Choose
**White background** for print. Pale strokes are darkened for contrast.
Figures always include the visible series keys, even if **Show legend**
is off on screen. Wrapped keys use space only in their own row.
[RT4-049 measurements and verification](docs/rt4-049-light-curve-density.md)
cover both applications. Existing data exports remain separate. Figure
arrangements are temporary and apply only to collected light curves. See the
[implementation and validation report](docs/rt4-047-048-light-curve-panels.md).

### Comparing folded cycles

Open a collected curve’s **Periodogram**, compute a search, then go to
**Peaks / fold → Phase folding**. **Normalize each cycle (min–max)**
maps the lowest and highest accepted values in each observed cycle to
0 and 1. This works independently in each analysis tab for all six
observables. Moving the phase slider shifts only the horizontal positions.
Editing the reference MJD or period regroups the measurements.

A single observation or a constant cycle has no defined normalized value.
The summary reports missing cycles and measurements. Incomplete sampling
can distort the shape. The physical GLS model is hidden while normalized.
Folded exports retain the original values and add cycle statistics and
scaled errors. These errors treat the observed extrema as fixed.
See the [RT4-045 scientific contract and verification](docs/rt4-045-cycle-normalization.md).

### Native dynamic spectrum tables

**Advanced → Export dynamic spectrum** starts with editable velocity bounds
and the L/P epoch range. Choose **Use current viewport** to copy visible
limits explicitly. To compare with Integrate, include all epochs
and use the same physical bounds. Both tools select native channel **centers**
in the inclusive interval independently per observation, even for irregular,
descending or differently sized grids.

* **Velocity bounds (km/s)** writes only centers inside the requested limits.
  Coverage is partial when at least one center is selected and a limit lies
  outside that observation's center extent. Empty epochs contribute no rows.
* **Full native velocity range** writes every channel in each selected epoch.
* **Legacy channels (matching grids)** requires identical velocity grids
  across the selected epochs. It retains relative epoch numbering and
  seven-decimal sample formatting. CSV time coordinates use round-trip precision.

The two physical modes stream one row per actual sample in native order.
The first field (`nr`) is the original one-based dataset epoch, followed by
optional ISO time, MJD, decimal year, original channel, V_LSR (km/s), and
each polarization with its RMS. Mixed declarations retain unit fields and a
warning. Values use up to 17 significant digits in both fixed-width TXT and
comma or semicolon CSV. Display normalization, resampling and padding never
alter the exported samples. The completion dialog gives row and coverage
counts and the destination. Expand **Show Details** for partial and empty
epoch numbers and MJDs. An entirely empty interval leaves the destination
untouched. See the [verification report](docs/rt4-010-043-native-export-diagnostics.md)
for schemas, examples and reconstruction tests.

### Command-line mode

General syntax:

```bash
rt4sv++ [INPUT FILES...] [OPTIONS]
```

Or:

```bash
rt4sv++ --input FILE [FILE ...] [OPTIONS]
```

### Available options

| Option | Description |
|---|---|
| `--input FILE [FILE ...]` | Add observation paths, a list, or filename patterns |
| `--aov START END` | Average over a specified range of spectral channels |
| `--aov all` | Average over all available channels |
| `--aot START END` | Average over a specified range of observation epochs |
| `--aot all` | Generate an average spectrum using all loaded epochs |
| `--flagged_files FILE` | Use a custom file containing flagged observations |
| `--format dat\|txt\|csv` | Scientific export format (default: `dat`) |
| `--delimiter comma\|semicolon` | CSV separator (default: comma; CSV only) |
| `--include-isotime` | Include observation ISO timestamps where applicable (TXT/CSV only) |
| `--include-velocity-info` | Include native channel and velocity provenance where applicable (TXT/CSV only) |
| `--noise-estimator clipped\|pooled\|legacy` | Use clipped noise (default), unclipped pooled noise or historical RMS about zero |
| `--storage-mode auto\|exact-lazy\|exact-full` | Select the lossless spectral storage policy for this load |
| `-h`, `--help` | Display command-line help |
| `-v`, `--version` | Display the application version |

Channel and epoch ranges are **1-based and inclusive**. Epochs are ordered by observation time after flagged files are excluded.

### Examples

**Average all observations into a single spectrum:**

```bash
rt4sv++ --input observations/*.fits --aot all
```

**Average observations 1 through 100:**

```bash
rt4sv++ --input observations/*.fits --aot 1 100
```

**Average spectral channels 100 through 300:**

```bash
rt4sv++ --input observations/*.fits --aov 100 300
rt4sv++ --input 'observations/*.fits' --aov 100 300
```

A quoted filename pattern is expanded by RT4SV++ in the specified directory.
Unquoted globs also work when expanded by the shell.

**Perform multiple operations:**

```bash
rt4sv++ --input observations/*.fits \
  --aov 100 300 \
  --aov 400 600 \
  --aot all
```

**Process observations using a custom flagging file:**

```bash
rt4sv++ --input observations/*.fits \
  --flagged_files /path/to/flags.dat \
  --aot all
```

Processing operations are independent. All AOV operations are performed before AOT operations.

**Choose a scientific export format and metadata:**

```bash
rt4sv++ --input '*.fits' --aov 100 110 --format csv

rt4sv++ --input '*.fits' --aov 100 110 \
  --format csv --delimiter semicolon --include-isotime --include-velocity-info

rt4sv++ --input '*.fits' --aot all --format txt

rt4sv++ --input '*.fits' --aov 100 110 --aot all --format csv
```

The options apply to every requested operation regardless of argument order. TXT and CSV use the same exporters as the desktop application; filenames retain their existing stem with the selected extension. Omitting these options (or using `--format dat`) preserves legacy DAT output. Optional metadata requires TXT or CSV; an explicit delimiter requires CSV.

CLI AOV always uses inclusive local channel numbers, including on heterogeneous native grids. Optional AOV metadata includes each observation's ISO timestamp and actual sampled native channels/velocities. AOT already exports channel and velocity coordinates; an averaged spectrum has no single observation timestamp, so the metadata flags do not append per-epoch columns to it. Its fixed-width header retains the existing MJD and ISO time range.

Export options are independent of saved desktop preferences. Recent sessions retain their batch export configuration, and restoring one reruns those exports without changing the desktop's own export settings. Older sessions default to DAT.

### Observation lists

Instead of specifying individual files, RT4SV++ can read a text file containing observation filenames.

Example `observations.list`:

```text
observation_001.fits
observation_002.fits
observation_003.fits
```

Run:

```bash
rt4sv++ --input observations.list --aot all
```

Relative paths within observation lists are interpreted relative to the directory containing the list file.

### Flagging observations

RT4SV++ supports excluding individual observations from processing.

By default, the application looks for:

```text
flagged_obs.dat
```

in the directory containing the first input observation.

The file contains one observation filename per line:

```text
observation_002.fits
observation_015.fits
observation_107.fits
```

Flagged observations are skipped during data loading.

To use another file:

```bash
rt4sv++ --input observations/*.fits \
  --flagged_files custom_flags.dat \
  --aot all
```

Custom relative paths are interpreted relative to the current working directory. Absolute paths are also supported.

The default flagging file is optional. A missing custom flagging file is treated as an error.

### Output files

Processing results are written to the **current working directory**, independently of the location of the input observations.

For example:

```bash
cd /home/user/results

rt4sv++ --input /data/observations/*.fits --aot all
```

The resulting average spectrum is saved under `/home/user/results`.

Output filenames are generated automatically by the corresponding processing operations.

## Sample data

The `sample_data` directory contains FITS observations of the 6.7 GHz methanol maser emission associated with Cepheus A.

The observations were obtained between 2009 and 2022 and are associated with the following publications:

- [Szymczak et al. (2014), MNRAS, 439, 407](https://ui.adsabs.harvard.edu/abs/2014MNRAS.439..407S/abstract)
- [Durjasz et al. (2022)](https://ui.adsabs.harvard.edu/abs/2022arXiv220508759D/abstract)

To open all sample observations in the GUI:

```bash
rt4sv++ --input sample_data/*.fits
```

To generate an average spectrum:

```bash
rt4sv++ --input sample_data/*.fits --aot all
```

The bundled observation list can also be passed directly:

```bash
rt4sv++ sample_data/lista
```

## Building from source

### Requirements

RT4SV++ requires:

- A C++17-compatible compiler (GCC or Clang)
- Qt 6 Core, GUI, Widgets, Print Support, SVG, Network with TLS support, OpenGL and OpenGLWidgets
- qmake6
- CCfits
- CFITSIO
- GNU Make

The application currently uses **qmake** as its build system. QPlotOC is compiled from the in-tree sources; no external plotting library is required. Set `RT4SVPP_MAP_BACKEND=software` before launch to explicitly select independent software rendering (unsupported native GL surfaces fall back automatically).

### Ubuntu / Debian

Install development dependencies:

```bash
sudo apt update
sudo apt install \
  build-essential \
  pkg-config \
  qt6-base-dev \
  qt6-base-dev-tools \
  qmake6 \
  libqt6svg6-dev \
  libccfits-dev \
  libcfitsio-dev \
  ca-certificates
```

On Ubuntu 22.04 also install `libqt6opengl6-dev` explicitly (particularly when using `--no-install-recommends`). Ubuntu 24.04 and 26.04 include the Qt OpenGL and OpenGLWidgets development modules in `qt6-base-dev`. Package availability may vary depending on the distribution version and enabled repositories.

### Fedora

Install the required development tools and libraries:

```bash
sudo dnf install \
  gcc-c++ \
  make \
  pkgconf-pkg-config \
  qt6-qtbase-devel \
  qt6-qtsvg-devel \
  CCfits-devel \
  cfitsio-devel \
  ca-certificates
```

### Compilation

Clone the repository:

```bash
git clone https://github.com/dachshund-ncu/rt4svpp.git
cd rt4svpp
```

Build in a separate directory:

```bash
mkdir -p build/local
(cd build/local && qmake6 ../../ui_class.pro && make -j2)
./build/local/rt4sv++
```

Use a fresh build directory when changing Qt installations or compiler flags. If C++ compilation or link-time optimization exhausts available memory, reduce the number of build jobs.

## Testing

Run the standalone CLI parser and numerical regression tests from the repository root. The numerical suite checks integration, time averaging, variability, and rejection of incompatible input shapes.

```bash
mkdir -p build/numerical-results

g++ -std=c++17 -Wall -Wextra \
  -Iinterface \
  tests/test_cli.cpp \
  interface/cli.cpp \
  -o build/test_cli
./build/test_cli

g++ -std=c++17 tests/test_numerical.cpp data/*.cpp \
  -lCCfits $(pkg-config --cflags --libs cfitsio) -o build/test_numerical
./build/test_numerical build/numerical-results
```

After building the application, check help and version and process two sample FITS files. The averaging commands write their output under `build/local`.

```bash
./build/local/rt4sv++ --help
./build/local/rt4sv++ --version
(cd build/local && ./rt4sv++ \
  --input ../../sample_data/cepa_55006716_AVR.fits \
          ../../sample_data/cepa_55008703_AVR.fits \
  --aov 100 110 --aot all)
```

The velocity average should contain two data rows and the time average should contain 2,048.

Run `bash packaging/test-build.sh` for the parser, numerical, observation and
update suites. Update tests use mocked responses and temporary settings, so they
run offline.

## Project structure

```text
rt4svpp/
├── UI/                   # Qt graphical components
├── data/                 # Spectral data processing
│   ├── spectral_container.cpp
│   ├── spectral_container.h
│   ├── averovertime.cpp
│   └── averovervelocity.cpp
├── interface/            # CLI parser and runner
│   ├── cli.cpp
│   ├── cli.h
│   ├── cli_runner.cpp
│   └── cli_runner.h
├── libs/                 # Bundled plotting library
├── images/               # Icons and UI resources
├── styles/               # Qt stylesheets
├── packaging/            # Native package build scripts
├── sample_data/          # Example FITS observations
├── tests/                # Tests
├── body.cpp              # Main GUI implementation
├── body.h
├── main.cpp              # Application entry point
├── resources.qrc
└── ui_class.pro          # qmake project
```

The application separates its graphical interface from the spectral processing layer.

The `spectral_container` class provides common data-loading and processing functionality used by both GUI and CLI modes.

## Troubleshooting

### Shared libraries cannot be found

If compilation succeeds but the executable cannot locate CCfits or CFITSIO, inspect its shared-library dependencies:

```bash
ldd ./build/local/rt4sv++
```

Libraries installed manually under `/usr/local/lib` or `/usr/local/lib64` may require additional dynamic linker configuration.

After configuring the appropriate library paths, update the linker cache:

```bash
sudo ldconfig
```

Prefer distribution-managed packages whenever possible.

### Qt build configuration issues

If qmake selects an incorrect Qt version, invoke `qmake6` explicitly.

After switching Qt versions or modifying the project file, perform a clean rebuild.

### FITS loading errors

Verify that input files exist and are readable.

Relative paths passed directly through the CLI are resolved against the process working directory.

Paths inside observation lists are resolved relative to the list file directory.

### File permissions

Make sure RT4SV++ has permission to read the input observations and write results into the current working directory.

## License

See [LICENSE.md](LICENSE.md) for licensing information.

## Acknowledgments

RT4SV++ was developed for analysis and visualization of radio astronomical observations obtained with the NCU 32-m radio telescope.

The application uses the following external libraries:

- [Qt](https://www.qt.io/)
- [CCfits](https://heasarc.gsfc.nasa.gov/fitsio/CCfits/)
- [CFITSIO](https://heasarc.gsfc.nasa.gov/docs/software/fitsio/fitsio.html)
