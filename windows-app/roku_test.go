package main

import (
	"encoding/json"
	"fmt"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"strings"
	"sync"
	"testing"
)

func TestRoku(t *testing.T) {
	var mu sync.Mutex
	var log []string
	deny := false
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		mu.Lock()
		log = append(log, r.Method+" "+r.URL.RequestURI())
		mu.Unlock()
		if deny {
			w.WriteHeader(403)
			return
		}
		switch r.URL.Path {
		case "/query/device-info":
			fmt.Fprint(w, `<device-info><user-device-name>Living room</user-device-name><model-name>Ultra</model-name></device-info>`)
		case "/query/apps":
			fmt.Fprint(w, `<apps><app id="12" type="appl">Netflix</app><app id="837" type="appl">YouTube</app><app id="13" type="appl">Prime Video</app><app id="x;rm" type="appl">Bad</app></apps>`)
		default:
			w.WriteHeader(200)
		}
	}))
	defer srv.Close()
	u, _ := url.Parse(srv.URL)
	oldPort, oldLAN := rokuPort, isLAN
	rokuPort = u.Port()
	defer func() { rokuPort, isLAN = oldPort, oldLAN }()
	isLAN = func(ip net.IP) bool { return ip.IsLoopback() || ip.To4() != nil && ip.To4()[0] == 192 }
	st.Set.Control = true
	st.Set.Roku = ""

	// a stand-in for the Roku's multicast answer
	udp, err := net.ListenUDP("udp4", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	defer udp.Close()
	go func() {
		b := make([]byte, 1024)
		for {
			n, from, err := udp.ReadFromUDP(b)
			if err != nil {
				return
			}
			if strings.Contains(string(b[:n]), "roku:ecp") {
				udp.WriteToUDP([]byte("HTTP/1.1 200 OK\r\nST: roku:ecp\r\nLOCATION: http://10.9.9.9:8060/\r\nUSN: uuid:roku:ecp:X\r\n\r\n"), from)
			}
		}
	}()
	oldS := rokuSSDP
	rokuSSDP = udp.LocalAddr().String()
	defer func() { rokuSSDP = oldS }()

	// not set up: tools hidden, action explains
	if len(rokuTools()) != 0 || !strings.Contains(roku("home", "", "", 1), "Find my Roku") {
		t.Fatal("unset roku should offer nothing")
	}
	call := func(body string) map[string]any {
		w := httptest.NewRecorder()
		hRoku(w, httptest.NewRequest("POST", "/api/roku", strings.NewReader(body)))
		var o map[string]any
		json.Unmarshal(w.Body.Bytes(), &o)
		return o
	}
	// finding: the address is the sender's (127.0.0.1), not the 10.9.9.9 written in the answer
	o := call(`{"find":true}`)
	if o["ip"] != "127.0.0.1" || !strings.Contains(fmt.Sprint(o["found"]), "Living room") {
		t.Fatal(o)
	}
	// a public or other-home address is refused, and nothing is contacted
	mu.Lock()
	log = nil
	mu.Unlock()
	if o := call(`{"ip":"8.8.8.8"}`); o["error"] == nil {
		t.Fatal("public address accepted")
	}
	if o := call(`{"ip":"10.0.0.5"}`); o["error"] == nil {
		t.Fatal("non-home address accepted")
	}
	if len(log) != 0 {
		t.Fatal("contacted a refused address", log)
	}
	if o := call(`{"ip":""}`); o["ip"] != "" || rokuIP() != "" {
		t.Fatal(o)
	}
	if o := call(`{"ip":"127.0.0.1"}`); o["name"] != "Living room" || rokuIP() != "127.0.0.1" {
		t.Fatal(o)
	}
	if len(rokuTools()) != 1 {
		t.Fatal("tool missing")
	}

	mu.Lock()
	log = nil
	mu.Unlock()
	if r := roku("volume_up", "", "", 3); !strings.HasPrefix(r, "Done") || strings.Count(strings.Join(log, "|"), "POST /keypress/VolumeUp") != 3 {
		t.Fatal(r, log)
	}
	if r := roku("launch", "netflix", "", 0); !strings.Contains(r, "Opened") || !strings.Contains(strings.Join(log, "|"), "POST /launch/12") {
		t.Fatal(r, log)
	}
	if r := roku("launch", "prime", "", 0); !strings.Contains(r, "Opened") || !strings.Contains(strings.Join(log, "|"), "POST /launch/13") {
		t.Fatal(r, log)
	}
	if r := roku("launch", "disney", "", 0); !strings.Contains(r, "Netflix") || strings.Contains(r, "Bad") {
		t.Fatal(r)
	}
	if r := roku("youtube", "", "https://youtu.be/dQw4w9WgXcQ?t=3", 0); !strings.Contains(r, "Started") || !strings.Contains(strings.Join(log, "|"), "POST /launch/837?contentId=dQw4w9WgXcQ&mediaType=video") {
		t.Fatal(r, log)
	}
	for _, bad := range []string{"", "https://evil.example/watch?v=dQw4w9WgXcQ", "https://www.youtube.com/watch?v=../../x", "dQw4w9WgXcQ&x=1"} {
		if youtubeID(bad) != "" {
			t.Fatal("accepted", bad)
		}
	}
	if youtubeID("https://www.youtube.com/watch?v=dQw4w9WgXcQ&list=1") != "dQw4w9WgXcQ" || youtubeID("https://youtube.com/shorts/dQw4w9WgXcQ") != "dQw4w9WgXcQ" {
		t.Fatal("good links refused")
	}
	if r := roku("search", "", "jazz & blues", 0); !strings.Contains(r, "on the TV") || !strings.Contains(strings.Join(log, "|"), "POST /search/browse?keyword=jazz+%26+blues") {
		t.Fatal(r, log)
	}
	if r := roku("format_disk", "", "", 0); r != "Unknown Roku action." {
		t.Fatal(r)
	}
	deny = true
	if r := roku("home", "", "", 1); !strings.Contains(r, "Control by mobile apps") {
		t.Fatal(r)
	}
	deny = false
	st.Set.Control = false
	if r, _ := runRokuTool("roku", map[string]any{"action": "home"}); r != "Not allowed in Settings." {
		t.Fatal(r)
	}
	st.Set.Control = true
	st.Set.Roku = ""
}
