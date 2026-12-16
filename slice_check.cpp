#include "slice.hpp"
#include <iostream>
using namespace slice;

// Literal definition, deliberately not using moments() or prefix corrections.
static void oracle(const slice::Config& p,const Bytes& db,const Bytes& q,const Bytes& y){
    Outer tree;
    for(size_t t=0;t<p.d;t++){
        Bytes direct((p.a+1)*p.b);
        for(size_t u=0;u<p.d;u++)if(u!=t){
            size_t k=1;
            while((u>>(p.a-k))==(t>>(p.a-k)))++k;
            auto seed=get<2>(q.data()+p.inner.up+16*(k-1));
            for(size_t i=p.a-k;i;i--)seed=tree.child(seed,(u>>(i-1))&1);
            size_t c=seed.x[0]%p.d;
            const u8* x=db.data()+(u*p.d+c)*p.b;
            for(size_t j=0;j<=p.a;j++)if(!j || (((u^t)>>(p.a-j))&1)==0)
                addrow(direct.data()+j*p.b,x,p.b);
        }
        require(std::equal(direct.begin(),direct.end(),y.begin()+p.index(t,0)*p.b),"literal candidates");
    }
}

// Test every ordered pair of target and anchor rows with an independently
// changed sibling. The candidate for this j must ignore the entire sibling.
static size_t cross(const slice::Config& p,const Bytes& db){
    Outer tree;
    slice::Server srv(p);
    B root=refresh::sample();
    vector<B> labels;
    tree.leaves(root,p.d,labels);
    Bytes rows(p.d*p.b),tab((p.a+1)*p.b);
    for(size_t r=0;r<p.d;r++)
        std::memcpy(rows.data()+r*p.b,db.data()+(r*p.d+labels[r].x[0]%p.d)*p.b,p.b);
    moments(rows.data(),p.a,p.b,tab.data());
    for(size_t r=0;r<p.d;r++){
        Bytes msg(p.up);
        B s=root;
        for(size_t k=1;k<=p.a;k++){
            put(msg.data()+p.inner.up+16*(k-1),tree.child(s,p.bit_at(r,k)^1));
            s=tree.child(s,p.bit_at(r,k));
        }
        for(size_t v=0;v<p.d;v++)if(v!=r){
            size_t j=p.divergence(r,v);
            Bytes altered=msg;
            put(altered.data()+p.inner.up+16*(j-1),refresh::sample());
            auto y=srv.candidates(db,altered);
            Bytes actual(p.b);
            pick(actual.data(),tab.data(),j,p.bit_at(r,j),p.b);
            addrow(actual.data(),y.data()+p.index(r,j)*p.b,p.b);
            const u8* want=db.data()+(r*p.d+labels[r].x[0]%p.d)*p.b;
            require(std::equal(actual.begin(),actual.end(),want),"changed sibling");
        }
    }
    return p.d*(p.d-1);
}
int main(){
    size_t ok=0,stops=0,rejects=0,reused=0,duplicates=0,checked=0,pairs=0,negative=0;
    for(size_t d:{8,16,32,64})for(size_t b:{1,16,17,32,49}){
        Bytes db(d*d*b);random_bytes(db.data(),db.size());
        if(d<=32)pairs+=cross(slice::Config(d*d,b,d/2),db);
        for(size_t factor:{40,96}){
            slice::Config p(d*d,b,d/2,factor);
            slice::Client client(p);
            slice::Server s0(p),s1(p);
            auto bad=db;bad.at(0)^=1;
            require(!client.setup(db.data(),db.size(),bad.data(),bad.size()),"setup");
            for(size_t mode=0;mode<9;mode++){
                require(client.setup(db.data(),db.size(),db.data(),db.size()),"setup");
                size_t prior=0;
                for(size_t i=0;i<p.limit;i++){
                    size_t x=(i*13*d+i*7+prior)%(d*d);
                    if(mode==0)x=i;
                    if(mode==1)x=i*d;
                    if(mode==2)x=0;
                    if(mode==3)x=i*(d+1);
                    auto q=client.query(x);
                    require(q[0].size()==p.up && q[1].size()==p.up,"query");
                    require(client.remaining()==p.limit-i-1,"reserve accounting");
                    if(i==0 || d<=16){
                        size_t probes=0;
                        auto y=s0.candidates(db,q[0],&probes);
                        require(probes==p.d*p.a,"probes");
                        oracle(p,db,q[0],y);checked+=p.inner.k;
                    }
                    Pair a={s0.answer(db,0,q[0]),s1.answer(db,1,q[1])};
                    if(mode>=5 && i==p.limit/2){
                        if(mode==5)a[0][0]^=1;
                        if(mode==6)a[1][b]^=1;
                        if(mode==7)a[0].clear();
                        if(mode==8)a[1].push_back(0);
                        require(client.recover(a).empty(),"alteration");rejects++;break;
                    }
                    auto y=client.recover(a);
                    require(y==Bytes(db.begin()+x*b,db.begin()+(x+1)*b),"record");
                    prior=y[0];ok++;
                }
                try{(void)client.query(0);throw std::logic_error("reuse");}
                catch(const std::runtime_error&){++stops;}
                if(mode==2)require(client.stats.duplicates==p.limit-1,"cache");
                reused+=client.stats.planted;duplicates+=client.stats.duplicates;
                negative+=client.stats.negative;
            }
        }
    }
    require(reused && duplicates && negative,"missing coverage");
    std::cout<<"honest "<<ok<<", candidates "<<checked<<", pairs "<<pairs<<", aborts "<<rejects
             <<", stopped "<<stops<<", reopened "<<reused<<", cache hits "<<duplicates
             <<", constraints "<<negative<<"\n";
}
