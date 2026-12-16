#include "refresh.hpp"
#include <iostream>
using namespace refresh;
static void check_array(const refresh::Params& p,const Bytes& db,const Bytes& q,const Bytes& y){
    Outer tree;
    for(size_t g=0;g<2;g++)for(size_t t=0;t<p.d;t++){
        Bytes pieces((p.a+1)*p.b);
        for(size_t u=0;u<p.d;u++)if(t!=u){
            size_t j=1;
            while((u>>(p.a-j))==(t>>(p.a-j)))++j;
            auto key=get<2>(q.data()+p.inner.up+16*(p.a*g+j-1));
            size_t c=p.eval(tree,key,u,j);
            auto x=db.data()+p.cell(g,u,c)*p.b;
            addrow(pieces.data(),x,p.b);
            addrow(pieces.data()+j*p.b,x,p.b);
        }
        for(size_t j=1;j<=p.a;j++)addrow(pieces.data()+j*p.b,pieces.data(),p.b);
        require(std::equal(pieces.begin(),pieces.end(),y.begin()+p.index(g,t,0)*p.b),"candidates");
    }
}
int main(){
    size_t ok=0,denied=0,altered=0,reused=0,duplicates=0,checked=0;
    for(size_t d:{8,16,32,64})for(size_t b:{1,16,17,32,49}){
        refresh::Params p(d*d,b,d/2);
        Bytes db(d*d*b);random_bytes(db.data(),db.size());
        refresh::Client client(p);
        refresh::Server s0(p),s1(p);
        auto bad=db;bad.at(0)^=1;
        require(!client.setup(db.data(),db.size(),bad.data(),bad.size()),"setup");
        for(size_t mode=0;mode<9;mode++){
            require(client.setup(db.data(),db.size(),db.data(),db.size()),"setup");
            size_t prior=0;
            for(size_t i=0;i<p.limit;i++){
                size_t x=(i*13*d+i*7+prior)%(d*d);
                if(mode==0)x=i;                   // hot row
                if(mode==1)x=i*d;                 // hot column
                if(mode==2)x=0;                   // repeated target
                if(mode==3)x=i*(d+1);             // diagonal
                auto q=client.query(x);
                require(q[0].size()==p.up && q[1].size()==p.up,"query");
                if(i==0 || d<=16){
                    size_t probes=0;
                    auto candidates=s0.candidates(db,q[0],&probes);
                    require(probes==2*p.a*d,"source probes");
                    check_array(p,db,q[0],candidates);checked+=p.inner.k;
                }
                Pair a={s0.answer(db,0,q[0]),s1.answer(db,1,q[1])};
                if(mode>=5 && i==p.limit/2){
                    if(mode==5)a[0][0]^=1;
                    if(mode==6)a[1][b]^=1;
                    if(mode==7)a[0].clear();
                    if(mode==8)a[1].push_back(0);
                    require(client.recover(a).empty(),"corruption accepted");
                    altered++;break;
                }
                auto y=client.recover(a);
                require(y==Bytes(db.begin()+x*b,db.begin()+(x+1)*b),"record");
                prior=y[0];ok++;
            }
            try{(void)client.query(0);throw std::logic_error("epoch reused");}
            catch(const std::runtime_error&){++denied;}
            require(client.stats.peak<=p.w,"greedy load");
            if(mode==2)require(client.stats.duplicates==p.limit-1,"repeat");
            reused+=client.stats.planted;duplicates+=client.stats.duplicates;
        }
    }
    require(reused>0 && duplicates>0,"missing coverage");
    std::cout<<"honest "<<ok<<", candidates "<<checked<<", aborts "<<altered
             <<", stopped "<<denied<<", reopened "<<reused<<", cache hits "<<duplicates<<"\n";
}
