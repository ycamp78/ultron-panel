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

// A stand-in for xAI and one for Google; the last requests are kept.
func grokBench(t *testing.T, grok http.HandlerFunc) (asked *[]string, gem *[]string) {
	t.Helper()
	asked, gem = &[]string{}, &[]string{}
	var mu sync.Mutex
	x := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		b, _ := io.ReadAll(r.Body)
		mu.Lock()
		*asked = append(*asked, r.URL.Path+" "+r.Header.Get("Authorization")+" "+string(b))
		mu.Unlock()
		grok(w, r)
	}))
	g := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		b, _ := io.ReadAll(r.Body)
		mu.Lock()
		*gem = append(*gem, string(b))
		mu.Unlock()
		io.WriteString(w, `{"choices":[{"message":{"role":"assistant","content":"from Gemini"}}]}`)
	}))
	stMu.Lock()
	set, cnt := st.Set, st.Grok
	st.Set.Key, st.Set.GrokKey, st.Set.Brain, st.Set.GrokCap, st.Grok, st.Set.Jarvis = "g", "xai-secret", "grok", 0, grokCount{}, false
	stMu.Unlock()
	a, b, w := grokURL, base, grokWait
	grokURL, base = x.URL, g.URL
	resumeGrok()
	resumeGemini()
	forgetChat()
	t.Cleanup(func() {
		x.Close()
		g.Close()
		grokURL, base, grokWait = a, b, w
		stMu.Lock()
		st.Set, st.Grok = set, cnt
		stMu.Unlock()
		resumeGrok()
		resumeGemini()
		forgetChat()
	})
	return
}
func grokSays(t string) string {
	b, _ := json.Marshal(obj{"output": []obj{{"type": "reasoning", "id": "r1", "summary": []obj{}}, {"type": "message", "role": "assistant", "content": []obj{{"type": "output_text", "text": t}}}}})
	return string(b)
}
func say(q string) (a struct{ Text, Error, Note string }) {
	r := httptest.NewRecorder()
	hChat(r, httptest.NewRequest("POST", "/", strings.NewReader(`{"text":"`+q+`","agent":"Altheon"}`)))
	json.Unmarshal(r.Body.Bytes(), &a)
	return
}

func TestGrokAnswers(t *testing.T) {
	asked, gem := grokBench(t, func(w http.ResponseWriter, r *http.Request) { io.WriteString(w, grokSays("[happy] from Grok")) })
	if a := say("how far is the moon"); a.Text != "from Grok" || a.Note != "" {
		t.Fatal(a)
	}
	if len(*asked) != 1 || len(*gem) != 0 || grokUsed() != 1 {
		t.Fatal(len(*asked), len(*gem), grokUsed())
	}
	q := (*asked)[0]
	for _, x := range []string{"/responses Bearer xai-secret ", `"model":"grok-4.7"`, `"reasoning":{"effort":"low"}`, `"store":false`, `"input":[{"content":`, `"type":"function"`} {
		if !strings.Contains(q, x) {
			t.Error("missing", x)
		}
	}
	if strings.Contains(q, `"tool_calls"`) || strings.Contains(q, `"function":{`) {
		t.Error("chat form sent to the Responses API")
	}
}

func TestGrokTool(t *testing.T) {
	n := 0
	asked, _ := grokBench(t, func(w http.ResponseWriter, r *http.Request) {
		if n++; n == 1 {
			io.WriteString(w, `{"output":[{"type":"reasoning","id":"r9","encrypted_content":"NOTE"},{"type":"function_call","call_id":"c7","name":"no_such_tool","arguments":"{}"}]}`)
			return
		}
		io.WriteString(w, grokSays("done"))
	})
	if a := say("do the thing"); a.Text != "done" {
		t.Fatal(a)
	}
	q := (*asked)[1]
	if !strings.Contains(q, "NOTE") || !strings.Contains(q, `"type":"function_call_output"`) || strings.Count(q, `"call_id":"c7"`) != 2 || grokUsed() != 2 {
		t.Fatal(q, grokUsed())
	}
}

