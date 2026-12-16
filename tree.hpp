#pragma once
#include "grid.hpp"
#include <array>
#if defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/sha.h>
#endif
namespace active {
using Digest=std::array<u8,32>;
using LongDigest=std::array<u8,64>;
inline Digest sha(const u8* x,size_t n){
    require(n<=0xffffffffu,"digest size");
    Digest out;
#if defined(__APPLE__)
    CC_SHA256(x,(CC_LONG)n,out.data());
#else
    SHA256(x,n,out.data());
#endif
    return out;
}
inline LongDigest expand(B seed){
    LongDigest z;
#if defined(__APPLE__)
    CC_SHA512(&seed,16,z.data());
#else
    SHA512((const u8*)&seed,16,z.data());
#endif
    return z;
}
inline vector<Digest> prepare(const Bytes& db,size_t b) {
    require(b&&db.size()%b==0,"records");
    vector<Digest> h(db.size()/b);
    for(size_t j=0;j<h.size();j++)h[j]=sha(db.data()+j*b,b);
    return h;
}
struct Node{B seed;bool t;};
using Fork=std::array<Node,2>;
inline Fork branch(Node x) {
    auto z=expand(x.seed);
    return {Node{get<2>(&z[0]),bool(z[32]&1)},Node{get<2>(&z[16]),bool(z[32]&2)}};
}
enum class Mode {Power, Fixed, Raw, Cached};
struct Tree {
    size_t k,b,h=0,core,up,down,w,m,extra;
    Mode mode;
    Tree(size_t K,size_t bytes,Mode kind):k(K),b(bytes),mode(kind) {
        require(k&&b&&k<=size_t(1)<<30&&b<=(1u<<28),"tree dimensions");
        while((size_t(1)<<h)<k)h++;
        core=16*(1+h)+ceildiv(2*h,8);
        w=(kind==Mode::Fixed||kind==Mode::Cached)?16:(b<=17*256?17:18);
        m=ceildiv(b,w);
        if(w>16)require(m<=(size_t(1)<<(8*w-128)),"record too long");
        extra=kind==Mode::Fixed?32:(kind==Mode::Power?m*w:0);
        up=core+extra;down=b+w;
    }
    bool dig()const{return w==16;}
};
inline Node step(Node x,const Fork& f,int dir,const Bytes& key,size_t depth,size_t level) {
    Node y=f[dir];auto cw=get<2>(&key[16*(1+level)]);
    u64 mask=0-u64(x.t);
    for(int l=0;l<2;l++)y.seed.x[l]^=mask&cw.x[l];
    y.t^=x.t&bit(key,(1+depth)*128+2*level+dir);
    return y;
}
// The terminal expansion is domain-separated from the tree by input length.
// Counter zero gives the same digest key or polynomial seed for all variants.
inline Digest terminal(B seed,u64 j=0){
    std::array<u8,24> buf;memcpy(buf.data(),&seed,16);memcpy(buf.data()+16,&j,8);
    return sha(buf.data(),buf.size());
}
inline void stream(B seed,u8* buf,size_t n){
    for(size_t p=0;p<n;p+=32){
        auto z=terminal(seed,p/32);
        memcpy(buf+p,z.data(),std::min<size_t>(32,n-p));
    }
}
struct Request {Pair q; F x{},y{}; B d0{},d1{};};
template<int W> inline void power_correction(Tree p,F x,Bytes& cw){
    F a=x;
    for(size_t j=0;j<p.m;j++){
        memcpy(cw.data()+j*W,&a,W);
        a=fm<W>(a,x);
    }
}
inline Request make(Tree p,size_t i){
    require(i<p.k,"target");
    Request r;
    Node nodes[2];
    for(int s=0;s<2;s++){
        r.q[s].resize(p.up);
        random_bytes(r.q[s].data(),16);nodes[s]={get<2>(r.q[s].data()),bool(s)};
    }
    for(size_t l=0;l<p.h;l++){
        int a=(i>>(p.h-1-l))&1,b=a^1;
        Fork f[2]={branch(nodes[0]),branch(nodes[1])};
        auto cw=f[0][b].seed^f[1][b].seed;
        for(int s=0;s<2;s++){
            put(&r.q[s][16*(1+l)],cw);
            for(int j=0;j<2;j++)if(f[0][j].t^f[1][j].t^(a==j))
                flip(r.q[s],128*(1+p.h)+2*l+j);
            nodes[s]=step(nodes[s],f[s],a,r.q[s],p.h,l);
        }
    }
    require(nodes[0].t!=nodes[1].t,"tree parity");
    if(p.extra){
        Bytes wanted(p.extra),u(p.extra),v(p.extra);
        if(p.mode==Mode::Power){
            random_bytes(&r.x,p.w);
            if(p.w==17)power_correction<17>(p,r.x,wanted);else power_correction<18>(p,r.x,wanted);
        }else{
            random_bytes(wanted.data(),wanted.size());
            r.d0=get<2>(wanted.data());r.d1=get<2>(wanted.data()+16);
        }
        stream(nodes[0].seed,u.data(),p.extra);stream(nodes[1].seed,v.data(),p.extra);
        for(size_t j=0;j<p.extra;j++)
            r.q[0][p.core+j]=r.q[1][p.core+j]=wanted[j]^u[j]^v[j];
    }else{
        auto a=terminal(nodes[0].seed),b=terminal(nodes[1].seed);
        if(p.dig()){
            r.d0=get<2>(a.data())^get<2>(b.data());
            r.d1=get<2>(a.data()+16)^get<2>(b.data()+16);
        }else{
            r.x=get<3>(a.data(),p.w);
            r.y=get<3>(b.data(),p.w);
        }
    }
    return r;
}
template<int W>inline F poly(F x,const u8* row,size_t bytes) {
    F a{};
    for(size_t n=ceildiv(bytes,W);n>0;n--){
        size_t j=(n-1)*W;
        a=fm<W>(a^get<3>(row+j,std::min<size_t>(W,bytes-j)),x);
    }
    return a;
}
inline B dot(B l,B r,const Digest& h){
    return mul(l,get<2>(h.data()))^mul(r,get<2>(h.data()+16));
}
template<int W>inline F linear(const u8* coeff,const u8* row,size_t b){
    F ans{};for(size_t j=0;j<b;j+=W)
        ans=ans^fm<W>(get<3>(coeff+j,W),get<3>(row+j,std::min<size_t>(b-j,W)));
    return ans;
}
template<class Fn> inline void traverse(Tree p,const Bytes& key,int side,Fn fn) {
    require(key.size()==p.up,"key");
    auto visit=[&](auto&& self,size_t l,size_t idx,Node x)->void {
        if(l==p.h){fn(idx,x);return;}
        auto f=branch(x);
        self(self,l+1,idx*2,step(x,f,0,key,p.h,l));
        if(((idx*2+1)<<(p.h-1-l))<p.k)
            self(self,l+1,idx*2+1,step(x,f,1,key,p.h,l));
    };
    visit(visit,0,0,{get<2>(key.data()),bool(side)});
}
inline Bytes tree_answer(Tree p,const Bytes& db,const vector<Digest>& hashes,const Bytes& q,int side) {
    require(db.size()==times(p.k,p.b)&&(!p.dig()||hashes.size()==p.k),"db");
    Bytes out(p.down),buf(std::max<size_t>(32,p.extra));
    F acc{};B pair{};
    traverse(p,q,side,[&](size_t j,Node x){
        auto row=db.data()+j*p.b;
        xor_body(out.data(),row,p.b,x.t);
        stream(x.seed,buf.data(),p.extra?p.extra:32);
        if(p.extra)for(size_t a=0;a<p.extra;a++)buf[a]^=q[p.core+a] & u8(0-u8(x.t));
        if(p.dig()){
            pair=pair^dot(get<2>(buf.data()),get<2>(buf.data()+16),hashes[j]);
        }else if(p.extra){
            acc=acc^(p.w==17?linear<17>(buf.data(),row,p.b):linear<18>(buf.data(),row,p.b));
        }else{
            auto z=get<3>(buf.data(),p.w);
            acc=acc^(p.w==17?poly<17>(z,row,p.b):poly<18>(z,row,p.b));
        }
    });
    if(p.dig())put(out.data()+p.b,pair);else memcpy(out.data()+p.b,&acc,p.w);
    return out;
}
inline Bytes tree_recover(Tree p,const Request& r,const Pair& ans){
    auto a=combine(ans,p.down);if(a.empty())return {};
    bool ok;
    if(p.dig())ok=dot(r.d0,r.d1,sha(a.data(),p.b))==get<2>(a.data()+p.b);
    else{
        auto f=[&](F x){return p.w==17?poly<17>(x,a.data(),p.b):poly<18>(x,a.data(),p.b);};
        F z=f(r.x);if(p.mode==Mode::Raw)z=z^f(r.y);
        ok=z==get<3>(a.data()+p.b,p.w);
    }
    if(!ok)return {};
    a.resize(p.b);return a;
}
} // namespace active
