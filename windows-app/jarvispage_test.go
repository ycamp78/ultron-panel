package main

import (
	"context"
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"strings"
	"sync"
	"testing"
	"time"
)

type fakeJarvis struct {
	sync.Mutex
	say  string
	hush bool
	sick bool
	slow time.Duration
	got  []map[string]any
}

func (f *fakeJarvis) serve(t *testing.T) {
	s := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		f.Lock()
		defer f.Unlock()
		switch r.URL.Path {
		case "/v1/info":
			io.WriteString(w, `{"model":"qwen3.5:2b","agent":"orchestrator","engine":"ollama"}`)
		case "/health":
			if f.sick {
				w.WriteHeader(503)
			}
			io.WriteString(w, `{"status":"ok"}`)
		case "/v1/chat/completions":
			var b map[string]any
			json.NewDecoder(r.Body).Decode(&b)
			f.got = append(f.got, b)
			time.Sleep(f.slow)
			if f.hush {
				io.WriteString(w, `{"choices":[{"message":{"content":null,"tool_calls":[{"id":"1","function":{"name":"stay_silent","arguments":"{}"}}]}}]}`)
				return
			}
			json.NewEncoder(w).Encode(obj{"choices": []obj{{"message": obj{"content": f.say}}}})
		}
	}))
	old := jbURL
	jbURL = s.URL
	t.Cleanup(func() { s.Close(); jbURL = old })
}
func (f *fakeJarvis) n() int { f.Lock(); defer f.Unlock(); return len(f.got) }

func resetJarvis(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	t.Setenv("HOME", t.TempDir())
	jv.Lock()
	jv.set, jv.state, jv.why, jv.model, jv.log, jv.tries, jv.next, jv.paused = jarvisSet{On: true, Help: true, Voice: true}, "off", "", "", nil, 0, time.Time{}, false
	jv.lastNote, jv.lastJoke, jv.stopHelp, jv.proc = time.Time{}, time.Time{}, nil, nil
	jv.Unlock()
	vp := voicePatience
	voicePatience = 0
	t.Cleanup(func() { voicePatience = vp })
	voice := jarvisURL // nothing that really runs on this computer may take part
	jarvisURL = "http://127.0.0.1:1"
	t.Cleanup(func() { jarvisURL = voice })
	d, r, j := jarvisDice, jarvisRest, jarvisJokeRest
	jarvisDice, jarvisRest, jarvisJokeRest = func() bool { return true }, 0, 0
	t.Cleanup(func() {
		jarvisDice, jarvisRest, jarvisJokeRest = d, r, j
		jv.Lock()
		jv.state = "off"
		jv.Unlock()
	})
}
func listenEvents(t *testing.T) func(string, time.Duration) map[string]any {
	c := make(chan []byte, 32)
	evMu.Lock()
	evSubs[c] = true
	evMu.Unlock()
	t.Cleanup(func() { evMu.Lock(); delete(evSubs, c); evMu.Unlock() })
	return func(kind string, d time.Duration) map[string]any {
		end := time.After(d)
		for {
			select {
			case b := <-c:
				var e struct {
					Kind string
					Data map[string]any
				}
				json.Unmarshal(b, &e)
				if e.Kind == kind {
					return e.Data
				}
			case <-end:
				return nil
			}
		}
	}
}

func TestJarvisSpeaksUp(t *testing.T) {
	resetJarvis(t)
	f := &fakeJarvis{say: "Careful, that road is closed for works until Sunday."}
	f.serve(t)
	ev := listenEvents(t)
	jarvisStep()
	if !jbUp() {
		t.Fatal("not up", jv.state, jv.why)
	}
	history = []any{obj{"role": "assistant", "content": "[happy] Take the coast road."}}
	jarvisListen("how do I get to Genoa", "Altheon", "Take the coast road.", "happy", nil)
	d := ev("jarvisnote", 2*time.Second)
	if d == nil || !strings.Contains(d["text"].(string), "closed") || d["joke"] != false {
		t.Fatal("no note", d)
	}
	if !strings.Contains(history[0].(obj)["content"].(string), "Jarvis") {
		t.Fatal("Altheon was not told")
	}
	f.Lock()
	b, _ := json.Marshal(f.got[0])
	f.Unlock()
	if !strings.Contains(string(b), "stay_silent") || strings.Contains(string(b), "ask_jarvis") {
		t.Fatal("wrong tools")
	}
	// passes, echoes and stay_silent are not heard
	for _, s := range []string{"PASS", "pass.", "Take the coast road, take the coast road.", "ok", "Niente da aggiungere."} {
		f.Lock()
		f.say = s
		f.Unlock()
		jarvisListen("how do I get to Genoa", "Altheon", "Take the coast road.", "", nil)
		if d := ev("jarvisnote", 150*time.Millisecond); d != nil {
			t.Fatal("should be silent for", s)
		}
	}
	f.Lock()
	f.hush = true
	f.Unlock()
	jarvisListen("how do I get to Genoa", "Altheon", "Take the coast road.", "", nil)
	if ev("jarvisnote", 150*time.Millisecond) != nil {
		t.Fatal("stay_silent was spoken")
	}
	// lights and the like are not commented, and the switch works
	n := f.n()
	jarvisListen("turn on the kitchen light", "Altheon", "Done.", "", []string{"tuya"})
	jv.Lock()
	jv.set.Help = false
	jv.Unlock()
	jarvisListen("how do I get to Genoa", "Altheon", "Take the coast road.", "", nil)
	time.Sleep(100 * time.Millisecond)
	if f.n() != n {
		t.Fatal("asked when he should not be")
	}
	history = nil
}

