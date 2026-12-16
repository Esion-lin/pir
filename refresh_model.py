"""Small exact checks of the distribution and routing lemmas. No crypto assumptions tested."""
import itertools as it
from collections import Counter
from math import comb
import random


def stationary():
    # d=3, C=2, M=2. Count all possible initial tables and all fresh
    # conditioned replacement vectors, including a cavity for misses.
    labels = list(it.product(range(2), repeat=3))
    tables = list(it.product(labels, repeat=2))
    cells = list(it.product(range(3),range(2)))
    history_count = 0
    for queries in it.permutations(cells, 3):
        states = Counter({(table, ()): 1 for table in tables})
        for r,c in queries:
            new = Counter()
            for (table, outputs), mass in states.items():
                match = next((j for j,v in enumerate(table) if v[r]==c),None)
                if match is None:
                    # Only the proof process continues on miss. Emit a
                    # fresh vector and leave the underlying table alone.
                    for obs in it.product(range(2),repeat=2):
                        new[(table,outputs+(obs,))]+=mass
                    continue
                hit = table[match]
                obs = hit[:r]+hit[r+1:]
                for v in labels:
                    if v[r]!=c: continue
                    rest = list(table)
                    rest[match]=v
                    new[(tuple(rest), outputs+(obs,))] += mass
            totals = Counter()
            for (table,outputs),mass in new.items(): totals[outputs]+=mass
            # The complete process, including the dummy steps on miss,
            # has uniform joint law on tables and off-target labels.
            k = len(outputs)
            assert len(totals)==4**k
            assert set(totals.values())=={64}
            assert len(new)==64*4**k and set(new.values())=={1}
            states=new
            history_count+=len(totals)
    return history_count


def routing():
    # Exact worst load over ordered sequences of up to four distinct cells
    # in the two-orientation grid. Rerouting a repeat uses an unused cell.
    n=4
    peak=0
    for seq in it.permutations(range(n*n),4):
        a=[0]*(2*n)
        for i,x in enumerate(seq,1):
            r,c=divmod(x,n)
            j=min((r,n+c),key=a.__getitem__)
            a[j]+=1
            assert a[j]*(a[j]+1)//2<=i
            peak=max(peak,a[j])
    return peak


def mul(x,y):
    # GF(64) modulo x^6 + x + 1.
    z=0
    while y:
        if y&1:z^=x
        x<<=1
        if x&64:x^=67
        y>>=1
    return z


def polynomial_layouts():
    # Tiny instance of the unbenchmarked public routing construction.
    # Horner evaluation is used only to check ranks and expansion, not timing.
    d,k,limit=8,8,4
    rng=random.Random(3819)
    adjacent=[0]*(d*d)
    assert sorted(mul(2,x) for x in range(64))==list(range(64))
    for g in range(k):
        coeff=[rng.randrange(64) for _ in range(d)]
        counts=Counter()
        mapped=set()
        for x in range(d*d):
            value=0
            for a in coeff:value=mul(value,x)^a
            r=value%8
            c=x%d
            slot=(r,c*d+counts[r,c])
            assert slot not in mapped
            mapped.add(slot)
            counts[r,c]+=1
            adjacent[x]|=1<<(g*d+r)
    for q in range(1,limit+1):
        for subset in it.combinations(adjacent,q):
            mask=0
            for x in subset:mask|=x
            assert bin(mask).count("1")>=2*q
    return sum(comb(d*d,j) for j in range(1,limit+1))


if __name__=="__main__":
    if not __debug__:raise SystemExit("use Python without -O")
    print("virtual prefixes",stationary(),"peak",routing(),"layout subsets",polynomial_layouts())
