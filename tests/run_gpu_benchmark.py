#!/usr/bin/env python3
"""Portable, resumable G.1 benchmark runner (standard-library only).

Examples:
  python3 tests/run_gpu_benchmark.py build/g1/app/gpu-benchmark --label intel --profile primary --qpa wayland
  python3 tests/run_gpu_benchmark.py build/g1/app/gpu-benchmark --label laptop-nvidia --profile budgets --qpa xcb --device nvidia --expect-renderer NVIDIA
  python3 tests/run_gpu_benchmark.py build/g1/app/gpu-benchmark --label desktop-4070 --profile custom --expect-renderer 4070 -- --observations 4000 --channels 2048 --viewport 3440x1440 --frames 60 --scenario zoom,palette
  python3 tests/run_gpu_benchmark.py build/g1/app/gpu-benchmark --label sustained --profile sustained --qpa wayland
"""
import argparse
import csv
import datetime as dt
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]

def sha(path):
    with path.open("rb") as f:
        h = hashlib.sha256()
        for part in iter(lambda: f.read(1 << 20), b""):
            h.update(part)
    return h.hexdigest()

def command(args, timeout=5):
    try:
        p = subprocess.run(args, capture_output=True, text=True, timeout=timeout, check=False)
        return {"returncode": p.returncode, "stdout": p.stdout, "stderr": p.stderr}
    except (OSError, subprocess.TimeoutExpired) as e:
        return {"unavailable": str(e)}

def text(path):
    try:
        return Path(path).read_text().strip()
    except OSError:
        return None

def telemetry():
    sensors = {}
    for root, patterns in [("/sys/class/hwmon", ("temp*_input", "power*_average", "power*_input", "freq*_input")),
                           ("/sys/devices/system/cpu", ("cpu*/cpufreq/scaling_cur_freq", "cpu*/cpufreq/scaling_governor")),
                           ("/sys/class/power_supply", ("*/online", "*/status")),
                           ("/sys/class/drm", ("card*/device/gt_cur_freq_mhz", "card*/gt/gt*/rps_cur_freq_mhz"))]:
        for pattern in patterns:
            for p in Path(root).glob("*/" + pattern if root.endswith("hwmon") else pattern):
                sensors[str(p)] = text(p)
    return {"utc": dt.datetime.now(dt.timezone.utc).isoformat(),
            "sensors": sensors, "meminfo": text("/proc/meminfo"),
            "nvidia_driver": text("/proc/driver/nvidia/version"),
            "power_profile": command(["powerprofilesctl", "get"]),
            "optional_nvidia_device_telemetry": command(["nvidia-smi", "--query-gpu=name,driver_version,memory.total,memory.used,temperature.gpu,power.draw,clocks.gr,clocks.mem", "--format=csv,noheader,nounits"])}
# nvidia-smi is optional device-wide telemetry, never inferred per-process VRAM.

def atomic(path, obj):
    temp = path.with_suffix(path.suffix + ".tmp")
    temp.write_text(json.dumps(obj, indent=2) + "\n")
    temp.replace(path)

def checkpoint(out, name, status, reason=""):
    row = {"utc": dt.datetime.now(dt.timezone.utc).isoformat(), "case": name, "status": status, "reason": reason}
    with (out / "checkpoints.jsonl").open("a") as f:
        f.write(json.dumps(row) + "\n")
    print(name, status, reason, flush=True)

def workload(name, n, width, *, cache=256, pols=1, size="3440x1440",
             scenario="map,zoom,pan,crosshair,palette,log", frames=30, extra=()):
    return name, ["--observations", str(n), "--channels", str(width), "--cache-mib", str(cache),
                  "--overall-mib", str(cache+128), "--polarizations", str(pols), "--viewport", size,
                  "--scenario", scenario, "--frames", str(frames), "--no-axes", *extra]

