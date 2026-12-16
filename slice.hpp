#pragma once
#include "refresh.hpp"

// One-layout refresh. The backup table is independent of the future anchor.
// Rows use most significant bit first. Columns use low seed bits throughout.
namespace slice {
using namespace shifted;
using refresh::Event;
using refresh::Ticket;
struct Config {
    const size_t d,a,b,limit;
    const Spec inner;
    const size_t up,m,tries;
    Config(size_t n,size_t bytes,size_t count,size_t factor=40):
        d(dimension(n)),a(Spec(d,bytes).h),b(bytes),limit(count),
        inner(d*(a+1),b),up(inner.up+16*a),m(factor*d),tries(160*d){
        require(count && count<=d/2 && (factor==40||factor==96),"slice epoch");
        times(n,b);
    }
    size_t index(size_t r,size_t j)const{return r*(a+1)+j;}
    size_t bit_at(size_t r,size_t j)const{return (r>>(a-j))&1;}
    size_t divergence(size_t r,size_t v)const{
        require(r!=v,"anchor is not a fresh physical match");
        size_t j=1;
        while(bit_at(r,j)==bit_at(v,j))++j;
        return j;
    }
    size_t eval(Outer& tree,B key,size_t row,size_t start=0)const{
        for(size_t j=start+1;j<=a;j++)key=tree.child(key,bit_at(row,j));
        return key.x[0]&(d-1);
    }
};
inline void plus(u8* dst,const u8* src,size_t n){
    if(n==32)addrow(dst,src,32);
    else addrow(dst,src,n);
}

// Destructive pair reductions, from the least significant bit upward.
// out[0] = total. out[j] = XOR of rows whose j-th bit is 1.
// Input is a 2^height by b row-major matrix, output starts at zero.
inline void moments(u8* values,size_t height,size_t b,u8* out){
    for(size_t k=height;k;k--){
        u8* one=out+k*b;
        for(size_t u=0;u<(size_t(1)<<(k-1));u++){
            const u8* left=values+2*u*b;
            const u8* right=left+b;
            plus(one,right,b);
            if(u)std::memcpy(values+u*b,left,b);
            plus(values+u*b,right,b);
        }
    }
    std::memcpy(out,values,b);
}
inline void pick(u8* dst,const u8* table,size_t bit,size_t want,size_t b){
    plus(dst,table+bit*b,b);
    if(!want)plus(dst,table,b);
}

struct Counters {
    size_t planted=0,draws=0,duplicates=0,search=0,negative=0;
};

// Expand across independent primary roots. Each recursion level holds one
// vector of child seeds. The same public permutations are used by Outer.
struct Batch {
    Perm aes[2]={Perm(B{{5,0}}),Perm(B{{6,0}})};
    vector<vector<B>> scratch;
    explicit Batch(size_t a):scratch(a,vector<B>(512)){}
    void accumulate(const Config& p,const u8* db,const B* keys,size_t n,
                    Ticket* tickets,size_t level=0,size_t row=0){
        if(level==p.a){
            const u8* base=db+row*p.d*p.b;
            for(size_t i=0;i<n;i++)
                plus(tickets[i].mask.data(),base+(keys[i].x[0]&(p.d-1))*p.b,p.b);
            return;
        }
        auto child=scratch[level].data();
        for(size_t b=0;b<2;b++){
            aes[b].run(keys,child,n);
            for(size_t i=0;i<n;i++)child[i]=child[i]^keys[i];
            accumulate(p,db,child,n,tickets,level+1,2*row+b);
        }
    }
};

class Client {
    Config p;
    Engine engine;
    Outer tree;
    vector<Ticket> primary,spares;
    vector<Event> log;
    std::map<size_t,Bytes> cache;
    size_t next=0,actual=0,logical=0;
    Secret state;
    Bytes mask;
    bool live=false,pending=false;
    bool resample(const Ticket& t,size_t slot,size_t j,B& output){
        vector<Event> neg;
        for(size_t k=t.birth;k<log.size();k++){
            auto z=log[k];
            if(slot<z.slot && (z.r>>(p.a-j))==(t.anchor>>(p.a-j)) && z.r!=t.anchor)
                neg.push_back(z);
        }
        stats.negative+=neg.size();
        for(size_t n=0;n<p.tries;n++){
            ++stats.draws;
            B seed=refresh::sample();
            if(p.eval(tree,seed,t.anchor,j)!=t.positive)continue;
            bool ok=true;
            for(const auto& z:neg)if(p.eval(tree,seed,z.r,j)==z.c){ok=false;break;}
            if(ok){output=seed;return true;}
        }
        return false;
    }
public:
    Counters stats;
    explicit Client(Config config):p(config){}
    Client(const Client&)=delete;
    Client& operator=(const Client&)=delete;
    size_t remaining()const{return spares.size();}
    bool setup(const u8* src,size_t n,const u8* other,size_t m){
        live=false;pending=false;
        if(n!=p.d*p.d*p.b || n!=m || std::memcmp(src,other,n))return false;
        primary.clear();spares.clear();cache.clear();log.clear();next=0;stats={};
        primary.reserve(p.m);spares.reserve(p.limit);log.reserve(p.limit);
        Batch batch(p.a);
        vector<B> keys(512);
        for(size_t off=0;off<p.m;off+=keys.size()){
            size_t k=std::min(keys.size(),p.m-off);
            random_bytes(keys.data(),k*sizeof(B));
            for(size_t i=0;i<k;i++)primary.push_back({keys[i],Bytes(p.b)});
            batch.accumulate(p,src,keys.data(),k,primary.data()+off);
        }
        vector<B> labels;
        Bytes values(p.d*p.b);
        for(size_t i=0;i<p.limit;i++){
            Ticket t{refresh::sample(),Bytes((p.a+1)*p.b)};
            tree.leaves(t.key,p.d,labels);
            for(size_t r=0;r<p.d;r++){
                size_t c=labels[r].x[0]&(p.d-1);
                std::memcpy(values.data()+r*p.b,src+(r*p.d+c)*p.b,p.b);
            }
            moments(values.data(),p.a,p.b,t.mask.data());
            spares.push_back(std::move(t));
        }
        live=true;
        return true;
    }
    Pair query(size_t x){
        require(live && !pending && !spares.empty() && x<p.d*p.d,"epoch ended");
        live=false;
        logical=x;
        if(cache.count(x)){
            ++stats.duplicates;
            while(cache.count(next))++next;
            x=next;
        }
        actual=x;
        size_t r=x/p.d,c=x%p.d,slot=0;
        for(;slot<p.m;++slot){
            const auto& t=primary[slot];++stats.search;
            if(t.birth && t.anchor==r)continue;
            if(p.eval(tree,t.key,r)==c)break;
        }
        if(slot==p.m)return {};
        auto& t=primary[slot];
        size_t j=t.birth?p.divergence(r,t.anchor):0;
        mask.assign(p.b,0);
        if(j)pick(mask.data(),t.mask.data(),j,p.bit_at(r,j),p.b);
        else mask=t.mask;
        Bytes w(16*p.a);
        B path=t.key;
        for(size_t k=1;k<=p.a;k++){
            size_t bit=p.bit_at(r,k);
            B sibling=tree.child(path,bit^1);
            if(k==j){
                ++stats.planted;
                if(!resample(t,slot,j,sibling))return {};
            }
            put(w.data()+16*(k-1),sibling);
            path=tree.child(path,bit);
        }
        log.push_back({slot,r,c});
        t=std::move(spares.back());spares.pop_back();
        t.anchor=r;t.positive=c;t.birth=log.size();
        auto q=generate(engine,p.inner,p.index(r,j));
        state=std::move(q.client);
        for(auto& k:q.q)k.insert(k.end(),w.begin(),w.end());
        pending=true;
        return std::move(q.q);
    }
    Bytes recover(const Pair& replies){
        require(pending,"no outstanding query");pending=false;
        auto y=finish(engine,p.inner,state,replies);
        if(y.empty())return {};
        plus(y.data(),mask.data(),p.b);
        cache.emplace(actual,std::move(y));
        live=true;
        return cache.at(logical);
    }
};

struct Server {
    Config p;
    Engine engine;
    Outer tree;
    explicit Server(Config config):p(config){}
    Bytes candidates(const Bytes& db,const Bytes& q,size_t* probes=nullptr){
        require(q.size()==p.up && db.size()==p.d*p.d*p.b,"message size");
        const u8* w=q.data()+p.inner.up;
        vector<B> labels;
        Bytes values(p.d*p.b/2),prefix(2*p.d*p.b),delta(2*p.d*p.b);
        vector<Bytes> tables(p.a+1);
        for(size_t k=1;k<=p.a;k++){
            const size_t width=p.d>>k,stride=(p.a-k+1)*p.b;
            tree.leaves(get<2>(w+16*(k-1)),width,labels);
            tables[k].resize((p.d/width)*stride);
            for(size_t v=0;v<p.d/width;v++){
                u8* bucket=tables[k].data()+v*stride;
                for(size_t z=0;z<width;z++){
                    size_t row=(v^1)*width+z,col=labels[z].x[0]&(p.d-1);
                    std::memcpy(values.data()+z*p.b,db.data()+(row*p.d+col)*p.b,p.b);
                    if(probes)++*probes;
                }
                moments(values.data(),p.a-k,p.b,bucket);
                const size_t node=(size_t(1)<<k)+v;
                u8* sum=prefix.data()+node*p.b;
                std::memcpy(sum,prefix.data()+(node/2)*p.b,p.b);
                plus(sum,bucket,p.b);
                // delta = prefix sum XOR earlier siblings restricted to bit k.
                u8* change=delta.data()+node*p.b;
                std::memcpy(change,sum,p.b);
                for(size_t i=1;i<k;i++){
                    const size_t past=v>>(k-i);
                    const u8* tab=tables[i].data()+past*(p.a-i+1)*p.b;
                    pick(change,tab,k-i,v&1,p.b);
                }
            }
        }
        Bytes result(p.inner.k*p.b);
        for(size_t r=0;r<p.d;r++){
            auto total=prefix.data()+(p.d+r)*p.b;
            for(size_t j=0;j<=p.a;j++){
                auto dst=result.data()+p.index(r,j)*p.b;
                std::memcpy(dst,total,p.b);
                if(j)plus(dst,delta.data()+((p.d+r)>>(p.a-j))*p.b,p.b);
            }
        }
        return result;
    }
    Bytes answer(const Bytes& db,int side,const Bytes& q){
        auto y=candidates(db,q);
        return respond(engine,p.inner,y,{},side,Bytes(q.begin(),q.begin()+p.inner.up));
    }
};
}
