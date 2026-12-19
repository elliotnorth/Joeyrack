package main

import (
	"context"
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func TestController(t *testing.T) {
	a := newApp("127.0.0.1:19341")
	defer a.disconnect()
	post := func(op, body, auth, origin string) *httptest.ResponseRecorder {
		req := httptest.NewRequest("POST", "/api/"+op, strings.NewReader(body))
		req.Host = a.host
		req.Header.Set("Origin", origin)
		req.Header.Set("X-Connect", auth)
		w := httptest.NewRecorder()
		a.ServeHTTP(w, req)
		return w
	}
	local := "http://" + a.host
	for _, bad := range []struct{ auth, origin string }{{a.key, "https://example.org"}, {"", local}, {"no", local}, {a.key, "null"}} {
		if post("status", "", bad.auth, bad.origin).Code != 403 {
			t.Fatal("control authorization")
		}
	}
	call := func(op, body string) map[string]string {
		w := post(op, body, a.key, local)
		out := map[string]string{}
		if w.Code != 200 || json.Unmarshal(w.Body.Bytes(), &out) != nil {
			t.Fatal("unexpected command result", op, w.Code)
		}
		return out
	}
	if call("status", "")["state"] != "empty" {
		t.Fatal("new app")
	}
	if post("import", "not a profile", a.key, local).Code != 400 {
		t.Fatal("invalid file accepted")
	}
	p, addr, roots := testPeer(t, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		io.WriteString(w, `<title>JoeyRack Home</title><a href="/files/Team/">`)
	}))
	a.dial = func(ctx context.Context, _ profile) (*session, error) { return dialTeam(ctx, p, addr, roots) }
	raw := config(fresh(), fresh())
	if call("import", raw)["state"] != "ready" {
		t.Fatal("import")
	}
	call("connect", "")
	limit := time.Now().Add(10 * time.Second)
	var out map[string]string
	for time.Now().Before(limit) {
		out = call("status", "")
		if out["state"] != "connecting" {
			break
		}
		time.Sleep(25 * time.Millisecond)
	}
	if out["state"] != "online" || !strings.HasPrefix(out["url"], "http://jr-") {
		t.Fatal("not online", out["state"])
	}
	if strings.Contains(post("status", "", a.key, local).Body.String(), strings.Split(raw, "\n")[1][13:]) {
		t.Fatal("profile disclosed")
	}
	if call("disconnect", "")["state"] != "ready" || call("forget", "")["state"] != "empty" {
		t.Fatal("disconnect / forget")
	}
}
