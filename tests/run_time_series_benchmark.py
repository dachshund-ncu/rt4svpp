#!/usr/bin/env python3
"""Resumable native GLS + both windows timing with Linux /proc resource sampling."""
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
sys.dont_write_bytecode = True
import run_parallel_loading_benchmark as runner

exe = Path(sys.argv[1]).resolve()
output = Path(sys.argv[2]).resolve()
output.mkdir(parents=True, exist_ok=True)
metadata={"executable_sha256":runner.sha(exe),"platform":platform.platform(),
          "compiler":subprocess.check_output(["g++","--version"],text=True).splitlines()[0],
          "cpu":next(line for line in Path("/proc/cpuinfo").read_text().splitlines() if "model name" in line),
          "flags":"C++17 -O3 -pthread","workers":[1,4,8],"repetitions":2}
manifest=output/"environment.json"
if manifest.exists() and json.loads(manifest.read_text())!=metadata:
    raise RuntimeError("Environment changed; use fresh output label")
runner.atomic_json(manifest,metadata)
for n,f in [(512,1000),(1000,10000),(3600,10000),(10000,10000),(1000,100000)]:
    for w in (1,4,8):
        for rep in range(2):
            path=output/f"{n}-{f}-w{w}-{rep}.json"
            if path.exists():continue
            result=runner.run_case([str(exe),str(n),str(f),str(w)],output,dict(os.environ))
            result["repetition"]=rep;runner.atomic_json(path,result)
            print(path.name,flush=True)
