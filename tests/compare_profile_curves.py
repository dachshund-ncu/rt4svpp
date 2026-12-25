"""Optional local comparison for test_profile_curves monitoring output. Run in RT4 Online's environment."""
from csv import DictReader
from math import isfinite, isnan
from pathlib import Path
import sys

from ncu_salsa_rt4 import FitsSpectrum
import numpy as np
from ncu_salsa_rt4.time_series_analysis import (
    TimeSeries, TimeSeriesSelection, FrequencyGrid, prepare_time_series, generalized_lomb_scargle,
)
from rt4_online.api.analysis import native_interval, physical_integration
from rt4_online.datasets import Dataset


def rows(name):
    with (directory / (name + ".csv")).open() as stream:
        return list(DictReader(line for line in stream if not line.startswith("#")))


def equal(x, y):
    return x == y or (isnan(x) and isnan(y))


directory = Path(sys.argv[1])
archive = Path(sys.argv[2])
flags = set((archive / "flagged_obs.dat").read_text().splitlines())
paths = [p for p in sorted(archive.glob("*.fits")) if p.name not in flags]
observations = sorted(((p, FitsSpectrum(str(p))) for p in paths), key=lambda pair: pair[1].mjd)
ids = tuple(str(p) for p, _ in observations)
spectra = tuple(s for _, s in observations)
data = Dataset("monitor", ids, spectra, "Cep A")
print(len(ids), "epochs", len(set(s.velocity_table.tobytes() for s in spectra)), "Online grids")
fields = {"velocity_integral": "", "velocity_centroid": "_centroid_km_s",
          "fwhm": "_fwhm_km_s", "peak_velocity": "_peak_velocity_km_s"}
for w, (lo, hi) in enumerate([(-4.25, -3.90), (-2.70, -2.25), (-8., 3.)], 1):
    online = physical_integration(data, 0, len(ids), lo, hi)
    assert list(ids) == online["observation_ids"] and online["integrated_unit"] is None
    standalone = rows(f"{w}-standalone")
    print("window", lo, hi, "Online count", set(map(int, online["channel_count"])))
    native = [native_interval(s.velocity_table, lo, hi) for s in spectra]
    differences = dict.fromkeys([*fields, "uncertainty"], 0.)
    missing = {key: [] for key in fields}
    comparisons = []
    for pol in ["I", "V", "LHC", "RHC"]:
        for kind, suffix in fields.items():
            name = f"{w}-{pol}-{kind}"
            collected = rows(name)
            integral = kind == "velocity_integral"
            accepted = {}
            for i, (row, ref, path) in enumerate(zip(collected, standalone, ids, strict=True)):
                assert row["observation_path"] == path and int(row["observation_number"]) == i+1
                assert row["observable"] == kind and row["polarization"] == pol
                assert row["unit"] == ("undeclared km/s" if integral else "km/s")
                assert abs(float(row["MJD"])-float(ref["MJD"])) < 5.01e-8
                for a, b in [("sampled_min_km_s", "actual_lower_km_s"), ("sampled_max_km_s", "actual_upper_km_s"),
                             ("native_channel_count", "native_channel_count"), ("coverage", "coverage")]:
                    assert row[a] == ref[b]
                value, expected = float(row["value"]), float(ref[pol+suffix])
                assert isfinite(value) == isfinite(expected)
                if isfinite(value):
                    differences[kind] = max(differences[kind], abs(value-expected))
                    accepted.setdefault(float(row["MJD"]), row)
                error = float(row["uncertainty"])
                assert (row["uncertainty_available"] == "yes") == isfinite(error)
                if integral:
                    differences["uncertainty"] = max(differences["uncertainty"], abs(error-float(ref[pol+"_error"])))
                    a, b = native[i]
                    comparisons.append((int(row["native_first_channel"]), int(row["native_last_channel"]), a+1, b,
                                        abs(value-online["amplitude"][pol][i]), abs(error-online["rms"][pol][i]),
                                        abs(float(row["sampled_min_km_s"])-online["velocity_start"][i]),
                                        abs(float(row["sampled_max_km_s"])-online["velocity_end"][i]),
                                        abs(float(row["MJD"])-online["mjd"][i])))
                else:
                    assert isnan(error)
            missing[kind].append(sum(not isfinite(float(r["value"])) for r in collected))
            if len(accepted) < 4:
                assert not (directory / (name+"-fold.csv")).exists()
                continue
            for mode in (["fold", "weighted"] if integral else ["fold"]):
                if integral and pol == "I":
                    weighted = mode == "weighted"
                    trial = rows(name + ("-weighted-gls" if weighted else "-gls"))
                    freq = FrequencyGrid.from_frequencies([float(t["frequency"]) for t in trial])
                    source = TimeSeries.from_arrays(online["mjd"], online["amplitude"][pol], online["rms"][pol])
                    prepared = prepare_time_series(source, TimeSeriesSelection(0., 100000., weighted, weighted, .12))
                    power = generalized_lomb_scargle(prepared, freq).power
                    expected = np.array([float(t["power"]) for t in trial])
                    print("GLS", w, mode, len(trial), np.nanmax(abs(power - expected)))
                    assert np.nanargmax(power) == np.nanargmax(expected)
                    np.testing.assert_allclose(power, expected, rtol=0, atol=1e-6)
                for folded, row in zip(rows(name+"-"+mode), accepted.values(), strict=True):
                    for key in ("observation_number", "observation_path", "MJD", "unit", "uncertainty_available"):
                        assert folded[key] == row[key]
                    assert folded[kind] == row["value"]
                    assert equal(float(folded["measurement_uncertainty"]), float(row["uncertainty"]))
                    if not integral:
                        assert isnan(float(folded["effective_uncertainty"]))
    print("Desktop unavailable I/V/L/R", missing, "maximum absolute differences", differences)
    assert all(delta <= (5.01e-8 if k in ("velocity_integral", "uncertainty") else 0)
               for k, delta in differences.items())
    print("Desktop/Online one-based inclusive intervals", sorted(set(c[:4] for c in comparisons)))
    print("max |Desktop-Online| integral, error, low, high, MJD", np.max(np.array(comparisons)[:, 4:], axis=0))
