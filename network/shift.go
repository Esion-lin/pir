package main

/*
typedef struct ShiftContext ShiftContext;
typedef unsigned char octet;
ShiftContext* sc_create(int,int,int,int,const octet*);
int sc_setup(ShiftContext*,const octet*,const octet*,int,int);
int sc_length(ShiftContext*);
void sc_query(ShiftContext*,int,octet*,octet*);
void sc_answer(ShiftContext*,const octet*,octet*);
int sc_recover(ShiftContext*,const octet*,const octet*,octet*);
*/
import "C"

type shifted struct {
	p *C.ShiftContext
	l int
	db []byte
}
type holder struct{ shifted }

func raw(x []byte) *C.octet {
	if len(x) == 0 { return nil }
	return (*C.octet)(&x[0])
}
func makeShift(s int, db []byte) shifted {
	ensure((name=="Shift" || name=="Shift-R") && rounds<=128 && n*b<=1<<25)
	rect:=0
	if name=="Shift-R" { rect=1 }
	p := C.sc_create(C.int(n),C.int(b),C.int(s),C.int(rect),raw(db))
	return shifted{p,int(C.sc_length(p)),db}
}
func newServer(s int,db []byte) server { return makeShift(s,db) }
func newClient() client { return holder{makeShift(-1,nil)} }
func (d shifted) setup() []byte { return d.db }
func (d holder) setup(x pair) {
	ensure(size(x)==2*n*b)
	ensure(C.sc_setup(d.p,raw(x[0]),raw(x[1]),C.int(n*b),C.int(rounds+1))==1)
}
func (d holder) query(i int) pair {
	q:=pair{make([]byte,d.l),make([]byte,d.l)}
	C.sc_query(d.p,C.int(i),raw(q[0]),raw(q[1]))
	return q
}
func (d shifted) answer(q []byte) []byte {
	ensure(len(q)==d.l)
	a:=make([]byte,b+16)
	C.sc_answer(d.p,raw(q),raw(a))
	return a
}
func (d holder) recover(a pair) []byte {
	ensure(size(a)==2*(b+16))
	y:=make([]byte,b)
	ensure(C.sc_recover(d.p,raw(a[0]),raw(a[1]),raw(y))==1)
	return y
}
