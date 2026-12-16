// cgo adapter. All Go buffers are consumed before returning.
#include "../slice.hpp"
using namespace slice;
struct SliceContext {
    slice::Config l;
    slice::Client cli;
    slice::Server srv;

    Bytes db;
    int side;
    SliceContext(size_t n,size_t b,int p,int epochs,int factor):l(n,b,epochs,factor),cli(l),srv(l),side(p){}
};
extern "C" {
SliceContext* sl_create(int n,int b,int side,int epochs,int factor,const u8* db){
    auto c=new SliceContext(n,b,side,epochs,factor);
    if(side>=0)c->db.assign(db,db+size_t(n)*b);
    return c;
}
int sl_setup(SliceContext* c,const u8* x,const u8* y,int bytes){
    return c->cli.setup(x,bytes,y,bytes);
}
void sl_stats(SliceContext* c,int* z){
    auto s=c->cli.stats;
    z[0]=int(s.planted);z[1]=int(s.duplicates);z[2]=int(s.negative);z[3]=int(s.search);z[4]=int(s.draws);
}
int sl_length(SliceContext* c){return int(c->l.up);}
void sl_query(SliceContext* c,int index,u8* a,u8* b){
    auto q=c->cli.query(index);
    require(q[0].size()==c->l.up,"client stopped");
    std::memcpy(a,q[0].data(),c->l.up);
    std::memcpy(b,q[1].data(),c->l.up);
}
void sl_answer(SliceContext* c,const u8* q,u8* out){
    auto z=c->srv.answer(c->db,c->side,Bytes(q,q+c->l.up));
    std::memcpy(out,z.data(),z.size());
}
int sl_recover(SliceContext* c,const u8* a,const u8* b,u8* out){
    size_t l=c->l.inner.down;
    auto v=c->cli.recover({Bytes(a,a+l),Bytes(b,b+l)});

    if(v.size()!=c->l.b)return 0;
    std::memcpy(out,v.data(),v.size());
    return 1;
}
}
