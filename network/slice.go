package main

/*
typedef struct SliceContext SliceContext;
typedef unsigned char octet;
SliceContext* sl_create(int,int,int,int,int,const octet*);
int sl_setup(SliceContext*,const octet*,const octet*,int);
void sl_stats(SliceContext*,int*);
int sl_length(SliceContext*);
void sl_query(SliceContext*,int,octet*,octet*);
void sl_answer(SliceContext*,const octet*,octet*);
int sl_recover(SliceContext*,const octet*,const octet*,octet*);
*/
import "C"

type sliced struct {
	p *C.SliceContext
	l int
	db []byte
}
type holder struct{ sliced }

func raw(x []byte) *C.octet {
	if len(x) == 0 { return nil }
	return (*C.octet)(&x[0])
}
func makeSlice(s int, db []byte) sliced {
	ensure((name=="Slice" || name=="Slice-96") && rounds<=511 && n*b<=1<<25)
	factor:=40
	if name=="Slice-96" { factor=96 }
	p := C.sl_create(C.int(n),C.int(b),C.int(s),C.int(rounds+1),C.int(factor),raw(db))
	return sliced{p,int(C.sl_length(p)),db}
}
func newServer(s int,db []byte) server { return makeSlice(s,db) }
func newClient() client { return holder{makeSlice(-1,nil)} }
func (d sliced) setup() []byte { return d.db }
func (d holder) setup(x pair) {
	ensure(size(x)==2*n*b)
	ensure(C.sl_setup(d.p,raw(x[0]),raw(x[1]),C.int(n*b))==1)
}
func (d holder) query(i int) pair {
	q:=pair{make([]byte,d.l),make([]byte,d.l)}
	C.sl_query(d.p,C.int(i),raw(q[0]),raw(q[1]))
	return q
}
func (d sliced) answer(q []byte) []byte {
	ensure(len(q)==d.l)
	a:=make([]byte,b+16)
	C.sl_answer(d.p,raw(q),raw(a))
	return a
}
// Benchmark-local diagnostics after the last network response. Never sent to the servers.
func diagnostics(c client) {
	d:=c.(holder)
	var z [5]C.int
	C.sl_stats(d.p,&z[0])
	emit(map[string]int{"planted":int(z[0]),"duplicates":int(z[1]),"negative":int(z[2]),"search":int(z[3]),"draws":int(z[4])})
}
func (d holder) recover(a pair) []byte {
	ensure(size(a)==2*(b+16))
	y:=make([]byte,b)
	ensure(C.sl_recover(d.p,raw(a[0]),raw(a[1]),raw(y))==1)
	return y
}
