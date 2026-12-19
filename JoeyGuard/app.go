package main

import (
	"context"
	"crypto/subtle"
	_ "embed"
	"encoding/json"
	"io"
	"net"
	"net/http"
	"sync"
	"time"
)

//go:embed index.html
var page []byte

type app struct {
	mu         sync.Mutex
	host, key  string
	dial       func(context.Context, profile) (*session, error)
	cfg        *profile
	active     *session
	attempt    context.CancelFunc
	generation uint64
	err        string
	last       time.Time
	quit       chan struct{}
	stop       sync.Once
}

func newApp(host string) *app {
	return &app{host: host, key: token(), dial: start, quit: make(chan struct{}), last: time.Now()}
}
func (a *app) drop() {
	a.generation++
	if a.attempt != nil {
		a.attempt()
		a.attempt = nil
	}
	if a.active != nil {
		a.active.shutdown()
		a.active = nil
	}
	a.err = ""
}
func (a *app) disconnect() { a.mu.Lock(); defer a.mu.Unlock(); a.drop() }
func (a *app) forget() {
	if a.cfg != nil {
		clear(a.cfg.private[:])
		a.cfg = nil
	}
}
func (a *app) connect() {
	if a.cfg == nil || a.attempt != nil || a.active != nil {
		return
	}
	a.err = ""
	a.generation++
	id := a.generation
	ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
	a.attempt = cancel
	go func(p profile) {
		defer cancel()
		s, err := a.dial(ctx, p)
		clear(p.private[:])
		a.mu.Lock()
		defer a.mu.Unlock()
		if id != a.generation {
			if s != nil {
				s.shutdown()
			}
			return
		}
		a.attempt = nil
		if err != nil {
			a.err = err.Error()
			return
		}
		_, port, _ := net.SplitHostPort(a.host)
		s.host = net.JoinHostPort(s.host, port)
		a.active = s
		go a.watch(s)
	}(*a.cfg)
}
func (a *app) watch(s *session) {
	tick := time.NewTicker(25 * time.Second)
	defer tick.Stop()
	for {
		select {
		case <-s.ctx.Done():
			return
		case <-tick.C:
			if err := s.health(s.ctx); err != nil {
				a.mu.Lock()
				if a.active == s {
					a.drop()
					a.err = err.Error()
				}
				a.mu.Unlock()
				return
			}
		}
	}
}
func (a *app) snapshot() map[string]string {
	out := map[string]string{"state": "empty"}
	if endpoint == "vpn.example.invalid" || team == "team.example.invalid" {
		out["setup"] = "Set the network details in site.go and rebuild before importing your profile."
	}
	switch {
	case a.active != nil:
		out["state"] = "online"
		out["url"] = "http://" + a.active.host + "/open/" + a.active.entry
	case a.attempt != nil:
		out["state"] = "connecting"
	case a.cfg != nil:
		out["state"] = "ready"
		out["error"] = a.err
	}
	return out
}
func (a *app) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	w.Header().Set("Cache-Control", "no-store")
	w.Header().Set("Referrer-Policy", "no-referrer")
	w.Header().Set("X-Content-Type-Options", "nosniff")
	if r.Host != a.host {
		a.mu.Lock()
		s := a.active
		a.mu.Unlock()
		if s != nil && r.Host == s.host {
			s.ServeHTTP(w, r)
			return
		}
		refuse(w)
		return
	}
	w.Header().Set("Content-Security-Policy", "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; img-src data:; connect-src 'self'; frame-ancestors 'none'; form-action 'none'; base-uri 'none'; worker-src 'none'")
	if r.Method == "GET" && r.URL.Path == "/" {
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		w.Write(page)
		return
	}
	if r.Method != "POST" || r.URL.IsAbs() || r.Header.Get("Origin") != "http://"+a.host || subtle.ConstantTimeCompare([]byte(r.Header.Get("X-Connect")), []byte(a.key)) != 1 {
		refuse(w)
		return
	}
	var p profile
	if r.URL.Path == "/api/import" {
		raw, e := io.ReadAll(http.MaxBytesReader(w, r.Body, maxProfile))
		defer clear(raw)
		if e != nil {
			http.Error(w, invalid.Error(), 400)
			return
		}
		p, e = parseProfile(raw)
		if e != nil {
			http.Error(w, invalid.Error(), 400)
			return
		}
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	a.last = time.Now()
	switch r.URL.Path {
	case "/api/import":
		if a.active != nil || a.attempt != nil {
			http.Error(w, "Disconnect first.", 409)
			return
		}
		a.forget()
		a.cfg = &p
		a.err = ""
	case "/api/connect":
		a.connect()
	case "/api/disconnect":
		a.drop()
	case "/api/forget":
		a.drop()
		a.forget()
	case "/api/quit":
		a.drop()
		a.forget()
		a.stop.Do(func() { close(a.quit) })
	case "/api/status":
	default:
		refuse(w)
		return
	}
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(a.snapshot())
}
