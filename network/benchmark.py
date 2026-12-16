"""Host-side Docker entry point. Never mount a host directory in a worker."""
import argparse
import datetime
import hashlib
from pathlib import Path
import subprocess as sp
import sys

from report import report

ROOT=Path(__file__).resolve().parents[2]
HERE=Path(__file__).resolve().parent
TAG="direct-pir:tc-v1"
ID="sha256:466828adefc9b75633b2a8d703f584635859cf5d3e8f3398fe02ea116adc4501"
ARCHIVE=ROOT/"output"/"direct-pir-tc-v1.tar"
SHA="030828068ff10fa1706377b51b3c62e6f4fb35a3f816fdd66a825d89e0bc4d63"


SHIFT_TAG="direct-pir:shift-v2"
SHIFT_ID="sha256:ef2dc5205ff6f23ac8e4d7dac2e7c7e571f715b45d42a9ff413fa428162f1994"
SHIFT_ARCHIVE=ROOT/"output"/"direct-pir-shift-v2.tar"
SHIFT_SHA="6a5d5119982cd42a81386885dc5f82bc1305d94f5c5bb576fcb7e2d006a65b70"


REFRESH_TAG="direct-pir:refresh-v1"
REFRESH_ID="sha256:d1b8d77711a3bad248c3cc7ad7cd09752c1087cf94ce1a112aaed59d92324366"
REFRESH_ARCHIVE=ROOT/"output"/"direct-pir-refresh-v1.tar"
REFRESH_SHA="bf2c7bf1a2d014798a96126c87aad16f99057fc5337966ba469492891a3f3953"


SLICE_TAG="direct-pir:slice-v1"
SLICE_ID="sha256:c262a0b9c1c25b5744b77a5fc907fd099578ba7f7075ba257de63b8feb2651c8"
SLICE_ARCHIVE=ROOT/"output"/"direct-pir-slice-v1.tar"
SLICE_SHA="ef603557159d3dbaab25b60bb9f6893b2ab4a096c842d7c886995e22c6478c99"


SETUP_TAG="direct-pir:setup-v1"
SETUP_ID="sha256:6d07052cf0bcb0a95f6a182c010c980fda9b3f30c7f677d6011a403311a01b88"
SETUP_ARCHIVE=ROOT/"output"/"direct-pir-setup-v1.tar"
SETUP_SHA="de2c1b83e73da2e8ce1ca6e1dc57a5d5ea26248a44b27dd7a596cd7ac81b2d73"


def local_summary(raw):
    import csv
    import itertools
    import statistics
    from decimal import Decimal
    data=list(csv.DictReader(raw.splitlines()))
    methods=("Refresh","Slice-serial","Slice")
    if len(data)!=63:
        raise ValueError("incomplete local setup run")
    summary={}
    for d in (256,512,1024):
        rows=[z for z in data if int(z["N"])==d*d]
        times={m:[] for m in methods}
        orders=[]
        for block in range(-1,6):
            group=[z for z in rows if int(z["block"])==block]
            if [int(z["position"]) for z in group]!=[0,1,2]:
                raise ValueError("invalid block order")
            order=tuple(z["method"] for z in group)
            if set(order)!=set(methods):
                raise ValueError("missing control")
            if block>=0: orders.append(order)
            for z in group:
                val=Decimal(z["setup_ms"])
                if int(z["B"])!=32 or int(z["T"])!=d//2 or not val.is_finite() or val<=0:
                    raise ValueError("invalid setup row")
                if block>=0: times[z["method"]].append(val)
        if set(orders)!=set(itertools.permutations(methods)):
            raise ValueError("incomplete order rotation")
        summary[d*d]=tuple(statistics.median(times[m]) for m in methods)
    return summary


def run_setup(image,dest):
    output=sp.check_output(["docker","run","--rm","--read-only","--network","none",
                            "--memory=384m","--memory-swap=384m","--cap-drop=ALL",image])
    summary=local_summary(output.decode("ascii"))
    dest.mkdir(parents=True,exist_ok=False)
    (dest/"setup-local.csv").write_bytes(output)
    print("N   Refresh, Slice-serial, Slice (median ms)")
    for n,row in summary.items():
        print(n,*(str(t) for t in row))
    print((dest/"setup-local.csv").resolve())


