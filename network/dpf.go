// Native one-field-element APIR-DPF from TAPIR, using the explicit alpha API.
package main

import (
	"crypto/rand"
	"math/bits"
	"tapir/modules/database"
	oc "tapir/modules/osu_crypto"
	"tapir/pir"
)

type dpfServer struct{ s *pir.DPF128Server }
type dpfClient struct{ c *pir.DPF128Client }

func newServer(side int, data []byte) server {
	if name == "DPF-2x" {
		ensure(b == 32)
		var ss stripes
		for j := range ss {
			col := make([]byte, 16*n)
			for i := 0; i < n; i++ {
				copy(col[16*i:16*(i+1)], data[b*i+16*j:b*i+16*(j+1)])
			}
			ss[j] = fieldServer(side, col)
		}
		return ss
	}
	ensure(b == 16)
	return fieldServer(side, data)
}
func fieldServer(side int, data []byte) dpfServer {
	db := &database.DB{N: n, RecSize: 16, Capacity: n, Data: data}
	return dpfServer{&pir.DPF128Server{Db: db, Role: byte(side)}}
}
func newClient() client {
	first := dpfClient{&pir.DPF128Client{N: n}}
	if name == "DPF-2x" {
		return stripeClient{first, dpfClient{&pir.DPF128Client{N: n}}}
	}
	return first
}

// Local composition only. Two independent calls on separate 16-byte columns
// share a single network round, with both authentications performed.
type stripes [2]dpfServer
type stripeClient [2]dpfClient

func (ss stripes) setup() []byte     { return nil }
func (cs stripeClient) setup(x pair) { ensure(size(x) == 0) }
func (cs stripeClient) query(i int) pair {
	a, z := cs[0].query(i), cs[1].query(i)
	return pair{append(a[0], z[0]...), append(a[1], z[1]...)}
}
func (ss stripes) answer(q []byte) []byte {
	l := 2 * keyLen()
	return append(ss[0].answer(q[:l]), ss[1].answer(q[l:])...)
}
func (cs stripeClient) recover(a pair) []byte {
	ensure(size(a) == 128)
	left := cs[0].recover(pair{a[0][:32], a[1][:32]})
	right := cs[1].recover(pair{a[0][32:], a[1][32:]})
	return append(left, right...)
}
func (s dpfServer) setup() []byte { return nil }
func (c dpfClient) setup(x pair)  { ensure(size(x) == 0) }
func keyLen() int                 { return 32 + 17*(bits.Len(uint(n))-1) }
func (t dpfClient) query(i int) (out pair) {
	alpha := oc.NewFieldElem()
	_, e := rand.Read(alpha.Data)
	check(e)
	q0, q1, e := t.c.QueryAlpha(i, alpha)
	check(e)
	for j, x := range []pir.Query{q0, q1} {
		q := x.(*pir.DPF128Query)
		ensure(int(q.KeySize) == keyLen() && len(q.QueryKey) == keyLen() && len(q.AuthKey) == keyLen())
		out[j] = append(q.QueryKey, q.AuthKey...)
	}
	return
}
func (s dpfServer) answer(q []byte) []byte {
	l := keyLen()
	ensure(len(q) == 2*l)
	x, e := s.s.Answer(&pir.DPF128Query{QueryKey: q[:l], AuthKey: q[l:], KeySize: uint64(l)})
	check(e)
	a := x.(*pir.DPF128Answer)
	return append(a.QueryRecord, a.AuthRecord...)
}
func (t dpfClient) recover(x pair) []byte {
	var a [2]*pir.DPF128Answer
	for j, v := range x {
		ensure(len(v) == 32)
		a[j] = &pir.DPF128Answer{QueryRecord: v[:16], AuthRecord: v[16:]}
	}
	y, e := t.c.Reconstruct(nil, nil, a[0], a[1])
	check(e)
	return y
}
