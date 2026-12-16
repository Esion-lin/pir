// One executable per implementation, same driver and TCP framing for all.
// The two servers have no route to the outside and learn only their share.
package main

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"fmt"
	"io"
	"math/rand"
	"net"
	"os"
	"runtime"
	"strconv"
	"time"
)

type pair [2][]byte
type client interface {
	setup(pair)
	query(int) pair
	recover(pair) []byte
}

type server interface {
	setup() []byte
	answer([]byte) []byte
}

var n, b, rounds int
var name string
var addresses = [2]string{"10.83.0.2:41231", "10.83.1.2:41231"}
var le = binary.LittleEndian

func check(err error) {
	if err != nil {
		panic(err)
	}
}
func ensure(ok bool) {
	if !ok {
		panic("unexpected size, role or value")
	}
}
func number(s string) int        { v, e := strconv.Atoi(s); check(e); return v }
func ms(start time.Time) float64 { return float64(time.Since(start)) / 1e6 }
func emit(x any)                 { check(json.NewEncoder(os.Stdout).Encode(x)) }

func write(c net.Conn, x []byte) {
	ensure(len(x) < 1<<30)
	buf := make([]byte, 4+len(x))
	le.PutUint32(buf, uint32(len(x)))
	copy(buf[4:], x)
	_, e := c.Write(buf)
	check(e)
}
func read(c net.Conn) []byte {
	var header [4]byte
	_, e := io.ReadFull(c, header[:])
	check(e)
	l := le.Uint32(header[:])
	ensure(l < 1<<30)
	x := make([]byte, l)
	_, e = io.ReadFull(c, x)
	check(e)
	return x
}

func serve(side int, db []byte) {
	s := newServer(side, db)
	l, e := net.Listen("tcp4", addresses[side])
	check(e)
	defer l.Close()
	fmt.Println("ready")
	c, e := l.Accept()
	check(e)
	defer c.Close()
	check(c.SetDeadline(time.Now().Add(10 * time.Minute)))
	ensure(len(read(c)) == 0)
	t := time.Now()
	init := s.setup()
	setup := ms(t)
	write(c, init)
	samples := make([]float64, 0, rounds+1)
	for r := -1; r < rounds; r++ {
		q := read(c)
		t = time.Now()
		a := s.answer(q)
		samples = append(samples, ms(t))
		write(c, a)
	}
	emit(map[string]any{"setup_ms": setup, "service": samples})
}

type links [2]net.Conn

func (cs links) exchange(x pair) (a pair) {
	done := make(chan int, 2)
	for j := 0; j < 2; j++ {
		go func(i int) { write(cs[i], x[i]); a[i] = read(cs[i]); done <- i }(j)
	}
	<-done
	<-done
	return
}

func size(x pair) int { ensure(len(x[0]) == len(x[1])); return len(x[0]) + len(x[1]) }
func run(db []byte) {
	c := newClient()
	var cs links
	for j, addr := range addresses {
		conn, e := net.DialTimeout("tcp4", addr, 5*time.Second)
		check(e)
		defer conn.Close()
		check(conn.SetDeadline(time.Now().Add(10 * time.Minute)))
		cs[j] = conn
	}
	start := time.Now()
	init := cs.exchange(pair{})
	c.setup(init)
	setup := ms(start)
	emit(map[string]any{"setup_ms": setup, "setup_bytes": size(init)})
	init = pair{}
	runtime.GC()
	rng := rand.New(rand.NewSource(20261215))
	for r := -1; r < rounds; r++ {
		i := rng.Intn(n)
		t0 := time.Now()
		q := c.query(i)
		t1 := time.Now()
		a := cs.exchange(q)
		t2 := time.Now()
		y := c.recover(a)
		t3 := time.Now()
		if !bytes.Equal(y, db[b*i:b*(i+1)]) {
			panic(fmt.Sprintf("%s mismatch at round %d index %d", name, r, i))
		}
		emit(map[string]any{"round": r, "index": i, "up": size(q), "down": size(a),
			"query_ms": float64(t1.Sub(t0)) / 1e6, "verify_ms": float64(t3.Sub(t2)) / 1e6, "elapsed_ms": float64(t3.Sub(t0)) / 1e6})
	}
}

func main() {
	ensure(len(os.Args) == 6)
	name = os.Args[1]
	n = number(os.Args[2])
	b = number(os.Args[3])
	rounds = number(os.Args[4])
	ensure(n >= 256 && n <= 1<<24 && n&(n-1) == 0 && b >= 16 && b <= 1<<20 && n*b <= 1<<29 && rounds > 0 && rounds <= 10000)
	db := make([]byte, n*b)
	_, err := rand.New(rand.NewSource(841120)).Read(db)
	check(err)
	if os.Args[5] == "client" {
		run(db)
	} else {
		serve(number(os.Args[5]), db)
	}
}