def find_image(tag):
    p=sp.run(["docker","image","inspect",tag,"--format","{{.Id}}"],
             stdout=sp.PIPE,stderr=sp.PIPE,text=True,check=False)
    return p.stdout.strip() if p.returncode==0 else ""


def main():
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--out",type=Path)
    cli.add_argument("--trials",type=int)
    mode=cli.add_mutually_exclusive_group()
    mode.add_argument("--smoke",action="store_true",help="ten small checks on WAN")
    mode.add_argument("--sweep",action="store_true",help="six-rate comparison only")
    mode.add_argument("--setup",action="store_true",help="offline setup experiment with six method orders")
    mode.add_argument("--slice",action="store_true",help="512 attempts, two Slice settings and four controls")
    mode.add_argument("--refresh",action="store_true",help="512 attempts, Direct, Shift, Refresh and TAPIR-MT")
    mode.add_argument("--shift",action="store_true",help="compare both layouts with Direct and TAPIR-MT")
    mode.add_argument("--matrix",action="store_true",help="three profiles only")
    cli.add_argument("--image",help="Use a locally built image instead of the paper image")
    args=cli.parse_args()
    if args.trials is not None and not 1<=args.trials<=10000:
        cli.error("--trials must be between 1 and 10000")
    dest=args.out or ROOT/"runs"/datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    if dest.exists():
        cli.error(f"choose a new output directory, already exists: {dest}")
    engine=sp.check_output(["docker","info","--format","{{.OSType}}"],text=True).strip()
    if engine!="linux":
        cli.error("A Linux Docker engine is required")
    if args.shift and args.trials and args.trials>128:
        cli.error("at most 128 timed trials with --shift")
    tag,ident,archive,sha=(SHIFT_TAG,SHIFT_ID,SHIFT_ARCHIVE,SHIFT_SHA) if args.shift else (TAG,ID,ARCHIVE,SHA)
    if args.refresh:
        if args.trials and args.trials>511: cli.error("at most 511 timed trials with --refresh")
        tag,ident,archive,sha=REFRESH_TAG,REFRESH_ID,REFRESH_ARCHIVE,REFRESH_SHA
    if args.slice:
        if args.trials and args.trials>511: cli.error("at most 511 timed trials with --slice")
        tag,ident,archive,sha=SLICE_TAG,SLICE_ID,SLICE_ARCHIVE,SLICE_SHA
    if args.setup:
        if args.trials is not None: cli.error("--setup uses exactly six orderings")
        tag,ident,archive,sha=SETUP_TAG,SETUP_ID,SETUP_ARCHIVE,SETUP_SHA
    image=args.image or tag
    found=find_image(image)
    if not args.image and not found and archive.exists():
        if hashlib.sha256(archive.read_bytes()).hexdigest()!=sha:
            cli.error("wrong archive SHA-256")
        sp.run(["docker","image","load","-i",str(archive)],check=True)
        found=find_image(image)
    if not args.image and found!=ident:
        cli.error("paper image missing or changed. Supply the saved archive or use --image for your own build")
    if not found:
        cli.error(f"missing local image: {image}")
    if args.setup:
        return run_setup(found,dest)
    jobs=[("smoke","--smoke")] if args.smoke else []
    if args.shift:
        jobs.append(("shift","--shift"))
    if args.refresh:
        jobs.append(("refresh","--refresh"))
    if args.slice:
        jobs.append(("slice","--slice"))
    if not jobs:
        if not args.sweep:
            jobs.append(("matrix",None))
        if not args.matrix:
            jobs.append(("sweep","--sweep"))
    for directory,flag in jobs:
        out=dest/directory
        command=[sys.executable,"-B",str(HERE/"run.py"),"--docker",found,"--compact"]
        if args.trials is not None:
            command.extend(["--trials",str(args.trials)])
        if flag:
            command.append(flag)
        sp.run(command+[str(out)],check=True)
        report(out)
        print((out/"summary.csv").resolve(),flush=True)


if __name__=="__main__":
    main()
