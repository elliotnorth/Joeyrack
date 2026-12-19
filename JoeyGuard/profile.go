package main

import (
	"bytes"
	"crypto/ecdh"
	"encoding/base64"
	"errors"
	"net/netip"
	"strings"
)

const maxProfile = 8192

var invalid = errors.New("Choose a complete JoeyRack.conf for a Team device, not the invitation or settings file.")

type profile struct {
	addr          netip.Addr
	private, peer [32]byte
}

func parseProfile(data []byte) (profile, error) {
	var p profile
	if len(data) > maxProfile || bytes.IndexByte(data, 0) >= 0 {
		return p, invalid
	}
	section := ""
	got := map[string]bool{}
	for _, line := range strings.Split(string(data), "\n") {
		line = strings.TrimSpace(line)
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		if line == "[Interface]" && section == "" || line == "[Peer]" && section == "[Interface]" {
			section = line
			continue
		}
		k, v, ok := strings.Cut(line, "=")
		k = section + strings.TrimSpace(k)
		v = strings.TrimSpace(v)
		if !ok || got[k] {
			return profile{}, invalid
		}
		got[k] = true
		switch k {
		case "[Interface]PrivateKey", "[Peer]PublicKey":
			raw, err := base64.StdEncoding.Strict().DecodeString(v)
			if err != nil || len(raw) != 32 || base64.StdEncoding.EncodeToString(raw) != v || [32]byte(raw) == [32]byte{} {
				return profile{}, invalid
			}
			if section == "[Interface]" {
				p.private = [32]byte(raw)
			} else {
				p.peer = [32]byte(raw)
			}
			clear(raw)
		case "[Interface]Address":
			ip, e := netip.ParsePrefix(v)
			if e != nil || ip.Bits() != 32 || !netip.MustParsePrefix(memberPrefix).Contains(ip.Addr()) {
				return profile{}, invalid
			}
			p.addr = ip.Addr()
		case "[Peer]AllowedIPs":
			if v != peerIP+"/32" {
				return profile{}, invalid
			}
		case "[Peer]Endpoint":
			if v != endpoint+":"+endpointPort {
				return profile{}, invalid
			}
		case "[Peer]PersistentKeepalive":
			if v != "25" {
				return profile{}, invalid
			}
		default:
			return profile{}, invalid
		}
	}
	if len(got) != 6 {
		return profile{}, invalid
	}
	key, e := ecdh.X25519().NewPrivateKey(p.private[:])
	if e != nil {
		return profile{}, invalid
	}
	pub, e := ecdh.X25519().NewPublicKey(p.peer[:])
	if e != nil || pub.Equal(key.PublicKey()) {
		return profile{}, invalid
	}
	secret, e := key.ECDH(pub)
	clear(secret)
	if e != nil {
		return profile{}, invalid
	}
	return p, nil
}
