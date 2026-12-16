"""Docker CLI orchestration. The two isolated bridges each have two endpoints."""
import json
import subprocess as sp
import uuid


def docker(*args):
    return sp.check_output(["docker",*args], text=True, timeout=90).strip()


def memory_report(nodes):
    report=[]
    for node in nodes:
        log=docker("exec",node,"sh","-ec",
                   'cd /sys/fs/cgroup; for f in memory.peak memory.swap.peak memory.max memory.swap.max; '
                   'do if test -f "$f"; then echo "$f $(cat "$f")"; fi; done; '
                   'if test -f memory.events; then cat memory.events; fi')
        report.append(dict(line.split() for line in log.splitlines()))
    return report


def docker_topology(stack,args):
    prefix="directpir-"+uuid.uuid4().hex[:10]
    networks=[prefix+"-net"+str(i) for i in range(2)]
    nodes=[prefix+"-"+role for role in ("client","s0","s1")]
    image=docker("image","inspect","--format","{{.Id}}",args.docker)
    meta={"docker":{"engine":docker("version","--format","{{.Server.Version}}"),
                    "image":image, "tag":args.docker, "containers":nodes,
                    "networks":networks, "gomaxprocs":1,
                    "memory_limits_mib":[]}}
    for i,net in enumerate(networks):
        ident=docker("network","create","--internal","--subnet",f"10.83.{i}.0/29",net)
        stack.callback(docker,"network","rm",ident)
    for j,node in enumerate(nodes):
        i=max(j-1,0)
        flags=[]
        if args.compact:
            mb=620 if j else 384
            meta["docker"]["memory_limits_mib"].append(mb)
            flags=["--memory",f"{mb}m","--memory-swap",f"{mb}m",
                   "-e","GOMEMLIMIT="+("460MiB" if j else "300MiB")]
        ident=docker("run","--pull=never","-d","--name",node,"--read-only",
                     "--tmpfs","/tmp:size=16m,noexec,nosuid","--cap-drop=ALL",
                     "--cap-add=NET_ADMIN","--cap-add=NET_RAW","--security-opt","no-new-privileges",
                     "--network",networks[i],"--ip",f"10.83.{i}.{2 if j else 3}",
                     "-e","GOMAXPROCS=1",*flags,image)
        stack.callback(docker,"rm","-f",ident)
    docker("network","connect","--ip","10.83.1.3",networks[1],nodes[0])
    links=[]
    for i,server in enumerate(nodes[1:]):
        link=[]
        for node,host in [(nodes[0],3),(server,2)]:
            interfaces=json.loads(docker("exec",node,"ip","-j","-4","addr","show"))
            dev,=[nic["ifname"] for nic in interfaces if any(
                v["local"]==f"10.83.{i}.{host}" for v in nic.get("addr_info",[]))]
            docker("exec",node,"ethtool","-K",dev,"tso","off","gso","off","gro","off")
            link.append((["docker","exec",node],dev))
        links.append(link)
    tools=docker("exec",nodes[0],"cat","toolchain.txt")
    (args.out/"toolchain.txt").write_text(tools+"\n",encoding="utf-8")
    prefixes=[["docker","exec","--user","65534:65534",node] for node in nodes]
    return links,prefixes[0],prefixes[1:],meta
