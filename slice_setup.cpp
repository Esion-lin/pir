// Paired offline setup experiment. See network/Dockerfile.setup for serial.hpp.
#include "slice.hpp"
#include "serial.hpp"
#include <chrono>
#include <iomanip>
#include <iostream>

using namespace shifted;
using Clock=std::chrono::steady_clock;

template<class Client, class Server, class Config>
double measure(const Config& cfg,const Bytes& x,const Bytes& y,size_t target){
    Client client(cfg);
    const auto start=Clock::now();
    bool ok=client.setup(x.data(),x.size(),y.data(),y.size());
    const auto stop=Clock::now();
    require(ok,"setup");
    Server a(cfg),b(cfg);
    auto keys=client.query(target);
    Pair replies={a.answer(x,0,keys[0]),b.answer(y,1,keys[1])};
    auto record=client.recover(replies);
    require(record==Bytes(x.begin()+target*cfg.b,x.begin()+(target+1)*cfg.b),"recovery");
    return std::chrono::duration<double,std::milli>(stop-start).count();
}
int main(){
    std::cout<<"N,B,T,block,position,method,setup_ms\n"<<std::fixed<<std::setprecision(4);
    const int orders[][3]={{0,1,2},{1,2,0},{2,0,1},{0,2,1},{2,1,0},{1,0,2}};
    const char* names[]={"Refresh","Slice-serial","Slice"};
    for(size_t d:{256,512,1024}){
        const size_t n=d*d,b=32,t=d/2;
        Bytes x(n*b);
        random_bytes(x.data(),x.size());
        const Bytes y=x;
        for(int block=-1;block<6;++block){
            for(int pos=0;pos<3;++pos){
                int i=orders[block<0?0:block][pos];
                const auto target=(127*(block+2)+41)%n;
                double ms=0;
                if(i==0)ms=measure<refresh::Client,refresh::Server>(refresh::Params(n,b,t),x,y,target);
                if(i==1)ms=measure<serial::Client,serial::Server>(serial::Config(n,b,t),x,y,target);
                if(i==2)ms=measure<slice::Client,slice::Server>(slice::Config(n,b,t),x,y,target);
                std::cout<<n<<','<<b<<','<<t<<','<<block<<','<<pos<<','<<names[i]<<','<<ms<<std::endl;
            }
        }
    }
}
