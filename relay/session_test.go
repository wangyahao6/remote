package main

import (
	"bufio"
	"bytes"
	"fmt"
	"io"
	"net"
	"strings"
	"testing"
	"time"
)

const testKey = "0123456789abcdef0123456789abcdef"
const otherKey = "fedcba9876543210fedcba9876543210"

type testPeer struct {
	t *testing.T
	c *net.TCPConn
	r *bufio.Reader
}

func listenForTest(t *testing.T) string {
	t.Helper()
	listener, err := net.ListenTCP("tcp4", &net.TCPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	done := make(chan struct{})
	t.Cleanup(func() {
		listener.Close()
		<-done
	})
	go func() {
		_ = serve(listener)
		close(done)
	}()
	return listener.Addr().String()
}

func dialForTest(t *testing.T, address string) *testPeer {
	t.Helper()
	connection, err := net.DialTimeout("tcp4", address, 5*time.Second)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { connection.Close() })
	if err := connection.SetDeadline(time.Now().Add(20 * time.Second)); err != nil {
		t.Fatal(err)
	}
	return &testPeer{t, connection.(*net.TCPConn), bufio.NewReader(connection)}
}

func (p *testPeer) write(message string) {
	p.t.Helper()
	if _, err := io.WriteString(p.c, message); err != nil {
		p.t.Fatal(err)
	}
}

func (p *testPeer) read() string {
	p.t.Helper()
	reply, err := p.r.ReadString('\n')
	if err != nil {
		p.t.Fatal(err)
	}
	return strings.TrimSuffix(reply, "\n")
}

func (p *testPeer) expect(want string) {
	p.t.Helper()
	if got := p.read(); got != want {
		p.t.Fatalf("got %q, want %q", got, want)
	}
}

func TestIndependentViewersAndUnregister(t *testing.T) {
	address := listenForTest(t)
	registration := dialForTest(t, address)
	registration.write("RDS1 REGISTER " + testKey + "\n")
	registration.expect("OK")
	dupe := dialForTest(t, address)
	dupe.write("RDS1 REGISTER " + testKey + "\n")
	dupe.expect("ERR key-in-use")
	wrong := dialForTest(t, address)
	wrong.write("RDS1 CONNECT " + otherKey + "\n")
	wrong.expect("ERR offline")

	var viewers, sharers []*testPeer
	for i := 0; i < maxViewers; i++ {
		viewer := dialForTest(t, address)
		viewer.write("RDS1 CONNECT " + testKey + "\n")
		open := strings.Fields(registration.read())
		if len(open) != 2 || open[0] != "OPEN" {
			t.Fatalf("unexpected OPEN: %v", open)
		}
		// Data coalesced with the header must survive the ownership handoff.
		sharer := dialForTest(t, address)
		sharer.write(fmt.Sprintf("RDS1 ATTACH %s %s\ninitial %d\n", testKey, open[1], i))
		sharer.expect("OK")
		viewer.expect("OK")
		viewer.expect(fmt.Sprintf("initial %d", i))

		replay := dialForTest(t, address)
		replay.write(fmt.Sprintf("RDS1 ATTACH %s %s\n", testKey, open[1]))
		replay.expect("ERR not-pending")
		viewers = append(viewers, viewer)
		sharers = append(sharers, sharer)
	}
	overflow := dialForTest(t, address)
	overflow.write("RDS1 CONNECT " + testKey + "\n")
	overflow.expect("ERR busy")
	for i := range viewers {
		viewers[i].write(fmt.Sprintf("input %d\n", i))
		sharers[i].write(fmt.Sprintf("frame %d\n", i))
	}
	for i := range viewers {
		sharers[i].expect(fmt.Sprintf("input %d", i))
		viewers[i].expect(fmt.Sprintf("frame %d", i))
	}
	registration.c.Close()
	for _, viewer := range viewers {
		if _, err := viewer.r.ReadByte(); err != io.EOF {
			t.Fatalf("registration exit should close viewer, got %v", err)
		}
	}
}

func TestBulkTransfer(t *testing.T) {
	address := listenForTest(t)
	registration := dialForTest(t, address)
	registration.write("RDS1 REGISTER " + testKey + "\n")
	registration.expect("OK")
	viewer := dialForTest(t, address)
	viewer.write("RDS1 CONNECT " + testKey + "\n")
	open := strings.Fields(registration.read())
	if len(open) != 2 || open[0] != "OPEN" {
		t.Fatalf("unexpected OPEN: %v", open)
	}
	sharer := dialForTest(t, address)
	sharer.write("RDS1 ATTACH " + testKey + " " + open[1] + "\n")
	viewer.expect("OK")
	sharer.expect("OK")

	payload := bytes.Repeat([]byte{0, 10, 255}, 64*1024)
	start := time.Now()
	if _, err := sharer.c.Write(payload); err != nil {
		t.Fatal(err)
	}
	received := make([]byte, len(payload))
	if _, err := io.ReadFull(viewer.r, received); err != nil || !bytes.Equal(payload, received) {
		t.Fatalf("received incomplete or changed payload, error: %v", err)
	}
	t.Logf("transferred %d verified bytes in %v", len(payload), time.Since(start).Round(time.Millisecond))
}
