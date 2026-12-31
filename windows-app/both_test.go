package main

import (
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestBoth(t *testing.T) {
	code, cloud, here := 200, []string{}, 0
	g := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		b, _ := io.ReadAll(r.Body)
		cloud = append(cloud, string(b))
		w.WriteHeader(code)
		io.WriteString(w, `{"choices":[{"message":{"role":"assistant","content":"from Gemini"}}]}`)
	}))
	l := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		here++
		io.WriteString(w, `{"choices":[{"message":{"role":"assistant","content":"from here"}}]}`)
	}))
	defer g.Close()
	defer l.Close()
	ob, oo, os, oh := base, ollamaURL, current(), history
	base, ollamaURL, history = g.URL, l.URL, nil
	set := func(f func(*settings)) { stMu.Lock(); f(&st.Set); stMu.Unlock() }
	defer func() { base, ollamaURL, history = ob, oo, oh; set(func(s *settings) { *s = os }); resumeGemini() }()
	set(func(s *settings) { s.Brain, s.Key, s.Jarvis = "both", "k", false })
	resumeGemini()
	say := func(q string) map[string]any {
		w := httptest.NewRecorder()
		hChat(w, httptest.NewRequest("POST", "/", strings.NewReader(`{"text":"`+q+`","agent":"Bob"}`)))
		var m map[string]any
		json.Unmarshal(w.Body.Bytes(), &m)
		return m
	}
	if m := say("Hello there"); m["text"] != "from Gemini" || m["offline"] != false || here != 0 {
		t.Fatal(m)
	}
	n := len(cloud)
	if m := say("In privato: il mio segreto e' blu"); m["text"] != "from here" || m["private"] != true || len(cloud) != n {
		t.Fatal("a private question left the computer", m)
	}
	say("And now?")
	if strings.Contains(cloud[len(cloud)-1], "segreto") {
		t.Fatal("the private question was sent later")
	}
	code = 403
	if m := say("Hello again"); m["text"] != "from here" || !strings.Contains(m["note"].(string), "check the key") {
		t.Fatal(m)
	}
	n = len(cloud)
	if say("Once more"); len(cloud) != n {
		t.Fatal("asked Gemini again straight away")
	}
	code = 200
	hSettings(httptest.NewRecorder(), httptest.NewRequest("POST", "/", strings.NewReader(`{"key":"new"}`)))
	if m := say("Back?"); m["text"] != "from Gemini" {
		t.Fatal("a new key must be tried at once", m)
	}
	set(func(s *settings) { s.Key = "" })
	if m := say("No key"); m["text"] != "from here" {
		t.Fatal(m)
	}
	set(func(s *settings) { s.Brain, s.Key = "", "k" })
	code = 403
	if m := say("Gemini only"); m["error"] == nil {
		t.Fatal("Gemini only must not go offline by itself", m)
	}
}
