package main

import (
	"crypto/x509"
	"encoding/pem"
	"os"
	"path/filepath"
	"testing"
)

func TestTeamTrust(t *testing.T) {
	path := filepath.Join(t.TempDir(), "team-ca.pem")
	if _, err := teamRoots(path); err == nil {
		t.Fatal("missing certificate must not fall back to system trust")
	}
	if err := os.WriteFile(path, []byte("not a certificate"), 0600); err != nil {
		t.Fatal(err)
	}
	if _, err := teamRoots(path); err == nil {
		t.Fatal("malformed certificate accepted")
	}
	cert := testCert(t)
	if err := os.WriteFile(path, pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: cert.Leaf.Raw}), 0600); err != nil {
		t.Fatal(err)
	}
	pool, err := teamRoots(path)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := cert.Leaf.Verify(x509.VerifyOptions{DNSName: team, Roots: pool}); err != nil {
		t.Fatal(err)
	}
	if _, err := cert.Leaf.Verify(x509.VerifyOptions{DNSName: "wrong.invalid", Roots: pool}); err == nil {
		t.Fatal("wrong name accepted")
	}
}
