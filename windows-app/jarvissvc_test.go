package main

import (
	"context"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

// Only the voice service is running: Jarvis thinks with the offline model, no second program is started.
func TestJarvisThroughTheVoiceService(t *testing.T) {
	resetJarvis(t)
	models, body := `["qwen3.5:2b"]`, ""
	v := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		io.WriteString(w, `{"ok":true,"models":`+models+`,"voices":[]}`)
	}))
	o := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		b, _ := io.ReadAll(r.Body)
		body = string(b)
		io.WriteString(w, `{"choices":[{"message":{"content":"The coast road is closed until Sunday."}}]}`)
	}))
	defer v.Close()
	defer o.Close()
	a, b, c, set := jarvisURL, ollamaURL, jbURL, current()
	jarvisURL, ollamaURL, jbURL = v.URL, o.URL, "http://127.0.0.1:1"
	defer func() {
		jarvisURL, ollamaURL, jbURL = a, b, c
		stMu.Lock()
		st.Set = set
		stMu.Unlock()
		jv.Lock()
		jv.svc = false
		jv.Unlock()
	}()
	stMu.Lock()
	st.Set.LocalModel, st.Set.Brain = "qwen3.5:2b", "claude"
	stMu.Unlock()
	jarvisStep()
	if !jbUp() || !jarvisAsk() {
		t.Fatal(jv.state, jv.why)
	}
	if s, err := jarvisSay(context.Background(), "is the coast road open"); err != nil || !strings.Contains(s, "closed") || !strings.Contains(body, `"model":"qwen3.5:2b"`) || !strings.Contains(body, `"reasoning_effort":"none"`) {
		t.Fatal(s, err, body)
	}
	jv.Lock()
	jv.svc = false // the OpenJarvis server can read email: an online brain must not get its words
	jv.Unlock()
	if s, _ := runPageTool("ask_jarvis", map[string]any{"question": "read my email"}); jarvisAsk() || !strings.Contains(s, "can't be asked") {
		t.Fatal(s)
	}
	stopJarvis()
	jarvisStep()
	if jbUp() {
		t.Fatal("still talking after Stop")
	}
	jv.Lock()
	jv.paused = false
	jv.Unlock()
	models = `[]`
	jarvisStep()
	if jv.state != "sick" || !strings.Contains(jv.why, "Ollama") {
		t.Fatal(jv.state, jv.why)
	}
	// a new question silences his thinking about the last one
	ev := listenEvents(t)
	jarvisHush()
	if ev("jarvisnote", 50*time.Millisecond) != nil {
		t.Fatal("spoke")
	}
}
