package main

import (
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"testing"
	"time"
)

func TestFastestAnswersAndStrongJoins(t *testing.T) {
	var mu sync.Mutex
	delay, reply, asked := map[string]time.Duration{}, map[string]string{}, map[string]int{}
	serve := func(fixed string) *httptest.Server {
		return httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			var b struct{ Model string }
			raw, _ := io.ReadAll(r.Body)
			json.Unmarshal(raw, &b)
			m := b.Model
			if fixed != "" {
				m = fixed
			}
			mu.Lock()
			asked[m]++
			d, a := delay[m], reply[m]
			mu.Unlock()
			select {
			case <-time.After(d):
			case <-r.Context().Done():
				return
			}
			if a == "" {
				w.WriteHeader(429)
				return
			}
			if strings.HasPrefix(a, "{\"") {
				io.WriteString(w, `{"choices":[{"message":`+a+`}]}`)
				return
			}
			x, _ := json.Marshal(a)
			io.WriteString(w, `{"choices":[{"message":{"role":"assistant","content":`+string(x)+`}}]}`)
		}))
	}
	om, g := serve(""), serve("gemini")
	defer om.Close()
	defer g.Close()
	ob, oo, set, oh, ol := base, omniURL, current(), history, ollamaURL
	base, omniURL, ollamaURL, history = g.URL, om.URL, "http://127.0.0.1:1", nil
	defer func() {
		base, omniURL, history, ollamaURL = ob, oo, oh, ol
		stMu.Lock()
		st.Set = set
		stMu.Unlock()
		resumeGemini()
		resumeClaude()
	}()
	stMu.Lock()
	st.Set.Brain, st.Set.Key, st.Set.ClaudeKey, st.Set.ClaudeModel, st.Set.Jarvis, st.Set.NoJoin = "claude", "k", "omni", "free", false, false
	stMu.Unlock()
	resumeGemini()
	resumeClaude()
	quick, kimi := fastModels[1], strongModels[0]
	count := func(m string) int { mu.Lock(); defer mu.Unlock(); return asked[m] }
	mu.Lock()
	delay["gemini"], reply["gemini"] = 900*time.Millisecond, "slow Gemini"
	reply[quick] = "The quick one says the capital of Japan is Tokyo, of course."
	delay[kimi], reply[kimi] = 300*time.Millisecond, `{"content":"{\"who\":\"Maya\",\"say\":\"Its government district is Chiyoda.\"}"}`
	mu.Unlock()
	say := func(q string) (map[string]any, time.Duration) {
		w, b := httptest.NewRecorder(), time.Now()
		hChat(w, httptest.NewRequest("POST", "/", strings.NewReader(`{"text":"`+q+`","agent":"Altheon"}`)))
		var m map[string]any
		json.Unmarshal(w.Body.Bytes(), &m)
		return m, time.Since(b)
	}
	m, d := say("What is the capital of Japan?")
	if !strings.HasPrefix(m["text"].(string), "The quick one") || d > 600*time.Millisecond || count(kimi) != 0 {
		t.Fatal(m, d)
	}
	if lastAnswer.who != quick {
		t.Fatal(lastAnswer.who)
	}
	join := func() string {
		w := httptest.NewRecorder()
		hJoin(w, httptest.NewRequest("POST", "/", strings.NewReader(`{"question":"What is the capital of Japan?","answer":"`+m["text"].(string)+`","agent":"Altheon","did":[]}`)))
		return w.Body.String()
	}
	if s := join(); !strings.Contains(s, "Chiyoda") || count(kimi) != 1 {
		t.Fatal(s)
	}
	history = append(history, obj{"role": "user", "content": "x"}, obj{"role": "assistant", "content": "about something else"})
	if s := join(); strings.Contains(s, "Chiyoda") {
		t.Fatal("came too late but was still said")
	}
	// a tool is used: the same brain finishes, the others are not mixed in
	mu.Lock()
	reply[quick] = `{"role":"assistant","content":"","tool_calls":[{"id":"1","type":"function","function":{"name":"no_such_tool","arguments":"{}"}}]}`
	n := asked["gemini"]
	mu.Unlock()
	say("Do something with a tool")
	if count("gemini") != n+1 {
		t.Fatal("Gemini was asked again in the middle")
	}
	// the quick ones are busy: Gemini still answers, and they are left alone for a while
	mu.Lock()
	reply[quick] = ""
	reply[kimi] = ""
	mu.Unlock()
	if m, _ := say("Are you there?"); m["text"] != "slow Gemini" || !resting(quick) {
		t.Fatal(m)
	}
	// OmniRoute itself is gone: Gemini answers at once, without a complaint
	om.Close()
	old := omniRun
	omniRun = func(func()) error { return nil }
	defer func() { omniRun, omniOn = old, false }()
	resumeClaude()
	if m, _ := say("Still there?"); m["text"] != "slow Gemini" || m["note"] != "" {
		t.Fatal(m)
	}
}
