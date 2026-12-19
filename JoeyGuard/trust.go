package main

import (
	"bytes"
	"crypto/x509"
	"io"
	"os"
	"path/filepath"
)

// Keep the trust anchor alongside the installed client, never in the imported profile.
func certificatePath() string {
	exe, err := os.Executable()
	if err != nil {
		return ""
	}
	exe, err = filepath.EvalSymlinks(exe)
	if err != nil {
		return ""
	}
	return filepath.Join(filepath.Dir(exe), "team-ca.pem")
}

func teamRoots(path string) (*x509.CertPool, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, certError
	}
	defer f.Close()
	const limit = 1 << 20
	data, err := io.ReadAll(io.LimitReader(f, limit+1))
	roots := x509.NewCertPool()
	if err != nil || len(data) > limit || bytes.Contains(data, []byte("PRIVATE KEY")) || !roots.AppendCertsFromPEM(data) {
		return nil, certError
	}
	return roots, nil
}
