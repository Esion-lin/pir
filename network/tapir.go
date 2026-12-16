// Wire adapter for laurahetz/TAPIR's Merkle variant. Encode indexed paths
// with the authors' codec, including index and number of hashes.
package main

import (
	"math/bits"
	"tapir/modules/database"
	"tapir/modules/vc"
	"tapir/pir"
)

type tapServer struct{ s *pir.TAPIRServer }
type tapClient struct{ c *pir.TAPIRClient }

func parts() int {
	q := 1 << ((bits.Len(uint(n)) - 1) / 2)
	ensure(q*q == n && b%16 == 0)
	return q
}
func newServer(side int, data []byte) server {
	db := &database.DB{N: n, RecSize: b, Capacity: n, Data: data}
	return tapServer{pir.NewTAPIRServer(db, parts(), side, vc.VC_MerkleTree)}
}
func newClient() client { return tapClient{pir.NewTAPIRClient(n, parts(), b, vc.VC_MerkleTree)} }
func (s tapServer) setup() []byte {
	d, e := s.s.GenDigest()
	check(e)
	h, e := s.s.GenHint(&pir.TAPIRHintQuery{})
	check(e)
	x := make([]byte, 0, 32*parts()+n*b)
	for _, com := range d.(*pir.TAPIRDigest).Coms {
		x = append(x, com.(*vc.MerkleCommitment).Root...)
	}
	for _, v := range h.(*pir.TAPIRHintResp).Answers {
		x = append(x, v...)
	}
	return x
}
func (t tapClient) setup(init pair) {
	_, _, e := t.c.RequestHint()
	check(e)
	var d [2]*pir.TAPIRDigest
	var h [2]*pir.TAPIRHintResp
	for s, x := range init {
		ensure(len(x) == 32*parts()+n*b)
		d[s] = &pir.TAPIRDigest{Coms: make([]vc.Commitment, parts())}
		for j := range d[s].Coms {
			d[s].Coms[j] = &vc.MerkleCommitment{Root: append([]byte(nil), x[:32]...)}
			x = x[32:]
		}
		h[s] = &pir.TAPIRHintResp{Answers: make([]database.Record, n)}
		for j := range h[s].Answers {
			h[s].Answers[j] = x[:b]
			x = x[b:]
		}
	}
	_, _, e = t.c.VerSetup(d[0], d[1], h[0], h[1])
	check(e)
}
func (t tapClient) query(i int) (out pair) {
	q0, q1, e := t.c.Query(i)
	check(e)
	for j, q := range []pir.Query{q0, q1} {
		out[j] = make([]byte, 4*parts())
		for k, v := range q.(*pir.TAPIRQuery).Indices {
			le.PutUint32(out[j][4*k:], v)
		}
	}
	return
}
func proofSize() int { return 8 + 32*(bits.Len(uint(n/parts()))-1) }
func (s tapServer) answer(x []byte) []byte {
	ensure(len(x) == 4*parts())
	q := &pir.TAPIRQuery{Indices: make([]uint32, parts())}
	for j := range q.Indices {
		q.Indices[j] = le.Uint32(x[4*j:])
	}
	res, e := s.s.Answer(q)
	check(e)
	a := res.(*pir.TAPIRAnswer)
	out := make([]byte, 0, parts()*(b+proofSize()))
	out = append(out, a.FlatRecords...)
	for _, p := range a.AggProof.(*vc.MerkleAggProof).Proofs {
		out = append(out, s.s.Vc.ProofToBytes(p)...)
	}
	return out
}
func (t tapClient) recover(x pair) []byte {
	var a [2]*pir.TAPIRAnswer
	l := proofSize()
	for j, buf := range x {
		ensure(len(buf) == parts()*(b+l))
		ps := &vc.MerkleAggProof{Proofs: make([]vc.Proof, parts())}
		a[j] = &pir.TAPIRAnswer{FlatRecords: buf[:parts()*b], AggProof: ps}
		buf = buf[parts()*b:]
		for k := range ps.Proofs {
			p, e := t.c.Vc.BytesToProof(buf[:l])
			check(e)
			ps.Proofs[k] = p
			buf = buf[l:]
		}
	}
	y, e := t.c.Reconstruct(t.c.Digest, t.c.Hint, a[0], a[1])
	check(e)
	return y
}
