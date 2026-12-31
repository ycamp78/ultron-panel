package main

import (
	"io"
	"net/http"
	"net/http/httptest"
	"testing"
	"time"
)

func TestNames(t *testing.T) {
	n := []string{"Altheon", "Jarvis", "Mercuvane"}
	for s, w := range map[string]string{"ciao Alteon come va": "Altheon", "Al teon, che ore sono": "Altheon", "jarvi play music": "Jarvis", "the service is slow": "", "Davis called me": "", "alla fine andiamo": "", "hey Jarvis": "Jarvis"} {
		if g := called(s, n); g != w {
			t.Errorf("%q: %q, want %q", s, g, w)
		}
	}
	for s, w := range map[string]bool{"Hey Jarvis!": true, "Altheon.": true, "Jarvis, play music": false} {
		if onlyName(s) != w {
			t.Errorf("%q", s)
		}
	}
}

// Ears that hang on noise must not make the user wait: after a moment the other one is asked.
func TestStuckEars(t *testing.T) {
	stop := make(chan bool)
	v := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Method == "GET" {
			io.WriteString(w, `{"ok":true,"fast_ears":true}`)
			return
		}
		select {
		case <-stop:
		case <-time.After(5 * time.Second):
		}
		io.WriteString(w, `{"text":"late","language":"en"}`)
	}))
	g := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		io.WriteString(w, `{"choices":[{"message":{"content":"{\"language\":\"en\",\"text\":\"hello Jarvis\"}"}}]}`)
	}))
	a, b, set, p, f := jarvisURL, base, current(), hearPatience, fastEars.Load()
	defer func() {
		close(stop)
		v.Close()
		g.Close()
		jarvisURL, base, hearPatience = a, b, p
		fastEars.Store(f)
		stMu.Lock()
		st.Set = set
		stMu.Unlock()
		resumeGemini()
	}()
	jarvisURL, base, hearPatience = v.URL, g.URL, 200*time.Millisecond
	stMu.Lock()
	st.Set.Key, st.Set.Jarvis, st.Set.Brain = "k", true, ""
	stMu.Unlock()
	resumeGemini()
	fastEars.Store(true)
	for _, waiting := range []bool{true, false} {
		begun := time.Now()
		h, err := hearBest(make([]byte, 40000), []string{"Jarvis"}, waiting)
		if err != nil || h.by != "Gemini" || time.Since(begun) > 2*time.Second {
			t.Fatal(waiting, h, err, time.Since(begun))
		}
	}
}
