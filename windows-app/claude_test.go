package main

import (
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"strings"
	"sync"
	"testing"
)

func TestClaudeFirst(t *testing.T) {
	var gm sync.Mutex
	code, fail, got, auth := 200, `{"error":{"message":"no"}}`, []string{}, ""
	srv := func(text string, n *int) *httptest.Server {
		return httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			*n++
			io.WriteString(w, `{"choices":[{"message":{"role":"assistant","content":"`+text+`"}}]}`)
		}))
	}
	c := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		b, _ := io.ReadAll(r.Body)
		gm.Lock()
		got, auth = append(got, string(b)), r.Header.Get("Authorization")
		gm.Unlock()
		w.WriteHeader(code)
		if code != 200 {
			io.WriteString(w, fail)
			return
		}
		io.WriteString(w, `{"choices":[{"message":{"role":"assistant","content":"from Claude"}}]}`)
	}))
	gn, ln := 0, 0
	g, l := srv("from Gemini", &gn), srv("from here", &ln)
	defer c.Close()
	defer g.Close()
	defer l.Close()
	ob, oo, oc, od, os_, oh, or := base, ollamaURL, omniURL, claudeURL, current(), history, omniRun
	base, ollamaURL, omniURL, claudeURL, history = g.URL, l.URL, c.URL, c.URL, nil
	started := 0
	omniRun = func(func()) error { started++; return nil }
	set := func(f func(*settings)) { stMu.Lock(); f(&st.Set); stMu.Unlock() }
	defer func() {
		base, ollamaURL, omniURL, claudeURL, history, omniRun, omniOn = ob, oo, oc, od, oh, or, false
		set(func(s *settings) { *s = os_ })
		resumeGemini()
		resumeClaude()
	}()
	set(func(s *settings) {
		s.Brain, s.Key, s.ClaudeKey, s.ClaudeModel, s.Jarvis = "claude", "gk", "omni-key", "claude-haiku-5-5", false
	})
	resumeGemini()
	resumeClaude()
	say := func(q string) map[string]any {
		w := httptest.NewRecorder()
		hChat(w, httptest.NewRequest("POST", "/", strings.NewReader(`{"text":"`+q+`","agent":"Bob"}`)))
		var m map[string]any
		json.Unmarshal(w.Body.Bytes(), &m)
		return m
	}
	if m := say("Hello"); m["text"] != "from Claude" || auth != "Bearer omni-key" || !strings.Contains(got[0], `"model":"anthropic/claude-haiku-5-5"`) || gn+ln != 0 {
		t.Fatal(m, auth, got)
	}
	n := len(got)
	if m := say("In privato: il segreto e' blu"); m["text"] != "from here" || len(got) != n || gn != 0 {
		t.Fatal("private question left the computer", m)
	}
	code, fail = 400, `{"error":{"message":"Your credit balance is too low"}}`
	if m := say("Again"); m["text"] != "from Gemini" || m["offline"] != false || !strings.Contains(m["note"].(string), "credit") {
		t.Fatal(m)
	}
	if n = len(got); say("Once more")["text"] != "from Gemini" || len(got) != n {
		t.Fatal("must not ask Claude again at once")
	}
	resumeClaude()
	set(func(s *settings) { s.Key = "" })
	if m := say("No Gemini"); m["text"] != "from here" || m["offline"] != true {
		t.Fatal(m)
	}
	code = 200
	hSettings(httptest.NewRecorder(), httptest.NewRequest("POST", "/", strings.NewReader(`{"claudeKey":" sk-ant-test ","claudeModel":"evil/model"}`)))
	if m := say("Direct"); m["text"] != "from Claude" || !strings.Contains(got[len(got)-1], `"model":"claude-haiku-5-5"`) {
		t.Fatal(m, got[len(got)-1])
	}
	if b, _ := json.Marshal(publicSettings()); strings.Contains(string(b), "sk-ant") {
		t.Fatal("key shown to the page")
	}
	if b, _ := os.ReadFile(dataFile()); strings.Contains(string(b), "sk-ant-test") {
		t.Fatal("key saved unencrypted")
	}
	set(func(s *settings) { s.ClaudeKey, s.ClaudeModel = "omni-key", "" })
	resumeClaude()
	n = len(got)
	if m := say("Free"); m["text"] != "from Claude" || len(got) < n+1 || strings.Contains(strings.Join(got[n:], ""), strongModels[0]) {
		t.Fatal(m)
	}
	resumeClaude()
	n = len(got)
	code, fail = 429, "{}"
	if m := say("All busy"); m["text"] != "from here" || len(got) < n+len(fastModels)+len(strongModels) || !strings.Contains(m["note"].(string), "free models") {
		t.Fatal(m, len(got)-n)
	}
	code = 200
	resumeClaude()
	c.Close()
	if m := say("OmniRoute is off"); m["text"] != "from here" || !strings.Contains(m["note"].(string), "starting") || started != 1 {
		t.Fatal(m, started)
	}
}
