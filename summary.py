"""Verify the charged sizes, paired schedules and report measured latency."""
import csv,math,sys,os,glob,statistics as st
from collections import defaultdict
base=sys.argv[1] if len(sys.argv)>1 else 'results'
def q(k):
    h=(k-1).bit_length()
    return 16*(h+1)+(h+3)//4
def sizes(k,b,method):
    if method=='Norm':
        m=(b+23)//24
        return 2*k*(16+(max(1,(m-1).bit_length())+7)//8),48*(1+m)
    method=method.replace("Fresh","Cached")
    z=q(k)
    if method in ('Fused','Twin','PackedTwin'):
        z+=16*((b+15)//16)
    if method=='Twin':z+=q(k)
    if method in ('PackedTwin','CachedPacked'):z+=q((k+127)//128)+16
    if method in ('CachedFixed','CachedPacked'):z+=32
    return 2*z,2*(b+16)
def percentile(seq,p):
    return sorted(seq)[math.ceil(len(seq)*p)-1]
def median(rows,key):
    return st.median([float(z[key]) for z in rows])
def save(name,header,rows):
    with open(os.path.join(base,name),'w',newline='') as f:
        w=csv.writer(f,lineterminator='\n');w.writerow(header.split(','))
        for row in rows:w.writerow([round(v,6) if isinstance(v,float) else v for v in row])
out=[];pairs=[];comparison=[]
points=sorted(glob.glob(os.path.join(base,'point-*.csv')),key=lambda x:tuple(map(int,os.path.basename(x)[6:-4].split('-')[::-1])))
assert len(points)==8
for path in points:
    with open(path) as f:rows=list(csv.DictReader(f))
    names=['Direct','Fused','Twin','PackedTwin']
    k,b=map(int,[rows[0]['K'],rows[0]['B']])
    if b>32:names+=['Cached','CachedFixed','CachedPacked','Fresh','FreshFixed','FreshPacked','Norm']
    table=defaultdict(list)
    for i,z in enumerate(rows):
        m=z['method'];r=int(z['round'])
        assert (int(z['K']),int(z['B']))==(k,b)
        assert r==i//len(names) and m==names[(r+i%len(names))%len(names)]
        assert (int(z['up']),int(z['down']))==sizes(k,b,m)
        assert 0<=int(z['index'])<k and float(z['elapsed_ms'])>0
        table[m].append(z)
    assert len(table)==len(names)
    for m in names:
        a=table[m];u,d=sizes(k,b,m)
        assert [z['index'] for z in a]==[z['index'] for z in table['Direct']]
        srv=[float(z['server%d_ms'%s]) for z in a for s in [0,1]]
        setup=[float(a[0]['setup%d_ms'%s]) for s in [0,1]]
        times=[float(z['elapsed_ms']) for z in a]
        extra=32*k if m.startswith('Cached') else ((d//2-b)*k if m=='Norm' else 0)
        out.append([k,b,m,len(a),u,d,u+d,extra,*setup,median(a,'query_ms'),st.median(srv),median(a,'verify_ms'),st.median(times),percentile(times,.95)])
        if m!='Direct':
            choice={'CachedFixed':'Cached','CachedPacked':'Cached','Norm':'Cached','FreshFixed':'Fresh','FreshPacked':'Fresh','Cached':'Cached','Fresh':'Fresh'}.get(m,'Direct')
            if choice==m:
                m="Direct"
                times=[float(z["elapsed_ms"]) for z in table[m]]
                u,d=sizes(k,b,m)
            base_t=[float(z['elapsed_ms']) for z in table[choice]]
            pairs.append([k,b,choice,m,100*(1-sum(sizes(k,b,choice))/(u+d)),100*(1-st.median(base_t)/st.median(times)),sum(x<y for x,y in zip(base_t,times)),len(a)])
    if b==32:
        pub={2**18:1.43,2**20:1.56,2**22:1.69,2**24:1.83}[k]
        direct=sum(sizes(k,b,'Direct'))
        comparison.append([k,pub,direct,100*(1-direct/(1024*pub))])
save('summary.csv','K,B,method,trials,up,down,total,extra_storage_per_replica,setup0_ms,setup1_ms,query_ms,server_ms,verify_ms,p50_ms,p95_ms',out)
save('comparisons.csv','K,B,choice,control,saved_percent,median_reduction_percent,paired_faster,trials',pairs)
save('literature.csv','K,TAPIR_Table1_APIR_DPF_KiB,Direct_B,approx_saved_percent',comparison)
print(len(points),'points,',sum(r[3] for r in out),'validated measurements')
