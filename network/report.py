"""Validate a full run, then regenerate its summary without third-party packages."""
import argparse
import csv
import io
import json
import math
from decimal import Decimal as D
from pathlib import Path
from statistics import median
from run import COLUMNS, SETUP, PROFILES, SWEEP, plan


def require(ok, why):
    if not ok:
        raise ValueError(why)


def sizes(n, b, method):
    """Return total online query, online response and setup payloads in bytes."""
    h=n.bit_length()-1
    if method in ("Slice","Slice-96"):
        d=math.isqrt(n)
        a=h//2
        f=(d*(a+1)-1).bit_length()
        return 2*(16*a+16*(f+1)+(f+3)//4),2*(b+16),2*n*b
    if method=="Refresh":
        d=math.isqrt(n)
        a=h//2
        f=(2*d*(a+1)-1).bit_length()
        return 2*(32*a+16*(f+1)+(f+3)//4),2*(b+16),2*n*b
    if method in ("Shift","Shift-R"):
        a=h//2
        require(n==1<<(2*a) and a>0,"square")
        if method=="Shift-R":
            a=max(j for j in range(1,a+1) if j*(1<<j)<=math.isqrt(n))
        return 2*(16*(2*a+1)+(a+3)//4+(h-a+7)//8),2*(b+16),2*n*b
    if method=="Colombo-MT":
        # bits.Len(n) = h+1, early termination after h-6 levels.
        return 2*(33+18*(h-6)),2*(b+8+32*h+1),64
    if method=="TAPIR-MT":
        q=math.isqrt(n)
        require(q*q==n,"Merkle partitions")
        return 8*q,2*q*(b+8+32*(h//2)),2*(n*b+32*q)
    if method in ("APIR-DPF","DPF-2x"):
        fields={"APIR-DPF":1,"DPF-2x":2}[method]
        require(b==16*fields,"DPF width")
        return 4*fields*(32+17*h),64*fields,0
    require(method in ("Direct","Fused","Cached"),method)
    extra=16*((b+15)//16) if method=="Fused" else 0
    return 2*(16*(h+1)+(h+3)//4+extra),2*(b+16),0


def table(path, expected):
    with path.open(newline="",encoding="utf-8") as f:
        reader=csv.DictReader(f)
        require(reader.fieldnames==expected,path)
        rows=list(reader)
    require(all(None not in z and None not in z.values() for z in rows),path)
    return rows


def links(meta, labels):
    require(set(meta["profiles"])==set(labels),"network profile coverage")
    rows=[]
    for name,x in meta["profiles"].items():
        rtt,rate={**PROFILES,**SWEEP}[name]
        require(len(x["before"])==len(x["after"])==4,name)
        require([v["side"] for v in x["links"]]==[0,1],name)
        for i,probe in enumerate(x["links"]):
            samples=probe["rtt_samples_ms"]
            require(len(samples)==6 and rtt*.8<=median(samples)<=rtt+max(2,rtt*.15),name)
            goodput=probe["download_mbit_s"]
            require(.5*rate<goodput<1.1*rate,name)
            counts=[]
            for j in (2*i,2*i+1):
                a,b=x["before"][j],x["after"][j]
                for q in (a,b):
                    opt=q["options"]
                    require(q["kind"]=="netem" and q["root"] and opt["limit"]==16384,name)
                    require(abs(opt["delay"]["delay"]*2000-rtt)<1e-5,name)
                    require(opt["rate"]["rate"]==rate*125000,name)
                require(a["handle"]==b["handle"] and a["bytes"]<b["bytes"],name)
                require(b["drops"]>=a["drops"],name)
                counts.extend([b["bytes"]-a["bytes"],b["drops"]-a["drops"]])
            rows.append([name,i,rtt,rate,round(median(samples),4),round(goodput,3),*counts])
    return rows


def read(directory):
    meta=json.loads((directory/"network.json").read_text())
    configs=list(plan(meta["smoke"],meta["skip_dpf"],meta.get("compact",False),meta.get("sweep",False),meta.get("shift",False),meta.get("rect",False),meta.get("refresh",False),meta.get("slices",False)))
    calibration=links(meta,[k[0] for k in configs])
    trials=meta["trials"]
    raw=table(directory/"trials.csv",COLUMNS)
    setup=table(directory/"setup.csv",SETUP)
    require(1<=trials<=10000 and len(raw)==len(configs)*(trials+1) and len(setup)==len(configs),"incomplete run")
    schedules={}
    summary={}
    for j,key in enumerate(configs):
        profile,n,b,method=key
        up,down,initial=sizes(n,b,method)
        s=setup[j]
        records=raw[j*(trials+1):(j+1)*(trials+1)]
        for row in [s]+records:
            require((row["profile"],int(row["N"]),int(row["B"]),row["method"])==key,key)
        require(int(s["setup_bytes"])==initial and D(s["setup_ms"])>0,key)
        require(all(D(s[col])>=0 for col in ["build0_ms","build1_ms"]),key)
        for r,row in enumerate(records,-1):
            require(int(row["round"])==r and 0<=int(row["index"])<n,key)
            require((int(row["rtt_ms"]),int(row["mbit"]))=={**PROFILES,**SWEEP}[profile],key)
            require((int(row["up"]),int(row["down"]))==(up,down),key)
            for field in COLUMNS[-5:]:
                v=D(row[field])
                require(v.is_finite() and v>=0,key)
                row[field]=v
            row["slower_ms"]=max(row["server0_ms"],row["server1_ms"])
            require(row["elapsed_ms"]>0 and row["elapsed_ms"]>=row["slower_ms"]+row["verify_ms"]+row["query_ms"],key)
        indices=[row["index"] for row in records]
        require(schedules.setdefault(n,indices)==indices,"unmatched targets")
        timed=records[1:]
        elapsed=sorted(z["elapsed_ms"] for z in timed)
        stats=dict(trials=trials,up=up,down=down,total=up+down,setup_bytes=initial,
                   setup_ms=D(s["setup_ms"]),build_max_ms=max(D(s["build0_ms"]),D(s["build1_ms"])))
        for field in ("query_ms","slower_ms","verify_ms"):
            stats[field]=median(z[field] for z in timed)
        for p in (25,50,75,95):
            stats[f"p{p}_ms"]=median(elapsed) if p==50 else elapsed[(trials*p+99)//100-1]
        summary[key]=stats
    return summary,calibration,meta


def csv_text(rows):
    buf=io.StringIO(newline="")
    csv.writer(buf,lineterminator="\n").writerows(rows)
    return buf.getvalue()


def report(directory,check=False):
    summary,calibration,meta=read(directory)
    cols=["profile","N","B","method",*next(iter(summary.values()))]
    tables={"summary.csv":[cols]+[[*key,*z.values()] for key,z in summary.items()],
            "links.csv":[["profile","side","target_rtt_ms","target_mbit","ping_p50_ms","download_mbit",
                          "client_qdisc_bytes","client_drops","server_qdisc_bytes","server_drops"]]+calibration}
    for name,rows in tables.items():
        path=directory/name
        data=csv_text(rows)
        if check:
            require(path.read_text(encoding="utf-8")==data,path)
        else:
            path.write_bytes(data.encode("utf-8"))
    print(f"{directory.name}: {len(summary)} points, {len(summary)*meta['trials']} timed queries, "
          f"{len(calibration)} calibrated links. Excluded one warmup per point.")
    return summary


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("directories",nargs="+",type=Path)
    parser.add_argument("--check",action="store_true")
    args=parser.parse_args()
    for directory in args.directories:
        report(directory,args.check)
