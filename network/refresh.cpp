// cgo adapter. All Go buffers are consumed before returning.
#include "../refresh.hpp"
using namespace refresh;
struct RefContext {
    refresh::Params l;
    refresh::Client cli;
    refresh::Server srv;

    Bytes db;
    int side;
    RefContext(size_t n,size_t b,int p,int epochs):l(n,b,epochs),cli(l),srv(l),side(p){}
};
extern "C" {
RefContext* rf_create(int n,int b,int side,int epochs,const u8* db){
    auto c=new RefContext(n,b,side,epochs);
    if(side>=0)c->db.assign(db,db+size_t(n)*b);
    return c;
}
int rf_setup(RefContext* c,const u8* x,const u8* y,int bytes){
    return c->cli.setup(x,bytes,y,bytes);
}
void rf_stats(RefContext* c,int* z){
    auto s=c->cli.stats;
    z[0]=int(s.planted);z[1]=int(s.duplicates);z[2]=int(s.peak);z[3]=int(s.search);z[4]=int(s.draws);
}
int rf_length(RefContext* c){return int(c->l.up);}
void rf_query(RefContext* c,int index,u8* a,u8* b){
    auto q=c->cli.query(index);
    require(q[0].size()==c->l.up,"client stopped");
    std::memcpy(a,q[0].data(),c->l.up);
    std::memcpy(b,q[1].data(),c->l.up);
}
void rf_answer(RefContext* c,const u8* q,u8* out){
    auto z=c->srv.answer(c->db,c->side,Bytes(q,q+c->l.up));
    std::memcpy(out,z.data(),z.size());
}
int rf_recover(RefContext* c,const u8* a,const u8* b,u8* out){
    size_t l=c->l.inner.down;
    auto v=c->cli.recover({Bytes(a,a+l),Bytes(b,b+l)});

    if(v.size()!=c->l.b)return 0;
    std::memcpy(out,v.data(),v.size());
    return 1;
}
}
