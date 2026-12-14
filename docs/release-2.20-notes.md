# RT4SV++ Desktop 2.20 “Es ist gut”

RT4SV++ Desktop 2.20 adds the 3D Spectrum and Sidelobe Analysis workspaces, improves how large datasets are stored and rendered, and makes observation selection consistent across views.

## New scientific analysis capabilities

- **Advanced → Sidelobe Analysis** estimates the theoretical RT4 beam response for the active observation and searches a local catalogue for nearby maser candidates at the corresponding transition. It supports the 6.7 and 12.2 GHz methanol lines and the 22 GHz water line. Inspect candidate positions, published measurements and their provenance, and compare the target with an explicitly associated local FITS or AVR spectrum.
- The model uses a symmetric 32 m annular aperture with a 3.2 m central obstruction and an assumed quadratic illumination taper. Coupled flux is a conditional estimate from an eligible published single-dish peak. Catalogue measurements can vary with epoch and resolution. The model omits measured pointing and beam asymmetry, and does not transform catalogue velocities into the target’s channel frame. Pointing, position-switched ON/OFF, and frequency-switch diagnostics require explicit observing information. Treat results as candidates for follow-up.
- Open **Manage catalogues…** and use **Add catalogue…** to import the local **CH₃OH (II class)** and **H₂O** observation CSVs from MaserDB. Add files together or in separate sessions. Grouped-object CSVs are optional. Supply the retrieval date and publisher version when available. Imported files stay available offline and can be inspected, replaced or removed individually. Identical files are skipped. Obtain catalogue files separately and cite MaserDB and the original measurements when using the results. [MaserDB downloads](https://maserdb.net/download.pl) · [Acknowledgements](https://maserdb.net/acknowledgement.html)

## Visualization and navigation

- **3D Spectrum** displays Waterfall or Surface views on physical velocity (km/s), time (MJD), and amplitude axes. Large views use a bounded overview, and zooming in reveals native detail. Left-drag orbits, middle- or right-drag pans the camera, and Ctrl+wheel zooms the camera. Select Camera, Velocity, MJD, or Amplitude under **Navigation axis**. Wheel zooms that axis, and Shift+wheel or Shift+left-drag pans a physical axis. **Axis ranges and scales…** provides numerical bounds. Velocity and MJD synchronize with Dynamic Spectrum by default. Turn off synchronization for independent ranges, or use **Use Dynamic Spectrum viewport** for a one-time copy.
- **Dynamic Spectrum → Observation gaps…** can mark or mask intervals longer than a user-supplied threshold in days. Mask mode leaves those regions blank and prevents the 3D Surface from connecting across them. Native observations, their timestamps, and scientific exports are preserved. Gap display starts disabled.
- Dynamic Spectrum, 3D Spectrum and RMS section share the selected observation. A diagnostic click selects a nearby available measurement. **Plot settings → Choose observation…** can select a duplicate timestamp or an observation with missing diagnostics. The time marker remains available for missing values. Selection preserves the current zoom. **Go to selected observation** recentres the RMS time plots when needed.
- The workspace tabs run top to bottom from Dynamic Spectrum to Single Spectrum, Light Curve, 3D Spectrum and RMS section. Scientific traces use antialiased 1.5 px logical strokes on CPU and GPU, with 2.5 px for emphasis.

## Performance and memory management

- **Advanced → Spectral storage mode…** selects the storage policy for the next load. **Exact Lazy** keeps the native circular samples and derives FITS Stokes I and V at full double precision on demand. **Exact Full** stores those same double-precision results for faster repeated reads. Both preserve native sample precision, coordinate precision, independent AVR Stokes rows and scientific results. **Automatic** chooses an exact mode based on the proposed load and available memory.
- Single Spectrum opens with the traces you collected. Observation selection reuses existing diagnostic providers and cached map imagery. 3D retains the published geometry during navigation and refines the view when movement settles.

## Scientific consistency and metadata handling

- New datasets use **Pooled noise standard deviation**, which removes each of the two line-free windows’ means before pooling their residuals. Use **Legacy RMS about zero** in the RMS windows dialog or `--noise-estimator legacy` for historical comparisons. Saved batches from 2.10 retain the historical estimator, and new saved batches record their chosen estimator. The CLI accepts `--noise-estimator pooled|legacy` and `--storage-mode auto|exact-lazy|exact-full`.
- Observation properties distinguish missing or undefined FITS declarations from real zeros, show keyword and HDU provenance, and preserve declared coordinates separately from the native axes used in calculations. Missing Tsys remains unavailable while the observation and its epoch stay in the diagnostics.

## Export and usability improvements

- In Single Spectrum, **Traces** manages visibility and removal. **Compare** reports the native bin covering a requested velocity for each visible trace and distinguishes uncovered velocities from missing amplitudes. **Export plotted observations** writes all four polarizations once for each represented observation, including observations represented by hidden traces.
- Grouped RMS diagnostics and variability exports check destination names and replacements before writing. If a later write fails, the application lists completed outputs. Viewport-based integrated flux export captures the physical velocity interval and includes all epochs.
- Sidelobe Analysis can export a candidate CSV, a structured JSON report, and beam and sky plots. Update notifications use the desktop browser, with a copyable release URL for manual installation.

## Bug fixes

- FITS inputs with incomplete optional header metadata can load when the native data and required tracking declarations are valid. Missing diagnostics no longer masquerade as zero measurements.
- Native spectra preserve line gaps at nonfinite samples and compare correctly on ascending or descending velocity grids. 3D navigation keeps the previous data visible while a new view is prepared.
