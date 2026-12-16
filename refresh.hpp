#pragma once
#include "shift.hpp"
#include <map>
#include <cmath>

// Two orientations, first-match slots, constrained resampling and a single
// authenticated lookup. For testing only. Fresh setup is required on abort.
namespace refresh {
using namespace shifted;
inline B sample(){B x;random_bytes(&x,16);return x;}
struct Params {
    const size_t d,a,b,limit;
    const Spec inner;
    const size_t up,m,w,tries;
    static size_t width(size_t t){
        size_t k=1;
        while(k*(k+1)/2<t)++k;
        return k;
    }
    Params(size_t n,size_t bytes,size_t attempts):
        d(dimension(n)),a(Spec(d,bytes).h),b(bytes),limit(attempts),
        inner(2*d*(a+1),b),up(inner.up+32*a),
        m(40*d),w(width(attempts)),tries(160*d){
        require(limit && limit<=d/2,"epoch size");
        times(n,b);
    }
    size_t index(size_t g,size_t r,size_t omit)const{
        return (g*d+r)*(a+1)+omit;
    }
    size_t cell(size_t g,size_t r,size_t c)const{
        return g?c*d+r:r*d+c;
    }
    size_t divergence(size_t u,size_t r)const{
        size_t j=a;
        for(size_t x=u^r;x>1;x>>=1)--j;
        return j;
    }
    size_t eval(Outer& tree,B s,size_t row,size_t start=0)const{
        for(size_t k=a-start;k;k--)s=tree.child(s,(row>>(k-1))&1);
        return s.x[0]&(d-1);
    }
};

struct Ticket {
    B key;
    Bytes mask; // primary parity or a complements for a backup
    size_t anchor=0,positive=0,birth=0;
};
struct Event {size_t slot,r,c;};
struct Pool {
    vector<Ticket> slots;
    vector<vector<Ticket>> reserves;
    vector<Event> log;
};
struct Stats {size_t planted=0,draws=0,duplicates=0,peak=0,search=0;};
class Client {
    Params p;
    Outer tree;
    Engine eng;
    Pool pool[2];
    std::map<size_t,Bytes> cache;
    size_t next=0,actual=0,logical=0;
    Secret st;
    Bytes mask;
    bool live=false,pending=false;
    Ticket make(const u8* db,size_t g,bool backup,size_t anchor=0){
        Ticket t{sample(),Bytes((backup?p.a:1)*p.b),anchor};
        vector<B> labels;
        tree.leaves(t.key,p.d,labels);
        Bytes total(p.b);
        for(size_t u=0;u<p.d;u++){
            size_t c=labels[u].x[0]&(p.d-1);
            const u8* x=db+p.cell(g,u,c)*p.b;
            addrow(total.data(),x,p.b);
            if(backup && u!=anchor)
                addrow(t.mask.data()+(p.divergence(u,anchor)-1)*p.b,x,p.b);
        }
        // For divergence j we keep the parity OUTSIDE the subtree whose
        // prefix is the first j bits of anchor. Bucket k contributes iff k<=j.
        if(backup){
            for(size_t j=1;j<p.a;j++)
                addrow(t.mask.data()+j*p.b,t.mask.data()+(j-1)*p.b,p.b);
        }else t.mask=std::move(total);
        return t;
    }
    bool replace_sibling(const Ticket& t,const Pool& group,size_t slot,size_t j,B& result){
        vector<Event> neg;
        for(size_t k=t.birth;k<group.log.size();k++){
            const auto& z=group.log[k];
            if(slot<z.slot && (z.r>>(p.a-j))==(t.anchor>>(p.a-j)) && z.r!=t.anchor)
                neg.push_back(z);
        }
        for(size_t count=0;count<p.tries;count++){
            ++stats.draws;
            B key=sample();
            if(p.eval(tree,key,t.anchor,j)!=t.positive)continue;
            bool ok=true;
            for(const auto& z:neg)if(p.eval(tree,key,z.r,j)==z.c){ok=false;break;}
            if(ok){result=key;return true;}
        }
        return false;
    }
public:
    Stats stats;
    explicit Client(Params x):p(x){}
    Client(const Client&)=delete;
    Client& operator=(const Client&)=delete;
    bool setup(const u8* src,size_t n,const u8* other,size_t m){
        live=false;pending=false;
        if(n!=p.d*p.d*p.b || n!=m || std::memcmp(src,other,n))return false;
        cache.clear();next=0;stats={};
        for(size_t g=0;g<2;g++){
            Pool& v=pool[g];v=Pool{};
            v.slots.reserve(p.m);
            for(size_t i=0;i<p.m;i++)v.slots.push_back(make(src,g,false));
            v.reserves.resize(p.d);
            for(size_t r=0;r<p.d;r++){
                auto& list=v.reserves[r];list.reserve(p.w);
                for(size_t k=0;k<p.w;k++)list.push_back(make(src,g,true,r));
            }
        }
        live=true;return true;
    }
    Pair query(size_t x){
        require(live && !pending && cache.size()<p.limit && x<p.d*p.d,"epoch ended");
        live=false;
        logical=x;
        if(cache.count(x)){
            ++stats.duplicates;
            while(cache.count(next))++next;
            x=next;
        }
        actual=x;
        const size_t u=x/p.d,v=x%p.d;
        const size_t g=pool[1].reserves[v].size()>pool[0].reserves[u].size();
        size_t r=g?v:u,c=g?u:v;
        auto& group=pool[g];
        auto& backups=group.reserves[r];
        require(!backups.empty(),"reserve bound");
        size_t slot=0;
        for(;slot<p.m;slot++){
            const auto& t=group.slots[slot];++stats.search;
            if(t.birth && t.anchor==r)continue; // positive is a different, already used cell
            if(p.eval(tree,t.key,r)==c)break;
        }
        if(slot==p.m)return {};
        auto& t=group.slots[slot];
        const size_t omit=t.birth?p.divergence(r,t.anchor):0;
        Bytes outer(32*p.a);
        random_bytes(outer.data()+16*p.a*(1-g),16*p.a);
        B path=t.key;
        for(size_t j=1;j<=p.a;j++){
            size_t bit=(r>>(p.a-j))&1;
            B sibling=tree.child(path,bit^1);
            if(j==omit){
                ++stats.planted;
                if(!replace_sibling(t,group,slot,j,sibling))return {};
            }
            put(outer.data()+16*(g*p.a+j-1),sibling);
            path=tree.child(path,bit);
        }
        auto start=t.mask.begin()+(omit?omit-1:0)*p.b;
        mask.assign(start,start+p.b);
        group.log.push_back({slot,r,c});
        t=std::move(backups.back());backups.pop_back();
        t.positive=c;t.birth=group.log.size();
        stats.peak=std::max(stats.peak,p.w-backups.size());
        auto q=generate(eng,p.inner,p.index(g,r,omit));
        st=std::move(q.client);
        for(auto& k:q.q)k.insert(k.end(),outer.begin(),outer.end());
        pending=true;
        return std::move(q.q);
    }
    Bytes recover(const Pair& reply){
        require(pending,"no outstanding request");pending=false;
        Bytes y=finish(eng,p.inner,st,reply);
        if(y.empty())return {};
        addrow(y.data(),mask.data(),p.b);
        cache.emplace(actual,std::move(y));
        live=true;
        return cache.at(logical);
    }
};
struct Server {
    Params p;
    Engine eng;
    Outer tree;
    explicit Server(Params x):p(x){}
    Bytes candidates(const Bytes& db,const Bytes& q,size_t* probes=nullptr){
        require(db.size()==p.d*p.d*p.b && q.size()==p.up,"size");
        Bytes y(p.inner.k*p.b);
        vector<B> labels;
        for(size_t g=0;g<2;g++){
            const u8* w=q.data()+p.inner.up+16*g*p.a;
            for(size_t j=1;j<=p.a;j++){
                const size_t width=p.d>>j;
                tree.leaves(get<2>(w+16*(j-1)),width,labels);
                Bytes parity(p.b);
                for(size_t v=0;v<p.d/width;v++){
                    std::fill(parity.begin(),parity.end(),0);
                    for(size_t z=0;z<width;z++){
                        size_t row=(v^1)*width+z,col=labels[z].x[0]&(p.d-1);
                        addrow(parity.data(),db.data()+p.cell(g,row,col)*p.b,p.b);
                        if(probes)++*probes;
                    }
                    for(size_t z=0;z<width;z++){
                        size_t t=v*width+z;
                        std::memcpy(y.data()+p.index(g,t,j)*p.b,parity.data(),p.b);
                        addrow(y.data()+p.index(g,t,0)*p.b,parity.data(),p.b);
                    }
                }
            }
            for(size_t t=0;t<p.d;t++)for(size_t j=1;j<=p.a;j++)
                addrow(y.data()+p.index(g,t,j)*p.b,y.data()+p.index(g,t,0)*p.b,p.b);
        }
        return y;
    }
    Bytes answer(const Bytes& db,int side,const Bytes& q){
        auto y=candidates(db,q);
        return respond(eng,p.inner,y,{},side,Bytes(q.begin(),q.begin()+p.inner.up));
    }
};
}
