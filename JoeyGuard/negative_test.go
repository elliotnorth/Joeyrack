package main

import (
	"context"
	"crypto/x509"
	"errors"
	"io"
	"net/http"
	"testing"
	"time"
)

func TestBadServer(t *testing.T) {
	for _, tt := range []struct {
		code   int
		cert   bool
		expect error
	}{{403, true, denied}, {200, true, mismatch}, {302, true, unreachable}, {200, false, certError}} {
		p, addr, roots := testPeer(t, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			w.WriteHeader(tt.code)
			io.WriteString(w, "<title>Not Joey</title>")
		}))
		if !tt.cert {
			roots = x509.NewCertPool()
		}
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		s, e := dialTeam(ctx, p, addr, roots)
		cancel()
		if s != nil {
			s.shutdown()
			t.Fatal("false positive")
		}
		if !errors.Is(e, tt.expect) {
			t.Fatal("unexpected error", e)
		}
	}
}
func TestNoPeer(t *testing.T) {
	p, e := parseProfile([]byte(config(fresh(), fresh())))
	if e != nil {
		t.Fatal(e)
	}
	ctx, cancel := context.WithTimeout(context.Background(), 300*time.Millisecond)
	defer cancel()
	s, e := dialTeam(ctx, p, "127.0.0.1:1", x509.NewCertPool())
	if s != nil || e == nil {
		t.Fatal("accepted without tunnel")
	}
}
