package main

import (
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func TestJarvis(t *testing.T) {
	var got map[string]string
	bad := false
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Header.Get("X-Jarvis") != "1" {
			w.WriteHeader(403)
			return
		}
		switch r.URL.Path {
		case "/health":
			io.WriteString(w, `{"ok":true,"models":["qwen3.5:4b"],"voices":[{"id":"IT4","label":"x","lang":"it","she":true}]}`)
		case "/pcm":
			if bad {
				w.WriteHeader(500)
				return
			}
			got = nil
			json.NewDecoder(r.Body).Decode(&got)
			w.Write([]byte{1, 2, 3, 4})
		case "/hear":
			io.WriteString(w, `{"text":" Bob accendi la luce ","lang":"it"}`)
		}
	}))
	defer srv.Close()
	old, oldSet, oldRun := jarvisURL, current(), jarvisRun
	jarvisURL = srv.URL
	started := 0
	jarvisRun = func() error { started++; return nil }
	set := func(f func(*settings)) { stMu.Lock(); f(&st.Set); stMu.Unlock() }
	defer func() { jarvisURL, jarvisRun = old, oldRun; set(func(s *settings) { *s = oldSet }) }()
	set(func(s *settings) { s.Jarvis, s.Brain, s.Key = true, "local", "" })
	post := func(h http.HandlerFunc, body string) *httptest.ResponseRecorder {
		w := httptest.NewRecorder()
		h(w, httptest.NewRequest("POST", "/", strings.NewReader(body)))
		return w
	}
	post(hSettings, `{"jarvisVoice":{"agent":"Faye","voice":"IT3"}}`)
	post(hSettings, `{"jarvisVoice":{"agent":"Faye","voice":"../x"}}`)
	post(hSettings, `{"jarvisVoice":{"agent":"Nobody","voice":"IT3"}}`)
	if w := post(hSpeak, `{"text":"Ciao","agent":"Faye","lang":"it"}`); w.Body.Len() != 4 || got["voice"] != "IT3" {
		t.Fatal(w.Code, got)
	}
	post(hSpeak, `{"text":"Hello","agent":"Faye","lang":"en"}`)
	if got["voice"] != "EN2" {
		t.Fatal("English voice changed", got)
	}
	got = nil
	if w := post(hSpeak, `{"text":"Γειά σου","agent":"Bob","lang":"it"}`); w.Code != 503 || got != nil {
		t.Fatal("Greek must not go to Jarvis", w.Code)
	}
	bad = true
	if w := post(hSpeak, `{"text":"Ciao","agent":"Bob","lang":"it"}`); w.Code != 503 {
		t.Fatal("offline must fall back to the Windows voice", w.Code)
	}
	if w := post(hHear, strings.Repeat("x", 2000)); !strings.Contains(w.Body.String(), `"called":"Bob"`) || !strings.Contains(w.Body.String(), "accendi la luce") {
		t.Fatal(w.Body.String())
	}
	if startJarvis() != nil || started != 0 {
		t.Fatal("started although it is running")
	}
	jarvisURL, jarvisTried = "http://127.0.0.1:1", time.Time{}
	startJarvis()
	startJarvis()
	if started != 1 {
		t.Fatal("must start once", started)
	}
	jarvisTried, jarvisRun = time.Time{}, func() error { return errors.New("no wsl") }
	if startJarvis() == nil {
		t.Fatal("error lost")
	}
	set(func(s *settings) { s.Jarvis = false })
	if len(jarvisTools()) != 0 {
		t.Fatal("tool offered while off")
	}
	if s, _ := runJarvisTool("jarvis", map[string]any{"action": "open"}); !strings.Contains(s, "switched off") {
		t.Fatal(s)
	}
}

// Every female agent has her own pair of female voices.
func TestFemaleVoices(t *testing.T) {
	female := map[string]bool{"IT1": true, "IT2": true, "IT3": true, "IT4": true, "IT5": true, "IT6": true, "EN1": true, "EN2": true, "EN3": true, "EN4": true, "EN5": true}
	seen := map[string]string{}
	for _, n := range []string{"Faye", "Maya", "Cassie"} {
		for _, v := range jarvisDefault[n] {
			if !female[v] || seen[v] != "" {
				t.Fatal(n, v, seen[v])
			}
			seen[v] = n
		}
	}
}
