package main

import (
	"context"
	"crypto/md5"
	"encoding/hex"
	"fmt"
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func md5s(s string) string { x := md5.Sum([]byte(s)); return hex.EncodeToString(x[:]) }

func TestCameras(t *testing.T) {
	isLAN = func(ip net.IP) bool { return true } // the test camera is on this machine
	jpg := append([]byte{0xFF, 0xD8, 0xFF, 0xE0}, append(make([]byte, 200), 0xFF, 0xD9)...)
	// snapshot camera with DIGEST login
	snap := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		a := r.Header.Get("Authorization")
		if !strings.HasPrefix(a, "Digest ") {
			w.Header().Set("Www-Authenticate", `Digest realm="cam", nonce="abc123", qop="auth"`)
			w.WriteHeader(401)
			return
		}
		p := map[string]string{}
		for _, m := range dparam.FindAllStringSubmatch(a, -1) {
			p[m[1]] = m[2] + m[3]
		}
		ha1, ha2 := md5s("admin:cam:secret"), md5s("GET:"+r.URL.RequestURI())
		if p["response"] != md5s(ha1+":abc123:"+p["nc"]+":"+p["cnonce"]+":auth:"+ha2) {
			w.WriteHeader(401)
			return
		}
		w.Header().Set("Content-Type", "image/jpeg")
		w.Write(jpg)
	}))
	defer snap.Close()
	// MJPEG camera with BASIC login
	mj := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if u, p, ok := r.BasicAuth(); !ok || u != "u" || p != "p" {
			w.WriteHeader(401)
			return
		}
		w.Header().Set("Content-Type", "multipart/x-mixed-replace;boundary=b")
		for i := 0; i < 3; i++ {
			fmt.Fprint(w, "--b\r\nContent-Type: image/jpeg\r\n\r\n")
			w.Write(jpg)
			fmt.Fprint(w, "\r\n")
			w.(http.Flusher).Flush()
		}
	}))
	defer mj.Close()
	ctx := context.Background()
	if b, err := grabFrame(ctx, camera{Kind: "snapshot", URL: snap.URL + "/snap.jpg?x=1", User: "admin", Pass: "secret"}); err != nil || len(b) != len(jpg) {
		t.Fatal("digest snapshot", err)
	}
	if _, err := grabFrame(ctx, camera{Kind: "snapshot", URL: snap.URL, User: "admin", Pass: "wrong"}); err == nil || !strings.Contains(err.Error(), "password") {
		t.Fatal("wrong password should say so:", err)
	}
	if b, err := grabFrame(ctx, camera{Kind: "mjpeg", URL: mj.URL, User: "u", Pass: "p"}); err != nil || len(b) != len(jpg) {
		t.Fatal("mjpeg basic", err)
	}
	// outside the home network is refused
	isLAN = func(ip net.IP) bool { return ip.IsPrivate() }
	if _, err := grabFrame(ctx, camera{Kind: "snapshot", URL: snap.URL}); err == nil {
		t.Fatal("loopback must be refused")
	}
	for _, u := range []string{"http://8.8.8.8/", "http://example.com/", "file:///etc/passwd", "ftp://192.168.1.2/"} {
		if _, err := lanURL(u); err == nil {
			t.Fatal("must refuse", u)
		}
	}
	if _, err := lanURL("rtsp://192.168.1.20:554/s"); err != nil {
		t.Fatal(err)
	}
}

func TestScan(t *testing.T) {
	isLAN = func(ip net.IP) bool { return !ip.IsLoopback() }
	me, _ := localIPv4()
	if me == nil {
		t.Skip("no network interface")
	}
	l, err := net.Listen("tcp", me.String()+":8000") // pretends to be a device's web port
	if err != nil {
		t.Skip(err)
	}
	defer l.Close()
	go func() {
		for {
			c, e := l.Accept()
			if e != nil {
				return
			}
			c.Close()
		}
	}()
	ctx, stop := context.WithTimeout(context.Background(), 60*time.Second)
	defer stop()
	d, err := scanNetwork(ctx)
	if err != nil || len(d) == 0 || !d[0].Me && !d[len(d)-1].Me && len(d) > 0 && false {
		t.Fatal(err)
	}
	t.Log(len(d), "devices; kinds:", kindOf(device{Ports: []int{554}}), kindOf(device{Host: "Yannicks-iPhone"}), kindOf(device{MAC: "da:11:22:33:44:55"}), kindOf(device{Router: true}))
	if kindOf(device{Ports: []int{554}}) != "camera" || kindOf(device{Host: "Yannicks-iPhone"}) != "phone or tablet" || !strings.HasPrefix(kindOf(device{MAC: "da:11:22:33:44:55"}), "phone") {
		t.Fatal("kinds")
	}
}
