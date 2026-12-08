package main

import (
	"crypto/rand"
	"encoding/hex"
	"io"
	"sync"
	"time"
)

type relay struct {
	mu     sync.Mutex
	shares map[string]*share
}

type share struct {
	control *peer
	done    chan struct{}
	write   sync.Mutex
	pending map[string]chan *peer
	viewers int
}

func (r *relay) register(p *peer, key string) {
	s := &share{control: p, done: make(chan struct{}), pending: make(map[string]chan *peer)}
	s.write.Lock()
	r.mu.Lock()
	if r.shares[key] != nil {
		r.mu.Unlock()
		s.write.Unlock()
		_ = p.reply("ERR key-in-use")
		return
	}
	r.shares[key] = s
	r.mu.Unlock()
	defer func() {
		r.mu.Lock()
		delete(r.shares, key)
		close(s.done)
		r.mu.Unlock()
	}()
	err := p.reply("OK")
	s.write.Unlock()
	if err == nil {
		_, _ = p.input.ReadByte()
	}
}

func (r *relay) connect(viewer *peer, key string) {
	var nonce [16]byte
	if _, err := rand.Read(nonce[:]); err != nil {
		_ = viewer.reply("ERR internal")
		return
	}
	id := hex.EncodeToString(nonce[:])
	arrival := make(chan *peer)
	r.mu.Lock()
	s := r.shares[key]
	if s == nil || s.viewers >= maxViewers {
		r.mu.Unlock()
		if s == nil {
			_ = viewer.reply("ERR offline")
		} else {
			_ = viewer.reply("ERR busy")
		}
		return
	}
	s.viewers++
	s.pending[id] = arrival
	r.mu.Unlock()
	defer func() {
		r.mu.Lock()
		delete(s.pending, id)
		s.viewers--
		r.mu.Unlock()
	}()

	s.write.Lock()
	err := s.control.reply("OPEN " + id)
	s.write.Unlock()
	if err != nil {
		_ = viewer.reply("ERR offline")
		return
	}
	timer := time.NewTimer(handshakeTimeout)
	defer timer.Stop()
	select {
	case sharer := <-arrival:
		defer sharer.Close()
		if sharer.reply("OK") == nil && viewer.reply("OK") == nil {
			bridge(viewer, sharer, s.done)
		}
	case <-s.done:
		_ = viewer.reply("ERR offline")
	case <-timer.C:
		_ = viewer.reply("ERR timeout")
	}
}

func (r *relay) attach(p *peer, key, id string) bool {
	r.mu.Lock()
	s := r.shares[key]
	var arrival chan *peer
	if s != nil {
		arrival = s.pending[id]
		delete(s.pending, id)
	}
	r.mu.Unlock()
	if arrival != nil {
		timer := time.NewTimer(handshakeTimeout)
		defer timer.Stop()
		select {
		case arrival <- p:
			return true
		case <-timer.C:
		case <-s.done:
		}
	}
	_ = p.reply("ERR not-pending")
	return false
}

func bridge(viewer, sharer *peer, shareClosed <-chan struct{}) {
	for _, p := range []*peer{viewer, sharer} {
		_ = p.SetDeadline(time.Time{})
	}
	finished := make(chan struct{}, 2)
	copyTo := func(dst, src *peer) {
		_, err := io.Copy(dst, src.input)
		if err != nil {
			_ = dst.Close()
			_ = src.Close()
		} else {
			_ = dst.CloseWrite()
		}
		finished <- struct{}{}
	}
	go copyTo(viewer, sharer)
	go copyTo(sharer, viewer)
	for i := 0; i < 2; i++ {
		select {
		case <-finished:
		case <-shareClosed:
			_ = viewer.Close()
			_ = sharer.Close()
			<-finished
		}
	}
}
