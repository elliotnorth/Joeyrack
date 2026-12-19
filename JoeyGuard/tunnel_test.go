package main

import (
	"context"
	"crypto/ecdh"
	"crypto/rand"
	"crypto/tls"
	"crypto/x509"
	"encoding/base64"
	"fmt"
	"golang.zx2c4.com/wireguard/conn"
	"golang.zx2c4.com/wireguard/device"
	"golang.zx2c4.com/wireguard/tun/netstack"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/netip"
	"strings"
	"testing"
	"time"
)

func fresh() *ecdh.PrivateKey {
	k, e := ecdh.X25519().GenerateKey(rand.Reader)
	if e != nil {
		panic(e)
	}
	return k
}
func config(c, h *ecdh.PrivateKey) string {
	return fmt.Sprintf("[Interface]\nPrivateKey = %s\nAddress = 192.0.2.64/32\n[Peer]\nPublicKey = %s\nEndpoint = %s:%s\nAllowedIPs = 192.0.2.1/32\nPersistentKeepalive = 25\n", base64.StdEncoding.EncodeToString(c.Bytes()), base64.StdEncoding.EncodeToString(h.PublicKey().Bytes()), endpoint, endpointPort)
}
func TestImport(t *testing.T) {
	s := config(fresh(), fresh())
	if _, err := parseProfile([]byte(s)); err != nil {
		t.Fatal(err)
	}
	for _, bad := range []string{strings.Replace(s, ".64/", ".3/", 1), strings.Replace(s, "192.0.2.1/32", "0.0.0.0/0", 1), strings.Replace(s, endpoint, "unexpected.invalid", 1), s + "PostUp = true\n", strings.Replace(s, "PrivateKey", "X", 1), s + s, "", s + strings.Repeat(" ", 9000)} {
		if _, err := parseProfile([]byte(bad)); err == nil {
			t.Fatal("invalid profile accepted")
		}
	}
}
func testPeer(t *testing.T, handler http.Handler) (profile, string, *x509.CertPool) {
	t.Helper()
	c, h := fresh(), fresh()
	p, err := parseProfile([]byte(config(c, h)))
	if err != nil {
		t.Fatal(err)
	}
	tun, ns, err := netstack.CreateNetTUN([]netip.Addr{netip.MustParseAddr("192.0.2.1")}, nil, 1280)
	if err != nil {
		t.Fatal(err)
	}
	wg := device.NewDevice(tun, conn.NewDefaultBind(), device.NewLogger(device.LogLevelSilent, ""))
	t.Cleanup(wg.Close)
	u, err := net.ListenPacket("udp4", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	a := u.LocalAddr().(*net.UDPAddr)
	u.Close()
	if err = wg.IpcSet(fmt.Sprintf("private_key=%x\nlisten_port=%d\npublic_key=%x\nallowed_ip=192.0.2.64/32\n", h.Bytes(), a.Port, c.PublicKey().Bytes())); err != nil {
		t.Fatal("test peer setup")
	}
	if err = wg.Up(); err != nil {
		t.Fatal(err)
	}
	ln, err := ns.ListenTCPAddrPort(netip.MustParseAddrPort("192.0.2.1:443"))
	if err != nil {
		t.Fatal(err)
	}
	cert := testCert(t)
	roots := x509.NewCertPool()
	roots.AddCert(cert.Leaf)
	srv := &http.Server{Handler: handler, TLSConfig: &tls.Config{Certificates: []tls.Certificate{cert}}}
	go srv.Serve(tls.NewListener(ln, srv.TLSConfig))
	t.Cleanup(func() { srv.Close() })
	return p, a.String(), roots
}
func TestTunnel(t *testing.T) {
	p, addr, roots := testPeer(t, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Host != team {
			http.Error(w, "wrong host", 421)
			return
		}
		if r.URL.Path == "/" {
			io.WriteString(w, "<title>JoeyRack Home</title><a href=\"/files/Team/\">")
			return
		}
		io.Copy(w, r.Body)
	}))
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	s, err := dialTeam(ctx, p, addr, roots)
	if err != nil {
		t.Fatal(err)
	}
	defer s.shutdown()
	if err = s.health(ctx); err != nil {
		t.Fatal(err)
	}
	r := httptest.NewRequest("POST", "/files/Team/Shared/", strings.NewReader("transfer check"))
	r.Host = s.host
	r.Header.Set("Origin", "http://"+s.host)
	r.AddCookie(&http.Cookie{Name: guardName, Value: s.guard})
	w := httptest.NewRecorder()
	s.ServeHTTP(w, r)
	if w.Code != 200 || w.Body.String() != "transfer check" {
		t.Fatal("roundtrip failed", w.Code)
	}
	for _, bad := range []string{"host", "origin", "cross-site"} {
		r := httptest.NewRequest("GET", "/", nil)
		r.Host = s.host
		r.AddCookie(&http.Cookie{Name: guardName, Value: s.guard})
		switch bad {
		case "host":
			r.Host = "unknown"
		case "origin":
			r.Header.Set("Origin", "https://example.org")
		case "cross-site":
			r.Header.Set("Sec-Fetch-Site", "cross-site")
		}
		w := httptest.NewRecorder()
		s.ServeHTTP(w, r)
		if w.Code != 403 {
			t.Fatal(bad, w.Code)
		}
	}
	s.shutdown()
	if s.health(ctx) == nil {
		t.Fatal("closed tunnel still working")
	}
	t.Log("real WireGuard over local UDP, verified TLS and Team POST roundtrip, origin controls and shutdown passed")
}
