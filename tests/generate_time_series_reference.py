#!/usr/bin/env python3
"""Independent dev-only Astropy reference, using Phase T amended first-valid exact MJD policy."""
import hashlib
import json
from pathlib import Path
import sys
import numpy as np
import astropy
from astropy.timeseries import LombScargle
from astropy.timeseries.periodograms.lombscargle import _statistics

root = Path(sys.argv[1])
root.mkdir(parents=True, exist_ok=True)
seed = 726141
rng = np.random.default_rng(seed)
cases = {}
t = np.arange(80.) * 1.23 + 57000
cases["uniform"] = (t, 2 + 3*np.sin(2*np.pi*(t-57000)/13.7), np.full(len(t), .3))
t = 55000 + np.sort(rng.uniform(0, 700, 160))
e = rng.uniform(.15, .8, len(t))
y = -1 + 2*np.cos(2*np.pi*(t-55000)/37) + rng.normal(0, e)
# First duplicate missing, later valid, different amplitudes/RMS, exact nearby time distinct.
t = np.insert(t, [10, 10, 70, 70, 100], [t[10], t[10], t[70], np.nextafter(t[70], np.inf), t[100]])
y = np.insert(y, [10, 10, 70, 70, 100], [np.nan, 8., -40., 3., 99.])
e = np.insert(e, [10, 10, 70, 70, 100], [.1, .75, .02, .19, 0.])
cases["irregular_duplicates"] = (t, y, e)
t = np.sort(np.concatenate([57000 + 365.25*i + np.arange(60)*1.01 for i in range(4)]))
cases["seasonal"] = (t, 2*np.sin(2*np.pi*(t-57000)/42)+.6*np.cos(2*np.pi*(t-57000)/117)+rng.normal(0,.2,len(t)), rng.uniform(.1,.4,len(t)))
t = 47000 + np.sort(rng.uniform(0, 12000, 140))
cases["long_low"] = (t, -1e-10+3e-12*np.sin(2*np.pi*(t-47000)/543), rng.uniform(1e-13,5e-13,len(t)))
t = 56000 + np.sort(rng.uniform(0,300,100))
cases["noise"] = (t, rng.normal(size=len(t)), rng.uniform(.2,1,len(t)))
t = 56000 + np.sort(rng.uniform(0,80,80))
cases["boundary"] = (t, np.sin(2*np.pi*(t-56000)/2.05), np.full(len(t),.2))
manifest = {"seed":seed,"astropy":astropy.__version__,"numpy":np.__version__,"cases":[]}
for name,(t,y,e) in cases.items():
    for weighted,calibration in ((True,False),(True,True),(False,True)):
        label=f"{name}-w{int(weighted)}-c{int(calibration)}"
        d=root/label;d.mkdir(exist_ok=True)
        lo,hi = (float(t[3]),float(t[-4])) if name=="irregular_duplicates" else (float(t.min()),float(t.max()))
        rows=np.column_stack([t,y,e])
        np.savetxt(d/"source.tsv",rows,fmt="%.17g",delimiter="\t")
        # Independently filter THEN deduplicate, no sorting or tolerance.
        admitted=[];seen=set();invalid=duplicates=interval=invalid_time=0
        for i,(time,amplitude,rms) in enumerate(rows):
            if not np.isfinite(time):
                invalid+=1;invalid_time+=1;continue
            if not lo<=time<=hi:continue
            interval+=1
            eff=np.hypot(rms,.1*amplitude if calibration else 0) if np.isfinite(rms) and rms>=0 else np.nan
            if not np.isfinite(amplitude) or (weighted and not (np.isfinite(eff) and eff>0)):
                invalid+=1;continue
            if time in seen:duplicates+=1;continue
            seen.add(time);admitted.append((i,time,amplitude,rms,eff))
        a=np.asarray(admitted)
        times=a[:,1];dt=times-times[0];signal=a[:,2];errors=a[:,4] if weighted else None
        low,high=(.0001,.012) if name=="long_low" else (.003,.49 if name=="boundary" else .37)
        f=np.linspace(low,high,401)
        ls=LombScargle(dt,signal,errors,fit_mean=True,center_data=True,nterms=1,normalization="standard")
        power=ls.power(f,method="chi2")
        w=np.ones(len(times)) if not weighted else 1/errors**2
        w/=w.sum()
        exp=np.exp(-2j*np.pi*f[:,None]*dt)
        ordinary=np.abs(exp.mean(axis=1))**2
        weightedwin=np.abs(exp@w)**2
        fap=_statistics.fap_baluev(power,high,dt,signal,errors)
        peaks=np.argmax(power);period=1/f[peaks];reference=float(times[0]+2.25*period)
        phase=((times-reference)/period)%1
        model=ls.model(dt,f[peaks])
        levels=[_statistics.inv_fap_baluev(x,high,dt,signal,errors).item() for x in (.1,.01,.001)]
        np.savetxt(d/"config.tsv",[[lo,hi,int(weighted),int(calibration),.1,low,high,len(f),len(t),interval,invalid,duplicates,len(times),times.max()-times.min(),period,reference,*levels]],fmt="%.17g",delimiter="\t")
        np.savetxt(d/"trials.tsv",np.column_stack([f,power,ordinary,weightedwin,fap]),fmt="%.17g",delimiter="\t")
        np.savetxt(d/"admitted.tsv",np.column_stack([a[:,0],a[:,4],phase,model]),fmt="%.17g",delimiter="\t")
        manifest["cases"].append({"name":label,"files":{x.name:hashlib.sha256(x.read_bytes()).hexdigest() for x in d.glob("*.tsv")}})
(root/"manifest.json").write_text(json.dumps(manifest,indent=2)+"\n")
print(f"{len(manifest['cases'])} independent Astropy cases")