func TestJarvisJokes(t *testing.T) {
	resetJarvis(t)
	f := &fakeJarvis{say: "Let there be light. I always wanted to say that."}
	f.serve(t)
	ev := listenEvents(t)
	jarvisStep()
	jv.Lock()
	jv.set.Fun = true
	jv.Unlock()
	jarvisListen("turn on the light", "Altheon", "The kitchen light is on.", "", []string{"tuya"})
	if d := ev("jarvisnote", 2*time.Second); d == nil || d["joke"] != true {
		t.Fatal("no joke", d)
	}
	n := f.n()
	jarvisDice = func() bool { return true }
	jv.Lock()
	jv.set.Help = false
	jv.Unlock()
	for _, q := range []string{"my grandfather died last night", "mio padre è in ospedale", "I am scared of this", "chiama il medico per favore"} {
		jarvisListen(q, "Altheon", "I am so sorry.", "", nil)
	}
	jarvisListen("I lost my cat today", "Altheon", "Oh no.", "sad", nil)
	jarvisJokeRest = time.Hour
	jarvisListen("turn on the light", "Altheon", "Done.", "", nil)
	time.Sleep(100 * time.Millisecond)
	if f.n() != n {
		t.Fatal("joked at the wrong moment")
	}
}

func TestJarvisLetsGoWhenTheTalkMovesOn(t *testing.T) {
	resetJarvis(t)
	f := &fakeJarvis{say: "A late but clever remark about Genoa traffic.", slow: 300 * time.Millisecond}
	f.serve(t)
	ev := listenEvents(t)
	jarvisStep()
	jarvisListen("how do I get to Genoa", "Altheon", "Take the coast road.", "", nil)
	time.Sleep(80 * time.Millisecond)
	a, err := jarvisSay(context.Background(), "hello Jarvis")
	if err != nil || a == "" {
		t.Fatal(a, err)
	}
	if ev("jarvisnote", 500*time.Millisecond) != nil {
		t.Fatal("spoke too late")
	}
	if len(jv.log) != 2 {
		t.Fatal("log", jv.log)
	}
}

func TestJarvisIsKeptRunning(t *testing.T) {
	resetJarvis(t)
	old := jarvisCommand
	defer func() { jarvisCommand = old }()
	n := 0
	jarvisCommand = func() ([]string, error) { n++; return []string{"sh", "-c", "echo model not found >&2; exit 1"}, nil }
	jbURL = "http://127.0.0.1:1"
	defer func() { jbURL = "http://127.0.0.1:8000" }()
	for i := 0; i < 8; i++ {
		jv.Lock()
		jv.next = time.Time{}
		jv.Unlock()
		jarvisStep()
		time.Sleep(60 * time.Millisecond)
	}
	if n != 3 || jv.state != "off" || !strings.Contains(jv.why, "model not found") {
		t.Fatal("tries", n, jv.state, jv.why)
	}
	// off means off
	jv.Lock()
	jv.set.On, jv.tries, jv.next = false, 0, time.Time{}
	jv.Unlock()
	jarvisStep()
	if n != 3 || jv.state != "off" {
		t.Fatal("started although off")
	}
	// the model behind him is down; another program on his port
	f := &fakeJarvis{sick: true}
	f.serve(t)
	jarvisStep()
	if jv.state != "sick" || !strings.Contains(jv.why, "ollama") {
		t.Fatal(jv.state, jv.why)
	}
	o := httptest.NewServer(http.NotFoundHandler())
	defer o.Close()
	jbURL = o.URL
	jarvisStep()
	if !strings.Contains(jv.why, "Another program") {
		t.Fatal(jv.why)
	}
}

