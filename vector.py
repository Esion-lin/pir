"""Independent raw-mode test vector for the paper. Fixed inputs for testing only.
Requires Python 3 and an openssl binary. No third-party Python packages.
"""
import subprocess
from functools import lru_cache
from operator import xor
from functools import reduce

def le(x,n=16):
    return x.to_bytes(n,'little')

def val(s):
    return int.from_bytes(s,'little')

@lru_cache(maxsize=None)
def H(j,x):
    result=subprocess.run(['openssl','enc','-aes-128-ecb','-e','-K',le(j).hex(),
                           '-nopad','-nosalt'],input=le(x),stdout=subprocess.PIPE,
                          check=True).stdout
    assert len(result)==16
    return val(result)^x

def split(node):
    x,_=node
    return [(H(j,x),(H(2,x)>>j)&1) for j in (0,1)]

def step(node,d,c,w):
    s,t=split(node)[d]
    return s^(c*node[1]), t^(w[d]*node[1])

def mul(a,b):
    out=0
    while b:
        if b&1:out^=a
        b>>=1
        a<<=1
        if a>>128:a^=(1<<128)|0x87
    return out

def generate(roots,path):
    nodes=[(roots[p],p) for p in range(2)]
    corrections=[]
    flags=0
    for ell,b in enumerate(path):
        a,z=map(split,nodes)
        c=a[1-b][0]^z[1-b][0]
        w=[a[d][1]^z[d][1]^(b==d) for d in range(2)]
        corrections.append((c,w))
        flags|=(w[0]+2*w[1])<<(2*ell)
        nodes=[step(n,b,c,w) for n in nodes]
    common=b''.join(le(c) for c,w in corrections)+le(flags,(2*len(path)+7)//8)
    return common,nodes

def expand(p,root,q,h):
    level=[(root,p)]
    flags=val(q[16*h:])
    for ell in range(h):
        c=val(q[16*ell:16*(ell+1)])
        w=[(flags>>(2*ell+d))&1 for d in range(2)]
        level=[step(x,d,c,w) for x in level for d in range(2)]
    return level

def report():
    roots=[val(bytes(range(j,j+16))) for j in (0,16)]
    path=(1,0)
    db=[val(x) for x in (b'cat',b'dog',b'owl')]
    q,nodes=generate(roots,path)
    print('c1',q[:16].hex())
    print('c2',q[16:32].hex())
    print('flags',q[32:].hex())
    y=t=a=0
    for p in range(2):
        level=expand(p,roots[p],q,len(path))
        assert level[2]==nodes[p]
        print('leaf'+str(p),le(nodes[p][0]).hex())
        print('bits'+str(p),''.join(str(b) for s,b in level[:3]))
        u=reduce(xor,(x*b for x,(s,b) in zip(db,level)))
        v=reduce(xor,(mul(x,H(3,s)) for x,(s,b) in zip(db,level)))
        print('reply'+str(p),(le(u,3)+le(v)).hex())
        y^=u
        t^=v
        a^=H(3,nodes[p][0])
    assert y==db[2] and t==mul(y,a)
    print('A',le(a).hex())
    print('T',le(t).hex())
    print('Y',le(y,3).hex())

if __name__=='__main__':
    report()
