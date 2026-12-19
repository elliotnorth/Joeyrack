package main

import (
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/tls"
	"crypto/x509"
	"math/big"
	"testing"
	"time"
)

func testCert(t *testing.T) tls.Certificate {
	k, e := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if e != nil {
		t.Fatal(e)
	}
	x := &x509.Certificate{SerialNumber: big.NewInt(1), DNSNames: []string{team}, NotBefore: time.Now().Add(-time.Minute), NotAfter: time.Now().Add(time.Hour), ExtKeyUsage: []x509.ExtKeyUsage{x509.ExtKeyUsageServerAuth}}
	b, e := x509.CreateCertificate(rand.Reader, x, x, &k.PublicKey, k)
	if e != nil {
		t.Fatal(e)
	}
	leaf, e := x509.ParseCertificate(b)
	if e != nil {
		t.Fatal(e)
	}
	return tls.Certificate{Certificate: [][]byte{b}, PrivateKey: k, Leaf: leaf}
}
