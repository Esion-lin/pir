#pragma once
#include "pir.hpp"
#include <utility>
#include <string>
namespace active {
using namespace pir;
using std::vector;
using std::array;
// Three little-endian words, top word has 8 or 16 useful bits.
template<int W> inline F fm(F a,F b) {
    static_assert(W==17||W==18);
    constexpr unsigned h=(W-16)*8;
    constexpr u64 r=(W==17?45:149), mask=(1ULL<<h)-1;
    auto p=cl(a.x[0],b.x[0]),q=cl(a.x[1],b.x[1]),z=cl(a.x[2],b.x[2]);
    auto cross=[&](int i,int j){return cl(a.x[i]^a.x[j],b.x[i]^b.x[j]);};
    auto l=cross(0,1)^p^q, m=cross(0,2)^p^z, n=cross(1,2)^q^z;
    u64 c0=p.l,c1=p.h^l.l,c2=q.l^l.h^m.l,c3=q.h^m.h^n.l,c4=z.l^n.h;
    auto e=cl((c2>>h)^(c3<<(64-h)),r),f=cl((c3>>h)^(c4<<(64-h)),r);
    u64 v=(c4>>h)*1;
    u64 top=(c2&mask)^f.h^cl(v,r).l;
    return {{c0^e.l^cl(top>>h,r).l,c1^e.h^f.l,top&mask}};
}
inline void xor_body(u8* out,const u8* row,size_t n,bool sel) {
    // Masked scan even for zero selection bits.
    u64 mask=0-u64(sel);size_t p=0;
    for(;p+8<=n;p+=8){
        u64 x,y;memcpy(&x,out+p,8);memcpy(&y,row+p,8);
        x^=y&mask;memcpy(out+p,&x,8);
    }
    for(;p<n;p++)out[p]^=row[p]&mask;
}
inline void flip(Bytes& a,size_t i){a[i/8]^=1u<<(i%8);}
inline bool bit(const Bytes& a,size_t i){return (a[i/8]>>(i%8))&1;}
inline Bytes combine(const Pair& replies,size_t n){
    if(replies[0].size()!=n||replies[1].size()!=n)return {};
    Bytes y(n);for(size_t j=0;j<n;j++)y[j]=replies[0][j]^replies[1][j];return y;
}
struct Grid {
    size_t k,b,w,g,t,n,m,r,d,up,down;
    Grid(size_t K,size_t B_,size_t W,size_t G,size_t T):k(K),b(B_),w(W),g(G),t(T){
        require(k&&b&&t&&g&&g<=k&&(w==17||w==18),"grid");
        n=ceildiv(k,g);m=ceildiv(b,w);r=ceildiv(m,t);d=g*t+r;
        up=ceildiv(k-1,8)+n*w;down=b+d*w;
    }
    bool good() const {return d<=(size_t(1)<<(8*w-128));}
    size_t cost()const{return 2*(up+down);}
};
inline Grid optimize(size_t k,size_t b,bool split) {
    Grid best(k,b,18,1,1);
    for(int w:{17,18}) {
        size_t m=ceildiv(b,w);
        for(size_t g=1;g<=k&&g<=(size_t(1)<<(8*w-128));g++)
            for(size_t t=1;t==1||(split&&(t-1)*(t-1)*g<=m);t++){
                Grid z(k,b,w,g,t);
                if(z.good()&&(!best.good()||z.cost()<best.cost()))best=z;
            }
    }
    require(best.good(),"no supported width");return best;
}
struct GridQ {Pair q;size_t row;};
inline GridQ grid_query(Grid p,size_t i) {
    require(i<p.k&&p.good(),"query dimensions");
    GridQ a;a.row=i%p.g;
    a.q[0].resize(p.up);random_bytes(a.q[0].data(),p.up);
    if((p.k-1)%8)a.q[0][(p.k-1)/8]&=(1u<<((p.k-1)%8))-1;
    a.q[1]=a.q[0];if(i<p.k-1)flip(a.q[1],i);
    random_bytes(a.q[1].data()+ceildiv(p.k-1,8)+(i/p.g)*p.w,p.w);
    return a;
}
template<int W> inline vector<F> powers(F x,size_t d){
    vector<F> v(d);v[0]=x;for(size_t j=1;j<d;j++)v[j]=fm<W>(v[j-1],x);return v;
}
template<int W> inline vector<F> grid_delta(Grid p,const GridQ& q,size_t i){
    size_t off=ceildiv(p.k-1,8)+(i/p.g)*W;
    auto x=powers<W>(get<3>(q.q[0].data()+off,W),p.d);
    auto y=powers<W>(get<3>(q.q[1].data()+off,W),p.d);
    for(size_t j=0;j<p.d;j++)x[j]=x[j]^y[j];
    return x;
}
template<int W> inline Bytes grid_answer(Grid p,const Bytes& db,const Bytes& q,int side) {
    require(p.w==W&&p.good()&&db.size()==times(p.b,p.k)&&q.size()==p.up,"grid sizes");
    Bytes out(p.down);vector<F> h(p.d);
    bool last=side;for(size_t j=0;j<p.k-1;j++)last^=bit(q,j);
    for(size_t l=0;l<p.n;l++) {
        auto a=powers<W>(get<3>(q.data()+ceildiv(p.k-1,8)+l*W,W),p.d);
        for(size_t j=0;j<p.g&&l*p.g+j<p.k;j++) {
            size_t i=l*p.g+j;auto row=db.data()+i*p.b;
            xor_body(out.data(),row,p.b,i+1==p.k?last:bit(q,i));
            for(size_t v=0;v<p.m;v++){
                size_t x=v%p.r,y=p.r+j*p.t+v/p.r;
                auto f=get<3>(row+v*W,std::min<size_t>(W,p.b-v*W));
                h[y]=h[y]^fm<W>(a[x],f);
                h[x]=h[x]^fm<W>(a[y],f);
            }
        }
    }
    for(size_t j=0;j<p.d;j++)memcpy(out.data()+p.b+j*W,&h[j],W);
    return out;
}
template<int W> inline Bytes grid_recover(Grid p,const vector<F>& a,size_t row,const Pair& ans){
    Bytes y=combine(ans,p.down);if(y.empty())return {};
    F c{};u64 diff=0;
    for(size_t j=0;j<p.d;j++)c=c^fm<W>(a[j],get<3>(y.data()+p.b+j*W,W));
    for(auto v:c.x)diff|=v;
    for(size_t s=0;s<p.t;s++){
        F f=get<3>(y.data()+p.b+(p.r+row*p.t+s)*W,W);
        for(size_t v=s*p.r;v<std::min(p.m,(s+1)*p.r);v++)
            f=f^fm<W>(a[v%p.r],get<3>(y.data()+v*W,std::min<size_t>(W,p.b-v*W)));
        for(auto x:f.x)diff|=x;
    }
    if(diff)return {};
    y.resize(p.b);return y;
}
} // namespace active
