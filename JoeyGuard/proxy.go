package main

import (
	"context"
	"io"
	"log"
	"net/http"
	"net/http/httputil"
	"net/url"
	"strings"
)

const guardName = "JR_Local_Access"

func refuse(w http.ResponseWriter) { http.Error(w, "Unavailable", 403) }
func (s *session) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	local := "http://" + s.host
	if s.ctx.Err() != nil || r.Host != s.host || r.URL.IsAbs() || r.Method == "CONNECT" {
		refuse(w)
		return
	}
	w.Header().Set("Cache-Control", "no-store")
	w.Header().Set("Referrer-Policy", "no-referrer")
	// Establish a host-only browser session before loading any of the Team site.
	if r.Method == "GET" && r.URL.Path == "/open/"+s.entry && r.URL.RawQuery == "" {
		http.SetCookie(w, &http.Cookie{Name: guardName, Value: s.guard, Path: "/", HttpOnly: true, SameSite: http.SameSiteStrictMode})
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		w.Header().Set("Content-Security-Policy", "default-src 'none'; frame-ancestors 'none'; script-src 'unsafe-inline'")
		io.WriteString(w, `<!doctype html><title>JoeyRack</title><script>location.replace('/') </script><a href="/">Open JoeyRack</a>`)
		return
	}
	guard, e := r.Cookie(guardName)
	origin := r.Header.Get("Origin")
	site := r.Header.Get("Sec-Fetch-Site")
	if e != nil || guard.Value != s.guard || (origin != "" && origin != local) || (site != "" && site != "same-origin" && site != "none") || (r.Method != "GET" && r.Method != "HEAD" && origin != local) {
		refuse(w)
		return
	}
	if r.Header.Get("Service-Worker") != "" || r.Header.Get("Sec-Fetch-Dest") == "serviceworker" {
		refuse(w)
		return
	}
	ctx, cancel := context.WithCancel(r.Context())
	defer cancel()
	stop := context.AfterFunc(s.ctx, cancel)
	defer stop()
	target, _ := url.Parse(teamURL)
	rp := httputil.ReverseProxy{Transport: s.transport, ErrorLog: log.New(io.Discard, "", 0), Rewrite: func(p *httputil.ProxyRequest) {
		p.SetURL(target)
		p.Out.Host = team
		h := p.Out.Header
		h.Del("Cookie")
		for _, cookie := range p.In.Cookies() {
			if cookie.Name != guardName {
				p.Out.AddCookie(cookie)
			}
		}
		for _, key := range []string{"Referer", "Forwarded", "X-Real-IP", "X-Original-URL", "X-Rewrite-URL", "X-Forwarded-Port"} {
			h.Del(key)
		}
		if origin != "" {
			h.Set("Origin", teamURL)
		}
	}, ModifyResponse: func(r *http.Response) error {
		h := r.Header
		h.Set("Cache-Control", "no-store")
		h.Set("Referrer-Policy", "no-referrer")
		h.Set("X-Frame-Options", "DENY")
		h.Del("Alt-Svc")
		h.Del("Strict-Transport-Security")
		h.Del("Access-Control-Allow-Origin")
		h.Del("Access-Control-Allow-Credentials")
		h.Add("Content-Security-Policy", "frame-ancestors 'none'; form-action 'self'; base-uri 'self'")
		if dest := h.Get("Location"); dest != "" {
			u, err := url.Parse(dest)
			if err != nil || u.User != nil || u.Opaque != "" || strings.Contains(dest, "\\") || strings.HasPrefix(dest, "//") || ((u.IsAbs() || u.Host != "") && (u.Scheme != "https" || u.Host != team)) {
				return mismatch
			}
			if u.IsAbs() {
				u.Host = s.host
				u.Scheme = "http"
				h.Set("Location", u.String())
			}
		}
		cookies := r.Cookies()
		h.Del("Set-Cookie")
		for _, c := range cookies {
			if c.Name != guardName {
				c.Domain = ""
				h.Add("Set-Cookie", c.String())
			}
		}
		return nil
	}, ErrorHandler: func(w http.ResponseWriter, r *http.Request, err error) {
		http.Error(w, "Team connection interrupted. Reconnect in JoeyGuard.", 502)
	}}
	rp.ServeHTTP(w, r.WithContext(ctx))
}
