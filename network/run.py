#!/usr/bin/env python3
"""Three private network namespaces. No named namespaces or host qdisc changes."""
import argparse
import csv
import ctypes
import json
import os
from pathlib import Path
import re
import queue
import shutil
import signal
import statistics
import subprocess as sp
import tempfile
import time
import threading
from contextlib import ExitStack, contextmanager

PROFILES = {"LAN": (1, 1000), "Limited": (1, 100), "WAN": (40, 100)}
SWEEP = {f"BW{rate}":(1,rate) for rate in (100,150,200,300,500,1000)}
BINS = {"Slice":"slice","Slice-96":"slice","Refresh":"refresh","Extended":"extended","Shift":"shift","Shift-R":"shift","Direct":"direct", "Fused":"direct", "Cached":"direct","DPF-2x":"dpf",
        "APIR-DPF":"dpf", "TAPIR-MT":"tapir", "Colombo-MT":"colombo"}
COLUMNS = ("profile,rtt_ms,mbit,N,B,method,round,index,up,down,query_ms,"
           "server0_ms,server1_ms,verify_ms,elapsed_ms").split(",")
SETUP = ("profile,N,B,method,setup_bytes,setup_ms,build0_ms,build1_ms").split(",")
DROP = ["setpriv","--reuid=65534","--regid=65534","--clear-groups","--no-new-privs"]

def plan(smoke=False, skip_dpf=False, compact=False, sweep=False, shift=False, rect=False, refresh=False, slices=False):
    if slices:
        for j,profile in enumerate(PROFILES):
            names=["Refresh","Slice","Direct","Shift","Slice-96","TAPIR-MT"]
            k=2*j
            for method in names[k:]+names[:k]:
                yield profile,1<<20,32,method
        return
    if refresh:
        for j,profile in enumerate(PROFILES):
            names=["Direct","Refresh","TAPIR-MT","Shift"]
            for method in names[j:]+names[:j]:
                yield profile,1<<20,32,method
        return
    if shift:
        for i,profile in enumerate(["LAN"] if smoke else PROFILES):
            for j,h in enumerate([12] if smoke else [16,18,20]):
                names=["Direct","Shift","TAPIR-MT"]
                if rect: names.append("Shift-R")
                k=(i+j)%len(names)
                for method in names[k:]+names[:k]:
                    yield profile,1<<h,32,method
        return
    if sweep:
        for i,profile in enumerate(SWEEP):
            for method in (["Direct","TAPIR-MT"] if i%2==0 else ["TAPIR-MT","Direct"]):
                yield profile,1<<20,32,method
        return
    for i, profile in enumerate(["WAN"] if smoke else PROFILES):
        cases = []
        for h in ([12] if smoke else ([16,18,20] if compact else [18,20])):
            if not skip_dpf:
                cases.append((1<<h,16,["Direct","APIR-DPF"]))
            methods=["Direct","Fused","Colombo-MT","TAPIR-MT"]
            if compact and h==20:
                methods.remove("Colombo-MT")
            if not skip_dpf:
                methods.append("DPF-2x")
            cases.append((1<<h,32,methods))
        cases.append((256 if compact and not smoke else 512,65536 if smoke else 1048576,["Direct","Fused","Cached"]))
        for j,(n,b,methods) in enumerate(cases):
            k=(i+j)%len(methods)
            for method in methods[k:]+methods[:k]:
                yield profile,n,b,method

def cmd(*args):
    return sp.check_output(args, text=True, timeout=60).strip()

@contextmanager
def process(args):
    p=sp.Popen(args,stdout=sp.PIPE,text=True)
    try:
        yield p
    finally:
        if p.poll() is None:
            p.terminate()
            try:
                p.wait(2)
            except sp.TimeoutExpired:
                p.kill()
                p.wait()
        p.stdout.close()

