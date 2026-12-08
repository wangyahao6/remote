package main

import (
	"bufio"
	"encoding/hex"
	"flag"
	"fmt"
	"log"
	"net"
	"strings"
	"time"
)

const (
	handshakeTimeout = 12 * time.Second
	maxViewers       = 4
	maxConnections   = 64
)

type peer struct {
	*net.TCPConn
	input *bufio.Reader
}

func (p *peer) line() ([]string, bool) {
	line, err := p.input.ReadSlice('\n')
	return strings.Fields(string(line)), err == nil
}

func (p *peer) reply(message string) error {
	if err := p.SetWriteDeadline(time.Now().Add(handshakeTimeout)); err != nil {
		return err
	}
	_, err := fmt.Fprintln(p, message)
	return err
}

func validKey(key string) bool {
	if len(key) != 32 || key != strings.ToLower(key) {
		return false
	}
	_, err := hex.DecodeString(key)
	return err == nil
}

func (r *relay) handle(conn *net.TCPConn) {
	p := &peer{conn, bufio.NewReaderSize(conn, 256)}
	owned := true
	defer func() {
		if owned {
			p.Close()
		}
	}()
	_ = p.SetReadDeadline(time.Now().Add(handshakeTimeout))
	words, ok := p.line()
	if !ok || len(words) < 3 || words[0] != "RDS1" || !validKey(words[2]) {
		_ = p.reply("ERR bad-request")
		return
	}
	_ = p.SetReadDeadline(time.Time{})
	switch {
	case len(words) == 3 && words[1] == "REGISTER":
		r.register(p, words[2])
	case len(words) == 3 && words[1] == "CONNECT":
		r.connect(p, words[2])
	case len(words) == 4 && words[1] == "ATTACH":
		owned = !r.attach(p, words[2], words[3])
	default:
		_ = p.reply("ERR bad-request")
	}
}

func serve(listener *net.TCPListener) error {
	r := relay{shares: make(map[string]*share)}
	slots := make(chan struct{}, maxConnections)
	for {
		conn, err := listener.AcceptTCP()
		if err != nil {
			return err
		}
		select {
		case slots <- struct{}{}:
			go func() {
				defer func() { <-slots }()
				r.handle(conn)
			}()
		default:
			conn.Close()
		}
	}
}

func main() {
	address := flag.String("listen", "127.0.0.1:47470", "private TCP listen address")
	flag.Parse()
	listener, err := net.Listen("tcp4", *address)
	if err != nil {
		log.Fatal(err)
	}
	log.Printf("listening on %s", listener.Addr())
	log.Fatal(serve(listener.(*net.TCPListener)))
}
