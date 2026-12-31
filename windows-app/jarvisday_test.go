package main

import (
	"context"
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func TestDayQuestions(t *testing.T) {
	for _, q := range []string{"Leggimi la posta", "Ho nuove email?", "read my email", "Do I have any appointments tomorrow?", "Che impegni ho oggi?", "Fammi il briefing", "chi mi ha scritto? controlla la posta", "what's on my calendar today", "any new mail"} {
		if !jarvisDayQ(q) {
			t.Error("missed:", q)
		}
	}
	for _, q := range []string{"Write an email to my boss", "Scrivi una mail a Marco", "Aggiungi un appuntamento domani alle 9", "How does email work?", "Che tempo fa oggi?", "Who invented the calendar?", "Ricordami la riunione di domani", "tell me a story"} {
		if jarvisDayQ(q) {
			t.Error("wrongly taken:", q)
		}
	}
}

func TestEmailStaysHere(t *testing.T) {
	resetJarvis(t)
	day := `{"mail":[{"who":"Anna Rossi","what":"SECRET-PLAN","bit":"see you","ad":false},{"who":"Shop","what":"Sale","ad":true}],"more":false,"events":[{"title":"Dentist","at":"` + time.Now().Format("2006-01-02") + `T15:00:00+01:00","allday":false,"today":true}],"birthdays":[],"error":""}`
	v := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path == "/day" {
			io.WriteString(w, day)
			return
		}
		io.WriteString(w, `{"ok":true,"models":["qwen3.5:2b"],"voices":[]}`)
	}))
	local, online, cloudSays := []string{}, []string{}, `{"content":"Hello from Gemini, nice to see you here today."}`
	o := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		b, _ := io.ReadAll(r.Body)
		local = append(local, string(b))
		io.WriteString(w, `{"choices":[{"message":{"content":"Anna Rossi wrote about SECRET-PLAN."}}]}`)
	}))
	g := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		b, _ := io.ReadAll(r.Body)
		online = append(online, string(b))
		io.WriteString(w, `{"choices":[{"message":`+cloudSays+`}]}`)
	}))
	defer v.Close()
	defer o.Close()
	defer g.Close()
	a, b, c, bs, set, h := jarvisURL, ollamaURL, jbURL, base, current(), history
	jarvisURL, ollamaURL, jbURL, base, history = v.URL, o.URL, "http://127.0.0.1:1", g.URL, nil
	defer func() {
		jarvisURL, ollamaURL, jbURL, base, history = a, b, c, bs, h
		stMu.Lock()
		st.Set = set
		stMu.Unlock()
		jv.Lock()
		jv.svc, jv.log = false, nil
		jv.Unlock()
		resumeGemini()
	}()
	stMu.Lock()
	st.Set.Brain, st.Set.Key, st.Set.Jarvis, st.Set.LocalModel = "", "k", true, "qwen3.5:2b"
	stMu.Unlock()
	resumeGemini()
	jv.Lock()
	jv.set.Help = false
	jv.Unlock()
	jarvisStep()
	say := func(path, q string) map[string]any {
		w := httptest.NewRecorder()
		b, _ := json.Marshal(obj{"text": q, "agent": "Altheon"})
		hChat(w, httptest.NewRequest("POST", path, strings.NewReader(string(b))))
		var m map[string]any
		json.Unmarshal(w.Body.Bytes(), &m)
		return m
	}
	if m := say("/api/chat", "Read my email please"); m["by"] != "Jarvis" || m["private"] != true || !strings.Contains(m["text"].(string), "SECRET") || !strings.Contains(local[0], "Dentist") || len(online) != 0 {
		t.Fatal(m, online)
	}
	// the online brain passes a question on: it gets nothing back
	cloudSays = `{"content":"","tool_calls":[{"id":"1","type":"function","function":{"name":"jarvis","arguments":"{\"action\":\"briefing\"}"}}]}`
	if m := say("/api/chat", "Anything I should know this morning?"); m["by"] != "Jarvis" || m["private"] != true {
		t.Fatal(m)
	}
	// it asks Jarvis something else: his private answers are not in what he reads or says
	cloudSays = `{"content":"Hello from Gemini, nice to see you here today."}`
	n := len(local)
	runPageTool("ask_jarvis", map[string]any{"question": "what did you just tell the user"})
	if strings.Contains(strings.Join(local[n:], ""), "SECRET") || strings.Contains(strings.Join(online, ""), "SECRET") {
		t.Fatal("private talk reached an online brain through ask_jarvis")
	}
	// a question that follows on from the email stays here; ordinary talk to Jarvis goes to the quick models, without the email
	jarvisTell(context.Background(), "Read my email please", false)
	k := len(online)
	n = len(local)
	if _, p, err := jarvisTell(context.Background(), "And what does she want from me?", false); err != nil || !p || len(online) != k || len(local) == n {
		t.Fatal("a follow-up left this computer", p, err)
	}
	jv.Lock()
	for i := range jv.log {
		jv.log[i].when = time.Now().Add(-time.Hour)
	}
	jv.Unlock()
	n = len(local)
	if a, p, err := jarvisTell(context.Background(), "How far is the moon?", false); err != nil || p || len(online) == k || len(local) != n || !strings.Contains(a, "Gemini") {
		t.Fatal("ordinary talk", a, p, err)
	}
	say("/api/chat", "Tell me something nice")
	if strings.Contains(strings.Join(online, ""), "SECRET") || strings.Contains(strings.Join(online, ""), "Anna") {
		t.Fatal("email went online", online)
	}
	n = len(local) // not from the glasses
	say("/v/chat", "Read my email please")
	if len(local) != n {
		t.Fatal("email read out to the glasses")
	}
	w := httptest.NewRecorder() // a private answer is never spoken by an online voice
	n = len(online)
	hSpeak(w, httptest.NewRequest("POST", "/api/speak", strings.NewReader(`{"text":"SECRET-PLAN","agent":"Jarvis","lang":"fr","private":true}`)))
	if w.Code != 503 || len(online) != n {
		t.Fatal("voice", w.Code)
	}

	// the greeting: once per start
	greetNow = func() time.Time { return time.Date(2026, 12, 30, 14, 49, 0, 0, time.Local) }
	defer func() { greetNow = time.Now; greeted.done, greeted.began = false, time.Time{} }()
	jv.Lock()
	jv.set.Greet, jv.set.GreetLang = true, ""
	jv.Unlock()
	hello := func() string {
		w := httptest.NewRecorder()
		hGreet(w, httptest.NewRequest("GET", "/api/greet?why=open&lang=it-IT", nil))
		return w.Body.String()
	}
	if s := hello(); !strings.Contains(s, "Buon pomeriggio") || !strings.Contains(s, "14:49") || !strings.Contains(s, "Anna Rossi") || !strings.Contains(s, "Dentist, oggi alle 15:00") {
		t.Fatal(s)
	}
	if s := hello(); !strings.Contains(s, "off") {
		t.Fatal("greeted twice", s)
	}
	greeted.done = false
	day = `{"error":"reconnect"}`
	jv.Lock()
	jv.set.GreetLang = "en"
	jv.Unlock()
	if s := hello(); !strings.Contains(s, "Good afternoon") || !strings.Contains(s, "can't read") {
		t.Fatal(s)
	}
}