def topology(stack):
    # CLONE_NEWNET first, before even bringing up loopback. On any error
    # we exit without falling back to an existing network namespace.
    libc=ctypes.CDLL(None,use_errno=True)
    if libc.unshare(0x40000000):
        raise OSError(ctypes.get_errno(),"unshare(CLONE_NEWNET) requires CAP_SYS_ADMIN")
    cmd("ip","link","set","lo","up")
    ns=[]
    for i in range(2):
        p=stack.enter_context(process(["unshare","--net","sleep","infinity"]))
        for _ in range(200):
            if not os.path.samefile("/proc/self/ns/net",f"/proc/{p.pid}/ns/net"):
                break
            time.sleep(.01)
        else:
            raise RuntimeError("replica namespace unavailable")
        remote=["nsenter","-t",str(p.pid),"-n","--"]
        ns.append(remote)
        cmd("ip","link","add",f"c{i}","type","veth","peer","name","srv","netns",str(p.pid))
        cmd(*remote,"ip","link","set","lo","up")
        for pre,dev,host in [([],f"c{i}",1),(remote,"srv",2)]:
            cmd(*pre,"ip","addr","add",f"10.83.{i}.{host}/30","dev",dev)
            cmd(*pre,"ip","link","set",dev,"mtu","1500","up")
            cmd(*pre,"ethtool","-K",dev,"tso","off","gso","off","gro","off")
    return ns

def counters(links):
    return [json.loads(cmd(*pre,"tc","-s","-j","qdisc","show","dev",dev))[0]
            for link in links for pre,dev in link]

def shape(links,profile,client,servers):
    rtt,rate={**PROFILES,**SWEEP}[profile]
    probes=[]
    for i,link in enumerate(links):
        for pre,dev in link:
            cmd(*pre,"tc","qdisc","replace","dev",dev,"root","netem","limit","16384",
                "delay",f"{rtt*500}us","rate",f"{rate}mbit")
        addr=f"10.83.{i}.2"
        ping=cmd(*link[0][0],"ping","-n","-c","6","-i","0.1","-W","1",addr)
        samples=[float(v) for v in re.findall(r"time=([\d.]+) ms",ping)]
        # A VM timer tick may add up to 1 ms per direction. Save every echo.
        if len(samples)!=6 or not rtt*.8<=statistics.median(samples)<=rtt+max(2,rtt*.15):
            raise RuntimeError(ping)
        with process(servers[i]+["iperf3","-s","-1","-B",addr]) as server:
            time.sleep(.6)
            probe=json.loads(cmd(*client,"iperf3","-c",addr,"-R","-t","2","-O","1","-J"))
            if server.wait(5):
                raise RuntimeError("iperf3 failed")
            throughput=probe["end"]["sum_received"]["bits_per_second"]/1e6
        if not .50*rate < throughput < 1.10*rate:
            raise RuntimeError(f"check TCP rate {throughput} vs {rate}")
        probes.append({"side":i,"rtt_samples_ms":samples,"download_mbit_s":throughput})
    return {"links":probes,"before":counters(links)}

def ready(p):
    # Windows select() cannot poll a docker exec stdout pipe.
    first=queue.Queue()
    threading.Thread(target=lambda:first.put(p.stdout.readline()),daemon=True).start()
    return first.get(timeout=90)=="ready\n"