def matrix(profile):
    if profile == "primary":
        return [
            workload("g107-exact",4000,2048),
            workload("g107-render",4000,2048,extra=("--render-only",)),
            workload("wide-exact",4000,16384,scenario="map,zoom,palette,log",frames=30),
            workload("wide-render",4000,16384,scenario="map,zoom,palette",extra=("--render-only",)),
        ]
    if profile == "budgets":
        return [workload(f"{name}-{budget}MiB-four",4000,width,cache=budget,pols=4,
                         scenario="polarization,pressure",frames=6,extra=("--render-only",))
                for name,width in [("g107",2048),("wide",16384)]
                for budget in [128,256,512,1024,2048]]
    if profile == "lines":
        return [workload(f"lines-{width}-{count}",max(count,128),width,scenario="lines",frames=30,
                         extra=("--render-only","--traces",str(count)))
                for width in [2048,16384] for count in [128,512,1000]]
    if profile == "sizes":
        return [workload(f"hom-{n}-{w}",n,w,scenario="map",frames=12) for n,w in
                [(128,2048),(1000,2048),(10000,2048),(10000,16384)]] + [
            workload("heterogeneous-1000",1000,2048,extra=("--heterogeneous",),scenario="map,deep,zoom,resize",frames=12),
            workload("1920",1000,2048,size="1920x1080",scenario="map",frames=12),
            workload("2560",1000,2048,size="2560x1440",scenario="map",frames=12,extra=("--dpr","1.25")),
            workload("4k",1000,2048,size="3840x2160",scenario="map",frames=12,extra=("--dpr","2")),
        ]
    if profile == "statistics":
        return [
            workload("g107-exact",4000,2048,scenario="map,zoom,pan,crosshair,palette,log,overlap,deep"),
            workload("wide-exact",4000,16384,scenario="map,zoom,palette,log,pan,overlap,deep"),
            workload("g107-pol",4000,2048,cache=256,pols=4,scenario="polarization-cold,polarization",frames=12),
            workload("wide-pol",4000,16384,cache=1024,pols=4,scenario="polarization-cold,polarization",frames=12),
            workload("hom-10000-2048",10000,2048,scenario="map,zoom,pan,overlap,deep"),
            workload("hom-10000-16384",10000,16384,cache=1024,scenario="map,zoom,pan,overlap,deep"),
            workload("heterogeneous-1000",1000,2048,extra=("--heterogeneous",),scenario="map,zoom,pan,overlap,deep"),
            workload("small-128",128,2048,scenario="map,zoom,pan,deep"),
        ]
    if profile == "sustained":
        return [workload("g107-sustained-5min",4000,2048,scenario="zoom",frames=30,extra=("--duration","300"))]
    if profile == "quick":
        return [workload("quick",128,2048,size="1920x1080",scenario="map,zoom,pan,deep,crosshair,palette,log,polarization,resize,multi,replacement,pressure,fallback,lines",frames=5,pols=2)]
    raise ValueError(profile)

