#pragma once
#include "tree.hpp"
#include <memory>
#if defined(__APPLE__)
#include <CommonCrypto/CommonCryptor.h>
#else
#include <openssl/evp.h>
#endif
// Experimental 2-replica authenticated point PIR. Each key belongs to one side.
// 128-bit arithmetic in pir.hpp, little-endian. No networking or external state.
namespace leaf {
using namespace active;
class Perm {
#if defined(__APPLE__)
    CCCryptorRef ctx{};
#else
    EVP_CIPHER_CTX* ctx{};
#endif
public:
    explicit Perm(B key) {
#if defined(__APPLE__)
        require(CCCryptorCreate(kCCEncrypt,kCCAlgorithmAES,kCCOptionECBMode,&key,16,nullptr,&ctx)==kCCSuccess,"AES");
#else
        ctx=EVP_CIPHER_CTX_new();
        require(ctx&&EVP_EncryptInit_ex(ctx,EVP_aes_128_ecb(),nullptr,(const u8*)&key,nullptr)==1&&EVP_CIPHER_CTX_set_padding(ctx,0)==1,"AES");
#endif
    }
    Perm(const Perm&)=delete;
    Perm& operator=(const Perm&)=delete;
    ~Perm(){
#if defined(__APPLE__)
        CCCryptorRelease(ctx);
#else
        EVP_CIPHER_CTX_free(ctx);
#endif
    }
    void run(const B* in,B* out,size_t n){
#if defined(__APPLE__)
        size_t count;
        require(CCCryptorUpdate(ctx,in,16*n,out,16*n,&count)==kCCSuccess&&count==16*n,"AES batch");
#else
        int count;
        require(EVP_EncryptUpdate(ctx,(u8*)out,&count,(const u8*)in,int(16*n))==1&&count==int(16*n),"AES batch");
#endif
    }
};
// Five fixed PUBLIC permutations. Security assumes the domain-separated
// feed-forward functions are pseudorandom on hidden independent seeds.
class Engine {
    Perm p[5]={Perm(B{}),Perm(B{{1,0}}),Perm(B{{2,0}}),Perm(B{{3,0}}),Perm(B{{4,0}})};
public:
    void run(int j,const B* in,B* out,size_t n){
        p[j].run(in,out,n);
        for(size_t i=0;i<n;i++)out[i]=out[i]^in[i];
    }
    B eval(int j,B seed){B a;run(j,&seed,&a,1);return a;}
    Fork split(Node x){
        auto t=eval(2,x.seed).x[0];
        return {Node{eval(0,x.seed),bool(t&1)},Node{eval(1,x.seed),bool(t&2)}};
    }
};
enum Kind {Direct, Fused, Twin};
enum Policy {Original, Snapshot, OnDemand};
struct Spec {
    size_t k,b,h=0,m,base,extra,up,down;
    Kind kind;
    bool cached,live;
    Spec(size_t K,size_t bytes,Kind how=Direct,Policy policy=Original):
      k(K),b(bytes),kind(how),cached(policy==Snapshot),live(policy==OnDemand){
        require(k&&k<=(size_t(1)<<30)&&b&&b<=(size_t(1)<<28),"dims");
        times(k,b);
        while((size_t(1)<<h)<k)h++;
        base=16*(1+h)+ceildiv(2*h,8);
        m=(cached||live)?2:ceildiv(b,16);
        extra=kind==Direct?0:16*m;
        up=(kind==Twin?2:1)*base+extra;
        down=b+16;
    }
};
inline B mask(B a,u64 t){return {{a.x[0]&t,a.x[1]&t}};}
// One linear function per seed. For m > 2 use AES under the secret leaf seed
// on distinct public input blocks. The seed is never a secret for its own server.
constexpr size_t CH=512;
inline const array<B,CH>& counters(){
    static const array<B,CH> a=[](){array<B,CH> u{};for(size_t i=0;i<CH;i++)u[i]={{i,0}};return u;}();
    return a;
}
template<class Fn> inline void coefficients(Engine& gen,B seed,size_t m,Fn fn) {
    if(m<=2){
        fn(0,gen.eval(3,seed));if(m>1)fn(1,gen.eval(4,seed));
        return;
    }
    Perm aes(seed);B z[CH],ctr[CH];
    for(size_t off=0;off<m;off+=CH){
        size_t n=std::min(m-off,CH);
        const B* c=counters().data();
        if(off){for(size_t j=0;j<n;j++)ctr[j]=B{{j+off,0}};c=ctr;}
        aes.run(c,z,n);
        for(size_t j=0;j<n;j++)fn(j+off,z[j]);
    }
}
struct Secret {
    B leaf[2]{};
    vector<B> fixed;
};
struct Keys {Pair q;Secret client;};
inline Keys generate(Engine& gen,Spec p,size_t i){
    require(i<p.k,"index");
    Keys r;Node nodes[2];
    for(int z=0;z<(p.kind==Twin?2:1);z++){
        Pair k;
        for(int s=0;s<2;s++){
            k[s].resize(p.base);random_bytes(k[s].data(),16);
            nodes[s]={get<2>(k[s].data()),bool(s)};
        }
        for(size_t l=0;l<p.h;l++){
            int a=(i>>(p.h-1-l))&1,b=a^1;
            Fork f[2]={gen.split(nodes[0]),gen.split(nodes[1])};
            B cw=f[0][b].seed^f[1][b].seed;
            for(int s=0;s<2;s++){
                put(&k[s][16*(1+l)],cw);
                for(int j=0;j<2;j++)if(f[0][j].t^f[1][j].t^(a==j))
                    flip(k[s],(1+p.h)*128+2*l+j);
                nodes[s]=step(nodes[s],f[s],a,k[s],p.h,l);
            }
        }
        for(int s=0;s<2;s++)r.q[s].insert(r.q[s].end(),k[s].begin(),k[s].end());
    }
    require(nodes[0].t!=nodes[1].t,"parity");
    if(!p.extra){
        for(int j=0;j<2;j++)r.client.leaf[j]=nodes[j].seed;
    }else{
        auto& c=r.client.fixed;c.resize(p.m);random_bytes(c.data(),p.extra);
        vector<B> v=c;
        for(auto& node:nodes)coefficients(gen,node.seed,p.m,[&](size_t j,B a){v[j]=v[j]^a;});
        for(auto& q:r.q)q.insert(q.end(),(const u8*)v.data(),(const u8*)v.data()+p.extra);
    }
    return r;
}
struct Block {
    static constexpr size_t LOG=10,N=size_t(1)<<LOG;
    B x[N],l[N],r[N],aux[N];u8 t[N];
    void fill(Engine& gen,size_t h,const Bytes& key,Node root,size_t level,bool shorttag) {
        x[0]=root.seed;t[0]=root.t;
        size_t n=1;
        while(level<h){
            gen.run(0,x,l,n);gen.run(1,x,r,n);gen.run(2,x,aux,n);
            auto cw=get<2>(key.data()+16*(level+1));
            auto a=bit(key,(1+h)*128+2*level);
            auto b=bit(key,(1+h)*128+2*level+1);
            for(size_t j=n;j-->0;){
                u8 tj=t[j];auto delta=mask(cw,0-u64(tj));
                x[2*j]=l[j]^delta;x[2*j+1]=r[j]^delta;
                u8 bits=u8(aux[j].x[0]);
                t[2*j]=(bits&1)^(tj&a);t[2*j+1]=((bits>>1)&1)^(tj&b);
            }
            ++level;n*=2;
        }
        if(shorttag){gen.run(3,x,l,n);gen.run(4,x,r,n);}
    }
};
inline B word(const u8* row,size_t b,size_t j){
    return get<2>(row+j*16,std::min<size_t>(16,b-16*j));
}
template<Kind mode,bool packed=false>
inline Bytes batch(Engine& gen,Spec p,const Bytes& db,const vector<Digest>& hashes,int side,const Bytes& q,const B* sel=nullptr){
    require(p.kind==mode&&unsigned(side)<2&&db.size()==p.b*p.k&&q.size()==p.up,"answer dimensions");
    require(!p.cached||hashes.size()==p.k,"snapshot");
    Bytes keys[2];keys[0]=Bytes(q.begin(),q.begin()+p.base);
    if constexpr(mode==Twin)keys[1]=Bytes(q.begin()+p.base,q.begin()+2*p.base);
    auto cw=q.data()+p.up-p.extra;
    Bytes out(p.down);
    B lo{},hi{},u{},v{};Acc<2> tag;
    if constexpr(mode!=Direct){
        u=get<2>(cw);if(p.m>1)v=get<2>(cw+16);
    }
    bool fast=!p.cached&&!p.live&&p.b==32;
    Block body,extra;
    auto walk=[&](auto&& self,size_t level,size_t at,Node a,Node b)->void{
        if(p.h-level>Block::LOG){
            auto left=gen.split(a);Fork right{};if constexpr(mode==Twin)right=gen.split(b);
            for(int j=0;j<2;j++){
                if(((at*2+j)<<(p.h-level-1))>=p.k)break;
                Node y{};if constexpr(mode==Twin)y=step(b,right,j,keys[1],p.h,level);
                self(self,level+1,2*at+j,step(a,left,j,keys[0],p.h,level),y);
            }
            return;
        }
        body.fill(gen,p.h,keys[0],a,level,mode!=Twin&&p.m<=2);
        if constexpr(mode==Twin)extra.fill(gen,p.h,keys[1],b,level,p.m<=2);
        auto& src=mode==Twin?extra:body;
        size_t len=size_t(1)<<(p.h-level),off=at*len,n=std::min(len,p.k-off);
        const u8* row=db.data()+p.b*off;
        auto selector=[&](size_t j)->u8{
            if constexpr(packed){
                size_t i=off+j;
                return (sel[i/128].x[(i/64)&1]>>(i&63))&1;
            }else return body.t[j];
        };
        if(fast){
            for(size_t j=0;j<n;j++){
                B f=get<2>(row+j*32),g=get<2>(row+j*32+16);
                u64 m=0-u64(selector(j)),z=0-u64(src.t[j]);
                lo=lo^mask(f,m);hi=hi^mask(g,m);
                B l=src.l[j],r=src.r[j];
                if constexpr(mode!=Direct){l=l^mask(u,z);r=r^mask(v,z);}
                tag.add(f,l);tag.add(g,r);
            }
        }else for(size_t j=0;j<n;j++){
            const u8* x=row+p.b*j;
            xor_body(out.data(),x,p.b,selector(j));
            u64 z=0-u64(src.t[j]);
            if(p.m<=2){
                Digest local{};if(p.live)local=sha(x,p.b);
                auto d=p.cached?hashes[off+j].data():(p.live?local.data():x);
                size_t s=(p.cached||p.live)?32:p.b;
                B l=src.l[j],r=src.r[j];
                if constexpr(mode!=Direct){l=l^mask(u,z);r=r^mask(v,z);}
                tag.add(word(d,s,0),l);
                if(p.m==2)tag.add(word(d,s,1),r);
            }else{
                coefficients(gen,src.x[j],p.m,[&](size_t a,B l){
                    if constexpr(mode!=Direct)l=l^mask(get<2>(cw+16*a),z);
                    tag.add(word(x,p.b,a),l);
                });
            }
        }
    };
    Node a{get<2>(keys[0].data()),bool(side)},b{};
    if constexpr(mode==Twin)b={get<2>(keys[1].data()),bool(side)};
    walk(walk,0,0,a,b);
    if(fast){put(out.data(),lo);put(out.data()+16,hi);}
    put(out.data()+p.b,tag.result());return out;
}
inline Bytes respond(Engine& gen,Spec p,const Bytes& db,const vector<Digest>& h,int side,const Bytes& q){
    switch(p.kind){
        case Direct:return batch<Direct>(gen,p,db,h,side,q);
        case Fused:return batch<Fused>(gen,p,db,h,side,q);
        case Twin:return batch<Twin>(gen,p,db,h,side,q);
    }
    throw std::runtime_error("bad mode");
}
inline Bytes finish(Engine& gen,Spec p,const Secret& state,const Pair& a) {
    auto msg=combine(a,p.down);if(msg.empty())return {};
    Digest hd{};
    if(p.cached||p.live)hd=sha(msg.data(),p.b);
    const u8* row=(p.cached||p.live)?hd.data():msg.data();
    Acc<2> acc;
    auto add=[&](size_t j,B k){acc.add(k,word(row,(p.cached||p.live)?32:p.b,j));};
    if(!p.extra){
        for(auto seed:state.leaf)coefficients(gen,seed,p.m,add);
    }else{
        require(state.fixed.size()==p.m,"client key");
        for(size_t i=0;i<p.m;i++)add(i,state.fixed[i]);
    }
    if(!(acc.result()==get<2>(msg.data()+p.b)))return {};
    msg.resize(p.b);return msg;
}
// A stronger two-tree control. The first DPF emits 128 selector bits per leaf,
// the second DPF supplies the prescribed vector of MAC coefficients.
// Build the selector tree independently from the coefficient tree.
inline size_t packed_size(size_t k){
    return Spec(ceildiv(k,128),16).base+16;
}
inline Keys packed_query(Engine& e,Spec p,size_t i){
    require(p.kind==Fused&&i<p.k,"packed spec");
    auto z=generate(e,p,i);
    auto d=generate(e,Spec(ceildiv(p.k,128),16),i>>7);
    B v=e.eval(3,d.client.leaf[0])^e.eval(3,d.client.leaf[1]);
    v.x[(i&127)/64]^=u64(1)<<(i&63);
    for(int s=0;s<2;s++){
        auto& k=z.q[s];k.insert(k.end(),d.q[s].begin(),d.q[s].end());
        size_t a=k.size();k.resize(a+16);put(k.data()+a,v);
    }
    return z;
}
inline vector<B> selectors(Engine& e,size_t k,int side,const Bytes& q){
    Spec p(ceildiv(k,128),16);
    require(q.size()==p.base+16,"selector bytes");
    B cw=get<2>(q.data()+p.base);
    vector<B> out(p.k);Block block;
    auto visit=[&](auto&& self,size_t level,size_t i,Node a)->void{
        if(p.h-level>Block::LOG){
            auto f=e.split(a);
            for(int j=0;j<2;j++){
                if(((2*i+j)<<(p.h-1-level))>=p.k)break;
                self(self,1+level,2*i+j,step(a,f,j,q,p.h,level));
            }
        }else{
            block.fill(e,p.h,q,a,level,false);
            size_t width=size_t(1)<<(p.h-level),off=i*width,n=std::min(width,p.k-off);
            e.run(3,block.x,block.l,n);
            for(size_t j=0;j<n;j++)out[off+j]=block.l[j]^mask(cw,0-u64(block.t[j]));
        }
    };
    visit(visit,0,0,{get<2>(q.data()),bool(side)});
    return out;
}
inline Bytes packed_respond(Engine& e,Spec p,const Bytes& db,const vector<Digest>& hashes,int s,const Bytes& q){
    require(q.size()==p.up+packed_size(p.k)&&p.kind==Fused,"packed");
    auto v=selectors(e,p.k,s,Bytes(q.begin()+p.up,q.end()));
    return batch<Fused,true>(e,p,db,hashes,s,Bytes(q.begin(),q.begin()+p.up),v.data());
}
} // namespace leaf
