#pragma once
// One-use shifted parities over a rectangular snapshot. The inner protocol is
// exactly the raw Direct implementation in active.hpp. Benchmark code only.
#include "active.hpp"

namespace shifted {
using namespace leaf;

inline size_t dimension(size_t n) {
    require(n>=4 && n<=size_t(1)<<30,"size");
    size_t d=2;
    while(d*d<n)d*=2;
    require(d*d==n,"need a power of four");
    return d;
}
// For a square number of cells, optionally choose the largest power of two
// R with R log2 R <= sqrt(N). All columns are XOR-addressed.
inline size_t rows(size_t n,bool rectangular) {
    size_t d=dimension(n);
    if(!rectangular)return d;
    size_t r=2;
    for(size_t j=2;j*(2*r)<=d;j++)r*=2;
    return r;
}
struct Layout {
    const size_t d,cols,b;
    const Spec inner;
    const size_t a,z,outer,up;
    Layout(size_t n,size_t width,bool rectangular=false):
      d(rows(n,rectangular)),cols(n/d),b(width),inner(d,b),
      a(inner.h),z(Spec(cols,b).h),outer(16*a+ceildiv(z,8)),up(outer+inner.up){times(n,b);}
};

// Separate public permutation indices for the two outer children.
class Outer {
    Perm aes[2]={Perm(B{{5,0}}),Perm(B{{6,0}})};
    vector<B> left,right;
public:
    B child(B x,size_t bit){
        B y;
        aes[bit].run(&x,&y,1);
        return y^x;
    }
    // Expand an entire sibling subtree only once, in suffix order.
    void leaves(B root,size_t width,vector<B>& out){
        out.resize(width);
        out[0]=root;
        for(size_t n=1;n<width;n*=2){
            left.resize(n);right.resize(n);
            aes[0].run(out.data(),left.data(),n);
            aes[1].run(out.data(),right.data(),n);
            for(size_t j=n;j-->0;){
                B x=out[j];
                out[2*j]=left[j]^x;
                out[2*j+1]=right[j]^x;
            }
        }
    }
};
inline void addrow(u8* dst,const u8* src,size_t n){
    for(size_t j=0;j<n;j++)dst[j]^=src[j];
}
struct Bank {
    B root;
    Bytes parity;
    explicit Bank(const Layout& l):parity(l.cols*l.b){random_bytes(&root,16);}
};
struct Pending {
    Secret inner;
    Bytes mask;
};

// Client-private state. Each query pops a bank before the first send. A
// rejected setup and an exhausted client both have zero usable banks.
class Client {
    Layout l;
    Engine e;
    Outer tree;
    vector<Bank> banks;
public:
    explicit Client(Layout layout):l(layout){}
    Client(const Client&)=delete;
    Client& operator=(const Client&)=delete;
    size_t available()const{return banks.size();}
    bool setup(const u8* x,size_t nx,const u8* y,size_t ny,size_t count){
        banks.clear();
        if(!count || nx!=l.d*l.cols*l.b || nx!=ny || std::memcmp(x,y,nx)!=0)return false;
        vector<vector<B>> labels(count);
        banks.reserve(count);
        for(size_t i=0;i<count;i++){
            banks.emplace_back(l);
            tree.leaves(banks.back().root,l.d,labels[i]);
        }
        // Process one database row for all banks before moving to the next.
        for(size_t u=0;u<l.d;u++){
            const u8* row=x+u*l.cols*l.b;
            for(size_t i=0;i<count;i++){
                size_t f=labels[i][u].x[0]&(l.cols-1);
                u8* h=banks[i].parity.data();
                for(size_t c=0;c<l.cols;c++)addrow(h+(f^c)*l.b,row+c*l.b,l.b);
            }
        }
        return true;
    }
    Pair query(size_t index,Pending& st){
        require(index<l.d*l.cols && !banks.empty(),"invalid index or no banks left");
        auto bank=std::move(banks.back());
        banks.pop_back();
        const size_t r=index/l.cols,c=index%l.cols;
        B cur=bank.root;
        Bytes w(l.outer);
        for(size_t j=0;j<l.a;j++){
            size_t bit=(r>>(l.a-j-1))&1;
            put(w.data()+16*j,tree.child(cur,bit^1));
            cur=tree.child(cur,bit);
        }
        size_t delta=(cur.x[0]&(l.cols-1))^c;
        std::memcpy(w.data()+16*l.a,&delta,ceildiv(l.z,8));
        auto q=generate(e,l.inner,r);
        st.inner=std::move(q.client);
        auto first=bank.parity.begin()+delta*l.b;
        st.mask.assign(first,first+l.b);
        for(auto& msg:q.q)msg.insert(msg.end(),w.begin(),w.end());
        return std::move(q.q);
    }
    Bytes recover(const Pending& st,const Pair& a){
        require(st.mask.size()==l.b,"no outstanding query");
        Bytes v=finish(e,l.inner,st.inner,a);
        if(!v.empty())addrow(v.data(),st.mask.data(),l.b);
        return v;
    }
};
struct Server {
    Layout l;
    Engine e;
    Outer tree;
    explicit Server(Layout layout):l(layout){}
    Bytes candidates(const Bytes& db,const Bytes& q,size_t* probes=nullptr){
        require(db.size()==l.d*l.cols*l.b && q.size()==l.up,"database or message length");
        const u8* w=q.data()+l.inner.up;
        size_t delta=0;
        std::memcpy(&delta,w+16*l.a,ceildiv(l.z,8));
        require(delta<l.cols,"noncanonical shift");
        Bytes acc(l.b);
        vector<B> leaves;
        for(size_t j=0;j<l.a;j++){
            const size_t width=l.d>>(j+1),groups=l.d/width;
            tree.leaves(get<2>(w+16*j),width,leaves);
            Bytes next(groups*l.b);
            for(size_t prefix=0;prefix<groups;prefix++){
                u8* out=next.data()+prefix*l.b;
                std::memcpy(out,acc.data()+(prefix>>1)*l.b,l.b);
                const size_t base=(prefix^1)*width;
                for(size_t s=0;s<width;s++){
                    size_t col=delta^(leaves[s].x[0]&(l.cols-1));
                    addrow(out,db.data()+((base+s)*l.cols+col)*l.b,l.b);
                    if(probes)++*probes;
                }
            }
            acc.swap(next);
        }
        return acc;
    }
    Bytes answer(const Bytes& db,int side,const Bytes& q){
        auto v=candidates(db,q);
        return respond(e,l.inner,v,{},side,Bytes(q.begin(),q.begin()+l.inner.up));
    }
};
} // namespace shifted