def run(exe,client,servers,name,n,b,trials):
    argv=[str(exe),name,str(n),str(b),str(trials)]
    with ExitStack() as stack:
        procs=[stack.enter_context(process(remote+argv+[str(i)])) for i,remote in enumerate(servers)]
        for p in procs:
            if not ready(p):
                raise RuntimeError("server failed before setup")
        out=sp.check_output(client+argv+["client"],text=True,timeout=620)
        records=[json.loads(line) for line in out.splitlines()]
        setup=records.pop(0)
        if name in ("Refresh","Slice","Slice-96"):
            setup["diagnostics"]=records.pop()
        servers=[]
        for i,p in enumerate(procs):
            trace=json.loads(p.communicate(timeout=20)[0])
            if p.returncode or len(trace["service"])!=trials+1:
                raise RuntimeError("incomplete server trace")
            setup[f"build{i}_ms"]=trace["setup_ms"]
            servers.append(trace["service"])
        if [r["round"] for r in records]!=list(range(-1,trials)):
            raise RuntimeError("incomplete client trace")
        for j,r in enumerate(records):
            for i in range(2):
                r[f"server{i}_ms"]=servers[i][j]
        return setup,records

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("bindir",type=Path,nargs="?")
    parser.add_argument("out",type=Path)
    parser.add_argument("--smoke",action="store_true")
    parser.add_argument("--slice",action="store_true",help="one layout and four matched baselines")
    parser.add_argument("--refresh",action="store_true",help="long horizon, 512 attempts")
    parser.add_argument("--shift",action="store_true",help="One-use bank comparison, custom image required")
    parser.add_argument("--sweep",action="store_true",help="Compare Direct and TAPIR-MT at six rates")
    parser.add_argument("--skip-dpf",action="store_true")
    parser.add_argument("--docker",metavar="IMAGE",help="Use three isolated Docker containers instead of local namespaces")
    parser.add_argument("--compact",action="store_true",help="2 GiB profile, omits Colombo-MT at 2^20 and uses 256 long records")
    parser.add_argument("--trials",type=int)
    args=parser.parse_args()
    if not args.docker and not args.bindir:
        parser.error("specify a local binary directory or --docker IMAGE")
    if args.smoke and args.sweep:
        parser.error("--sweep requires the full-size database")
    trials=args.trials if args.trials is not None else (2 if args.smoke else 31)
    if args.refresh or args.slice:
        if (args.refresh and args.slice) or args.shift or args.smoke or args.sweep:
            parser.error("long benchmarks run separately")
        trials=args.trials or 511
        if trials>511: parser.error("epoch limit 512 including warmup")
    if not 1<=trials<=10000:
        parser.error("need 1..10000 trials")
    if args.shift and (args.sweep or trials>128):
        parser.error("shift requires at most 128 timed trials and no bandwidth sweep")
    args.out.mkdir(parents=True,exist_ok=False)
    os.environ.update(LC_ALL="C",GOMAXPROCS="1")
    signal.signal(signal.SIGTERM,lambda *_:exit(1))
    with ExitStack() as stack:
        if args.docker:
            from containers import docker_topology
            links,client,servers,meta=docker_topology(stack,args)
            admin=links[0][0][0]
            executables={exe:"/opt/pir/"+exe for exe in BINS.values()}
        else:
            tmp=Path(stack.enter_context(tempfile.TemporaryDirectory(dir="/tmp")))
            tmp.chmod(0o755)
            executables={}
            for exe in {BINS[m] for _,_,_,m in plan(args.smoke,args.skip_dpf,args.compact,args.sweep,args.shift,args.shift,args.refresh,args.slice)}:
                if not (args.skip_dpf and exe=="dpf"):
                    if (args.refresh or args.slice) and exe=="shift": exe="extended"
                    shutil.copyfile(args.bindir/exe,tmp/exe)
                    (tmp/exe).chmod(0o755)
                    executables[exe]=tmp/exe
            ns=topology(stack)
            links=[[([],f"c{i}"),(r,"srv")] for i,r in enumerate(ns)]
            client,servers,admin,meta=DROP,[r+DROP for r in ns],[],{}
        meta.update(kernel=cmd(*admin,"uname","-rm"),cpu=re.search(r"model name\s*: (.+)",cmd(*admin,"cat","/proc/cpuinfo"))[1],
                    tc=cmd(*admin,"tc","-V"),iperf=cmd(*admin,"iperf3","--version").splitlines()[0],
                    trials=trials,smoke=args.smoke,skip_dpf=args.skip_dpf,compact=args.compact,sweep=args.sweep,shift=args.shift,rect=args.shift,refresh=args.refresh,slices=args.slice,profiles={})
        def writer(path,fields):
            f=stack.enter_context((args.out/path).open("x",newline=""))
            w=csv.DictWriter(f,fields,lineterminator="\n")
            w.writeheader()
            return w,f
        runs,rf=writer("trials.csv",COLUMNS)
        setups,sf=writer("setup.csv",SETUP)
        for profile,n,b,name in plan(args.smoke,args.skip_dpf,args.compact,args.sweep,args.shift,args.shift,args.refresh,args.slice):
            if profile not in meta["profiles"]:
                meta["profiles"][profile]=shape(links,profile,client,servers)
            rtt,rate={**PROFILES,**SWEEP}[profile]
            print(profile,n,b,name,flush=True)
            key="extended" if (args.refresh or args.slice) and name=="Shift" else BINS[name]
            setup,records=run(executables[key],client,servers,name,n,b,trials)
            if "diagnostics" in setup:
                meta["profiles"][profile][name.lower()+"_stats"]=setup.pop("diagnostics")
            base=dict(profile=profile,N=n,B=b,method=name)
            setups.writerow(dict(base,**setup))
            for record in records: # retain the warmup at -1
                runs.writerow(dict(base,rtt_ms=rtt,mbit=rate,**record))
            rf.flush()
            sf.flush()
            meta["profiles"][profile]["after"]=counters(links)
            (args.out/"network.json").write_text(json.dumps(meta,indent=2)+"\n")
        if args.docker:
            from containers import memory_report
            meta["docker"]["memory"]=memory_report(meta["docker"]["containers"])
            (args.out/"network.json").write_text(json.dumps(meta,indent=2)+"\n")

if __name__=="__main__":
    main()