func TestGrokFallsBack(t *testing.T) {
	for _, c := range []int{401, 403, 429, 500} {
		asked, _ := grokBench(t, func(w http.ResponseWriter, r *http.Request) { http.Error(w, `{"error":"x"}`, c) })
		if a := say("how far is the moon"); a.Text != "from Gemini" || a.Note == "" || strings.Contains(a.Note, "xai-secret") {
			t.Fatal(c, a)
		}
		if a := say("and the sun"); a.Text != "from Gemini" || len(*asked) != 1 { // not asked again at once
			t.Fatal(c, a, len(*asked))
		}
	}
	// halfway: Grok asked for a tool and then broke down; Gemini gets a form it accepts
	n := 0
	_, gem := grokBench(t, func(w http.ResponseWriter, r *http.Request) {
		if n++; n == 1 {
			io.WriteString(w, `{"output":[{"type":"function_call","call_id":"c7","name":"no_such_tool","arguments":"{}"}]}`)
			return
		}
		w.WriteHeader(500)
	})
	if a := say("do the thing"); a.Text != "from Gemini" || !strings.Contains((*gem)[0], "thought_signature") {
		t.Fatal(a)
	}
}

func TestGrokSlowAndGone(t *testing.T) {
	stop := make(chan bool)
	grokBench(t, func(w http.ResponseWriter, r *http.Request) { <-stop })
	defer close(stop)
	grokWait = 150 * time.Millisecond
	if a := say("how far is the moon"); a.Text != "from Gemini" || grokUsed() != 1 {
		t.Fatal(a, grokUsed())
	}
	resumeGrok()
	grokURL = "http://127.0.0.1:1"
	if a := say("how far is the moon"); a.Text != "from Gemini" || grokUsed() != 1 { // nothing was sent, nothing is counted
		t.Fatal(a, grokUsed())
	}
}

func TestGrokLimit(t *testing.T) {
	asked, _ := grokBench(t, func(w http.ResponseWriter, r *http.Request) { io.WriteString(w, grokSays("yes")) })
	stMu.Lock()
	st.Set.GrokCap = 5
	stMu.Unlock()
	var wg sync.WaitGroup
	for i := 0; i < 20; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			if i%2 == 0 {
				mvGrok(context.Background(), "hello") // Mercuvane and the agents share it
			} else {
				askGrok("", obj{"messages": []obj{{"role": "user", "content": "x"}}})
			}
		}()
	}
	wg.Wait()
	if len(*asked) != 5 || grokUsed() != 5 || grokOK() {
		t.Fatal(len(*asked), grokUsed())
	}
	if a := say("how far is the moon"); a.Text != "from Gemini" || len(*asked) != 5 {
		t.Fatal(a)
	}
	stMu.Lock()
	st.Grok.Day = "2020-01-01"
	stMu.Unlock()
	if grokUsed() != 0 || !grokOK() {
		t.Fatal("a new day starts at zero")
	}
}

func TestGrokPrivateAndKey(t *testing.T) {
	asked, _ := grokBench(t, func(w http.ResponseWriter, r *http.Request) { io.WriteString(w, grokSays("no")) })
	say("in private, how far is the moon")
	if len(*asked) != 0 {
		t.Fatal("a private question went to xAI")
	}
	set := func(b string) string {
		r := httptest.NewRecorder()
		hSettings(r, httptest.NewRequest("POST", "/", strings.NewReader(b)))
		return r.Body.String()
	}
	set(`{"brain":"local"}`)
	if grokOK() {
		t.Fatal("not chosen, still used")
	}
	out := set(`{"grokKey":" xai-new secret \n","grokCap":7}`)
	if s := current(); s.GrokKey != "xai-newsecret" || s.Brain != "grok" || grokCap(s) != 7 || strings.Contains(out, "xai-new") || !strings.Contains(out, `"hasGrok":true`) {
		t.Fatal(s.Brain, out)
	}
	if set(`{"grokKey":""}`); current().Brain != "both" {
		t.Fatal(current().Brain)
	}
	if _, err := os.Stat(dataFile()); err != nil {
		t.Fatal(err)
	}
}
