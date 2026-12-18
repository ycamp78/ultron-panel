package main

import (
	"bufio"
	"crypto/sha1"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"strings"
	"sync"
	"testing"
)

// a stand-in TV: accepts the WebSocket handshake and hands each connection to f
func mockWS(f func(path string, c net.Conn, br *bufio.Reader), tls bool) *httptest.Server {
	h := http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		k := r.Header.Get("Sec-WebSocket-Key")
		hj, _ := w.(http.Hijacker)
		c, brw, _ := hj.Hijack()
		br := brw.Reader
		s := sha1.Sum([]byte(k + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"))
		c.Write([]byte("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + base64.StdEncoding.EncodeToString(s[:]) + "\r\n\r\n"))
		defer c.Close()
		f(r.URL.RequestURI(), c, br)
	})
	if tls {
		return httptest.NewTLSServer(h)
	}
	return httptest.NewServer(h)
}

func srvWrite(c net.Conn, s string) {
	p := []byte(s)
	h := []byte{0x81}
	if len(p) < 126 {
		h = append(h, byte(len(p)))
	} else {
		h = append(h, 126, byte(len(p)>>8), byte(len(p)))
	}
	c.Write(append(h, p...))
}

func srvRead(br *bufio.Reader) (string, bool) {
	var h [2]byte
	if _, err := io.ReadFull(br, h[:]); err != nil {
		return "", false
	}
	n := int(h[1] & 0x7f)
	if n == 126 {
		var b [2]byte
		io.ReadFull(br, b[:])
		n = int(binary.BigEndian.Uint16(b[:]))
	}
	var m [4]byte
	io.ReadFull(br, m[:])
	p := make([]byte, n)
	io.ReadFull(br, p)
	for i := range p {
		p[i] ^= m[i%4]
	}
	if h[0]&0x0f == 8 {
		return "", false
	}
	return string(p), true
}

func portOf(s *httptest.Server) string { u, _ := url.Parse(s.URL); return u.Port() }

func TestSamsungAndLG(t *testing.T) {
	oldLAN, oldP := isLAN, tvPorts
	isLAN = func(ip net.IP) bool { return ip.IsLoopback() }
	defer func() { isLAN, tvPorts = oldLAN, oldP }()
	st.Set.Control, st.Set.Samsung, st.Set.LG = true, "", ""
	st.TV = tvKeys{}
	var mu sync.Mutex
	var got []string
	rec := func(s string) { mu.Lock(); got = append(got, s); mu.Unlock() }
	all := func() string { mu.Lock(); defer mu.Unlock(); return strings.Join(got, "\n") }

	// ---- Samsung: first time the TV hands out a token; the next time it is sent back
	sam := mockWS(func(path string, c net.Conn, br *bufio.Reader) {
		rec("PATH " + path)
		srvWrite(c, `{"event":"ms.channel.connect","data":{"token":"777"}}`)
		for {
			m, ok := srvRead(br)
			if !ok {
				return
			}
			rec(m)
		}
	}, true)
	defer sam.Close()
	tvPorts.samsung = portOf(sam)
	if len(tvTools()) != 0 || !strings.Contains(samsung("home", "", "", 1), "Settings") {
		t.Fatal("unset")
	}
	st.Set.Samsung = "127.0.0.1"
	if r := samsung("volume_up", "", "", 2); !strings.HasPrefix(r, "Done") {
		t.Fatal(r)
	}
	if st.TV.Samsung != "777" {
		t.Fatal("token not kept", st.TV.Samsung)
	}
	if r := samsung("launch", "Netflix", "", 0); !strings.HasPrefix(r, "Done") {
		t.Fatal(r)
	}
	if r := samsung("youtube", "", "https://youtu.be/dQw4w9WgXcQ", 0); !strings.HasPrefix(r, "Done") {
		t.Fatal(r)
	}
	if r := samsung("launch", "$(reboot)", "", 0); !strings.Contains(r, "only know") {
		t.Fatal(r)
	}
	a := all()
	if strings.Count(a, `"DataOfCmd":"KEY_VOLUP"`) != 2 || !strings.Contains(a, `"appId":"11101200001"`) || !strings.Contains(a, `"metaTag":"v=dQw4w9WgXcQ"`) ||
		!strings.Contains(a, "name=QWx0aGVvbg==") || !strings.Contains(a, "token=777") || strings.Contains(a, "reboot") {
		t.Fatal(a)
	}
	// a TV that never says yes
	sam2 := mockWS(func(path string, c net.Conn, br *bufio.Reader) { srvWrite(c, `{"event":"ms.channel.timeOut"}`) }, true)
	defer sam2.Close()
	tvPorts.samsung = portOf(sam2)
	st.TV.Samsung = "x"
	if r := samsung("home", "", "", 1); !strings.Contains(r, "choose Allow") {
		t.Fatal(r)
	}
	tvPorts.samsung = "1" // nothing there
	if r := samsung("home", "", "", 1); !strings.Contains(r, "does not answer") {
		t.Fatal(r)
	}

	// ---- LG: pointer socket for buttons, requests for the rest
	var lgSrv *httptest.Server
	lgSrv = mockWS(func(path string, c net.Conn, br *bufio.Reader) {
		if path == "/pointer" {
			for {
				m, ok := srvRead(br)
				if !ok {
					return
				}
				rec("PTR " + strings.ReplaceAll(m, "\n", "|"))
			}
		}
		for {
			m, ok := srvRead(br)
			if !ok {
				return
			}
			var r map[string]any
			json.Unmarshal([]byte(m), &r)
			if r["type"] == "register" {
				rec("REG " + m)
				srvWrite(c, `{"type":"response","id":"reg","payload":{"pairingType":"PROMPT"}}`)
				srvWrite(c, `{"type":"registered","id":"reg","payload":{"client-key":"KEY42"}}`)
				continue
			}
			id, uri := r["id"].(string), r["uri"].(string)
			p, _ := json.Marshal(r["payload"])
			rec("REQ " + uri + " " + string(p))
			if strings.HasSuffix(uri, "getPointerInputSocket") {
				srvWrite(c, `{"type":"response","id":"`+id+`","payload":{"returnValue":true,"socketPath":"ws://127.0.0.1:`+portOf(lgSrv)+`/pointer"}}`)
			} else if strings.HasSuffix(uri, "setMute") && strings.Contains(string(p), "false") {
				srvWrite(c, `{"type":"error","id":"`+id+`","error":"403 not allowed"}`)
			} else {
				srvWrite(c, `{"type":"response","id":"`+id+`","payload":{"returnValue":true}}`)
			}
		}
	}, false)
	defer lgSrv.Close()
	tvPorts.lgTLS, tvPorts.lg = "1", portOf(lgSrv) // no TLS here: it falls back to the plain port
	st.Set.LG = "127.0.0.1"
	if r := lg("volume_up", "", "", 2); !strings.HasPrefix(r, "Done") || st.TV.LG != "KEY42" {
		t.Fatal(r, st.TV.LG)
	}
	for _, c := range [][3]string{{"launch", "Netflix", ""}, {"youtube", "", "https://youtu.be/dQw4w9WgXcQ"}, {"mute", "", ""}, {"power_off", "", ""}, {"select", "", ""}, {"home", "", ""}, {"message", "", "dinner is ready"}} {
		if r := lg(c[0], c[1], c[2], 1); !strings.HasPrefix(r, "Done") {
			t.Fatal(c, r)
		}
	}
	if r := lg("unmute", "", "", 0); !strings.Contains(r, "said no") {
		t.Fatal(r)
	}
	if r := lg("power_on", "", "", 0); !strings.Contains(r, "remote") {
		t.Fatal(r)
	}
	if r := lg("format", "", "", 0); r != "Unknown LG action." {
		t.Fatal(r)
	}
	a = all()
	for _, w := range []string{"client-key", "ssap://audio/volumeUp", `{"id":"netflix"}`, `"contentId":"dQw4w9WgXcQ"`, "ssap://audio/setMute {\"mute\":true}", "ssap://system/turnOff", "PTR type:button|name:ENTER", "PTR type:button|name:HOME", "dinner is ready"} {
		if !strings.Contains(a, w) {
			t.Fatal("missing", w, "\n", a)
		}
	}
	if strings.Count(a, "ssap://audio/volumeUp") != 2 {
		t.Fatal("volume steps")
	}
	if !strings.Contains(a, `"client-key":"KEY42"`) { // second connection sends the saved key
		t.Fatal("key not reused")
	}
	// the page: refused address, forget wipes the key
	call := func(b string) map[string]any {
		w := httptest.NewRecorder()
		hTV(w, httptest.NewRequest("POST", "/api/tv", strings.NewReader(b)))
		var o map[string]any
		json.Unmarshal(w.Body.Bytes(), &o)
		return o
	}
	if o := call(`{"kind":"lg","ip":"8.8.8.8"}`); o["error"] == nil {
		t.Fatal("public accepted")
	}
	if o := call(`{"kind":"lg","ip":""}`); o["ip"] != "" || st.TV.LG != "" || st.Set.LG != "" {
		t.Fatal(o)
	}
	if o := call(`{"kind":"toaster","ip":"1.2.3.4"}`); o["error"] == nil {
		t.Fatal("bad kind")
	}
	st.Set.Control = false
	if r, _ := runTVTool("lg_tv", map[string]any{"action": "home"}); r != "Not allowed in Settings." {
		t.Fatal(r)
	}
	st.Set.Control, st.Set.Samsung, st.Set.LG = true, "", ""
	st.TV = tvKeys{}
}