def main():
    ap=argparse.ArgumentParser(__doc__,formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("executable",type=Path)
    ap.add_argument("--label",required=True,help="Unique output group; resume only same executable/settings")
    ap.add_argument("--output",type=Path,default=ROOT/"build/gpu-benchmarks")
    ap.add_argument("--profile",choices=["quick","primary","budgets","lines","sizes","statistics","sustained","custom"],default="quick")
    ap.add_argument("--screen",help="Preferred Qt screen name; actual framebuffer/DPR recorded")
    ap.add_argument("--qpa",help="wayland, xcb, offscreen, windows, cocoa; defaults to runtime native")
    ap.add_argument("--backend",choices=["auto","gl","software"],default="auto")
    ap.add_argument("--device",choices=["default","intel","nvidia"],default="default",help="Linux process-local PRIME launch preferences")
    ap.add_argument("--expect-renderer",help="Reject mislabeled hardware results; substring of GL_RENDERER")
    ap.add_argument("--env",action="append",default=[],help="Process-local KEY=VALUE override (repeatable)")
    ap.add_argument("--vsync",choices=["on","off"],default="on")
    ap.add_argument("--timeout",type=int,default=900)
    ap.add_argument("--telemetry-interval",type=float,default=0,help="Optional periodic whole-device telemetry sampling in seconds")
    ap.add_argument("--retry-failed",action="store_true")
    # Arguments after -- pass through verbatim to custom profile.
    argv=sys.argv[1:]; split=argv.index("--") if "--" in argv else len(argv)
    args=ap.parse_args(argv[:split]);custom=argv[split+1:]
    exe=args.executable.resolve()
    out=(args.output/args.label).resolve();out.mkdir(parents=True,exist_ok=True)
    env=os.environ.copy()
    if args.qpa:env["QT_QPA_PLATFORM"]=args.qpa
    if args.device=="nvidia":
        env["__NV_PRIME_RENDER_OFFLOAD"]="1";env["__GLX_VENDOR_LIBRARY_NAME"]="nvidia"
    elif args.device=="intel":
        env.pop("__NV_PRIME_RENDER_OFFLOAD",None);env.pop("__GLX_VENDOR_LIBRARY_NAME",None);env["DRI_PRIME"]="0"
    for var in args.env:
        k,v=var.split("=",1);env[k]=v
    cases=[("custom",custom)] if args.profile=="custom" else matrix(args.profile)
    if custom and args.profile!="custom":ap.error("extra arguments require --profile custom")
    relevant={k:env.get(k) for k in ("QT_QPA_PLATFORM","QT_SCALE_FACTOR","DISPLAY","WAYLAND_DISPLAY","DRI_PRIME","__NV_PRIME_RENDER_OFFLOAD","__GLX_VENDOR_LIBRARY_NAME")}
    for var in args.env: relevant[var.split("=",1)[0]]=var.split("=",1)[1]
    manifest={"schema_version":1,"executable":str(exe),"executable_sha256":sha(exe),
              "source_revision":command(["git","-C",str(ROOT),"rev-parse","HEAD"]),
              "sources":{str(p.relative_to(ROOT)):sha(p) for p in sorted(list((ROOT/"UI/plot").glob("*"))+list((ROOT/"tests").glob("*gpu_benchmark*"))+[ROOT/"tests/gpu_synthetic.h"]) if p.is_file()},
              "system":platform.uname()._asdict(),"processor":platform.processor(),"cpu_info":text("/proc/cpuinfo"),
              "build_flags":"qmake C++17 release -O3 (compiler/version recorded by executable)",
              "environment":relevant,"profile":args.profile,"backend":args.backend,"device_preference":args.device,"expected_renderer":args.expect_renderer,"vsync":args.vsync,"screen":args.screen,"cases":cases}
    # JSON round trip for normalized tuple/list equality.
    manifest=json.loads(json.dumps(manifest));mp=out/"manifest.json"
    if mp.exists() and json.loads(mp.read_text())!=manifest:
        # CPU frequency in /proc/cpuinfo changes constantly: compare only stable
        # source/case/launch identity (retain original machine snapshot).
        old=json.loads(mp.read_text())
        for field in ("executable_sha256","source_revision","sources","environment","profile","backend","device_preference","expected_renderer","vsync","screen","cases"):
            if old[field]!=manifest[field]:raise SystemExit("Manifest differs ("+field+"); choose a new --label")
    else:atomic(mp,manifest)
    for name,options in cases:
        dest=out/(name+".json");state=out/(name+".status.json")
        if state.exists():
            st=json.loads(state.read_text())["status"]
            if st=="completed" or (st in ("failed","unavailable") and not args.retry_failed):continue
        if dest.exists() and not state.exists():
            try:
                prior=json.loads(dest.read_text())
                if prior.get("status")=="completed" and (out/(name+".csv")).exists():
                    actual=prior.get("capabilities",{}).get("renderer","")
                    recovered="completed" if not args.expect_renderer or args.expect_renderer.lower() in actual.lower() else "unavailable"
                    reason="Recovered completed JSON/CSV after interruption" if recovered=="completed" else "Renderer mismatch"
                    atomic(state,{"status":recovered,"reason":reason,"actual_renderer":actual})
                    checkpoint(out,name,recovered,reason)
                    continue
            except (OSError,ValueError):pass
        checkpoint(out,name,"started")
        before=telemetry();during=[];stdout=out/(name+".stdout");stderr=out/(name+".stderr")
        invocation=[str(exe),"--backend",args.backend,"--vsync",args.vsync,*(["--screen",args.screen] if args.screen else []),*options,"--output",str(dest),"--csv",str(out/(name+".csv"))]
        try:
            with stdout.open("w") as so,stderr.open("w") as se:
                if args.telemetry_interval>0:
                    with subprocess.Popen(invocation,env=env,stdout=so,stderr=se) as proc:
                        deadline=time.monotonic()+args.timeout
                        while proc.poll() is None:
                            try:proc.wait(timeout=min(args.telemetry_interval,max(.01,deadline-time.monotonic())))
                            except subprocess.TimeoutExpired:
                                if time.monotonic()>=deadline:
                                    proc.kill();proc.wait();raise subprocess.TimeoutExpired(invocation,args.timeout)
                                sample=telemetry();during.append(sample)
                                with (out/(name+".telemetry.partial.jsonl")).open("a") as tf:
                                    tf.write(json.dumps(sample)+"\n")
                        rc=proc.returncode
                else:rc=subprocess.run(invocation,env=env,stdout=so,stderr=se,timeout=args.timeout).returncode
            report=json.loads(dest.read_text()) if dest.exists() else {}
            status=report.get("status","failed");reason=report.get("reason","")
            if rc not in (0,3):status="failed";reason=reason or f"exit {rc}"
            actual=report.get("capabilities",{}).get("renderer","")
            if status=="completed" and args.expect_renderer and args.expect_renderer.lower() not in actual.lower():
                status="unavailable";reason=f"Expected {args.expect_renderer}; actual renderer {actual or '(none)'}"
        except (OSError,subprocess.TimeoutExpired,ValueError) as e:
            status="failed";reason=str(e);report={}
        atomic(out/(name+".telemetry.json"),{"before":before,"during":during,"after":telemetry()})
        atomic(state,{"status":status,"reason":reason,"command":invocation,"actual_renderer":report.get("capabilities",{}).get("renderer")})
        checkpoint(out,name,status,reason)
    rows=[]
    for state in sorted(out.glob("*.status.json")):
        st=json.loads(state.read_text());name=state.name.removesuffix(".status.json");p=out/(name+".json")
        report=json.loads(p.read_text()) if p.exists() else {}
        row={"case":name,**st,"observations":report.get("observations"),"width":report.get("requested_channels"),"viewport":json.dumps(report.get("viewport")),**report.get("summary",{})};row.pop("command",None);rows.append(row)
    if rows:
        fields=list(dict.fromkeys(k for row in rows for k in row))
        with (out/"summary.csv").open("w",newline="") as f:
            writer=csv.DictWriter(f,fields);writer.writeheader();writer.writerows(rows)
    return 1 if any(row["status"]=="failed" for row in rows) else 0
if __name__=="__main__":raise SystemExit(main())
