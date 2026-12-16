// Check the independently generated fixed vector through the fast C++ answer
// and recovery paths. This only replays public test data, never the RNG.
#include "active.hpp"
#include <sstream>
#include <iostream>
#include <map>
using namespace leaf;
static Bytes unhex(const std::string& str) {
    require(str.size()%2==0,"odd hex length");
    Bytes out;
    for(size_t i=0;i<str.size();i+=2) out.push_back(u8(std::stoul(str.substr(i,2),nullptr,16)));
    return out;
}
int main(){
    std::map<std::string,std::string> v;
    std::string k,val;
    while(std::cin>>k>>val) v[k]=val;
    Engine engine;
    Spec spec(3,3);
    Pair a;Secret sk;
    Bytes db={'c','a','t','d','o','g','o','w','l'};
    auto common=unhex(v.at("c1")+v.at("c2")+v.at("flags"));
    B coefficient{};
    for(int side=0;side<2;side++){
        auto suffix=std::to_string(side);
        Bytes q;
        for(int i=0;i<16;i++)q.push_back(u8(16*side+i));
        q.insert(q.end(),common.begin(),common.end());
        require(q.size()==49,"query");
        for(int i=0;i<3;i++) {
            Node x{get<2>(q.data()),bool(side)};
            for(size_t depth=0;depth<spec.h;depth++)
                x=step(x,engine.split(x),(i>>(spec.h-depth-1))&1,q,spec.h,depth);
            require(x.t==(v.at("bits"+suffix).at(i)=='1'),"leaf bit");
            if(i==2){
                auto target=unhex(v.at("leaf"+suffix));
                require(target.size()==16&&get<2>(target.data())==x.seed,"target");
                sk.leaf[side]=x.seed;
                coefficient=coefficient^engine.eval(3,x.seed);
            }
        }
        a[side]=respond(engine,spec,db,{},side,q);
        require(a[side]==unhex(v.at("reply"+suffix)),"answer");
    }
    Bytes tmp(16);put(tmp.data(),coefficient);
    require(tmp==unhex(v.at("A")),"coefficient");
    for(int j=0;j<16;j++)tmp[j]=a[0][3+j]^a[1][3+j];
    require(tmp==unhex(v.at("T")),"tag");
    Bytes y=finish(engine,spec,sk,a);
    require(y==unhex(v.at("Y"))&&y==Bytes({'o','w','l'}),"record");
    std::cout<<"Fixed vector matched. Delivered owl.\n";
}
