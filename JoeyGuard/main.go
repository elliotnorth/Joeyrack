package main

import (
	"context"
	"io"
	"log"
	"net"
	"net/http"
	"os"
	"os/exec"
	"os/signal"
	"runtime"
	"time"
)

func launch(url string) error {
	var c *exec.Cmd
	switch runtime.GOOS {
	case "darwin":
		c = exec.Command("/usr/bin/open", url)
	case "windows":
		c = exec.Command("rundll32.exe", "url.dll,FileProtocolHandler", url)
	default:
		if _, e := exec.LookPath("xdg-open"); e == nil {
			c = exec.Command("xdg-open", url)
		} else {
			c = exec.Command("gio", "open", url)
		}
	}
	if e := c.Start(); e != nil {
		return e
	}
	go c.Wait()
	return nil
}
func main() {
	ln, e := net.Listen("tcp4", "127.0.0.1:0")
	if e != nil {
		os.Exit(1)
	}
	defer ln.Close()
	_, port, _ := net.SplitHostPort(ln.Addr().String())
	a := newApp(net.JoinHostPort("connect-"+token()+".localhost", port))
	defer a.disconnect()
	server := &http.Server{Handler: a, ReadHeaderTimeout: 6 * time.Second, IdleTimeout: 65 * time.Second, MaxHeaderBytes: 65536, ErrorLog: log.New(io.Discard, "", 0)}
	ctx, cancel := signal.NotifyContext(context.Background(), os.Interrupt)
	defer cancel()
	go func() { server.Serve(ln); cancel() }()
	if launch("http://"+a.host+"/#"+a.key) != nil {
		os.Exit(2)
	}
	ticker := time.NewTicker(10 * time.Second)
	defer ticker.Stop()
run:
	for {
		select {
		case <-ctx.Done():
			break run
		case <-a.quit:
			break run
		case <-ticker.C:
			a.mu.Lock()
			expired := time.Since(a.last) > 180*time.Second
			a.mu.Unlock()
			if expired {
				break run
			}
		}
	}
	a.disconnect()
	end, stop := context.WithTimeout(context.Background(), 2*time.Second)
	defer stop()
	server.Shutdown(end)
}
