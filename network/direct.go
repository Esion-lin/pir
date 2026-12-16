package main

/*
typedef struct Context Context;
typedef unsigned char byte_t;
Context* create(int,int,int,int,const byte_t*);
void setup(Context*);
int length(Context*);
void query(Context*,int,byte_t*,byte_t*);
void reply(Context*,const byte_t*,byte_t*);
int verify(Context*,const byte_t*,const byte_t*,byte_t*);
*/
import "C"

type direct struct {
	p *C.Context
	l int
}
type localClient struct{ direct }

func ptr(x []byte) *C.byte_t {
	if len(x) == 0 {
		return nil
	}
	return (*C.byte_t)(&x[0])
}
func makeDirect(s int, db []byte) direct {
	mode, ok := map[string]int{"Direct": 0, "Fused": 1, "Cached": 2}[name]
	ensure(ok)
	p := C.create(C.int(n), C.int(b), C.int(mode), C.int(s), ptr(db))
	return direct{p, int(C.length(p))}
}
func newServer(s int, db []byte) server { return makeDirect(s, db) }
func newClient() client                 { return localClient{makeDirect(-1, nil)} }
func (d direct) setup() []byte          { C.setup(d.p); return nil }
func (d localClient) setup(x pair)      { ensure(size(x) == 0) }
func (d localClient) query(i int) pair {
	x := pair{make([]byte, d.l), make([]byte, d.l)}
	C.query(d.p, C.int(i), ptr(x[0]), ptr(x[1]))
	return x
}
func (d direct) answer(q []byte) []byte {
	ensure(len(q) == d.l)
	a := make([]byte, b+16)
	C.reply(d.p, ptr(q), ptr(a))
	return a
}
func (d localClient) recover(a pair) []byte {
	ensure(size(a) == 2*(b+16))
	out := make([]byte, b)
	ensure(C.verify(d.p, ptr(a[0]), ptr(a[1]), ptr(out)) == 1)
	return out
}
