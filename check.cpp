#include "active.hpp"
#include <random>
#include <iostream>
using namespace leaf;
// Independent path-by-path evaluation, no batched leaf traversal.
static Node at(Engine& engine,Spec p,const Bytes& q,size_t which,int b,size_t i) {
    auto key=q.data()+which*p.base;
    Node a{get<2>(key),bool(b)};
    for(size_t depth=0;depth<p.h;depth++){
        int dir=(i>>(p.h-1-depth))&1;
        Node v=engine.split(a)[dir];
        if(a.t){
            v.seed=v.seed^get<2>(key+16*(depth+1));
            v.t^=(key[(p.h+1)*16+depth/4]>>(2*(depth%4)+dir))&1;
        }
        a=v;
    }
    return a;
}
static Bytes reference(Engine& e,Spec p,const Bytes& q,int side,const Bytes& db){
    Bytes a(p.down);B tag{};
    for(size_t i=0;i<p.k;i++){
        auto x=at(e,p,q,0,side,i),z=p.kind==Twin?at(e,p,q,1,side,i):x;
        auto row=db.data()+p.b*i;
        if(x.t)for(size_t j=0;j<p.b;j++)a[j]^=row[j];
        Digest d{};if(p.cached||p.live){d=sha(row,p.b);row=d.data();}
        size_t len=(p.cached||p.live)?32:p.b;
        Perm aes(z.seed);
        for(size_t j=0;j<p.m;j++){
            B f{},c{{j,0}},w{};
            if(p.m>2)aes.run(&c,&f,1);else f=e.eval(3+int(j),z.seed);
            if(p.extra&&z.t)f=f^get<2>(q.data()+p.up-p.extra+16*j);
            memcpy(&w,row+j*16,std::min<size_t>(16,len-16*j));
            tag=tag^mul(f,w);
        }
    }
    put(a.data()+p.b,tag);return a;
}
int main(){
    Engine e;B zero{},a{},expected{{0x3b2c8aefd44be966ULL,0x2e2b34ca59fa4c88ULL}};
    Perm aes(zero);aes.run(&zero,&a,1);require(a==expected,"AES zero block");
    std::mt19937_64 rng(121516);
    size_t ok=0,changes=0,malformed=0,refs=0;
    auto test=[&](size_t k,size_t b,int style,bool ref){
        Bytes db(k*b);for(auto& x:db)x=style==0?0:style==1?255:u8(rng());
        auto h=prepare(db,b);
        db.back()^=1;h[k-1]=sha(db.data()+b*(k-1),b);
        require(h==prepare(db,b),"updated snapshot");
        for(size_t i:{size_t(0),k/2,k-1})for(int method:{0,1,2,3})for(Policy policy:{Original,Snapshot,OnDemand}){
            bool packed=method==3;Spec p(k,b,packed?Fused:Kind(method),policy);Keys q=packed?packed_query(e,p,i):generate(e,p,i);
            if(packed){
                vector<B> u[2];
                for(int s=0;s<2;s++)u[s]=selectors(e,p.k,s,Bytes(q.q[s].begin()+p.up,q.q[s].end()));
                for(size_t j=0;j<u[0].size();j++){
                    B target{};if(j==i/128)target.x[(i/64)%2]=u64(1)<<(i%64);
                    require((u[0][j]^u[1][j])==target,"packed vector");
                }
            }
            Pair replies;
            for(int s=0;s<2;s++){
                require(q.q[s].size()==p.up+(packed?packed_size(p.k):0),"key size");
                replies[s]=packed?packed_respond(e,p,db,h,s,q.q[s]):respond(e,p,db,h,s,q.q[s]);
                require(replies[s].size()==p.down,"answer size");
                if(ref&&!packed){
                    auto v=reference(e,p,q.q[s],s,db);
                    require(v==replies[s],"scalar response");
                    refs++;
                }
            }
            auto y=finish(e,p,q.client,replies);
            require(y.size()==p.b&&!memcmp(y.data(),db.data()+i*b,b),"retrieve");ok++;
            for(int s=0;s<2;s++)for(int j=0;j<6;j++){
                Pair alt=replies;auto& x=alt[s];
                if(j<3){
                    if(j!=1)x[rng()%p.b]^=u8(1u<<(rng()%8));
                    if(j!=0)x[p.b+rng()%16]^=u8(1u<<(rng()%8));
                    changes++;
                }else{
                    if(j==3)x.clear();else if(j==4)x.push_back(0);else x.pop_back();
                    malformed++;
                }
                require(finish(e,p,q.client,alt).empty(),"rejection");
            }
        }
    };
    for(size_t k:{1,2,3,7,16,31})for(size_t b:{1,15,16,17,31,32,33,47,48,49,127,256})
        for(int style=0;style<3;style++)test(k,b,style,true);
    for(size_t k:{1023,1024,1025,2049,4096})test(k,32,2,true);
    for(size_t b:{8191,8192,8193,16384,65553})test(3,b,2,true);
    test(2,1048576,2,false);
    std::cout<<"AES known answer passed, honest "<<ok<<", altered "<<changes<<", malformed "<<malformed<<", matched scalar replies "<<refs<<"\n";
}
