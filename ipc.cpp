// Exactly two local socketpair worker processes per setting. Synthetic snapshots.
// The client/replica boundary carries only the declared query and reply bytes.
// Timings and setup costs are collected after the run in separate instrumentation.
#include "active.hpp"
#include <iostream>
#include <chrono>
#include <random>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cerrno>
using namespace leaf;
using Clock=std::chrono::steady_clock;
static double ms(Clock::time_point x,Clock::time_point y) {
    return std::chrono::duration<double,std::milli>(y-x).count();
}
static void io(int fd,Bytes& b,bool send){
    size_t n=0;
    while(n<b.size()){
        auto r=send?write(fd,b.data()+n,b.size()-n):read(fd,b.data()+n,b.size()-n);
        if(r<0&&errno==EINTR)continue;
        require(r>0,"socket");n+=size_t(r);
    }
}
struct Method {
    const char* name;
    Spec p;
    bool packed=false,norm=false;
    size_t up()const{return norm?p.k*Params(p.k,p.b).coeff:p.up+(packed?packed_size(p.k):0);}
    size_t down()const{return norm?Params(p.k,p.b).wire:p.down;}
};
static void worker(int fd,int side,const vector<Method>& list,const Bytes& original,int rounds) {
    Bytes db=original;Engine gen;
    size_t k=list[0].p.k,b=list[0].p.b;
    vector<Digest> hashes;Bytes normdb;
    double prep[2]{};
    Params par(k,b);
    if(b>32){
        auto start=Clock::now();hashes=prepare(db,b);
        auto mid=Clock::now();normdb=encode(par,db);
        auto end=Clock::now();prep[0]=ms(start,mid);prep[1]=ms(mid,end);
    }
    Bytes ack(sizeof(prep));memcpy(ack.data(),prep,sizeof(prep));io(fd,ack,true);
    vector<double> trace;
    int d=int(list.size());
    for(int r=-1;r<rounds;r++)for(int j=0;j<d;j++){
        auto m=list[(r+j+d)%d];Bytes q(m.up());io(fd,q,false);
        auto start=Clock::now();
        Bytes resp=m.norm?answer(par,normdb,q):(m.packed?packed_respond(gen,m.p,db,hashes,side,q):respond(gen,m.p,db,hashes,side,q));
        auto end=Clock::now();
        if(r>=0)trace.push_back(ms(start,end));
        require(resp.size()==m.down(),"worker response");io(fd,resp,true);
    }
    Bytes raw(sizeof(double)*trace.size());memcpy(raw.data(),trace.data(),raw.size());io(fd,raw,true);
}
struct Trial{
    int r,method;size_t idx;double query,verify,elapsed;
};
int main(int argc,char** argv){
    require(argc==4,"usage: ipc K bytes rounds");
    size_t k=std::stoull(argv[1]),b=std::stoull(argv[2]);
    int rounds=std::stoi(argv[3]);require(rounds>=1&&rounds<=10000&&k&&b,"params");
    vector<Method> list={{"Direct",{k,b}},{"Fused",{k,b,Fused}},{"Twin",{k,b,Twin}},{"PackedTwin",{k,b,Fused},true}};
    if(b>32){
        list.push_back({"Cached",{k,b,Direct,Snapshot}});
        list.push_back({"CachedFixed",{k,b,Fused,Snapshot}});
        list.push_back({"CachedPacked",{k,b,Fused,Snapshot},true});
        list.push_back({"Fresh",{k,b,Direct,OnDemand}});
        list.push_back({"FreshFixed",{k,b,Fused,OnDemand}});
        list.push_back({"FreshPacked",{k,b,Fused,OnDemand},true});
        list.push_back({"Norm",{k,b},false,true});
    }
    Params par(k,b);
    Bytes db(times(k,b));std::mt19937_64 rng(841120);
    for(size_t j=0;j<db.size();j+=8){u64 x=rng();memcpy(db.data()+j,&x,std::min<size_t>(8,db.size()-j));}
    int f[2][2];pid_t children[2];
    for(auto& x:f)require(socketpair(AF_UNIX,SOCK_STREAM,0,x)==0,"socketpair");
    for(int s=0;s<2;s++){
        children[s]=fork();require(children[s]>=0,"fork");
        if(!children[s]){
            close(f[0][0]);close(f[1][0]);close(f[1-s][1]);
            worker(f[s][1],s,list,db,rounds);close(f[s][1]);_exit(0);
        }
    }
    Engine gen;
    double prep[2][2];vector<Trial> log;
    for(int s=0;s<2;s++){
        close(f[s][1]);Bytes ack(sizeof(prep[s]));io(f[s][0],ack,false);
        memcpy(prep[s],ack.data(),ack.size());
    }
    int d=int(list.size());
    for(int r=-1;r<rounds;r++){
        size_t i=rng()%k;
        for(int j=0;j<d;j++){
            int id=(r+d+j)%d;auto m=list[id];
            auto t0=Clock::now();Keys q;pir::Query v;
            if(m.norm)v=client_query(par,i);
            else q=m.packed?packed_query(gen,m.p,i):generate(gen,m.p,i);
            auto& sent=m.norm?v.q:q.q;auto tq=Clock::now();
            for(int s=0;s<2;s++){
                require(sent[s].size()==m.up(),"sent count");
                io(f[s][0],sent[s],true);
            }
            Pair ans;for(int s=0;s<2;s++){ans[s].resize(m.down());io(f[s][0],ans[s],false);}
            auto tv=Clock::now();Bytes y;
            if(m.norm)require(recover(par,v.client,ans,y),"Norm rejection");
            else y=finish(gen,m.p,q.client,ans);
            auto end=Clock::now();
            require(y.size()==b&&!memcmp(y.data(),db.data()+b*i,b),"incorrect record");
            if(r>=0)log.push_back({r,id,i,ms(t0,tq),ms(tv,end),ms(t0,end)});
        }
    }
    vector<double> times[2];
    for(int s=0;s<2;s++){
        Bytes raw(sizeof(double)*log.size());io(f[s][0],raw,false);times[s].resize(log.size());
        memcpy(times[s].data(),raw.data(),raw.size());
        close(f[s][0]);int st;require(waitpid(children[s],&st,0)==children[s]&&WIFEXITED(st)&&WEXITSTATUS(st)==0,"worker");
    }
    std::cout.precision(10);
    std::cout<<"K,B,method,round,index,up,down,setup0_ms,setup1_ms,query_ms,server0_ms,server1_ms,verify_ms,elapsed_ms\n";
    for(size_t j=0;j<log.size();j++){
        auto r=log[j];auto m=list[r.method];
        auto setup=[&](int s){return m.norm?prep[s][1]:(m.p.cached?prep[s][0]:0.);};
        std::cout<<k<<","<<b<<","<<m.name<<","<<r.r<<","<<r.idx<<","<<2*m.up()<<","<<2*m.down()<<","<<setup(0)<<","<<setup(1)<<","<<r.query<<","<<times[0][j]<<","<<times[1][j]<<","<<r.verify<<","<<r.elapsed<<"\n";
    }
}