func TestJarvisSteadsInWhenTheBrainFails(t *testing.T) {
	resetJarvis(t)
	f := &fakeJarvis{say: "Rome is the capital of Italy."}
	f.serve(t)
	jarvisStep()
	st.Set.Key, st.Set.Brain = "", ""
	w := httptest.NewRecorder()
	hChat(w, httptest.NewRequest("POST", "/api/chat", strings.NewReader(`{"text":"capital of Italy?","agent":"Altheon"}`)))
	if !strings.Contains(w.Body.String(), `"by":"Jarvis"`) || !strings.Contains(w.Body.String(), "Rome") {
		t.Fatal(w.Body.String())
	}
}

func TestJarvisNameAndWslList(t *testing.T) {
	if called("ehi Giarvis, che ore sono", []string{"Altheon", "Jarvis"}) != "Jarvis" {
		t.Fatal("name")
	}
	if g := utf16Text([]byte("U\x00b\x00\r\x00\n\x00")); strings.TrimSpace(g) != "Ub" {
		t.Fatalf("%q", g)
	}
	if jarvisServe([]byte("Welcome!\n/home/yan/.local/bin/jarvis\n")) != "exec /home/yan/.local/bin/jarvis serve --host 127.0.0.1 --port 8000" || jarvisServe([]byte("/x; rm -rf /jarvis")) != "" {
		t.Fatal("start command")
	}
	if utf16Text([]byte("Ubuntu\n")) != "Ubuntu\n" {
		t.Fatal("plain")
	}
}

func TestMercuvaneProxyIsClosed(t *testing.T) {
	for _, u := range []string{"http://api.binance.com/api/v3/klines", "https://api.binance.com/api/v3/order", "https://evil.com/api/v3/klines", "https://api.binance.com@evil.com/api/v3/klines",
		"https://api.binance.com:8443/api/v3/klines", "https://api.binance.com/api/v3/klines/../order", "https://127.0.0.1/", "file:///c:/x", ""} {
		w := httptest.NewRecorder()
		r := httptest.NewRequest("GET", "/api/mv/get", nil)
		q := r.URL.Query()
		q.Set("u", u)
		r.URL.RawQuery = q.Encode()
		hMvGet(w, r)
		if w.Code != 403 {
			t.Fatal("open:", u)
		}
	}
	if _, err := mvAllowed("https://data-api.binance.vision/api/v3/klines?symbol=BTCUSDT"); err != nil {
		t.Fatal(err)
	}
	old := token
	token = "secret"
	defer func() { token = old }()
	w := httptest.NewRecorder()
	guard(hMercuvane)(w, httptest.NewRequest("GET", "http://localhost:"+port+"/mercuvane", nil))
	if w.Code != 403 {
		t.Fatal("page without the secret")
	}
}

func TestMercuvaneNews(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	x := `<rss><item><title><![CDATA[Fed &amp; <b>rates</b>]]></title><link>https://a.b/1</link><pubDate>Tue, 29 Dec 2026 14:00:00 EST</pubDate></item><item><title>=cmd()</title><link>javascript:alert(1)</link></item><item><link>https://a.b/3</link></item></rss>`
	it := mvParse("US central bank", x)
	if len(it) != 2 || it[0].H != "Fed & rates" || it[0].T != "2026-12-29T19:00:00Z" || it[1].U != "" {
		t.Fatalf("%+v", it)
	}
	mvSeen = nil
	mvSave(it)
	mvSave(it)
	mvSeen = nil // as after a restart
	mvSave(it)
	b, _ := os.ReadFile(mvDir() + "/news-database.csv")
	if strings.Count(string(b), "\r\n") != 3 || !strings.Contains(string(b), "'=cmd") {
		t.Fatalf("%q", b)
	}
	mvSeen = nil
}

func TestNewerSettingsSurvive(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	os.WriteFile(dataFile(), []byte(`{"settings":{"name":"Yan","omniUrl":"http://x"},"future":{"a":1},"mig":2}`), 0o600)
	was := st
	defer func() { st = was }()
	st = store{}
	loadStore()
	st.Set.City = "Rome"
	if err := saveStore(); err != nil {
		t.Fatal(err)
	}
	b, _ := os.ReadFile(dataFile())
	for _, k := range []string{`"omniUrl"`, `"future"`, `"Rome"`, `"Yan"`} {
		if !strings.Contains(string(b), k) {
			t.Fatal("lost", k)
		}
	}
}
