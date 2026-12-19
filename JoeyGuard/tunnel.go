package main

import (
	"context"
	"crypto/rand"
	"crypto/tls"
	"crypto/x509"
	"encoding/hex"
	"errors"
	"fmt"
	"golang.zx2c4.com/wireguard/conn"
	"golang.zx2c4.com/wireguard/device"
	"golang.zx2c4.com/wireguard/tun/netstack"
	"io"
	"net"
	"net/http"
	"net/netip"
	"strings"
	"sync"
	"time"
)

func token() string { var b [24]byte; rand.Read(b[:]); return hex.EncodeToString(b[:]) }

var unreachable = errors.New("No verified reply from JoeyRack. Check this device’s approval and network, then retry.")
var denied = errors.New("JoeyRack denied access. Ask the owner to check this device.")
var certError = errors.New("The JoeyRack certificate didn’t verify. Check your clock or contact the owner.")
var mismatch = errors.New("The server did not return the JoeyRack dashboard.")

type session struct {
	host, entry, guard string
	dev                *device.Device
	transport          *http.Transport
	ctx                context.Context
	cancel             context.CancelFunc
	once               sync.Once
}

func (s *session) shutdown() {
	s.once.Do(func() { s.cancel(); s.transport.CloseIdleConnections(); s.dev.Close() })
}
func start(ctx context.Context, p profile) (*session, error) {
	ips, e := net.DefaultResolver.LookupNetIP(ctx, "ip4", endpoint)
	if e != nil || len(ips) == 0 {
		return nil, errors.New("Can’t resolve the JoeyRack server. Check your network.")
	}
	roots, trustErr := teamRoots(certificatePath())
	if trustErr != nil {
		return nil, certError
	}
	return dialTeam(ctx, p, net.JoinHostPort(ips[0].Unmap().String(), endpointPort), roots)
}
func dialTeam(ctx context.Context, p profile, addr string, roots *x509.CertPool) (*session, error) {
	if _, e := netip.ParseAddrPort(addr); e != nil {
		return nil, unreachable
	}
	tun, stack, e := netstack.CreateNetTUN([]netip.Addr{p.addr}, nil, 1280)
	if e != nil {
		return nil, unreachable
	}
	wg := device.NewDevice(tun, conn.NewDefaultBind(), device.NewLogger(device.LogLevelSilent, ""))
	e = wg.IpcSet(fmt.Sprintf("private_key=%x\npublic_key=%x\nendpoint=%s\nallowed_ip=%s/32\npersistent_keepalive_interval=25\n", p.private, p.peer, addr, peerIP))
	clear(p.private[:])
	if e != nil || wg.Up() != nil {
		wg.Close()
		return nil, unreachable
	}
	life, stop := context.WithCancel(context.Background())
	s := &session{dev: wg, ctx: life, cancel: stop, host: "jr-" + token() + ".localhost", entry: token(), guard: token()}
	s.transport = &http.Transport{TLSClientConfig: &tls.Config{ServerName: team, RootCAs: roots, MinVersion: tls.VersionTLS12}, TLSHandshakeTimeout: 5 * time.Second, ResponseHeaderTimeout: 40 * time.Second, IdleConnTimeout: 35 * time.Second, MaxIdleConnsPerHost: 4,
		DialContext: func(ctx context.Context, network, address string) (net.Conn, error) {
			if address != team+":443" || life.Err() != nil {
				return nil, unreachable
			}
			ctx, cancel := context.WithTimeout(ctx, 8*time.Second)
			defer cancel()
			off := context.AfterFunc(life, cancel)
			defer off()
			return stack.DialContext(ctx, "tcp4", peerIP+":443")
		}}
	if e = s.health(ctx); e != nil {
		s.shutdown()
		return nil, e
	}
	return s, nil
}
func (s *session) health(ctx context.Context) error {
	if s.ctx.Err() != nil {
		return unreachable
	}
	ctx, cancel := context.WithTimeout(ctx, 10*time.Second)
	defer cancel()
	off := context.AfterFunc(s.ctx, cancel)
	defer off()
	req, _ := http.NewRequestWithContext(ctx, "GET", teamURL+"/", nil)
	resp, e := s.transport.RoundTrip(req)
	if e != nil {
		var v *tls.CertificateVerificationError
		if errors.As(e, &v) {
			return certError
		}
		return unreachable
	}
	defer resp.Body.Close()
	if resp.StatusCode == 403 || resp.StatusCode == 401 {
		return denied
	}
	if resp.StatusCode != 200 {
		return unreachable
	}
	b, e := io.ReadAll(io.LimitReader(resp.Body, 256<<10))
	if e != nil {
		return unreachable
	}
	if !strings.Contains(string(b), "<title>JoeyRack Home</title>") || !strings.Contains(string(b), `href="/files/Team/"`) {
		return mismatch
	}
	return nil
}
