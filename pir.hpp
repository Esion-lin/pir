#pragma once
// One round, two replicas, one malicious server. Little-endian wire format.
// A query and answer contain only bytes. No client secret is sent to a server.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <vector>
#if defined(__aarch64__) && defined(__ARM_FEATURE_AES) && !defined(PORTABLE)
#include <arm_neon.h>
#elif defined(__PCLMUL__) && !defined(PORTABLE)
#include <immintrin.h>
#endif
#if defined(__linux__)
#include <sys/random.h>
#include <cerrno>
#endif
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "Little-endian machine required"
#endif
namespace pir {
using u64=uint64_t;
using u8=uint8_t;
using Bytes=std::vector<u8>;
using Pair=std::array<Bytes,2>;
inline void require(bool b,const char* s){if(!b) throw std::runtime_error(s);}
inline size_t ceildiv(size_t x,size_t y){return x/y+(x%y!=0);}
inline size_t times(size_t x,size_t y){
  require(y==0||x<=std::numeric_limits<size_t>::max()/y,"dimension overflow");return x*y;
}
inline void random_bytes(void* data,size_t len){
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__)
  arc4random_buf(data,len);
#elif defined(__linux__)
  auto p=(u8*)data;
  while(len){
    ssize_t r=getrandom(p,len,0);
    if(r<0 && errno==EINTR)continue;
    require(r>0,"OS random service failed");
    p+=r;len-=size_t(r);
  }
#else
#error "Provide an OS random source"
#endif
}
struct Wide {u64 l,h;};
inline Wide cl(u64 a,u64 b){
#if defined(__aarch64__) && defined(__ARM_FEATURE_AES) && !defined(PORTABLE)
  auto z=vreinterpretq_u64_p128(vmull_p64(a,b));
  return {vgetq_lane_u64(z,0),vgetq_lane_u64(z,1)};
#elif defined(__PCLMUL__) && !defined(PORTABLE)
  __m128i z=_mm_clmulepi64_si128(_mm_set_epi64x(0,a),_mm_set_epi64x(0,b),0);
  Wide w;std::memcpy(&w,&z,16);return w;
#else
  __uint128_t r=0;
  for(int i=0;i<64;i++)r^=((__uint128_t)a<<i)&(0-(__uint128_t)((b>>i)&1));
  return {(u64)r,(u64)(r>>64)};
#endif
}
template<int N> struct Word{
  u64 x[N]{};
  Word operator^(const Word& b) const {Word r;for(int i=0;i<N;i++)r.x[i]=x[i]^b.x[i];return r;}
  bool operator==(const Word& b) const {u64 t=0;for(int i=0;i<N;i++)t|=x[i]^b.x[i];return t==0;}
};
using F=Word<3>;using B=Word<2>;
static_assert(sizeof(F)==24 && sizeof(B)==16);
template<int N> inline Word<N> get(const u8* p,size_t n=8*N){
  Word<N> a;std::memcpy(&a,p,n);return a;
}
template<int N> inline void put(u8* p,Word<N> a){std::memcpy(p,&a,8*N);}
inline Wide operator^(Wide a,Wide b){return {a.l^b.l,a.h^b.h};}
// Accumulate independent carryless products before interpolation and reduction.
template<int N>struct Acc{
  Wide z[N*(N+1)/2]{};
  inline void add(Word<N> a,Word<N> b){
    int k=0;
    for(int i=0;i<N;++i){z[k]=z[k]^cl(a.x[i],b.x[i]);++k;}
    for(int i=0;i<N;i++)for(int j=i+1;j<N;j++){
      z[k]=z[k]^cl(a.x[i]^a.x[j],b.x[i]^b.x[j]);++k;
    }
  }
  inline Word<N> result() const{
    u64 y[2*N]{};
    for(int i=0;i<N;i++){y[2*i]^=z[i].l;y[2*i+1]^=z[i].h;}
    int k=N;
    for(int i=0;i<N;i++)for(int j=i+1;j<N;j++){
      Wide u=z[k++]^z[i]^z[j];y[i+j]^=u.l;y[i+j+1]^=u.h;
    }
    // Both fields have polynomial x^(64*N) + x^7 + x^2 + x + 1.
    for(int i=2*N-1;i>=N;i--){Wide t=cl(y[i],135);y[i-N]^=t.l;y[i-N+1]^=t.h;}
    Word<N> r;std::memcpy(&r,y,sizeof(r));return r;
  }
};
template<int N> inline Word<N> mul(Word<N> a,Word<N> b){
  Acc<N> c;c.add(a,b);return c.result();
}
inline F inverse(F a){
  require(!(a==F{}),"zero challenge");
  F z=a;
  for(int i=1;i<191;i++)z=mul(mul(z,z),a);
  return mul(z,z);
}
inline F norm2(F a,F b){
  constexpr F c={{0,0,1ULL<<57}}; // z^185, absolute trace one
  return mul(a,a^b)^mul(c,mul(b,b));
}
// Implicit zeros only at the right. Q(a,0) is a square, even on partial levels.
inline F tag(const u8* data,size_t bytes,std::vector<F>& tmp){
  size_t n=ceildiv(bytes,24);
  require(n>0,"empty payload");
  tmp.resize(n);
  for(size_t j=0;j<n;j++)tmp[j]=get<3>(data+24*j,std::min<size_t>(24,bytes-24*j));
  do {
    for(size_t i=0;i<n;i+=2)tmp[i/2]=norm2(tmp[i],i+1<n?tmp[i+1]:F{});
    n=ceildiv(n,2);
  }while(n>1);
  return tmp[0];
}
struct Params {
  size_t count,bytes,pack,groups,payload,m,degree,coeff,wire;
  Params(size_t k,size_t sz,size_t g=1):count(k),bytes(sz),pack(g){
    require(k&&sz&&g&&g<=k,"bad dimensions");
    times(k,sz);groups=ceildiv(k,g);payload=times(sz,g);
    m=ceildiv(payload,24);degree=2;
    while(degree<m)degree=times(2,degree);
    size_t logd=0;for(size_t d=degree;d>1;d>>=1)logd++;
    coeff=16+ceildiv(logd,8);require(coeff<=24,"record too long");
    wire=times(24,m+1);times(groups,wire);times(groups,coeff);
  }
};
struct State{size_t offset; F inverse_beta;};
struct Query{Pair q;State client;};
inline Query client_query(Params p,size_t i){
  require(i<p.count,"index");
  Query r;r.q[0].resize(p.groups*p.coeff);random_bytes(r.q[0].data(),r.q[0].size());
  r.q[1]=r.q[0];F beta;
  do {random_bytes(&beta,p.coeff);} while(beta==F{});
  for(size_t j=0;j<p.coeff;j++)r.q[1][(i/p.pack)*p.coeff+j]^=((u8*)&beta)[j];
  r.client={i%p.pack*p.bytes,inverse(beta)};return r;
}
// Done independently by each replica, once per snapshot or only on a changed pack.
inline void encode_group(Params p,const Bytes& db,size_t i,Bytes& out,std::vector<F>& tmp){
  require(i<p.groups&&db.size()==p.count*p.bytes&&out.size()==p.groups*p.wire,"database");
  size_t off=i*p.payload,n=std::min(p.payload,db.size()-off);
  u8* a=out.data()+i*p.wire;
  std::memcpy(a,db.data()+off,n);std::memset(a+n,0,p.m*24-n);
  put(a+24*p.m,tag(a,p.m*24,tmp));
}
inline Bytes encode(Params p,const Bytes& db){
  Bytes z(p.groups*p.wire);std::vector<F> tmp;
  for(size_t i=0;i<p.groups;i++)encode_group(p,db,i,z,tmp);
  return z;
}
inline Bytes answer(Params p,const Bytes& encoded,const Bytes& q){
  require(q.size()==p.groups*p.coeff&&encoded.size()==p.groups*p.wire,"server lengths");
  Bytes a(p.wire);constexpr size_t T=576;
  std::vector<F> keys(p.groups);
  for(size_t i=0;i<p.groups;i++)keys[i]=get<3>(&q[i*p.coeff],p.coeff);
  for(size_t base=0;base<=p.m;base+=T){
    Acc<3> sums[T]{};size_t n=std::min(T,p.m+1-base);
    size_t i=0;
    for(;i+3<p.groups;i+=4){
      const u8* d=encoded.data()+i*p.wire+base*24;
      F k0=keys[i], k1=keys[i+1],k2=keys[i+2],k3=keys[i+3];
      for(size_t j=0;j<n;j++){
        auto a0=sums[j];a0.add(k0,get<3>(d+j*24));a0.add(k1,get<3>(d+p.wire+j*24));a0.add(k2,get<3>(d+2*p.wire+j*24));a0.add(k3,get<3>(d+3*p.wire+j*24));sums[j]=a0;
      }
    }
    for(;i<p.groups;i++){
      const u8* d=encoded.data()+i*p.wire+base*24;
      F key=keys[i];for(size_t j=0;j<n;j++)sums[j].add(key,get<3>(d+j*24));
    }
    for(size_t j=0;j<n;j++)put(a.data()+24*(base+j),sums[j].result());
  }
  return a;
}
inline bool recover(Params p,const State& c,const Pair& a,Bytes& out){
  out.clear();if(a[0].size()!=p.wire||a[1].size()!=p.wire)return false;
  Bytes msg(p.wire);
  for(size_t j=0;j<p.wire;j+=24)put(&msg[j],mul(c.inverse_beta,get<3>(&a[0][j])^get<3>(&a[1][j])));
  std::vector<F> tmp;
  bool ok=(tag(msg.data(),p.m*24,tmp)==get<3>(&msg[p.m*24]));
  u8 pad=0;for(size_t j=p.payload;j<p.m*24;j++)pad|=msg[j];
  if(!ok||pad||c.offset>p.payload-p.bytes)return false;
  out.assign(msg.begin()+c.offset,msg.begin()+c.offset+p.bytes);return true;
}
} // namespace pir

