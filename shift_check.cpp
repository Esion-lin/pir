#include "shift.hpp"
#include <iostream>
using namespace shifted;

// Independent, slow reconstruction for every candidate. For the first bit
// differing from t, descend from that sibling using the actual row suffix.
static Bytes naive(const Layout& l,const Bytes& db,const Bytes& q){
    Outer tree;
    Bytes out(l.d*l.b);
    const u8* w=q.data()+l.inner.up;
    size_t shift=0;
    std::memcpy(&shift,w+16*l.a,ceildiv(l.z,8));
    for(size_t t=0;t<l.d;t++)for(size_t u=0;u<l.d;u++)if(u!=t){
        size_t h=l.a;
        while(((u^t)>>(h-1))==0)h--;
        B seed=get<2>(w+16*(l.a-h));
        for(size_t k=h-1;k>0;k--)seed=tree.child(seed,(u>>(k-1))&1);
        size_t col=(seed.x[0]&(l.cols-1))^shift;
        for(size_t i=0;i<l.b;i++)out[t*l.b+i]^=db[(u*l.cols+col)*l.b+i];
    }
    return out;
}
int main(){
    size_t honest=0,tamper=0,format=0,candidates=0,failedSetup=0,spent=0;
    for(bool rect:{false,true})for(size_t d:{2,4,8,16})for(size_t b:{1,15,16,17,32,49}){
        Layout l(d*d,b,rect);
        Bytes db(d*d*b);
        random_bytes(db.data(),db.size());
        Client c(l);
        Server left(l),right(l);
        auto bad=db;bad.at(0)^=1;
        require(!c.setup(db.data(),db.size(),bad.data(),bad.size(),1),"disagreement");
        require(!c.setup(db.data(),db.size(),db.data(),db.size()-1,1),"truncated snapshot");
        failedSetup+=2;
        require(c.available()==0,"failed setup retained a bank");
        size_t total=d*d+2;
        require(c.setup(db.data(),db.size(),db.data(),db.size(),total),"setup");
        for(size_t round=0;round<total;round++){
            size_t i=round<d*d?round:0;
            Pending state;
            auto q=c.query(i,state);
            require(c.available()==total-1-round,"bank count");
            require(q[0].size()==l.up && q[1].size()==l.up,"query length");
            require(std::equal(q[0].begin()+l.inner.up,q[0].end(),
                               q[1].begin()+l.inner.up),"outer message");
            size_t count=0;
            auto y=left.candidates(db,q[0],&count);
            require(count==l.d*l.a && y==naive(l,db,q[0]),"prefix evaluation");
            candidates+=l.d;
            Pair a={left.answer(db,0,q[0]),right.answer(db,1,q[1])};
            require(c.recover(state,a)==Bytes(db.begin()+i*b,db.begin()+(i+1)*b),"record");
            honest++;
            for(int side:{0,1}){
                for(size_t pos:{size_t(0),b,b+15}){
                    auto badReply=a;
                    badReply[side][pos]^=1;
                    require(c.recover(state,badReply).empty(),"modified answer");
                    tamper++;
                }
                for(int k:{0,1,2}){
                    auto broken=a;
                    if(k==0)broken[side].clear();
                    if(k==1)broken[side].pop_back();
                    if(k==2)broken[side].push_back(0);
                    require(c.recover(state,broken).empty(),"length");
                    format++;
                }
            }
        }
        // The last simulated reply was missing or malformed.
        bool refused=false;
        Pending st;
        try{(void)c.query(0,st);}catch(const std::runtime_error&){refused=true;}
        require(refused,"bank reuse");
        spent++;
    }
    std::cout<<"honest "<<honest<<", candidates "<<candidates<<", tampered "<<tamper
             <<", malformed "<<format<<", bad setup "<<failedSetup<<", exhausted "<<spent<<"\n";
}
