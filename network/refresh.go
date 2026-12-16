package main

/*
typedef struct RefContext RefContext;
typedef unsigned char octet;
RefContext* rf_create(int,int,int,int,const octet*);
int rf_setup(RefContext*,const octet*,const octet*,int);
void rf_stats(RefContext*,int*);
int rf_length(RefContext*);
void rf_query(RefContext*,int,octet*,octet*);
void rf_answer(RefContext*,const octet*,octet*);
int rf_recover(RefContext*,const octet*,const octet*,octet*);
*/
import "C"

type refreshed struct {
	p *C.RefContext
	l int
	db []byte
}
type holder struct{ refreshed }

func raw(x []byte) *C.octet {
	if len(x) == 0 { return nil }
	return (*C.octet)(&x[0])
}
func makeRefresh(s int, db []byte) refreshed {
	ensure(name=="Refresh" && rounds<=511 && n*b<=1<<25)
	p := C.rf_create(C.int(n),C.int(b),C.int(s),C.int(rounds+1),raw(db))
	return refreshed{p,int(C.rf_length(p)),db}
}
func newServer(s int,db []byte) server { return makeRefresh(s,db) }
func newClient() client { return holder{makeRefresh(-1,nil)} }
func (d refreshed) setup() []byte { return d.db }
func (d holder) setup(x pair) {
	ensure(size(x)==2*n*b)
	ensure(C.rf_setup(d.p,raw(x[0]),raw(x[1]),C.int(n*b))==1)
}
func (d holder) query(i int) pair {
	q:=pair{make([]byte,d.l),make([]byte,d.l)}
	C.rf_query(d.p,C.int(i),raw(q[0]),raw(q[1]))
	return q
}
func (d refreshed) answer(q []byte) []byte {
	ensure(len(q)==d.l)
	a:=make([]byte,b+16)
	C.rf_answer(d.p,raw(q),raw(a))
	return a
}
// Benchmark-local diagnostics after the last network response. Never sent to the servers.
func diagnostics(c client) {
	d:=c.(holder)
	var z [5]C.int
	C.rf_stats(d.p,&z[0])
	emit(map[string]int{"planted":int(z[0]),"duplicates":int(z[1]),"peak":int(z[2]),"search":int(z[3]),"draws":int(z[4])})
}
func (d holder) recover(a pair) []byte {
	ensure(size(a)==2*(b+16))
	y:=make([]byte,b)
	ensure(C.rf_recover(d.p,raw(a[0]),raw(a[1]),raw(y))==1)
	return y
}
