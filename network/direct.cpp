// C ABI for a single process. Buffers from Go are never retained.
#include "../active.hpp"
using namespace leaf;
struct Context {
    Engine engine;
    Spec spec;
    Bytes db;
    vector<Digest> hashes;
    Secret state;
    int side;
    Context(int n,int b,int mode,int s,const u8* data):
        spec(n,b,mode==1?Fused:Direct,mode==2?Snapshot:Original),side(s) {
        if(s>=0)db.assign(data,data+spec.k*spec.b);
    }
};
extern "C" {
Context* create(int n,int b,int mode,int s,const u8* data) {
    return new Context(n,b,mode,s,data);
}
void setup(Context* c) {
    if(c->spec.cached)c->hashes=prepare(c->db,c->spec.b);
}
int length(Context* c) { return int(c->spec.up); }
void query(Context* c,int i,u8* a,u8* b) {
    auto q=generate(c->engine,c->spec,i);
    c->state=std::move(q.client);
    memcpy(a,q.q[0].data(),c->spec.up);
    memcpy(b,q.q[1].data(),c->spec.up);
}
void reply(Context* c,const u8* q,u8* out) {
    auto a=respond(c->engine,c->spec,c->db,c->hashes,c->side,Bytes(q,q+c->spec.up));
    memcpy(out,a.data(),a.size());
}
int verify(Context* c,const u8* a,const u8* b,u8* out) {
    auto l=c->spec.down;
    auto y=finish(c->engine,c->spec,c->state,{Bytes(a,a+l),Bytes(b,b+l)});
    if(y.size()!=c->spec.b)return 0;
    memcpy(out,y.data(),y.size());return 1;
}
}
