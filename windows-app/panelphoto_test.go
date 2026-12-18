package main

import (
	"bytes"
	"encoding/json"
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestPanelPhoto(t *testing.T) {
	oldLAN, oldPort := isLAN, panelPort
	defer func() { isLAN, panelPort = oldLAN, oldPort }()
	isLAN = func(ip net.IP) bool { return ip.IsLoopback() || ip.IsPrivate() }
	var gotKey, gotPass, gotMethod string
	var gotLen int
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path == "/ping" {
			w.Write([]byte("altheon-photo 1"))
			return
		}
		gotKey, gotPass, gotMethod = r.URL.Query().Get("key"), r.Header.Get("X-Altheon-Pass"), r.Method
		b := new(bytes.Buffer)
		b.ReadFrom(r.Body)
		gotLen = b.Len()
		if gotPass != "secret123" {
			http.Error(w, "wrong password, or too many tries", 403)
			return
		}
		w.Write([]byte("ok"))
	}))
	defer srv.Close()
	_, port, _ := net.SplitHostPort(srv.Listener.Addr().String())
	panelPort = port
	file := append([]byte("ALTP"), make([]byte, panelFileBytes-4)...)
	call := func(method, q, pass string, body []byte) map[string]any {
		r := httptest.NewRequest(method, "/api/panelphoto?"+q, bytes.NewReader(body))
		if pass != "" {
			r.Header.Set("X-Pass", pass)
		}
		w := httptest.NewRecorder()
		hPanelPhoto(w, r)
		return decode(t, w.Body.Bytes())
	}
	if o := call("POST", "agent=Faye&ip=127.0.0.1", "secret123", file); o["error"] != nil || gotKey != "green" || gotLen != panelFileBytes || gotMethod != "POST" {
		t.Fatalf("send: %v key=%s len=%d", o, gotKey, gotLen)
	}
	if o := call("POST", "agent=Faye&ip=127.0.0.1", "nope", file); o["error"] == nil || !strings.Contains(o["error"].(string), "wrong password") {
		t.Fatalf("wrong password not reported: %v", o)
	}
	if o := call("DELETE", "agent=Bob&ip=127.0.0.1", "secret123", nil); o["error"] != nil || gotKey != "silver" || gotMethod != "DELETE" {
		t.Fatalf("delete: %v", o)
	}
	for name, q := range map[string]string{"public ip": "agent=Bob&ip=8.8.8.8", "no ip": "agent=Bob&ip=", "hostname": "agent=Bob&ip=example.com", "unknown agent": "agent=Evil&ip=127.0.0.1"} {
		if o := call("POST", q, "secret123", file); o["error"] == nil {
			t.Fatalf("%s accepted", name)
		}
	}
	if o := call("POST", "agent=Bob&ip=127.0.0.1", "secret123", []byte("ALTPshort")); o["error"] == nil {
		t.Fatal("short file accepted")
	}
	if o := call("POST", "agent=Bob&ip=127.0.0.1", "", file); o["error"] == nil {
		t.Fatal("no password accepted")
	}
	if o := call("POST", "agent=Bob&ip=127.0.0.1", "bad\r\nX: y", file); o["error"] == nil {
		t.Fatal("header injection accepted")
	}
	if ip := findPanel([]string{"127.0.0.1:" + port, "127.0.0.1:1"}); ip != "127.0.0.1" {
		t.Fatalf("find: %q", ip)
	}
	if ip := findPanel([]string{"127.0.0.1:1"}); ip != "" {
		t.Fatalf("found a ghost: %q", ip)
	}
}

func decode(t *testing.T, b []byte) map[string]any {
	var o map[string]any
	if err := json.Unmarshal(b, &o); err != nil {
		t.Fatalf("not json: %q", b)
	}
	return o
}
