// Original two-server Merkle point API from dedis/apir-code. Use one row
// to keep the DPF answer short, and compare the two roots at setup.
package main

import (
	"bytes"
	"crypto/rand"
	"encoding/binary"
	cl "github.com/si-co/vpir-code/lib/client"
	"github.com/si-co/vpir-code/lib/database"
	sv "github.com/si-co/vpir-code/lib/server"
	"math/bits"
)

type colServer struct {
	db []byte
	s  *sv.PIR
}
type colClient struct{ c *cl.PIR }

func newServer(_ int, db []byte) server { return &colServer{db: db} }
func newClient() client                 { return &colClient{} }
func (s *colServer) setup() []byte {
	db := database.CreateRandomMerkle(bytes.NewReader(s.db), n*b*8, 1, b)
	ensure(db.ProofLen == 8+32*(bits.Len(uint(n))-1))
	s.s = sv.NewPIRTwo(db)
	return db.Root
}
func (s *colServer) answer(q []byte) []byte { a, e := s.s.AnswerBytes(q); check(e); return a }
func (c *colClient) setup(init pair) {
	ensure(size(init) == 64 && bytes.Equal(init[0], init[1]))
	p := 8 + 32*(bits.Len(uint(n))-1)
	info := &database.Info{NumRows: 1, NumColumns: n, BlockSize: b + p + 1, PIRType: "merkle", Merkle: &database.Merkle{Root: init[0], ProofLen: p}}
	c.c = cl.NewPIR(rand.Reader, info)
}
func (c *colClient) query(i int) pair {
	var buf [4]byte
	binary.BigEndian.PutUint32(buf[:], uint32(i))
	q, e := c.c.QueryBytes(buf[:], 2)
	check(e)
	return pair{q[0], q[1]}
}
func (c *colClient) recover(a pair) []byte {
	y, e := c.c.ReconstructBytes(a[:])
	check(e)
	return y.([]byte)
}
