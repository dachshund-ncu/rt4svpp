#!/usr/bin/env python3
"""Time-series phase high-channel FITS stress; warm, checkpointed, no original FITS writes."""
import csv
import hashlib
import json
import os
from pathlib import Path
import sys
sys.dont_write_bytecode = True
import run_parallel_loading_benchmark as runner

exe = Path(sys.argv[1]).resolve()
fixtures = Path(sys.argv[2]).resolve()
output = Path(sys.argv[3]).resolve()
output.mkdir(parents=True, exist_ok=True)
rows = list(csv.DictReader((fixtures/"grids.tsv").open(), delimiter="\t"))
if len(rows) != 1000:
    raise ValueError("Expected the 1000-epoch stress fixture set")
digest = hashlib.sha256()
for row in rows:
    digest.update(hashlib.sha256((fixtures/(row["file"]+".fits")).read_bytes()).digest())
manifest = fixtures/"manifest.json"
info = {"count": len(rows), "ordered_fixture_sha256_digest":digest.hexdigest(),
        "grids_sha256":runner.sha(fixtures/"grids.tsv"),
        "widths":sorted({int(r["count"]) for r in rows}),
        "bandwidth_mhz":sorted({round(float(r["spacing"])*int(r["count"])*6668.51807/299792.458,7) for r in rows})}
if manifest.exists() and json.loads(manifest.read_text()) != info:
    raise RuntimeError("Fixture manifest mismatch")
if not manifest.exists():
    runner.atomic_json(manifest,info)
runner.FIXTURES=fixtures
env=dict(os.environ,QT_QPA_PLATFORM="offscreen",QT_SCALE_FACTOR="1")
provenance=runner.environment(exe,env,"stress")
if (output/"environment.json").exists() and json.loads((output/"environment.json").read_text())!=provenance:
    raise RuntimeError("Benchmark executable or environment changed; use new output")
runner.atomic_json(output/"environment.json",provenance)
for n in (128,1000):
    lst=fixtures/f"list-{n}"
    if not lst.exists():
        lst=output/f"list-{n}"
        lst.write_text("".join(str(fixtures/(r["file"]+".fits"))+"\n" for r in rows[:n]))
    for workers in (1,0):
        for repetition in range(2):
            case=output/f"{n}-w{workers}-{repetition}.json"
            if case.exists():
                continue
            result=runner.run_case([str(exe),"stress",str(lst),str(workers),"0"],output,env)
            runner.atomic_json(case,result)
            print(case.name,flush=True)
