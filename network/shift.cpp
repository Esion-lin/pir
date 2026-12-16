// cgo adapter. All Go buffers are consumed before returning.
#include "../shift.hpp"
using namespace shifted;
struct ShiftContext {
    Layout l;
    Client cli;
    Server srv;
    Pending st;
    Bytes db;
    int side;
    ShiftContext(size_t n,size_t b,int p,bool rect):l(n,b,rect),cli(l),srv(l),side(p){}
};
extern "C" {
ShiftContext* sc_create(int n,int b,int side,int rect,const u8* db){
    auto c=new ShiftContext(n,b,side,rect);
    if(side>=0)c->db.assign(db,db+size_t(n)*b);
    return c;
}
int sc_setup(ShiftContext* c,const u8* x,const u8* y,int bytes,int count){
    return c->cli.setup(x,bytes,y,bytes,count);
}
int sc_length(ShiftContext* c){return int(c->l.up);}
void sc_query(ShiftContext* c,int index,u8* a,u8* b){
    auto q=c->cli.query(index,c->st);
    std::memcpy(a,q[0].data(),c->l.up);
    std::memcpy(b,q[1].data(),c->l.up);
}
void sc_answer(ShiftContext* c,const u8* q,u8* out){
    auto z=c->srv.answer(c->db,c->side,Bytes(q,q+c->l.up));
    std::memcpy(out,z.data(),z.size());
}
int sc_recover(ShiftContext* c,const u8* a,const u8* b,u8* out){
    size_t l=c->l.inner.down;
    auto v=c->cli.recover(c->st,{Bytes(a,a+l),Bytes(b,b+l)});
    c->st=Pending{};
    if(v.size()!=c->l.b)return 0;
    std::memcpy(out,v.data(),v.size());
    return 1;
}
}
