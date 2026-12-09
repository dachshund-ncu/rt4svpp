#!/usr/bin/env python3
"""Summarize workspace latency and data-pass GPU queries (not presented FPS)."""
import argparse
import collections
import json
import math
import pathlib

def percentile(values, fraction):
    ordered = sorted(values)
    if not ordered:
        return ""
    i = (len(ordered) - 1) * fraction
    a, b = math.floor(i), math.ceil(i)
    return f"{ordered[a]+(ordered[b]-ordered[a])*(i-a):.3f}"

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=pathlib.Path)
    args = parser.parse_args()
    measures = ["workspace_ms", "stats_ms", "layout_ms", "geometry_ms", "preview_prepare_ms",
                "spectrum_cpu_ms", "lightcurve_cpu_ms", "upload_ms", "cpu_ms", "gpu_query_ms",
                "sample_bytes", "evictions", "cache_bytes", "surface_bytes"]
    print("\t".join(["case", "observations", "distinct_mjd", "action", "samples", "measure",
                     "p50", "p95", "p99", "fallback_frames", "pending_frames", "reasons"]))
    for path in sorted(args.directory.glob("*.json")):
        data = json.loads(path.read_text())
        if "error" in data:
            print(f"# {path.name}: {data['error']}")
            continue
        frames = data.get("frames", [])
        queries = {q["frame"]: q["ms"] for f in frames for q in f.get("gpu_timings", [])}
        queries.update({q["frame"]: q["ms"] for q in data.get("final_gpu_timings", [])})
        grouped = collections.defaultdict(list)
        for row in frames:
            ids = [f["id"] for f in row.get("map_frame_details", [])] or [row.get("frame")]
            matching = [queries[i] for i in ids if i in queries]
            if matching:
                row["gpu_query_ms"] = sum(matching)
            grouped[row["action"]].append(row)
        for action, rows in sorted(grouped.items()):
            total_fallback = sum(r.get("fallback_frames", int(not r.get("gpu", True))) for r in rows)
            total_pending = sum(r.get("pending_frames", 0) for r in rows)
            reasons = sorted({f["reason"] for r in rows for f in r.get("map_frame_details", [{"reason": r.get("reason", "")}]) if f["reason"]})
            for measure in measures:
                values = [r[measure] for r in rows if measure in r and r[measure] >= 0]
                if not values:
                    continue
                print("\t".join(map(str, [path.stem, data.get("loaded_epochs", data.get("sample_count", "")),
                    data.get("distinct_mjd", ""), action, len(values), measure,
                    percentile(values, .5), percentile(values, .95), percentile(values, .99),
                    total_fallback, total_pending, "; ".join(reasons)])))

if __name__ == "__main__":
    main()
