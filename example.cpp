#include "active.hpp"
#include <iostream>
int main(){
    using namespace leaf;
    Spec p(7,101);
    Bytes db(p.k*p.b);
    for(size_t j=0;j<p.k;j++)std::fill_n(db.begin()+j*p.b,p.b,u8(10+j));
    Engine client,server0,server1;
    auto q=generate(client,p,4);
    Pair a={respond(server0,p,db,{},0,q.q[0]),respond(server1,p,db,{},1,q.q[1])};
    auto got=finish(client,p,q.client,a);
    require(got==Bytes(p.b,14),"unexpected record");
    std::cout<<"Recovered "<<got.size()<<" bytes, upload "<<2*p.up<<", download "<<2*p.down<<"\n";
}
