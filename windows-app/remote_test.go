//go:build !windows

package main

import (
	"bytes"
	"encoding/json"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func TestPCAndRemote(t *testing.T) {
	var ran []string
	oldRun, oldLAN, oldListen := pcRun, isLAN, remoteListen
	pcRun = func(n string, a ...string) error { ran = append(ran, n+" "+strings.Join(a, " ")); return nil }
	isLAN = func(ip net.IP) bool { return ip.IsLoopback() }
	remoteListen = "127.0.0.1:0"
	defer func() { pcRun, isLAN, remoteListen = oldRun, oldLAN, oldListen; st.Set.Remote = false; remoteSync() }()
	st.Set.Control, st.Set.Remote, st.Set.RemotePIN = true, false, "123456"

	// by voice
	if r := pcDo("lock", ""); r != "Locked." || ran[len(ran)-1] != "rundll32.exe user32.dll,LockWorkStation" {
		t.Fatal(r, ran)
	}
	if r := pcDo("shutdown", ""); !strings.Contains(r, "30 seconds") || !strings.Contains(ran[len(ran)-1], "shutdown /s /t 30") {
		t.Fatal(r, ran)
	}
	pcDo("cancel_shutdown", "")
	if ran[len(ran)-1] != "shutdown /a" {
		t.Fatal(ran)
	}
	n := len(ran)
	for _, bad := range []string{"explorer", "Explorer.exe", "winlogon", "altheon", "notepad & calc", "..\\x", "a;b", ""} {
		if r := pcDo("close_app", bad); r != "I will not close that." {
			t.Fatal(bad, r)
		}
	}
	if len(ran) != n {
		t.Fatal("ran something it should not", ran[n:])
	}
	if r := pcDo("close_app", "Notepad"); !strings.Contains(r, "Notepad") || ran[len(ran)-1] != "taskkill /IM Notepad.exe" {
		t.Fatal(r, ran)
	}
	if r := pcDo("format", ""); r != "Unknown action." {
		t.Fatal(r)
	}
	st.Set.Control = false
	if r, _ := runPCTool("pc", map[string]any{"action": "lock"}); r != "Not allowed in Settings." {
		t.Fatal(r)
	}
	st.Set.Control = true
	if err := pcChord("ctrl+shift+q+x+y"); err == nil {
		t.Fatal("too long chord")
	}
	if err := pcChord("ctrl+nuke"); err == nil {
		t.Fatal("unknown key")
	}

	// the phone page: switch on through Altheon's own settings call
	if o := callRemoteSettings(`{"on":true}`); o["on"] != true || o["pin"] != "123456" {
		t.Fatal(o)
	}
	addr := rem.ln.Addr().String()
	cl := &http.Client{Timeout: 3 * time.Second, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
	do := func(method, path, body string, hdr map[string]string, cookie string) (int, string) {
		req, _ := http.NewRequest(method, "http://"+addr+path, bytes.NewBufferString(body))
		for k, v := range hdr {
			req.Header.Set(k, v)
		}
		if cookie != "" {
			req.AddCookie(&http.Cookie{Name: "altr", Value: cookie})
		}
		resp, err := cl.Do(req)
		if err != nil {
			t.Fatal(err)
		}
		defer resp.Body.Close()
		b, _ := io.ReadAll(resp.Body)
		for _, c := range resp.Cookies() {
			if c.Name == "altr" {
				return resp.StatusCode, string(b) + "|" + c.Value
			}
		}
		return resp.StatusCode, string(b)
	}
	X := map[string]string{"X-Alt-R": "1"}
	if c, b := do("GET", "/", "", nil, ""); c != 200 || !strings.Contains(b, "Altheon remote") {
		t.Fatal(c)
	}
	if c, _ := do("POST", "/r/act", `{"t":"key","k":"enter"}`, X, ""); c != 403 {
		t.Fatal("act without login", c)
	}
	// wrong PINs lock it; the right one does not get in during the lock
	for i := 0; i < 5; i++ {
		if _, b := do("POST", "/r/login", `{"pin":"000000"}`, X, ""); !strings.Contains(b, "Wrong PIN") {
			t.Fatal(i, b)
		}
	}
	if _, b := do("POST", "/r/login", `{"pin":"123456"}`, X, ""); !strings.Contains(b, "Too many") {
		t.Fatal("no lockout", b)
	}
	rem.mu.Lock()
	rem.lockTill = time.Time{}
	rem.mu.Unlock()
	if c, _ := do("POST", "/r/login", `{"pin":"123456"}`, nil, ""); c != 403 { // no custom header
		t.Fatal("login without header", c)
	}
	_, b := do("POST", "/r/login", `{"pin":"123456"}`, X, "")
	i := strings.LastIndex(b, "|")
	if i < 0 {
		t.Fatal("no cookie", b)
	}
	ck := b[i+1:]
	if c, _ := do("POST", "/r/act", `{"t":"key","k":"enter"}`, nil, ck); c != 403 {
		t.Fatal("act without header", c)
	}
	pcMu.Lock()
	pcLog = nil
	pcMu.Unlock()
	for _, body := range []string{`{"t":"move","dx":5000,"dy":-4}`, `{"t":"click","b":"left","double":true}`, `{"t":"scroll","d":-3}`, `{"t":"text","s":"héllo"}`, `{"t":"key","k":"ctrl+c"}`} {
		if _, r := do("POST", "/r/act", body, X, ck); !strings.Contains(r, `"ok":true`) {
			t.Fatal(body, r)
		}
	}
	pcMu.Lock()
	log := strings.Join(pcLog, "\n")
	pcMu.Unlock()
	for _, w := range []string{"mouse 1 300 -4 0", "mouse 2 0 0 0", "mouse 4 0 0 0", "mouse 800 0 0 -360", "text héllo", "key 11 up=false", "key 43 up=true"} {
		if !strings.Contains(log, w) {
			t.Fatal("missing", w, "\n", log)
		}
	}
	if strings.Count(log, "mouse 2 0 0 0") != 2 {
		t.Fatal("double click")
	}
	for _, body := range []string{`{"t":"text","s":"` + strings.Repeat("x", 201) + `"}`, `{"t":"key","k":"ctrl+boom"}`, `{"t":"do","a":"format_disk"}`, `{"t":"click","b":"thumb"}`, `{"t":"zzz"}`} {
		if _, r := do("POST", "/r/act", body, X, ck); !strings.Contains(r, "error") {
			t.Fatal("accepted", body, r)
		}
	}
	ran = nil
	if _, r := do("POST", "/r/act", `{"t":"do","a":"restart"}`, X, ck); !strings.Contains(r, "30 seconds") || ran[0] != "shutdown /r /t 30 /c Altheon: the computer will switch off in 30 seconds. Ask to cancel the shutdown to stop it." {
		t.Fatal(r, ran)
	}
	if _, r := do("POST", "/r/act", `{"t":"do","a":"close_app","app":"explorer"}`, X, ck); !strings.Contains(r, "will not") {
		t.Fatal(r)
	}
	// control switched off in Settings: nothing happens
	st.Set.Control = false
	if _, r := do("POST", "/r/act", `{"t":"key","k":"enter"}`, X, ck); !strings.Contains(r, "Let me control") && !strings.Contains(r, "Settings") {
		t.Fatal(r)
	}
	st.Set.Control = true
	// a name instead of a number in the address bar (DNS rebinding), and a stranger's address
	req, _ := http.NewRequest("GET", "http://"+addr+"/", nil)
	req.Host = "evil.example.com:80"
	if resp, _ := cl.Do(req); resp == nil || resp.StatusCode != 403 {
		t.Fatal("hostname accepted")
	}
	isLAN = func(ip net.IP) bool { return false }
	if c, _ := do("GET", "/", "", nil, ""); c != 403 {
		t.Fatal("outside address served", c)
	}
	isLAN = func(ip net.IP) bool { return ip.IsLoopback() }
	// a new PIN signs everybody out
	callRemoteSettings(`{"newPin":true}`)
	if c, _ := do("POST", "/r/act", `{"t":"key","k":"enter"}`, X, ck); c != 403 {
		t.Fatal("old session still works", c)
	}
	// switched off: nothing listens
	callRemoteSettings(`{"on":false}`)
	if _, err := net.DialTimeout("tcp", addr, time.Second); err == nil {
		t.Fatal("still listening")
	}
}

func callRemoteSettings(body string) map[string]any {
	w := httptest.NewRecorder()
	hRemoteSettings(w, httptest.NewRequest("POST", "/api/remote", strings.NewReader(body)))
	var o map[string]any
	json.Unmarshal(w.Body.Bytes(), &o)
	return o
}
