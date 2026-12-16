"""Regenerate or verify the self-contained TeX rows and TikZ coordinates."""
import argparse
from decimal import Decimal as D, ROUND_HALF_UP
import math
from pathlib import Path
from report import report, require
from run import PROFILES, SWEEP

HERE=Path(__file__).resolve().parent
TEX=HERE.parents[1]/"direct-pir.tex"


def fmt(value):
    return str(D(value).quantize(D("0.01"),rounding=ROUND_HALF_UP))


def row(fields):
    return " & ".join(fields)+r"\\"


def rows(main):
    # In the tables [4] identifies the protocol and [5] its DPF128 implementation.
    # DPF-2x is a local adapter. Keep that attribution when regenerating rows.
    names={"Direct":r"\DP{}", "Fused":"Fused", "Cached":"Cached",
           "APIR-DPF":r"APIR-DPF~\cite{apir,tapir}",
           "DPF-2x":r"DPF-$2\times$ (ours)~\cite{apir,tapir}",
           "Colombo-MT":r"Colombo-MT~\cite{apir}",
           "TAPIR-MT":r"TAPIR-MT~\cite{tapir}"}
    online=[]
    setup=[]
    for h,b in [(h,b) for h in (16,18,20) for b in (16,32)]+[(8,1<<20)]:
        n=1<<h
        first=True
        for m in ("Direct","Fused","APIR-DPF","DPF-2x","Colombo-MT","TAPIR-MT","Cached"):
            if ("LAN",n,b,m) not in main:
                continue
            cells=[main[p,n,b,m] for p in PROFILES]
            require(all(z["trials"]==31 for z in cells),"sample count")
            method=names[m]
            label=(r"$2^{%d}$"%h if h>8 else "256")
            width=str(b) if b<100 else "1 MiB"
            if first and online:
                online.append(r"\midrule" if h==8 else r"\addlinespace[3pt]")
            online.append(row([label if first else "",width if first else "",method,
                               f"{cells[0]['total']:,}"]+
                              [fmt(z["p50_ms"])+r"\,/\, "+fmt(z["p95_ms"]) for z in cells]))
            first=False
            if m in ("TAPIR-MT","Colombo-MT","Cached"):
                setup.append(row([label,method,f"{cells[0]['setup_bytes']:,}"]+
                                  [fmt(z["setup_ms"]) for z in cells]))
    return {"online":"\n".join(online),"setup":"\n".join(setup)}


def curves(sweep):
    lines=[]
    for panel,field in enumerate(("p50_ms","p95_ms")):
        for method,style in (("Direct","directline"),("TAPIR-MT","tapirline")):
            coords=[]
            for profile,(_,rate) in SWEEP.items():
                z=sweep[profile,1<<20,32,method]
                require(z["trials"]==31,"sweep sample count")
                coords.append(f"({5.6*math.log10(rate/100):.4f},{fmt(z[field])})")
            lines.append(r"\draw[%s] plot coordinates {%s};"%(style," ".join(coords)))
        if not panel:
            lines.append(r"\end{scope}"+"\n"+r"\begin{scope}[xshift=7.0cm]"+"\n"+r"\axes{P95 (ms)}")
    return "\n".join(lines)


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("--update",action="store_true",help="Replace marked regions in the paper")
    args=parser.parse_args()
    results=report(HERE/"docker-results",True)
    sweep=report(HERE/"docker-sweep",True)
    require(len(results)==69 and len(sweep)==12,"expected Docker runs")
    data=rows(results)
    data["sweep"]=curves(sweep)
    text=TEX.read_text(encoding="utf-8")
    for name,part in data.items():
        left=f"% BEGIN docker-{name}\n"
        right=f"\n% END docker-{name}"
        require(text.count(left)==text.count(right)==1,name)
        a,rest=text.split(left)
        old,b=rest.split(right)
        if not args.update:
            require(old==part,"stale manuscript "+name)
        text=a+left+part+right+b
    if args.update:
        TEX.write_bytes(text.encode("utf-8"))
    print("Docker online and setup rows and sweep coordinates matched.")


if __name__=="__main__":
    main()
