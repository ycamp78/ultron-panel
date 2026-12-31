package main

import (
	"errors"
	"io"
	"net/http"
	"net/http/httptest"
	"testing"
	"time"
)

func TestWakeOllama(t *testing.T) {
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path == "/api/tags" {
			io.WriteString(w, `{"models":[{"name":"qwen3.5:4b"}]}`)
			return
		}
		io.WriteString(w, `{"choices":[{"message":{"role":"assistant","content":"Ciao"}}]}`)
	}))
	defer srv.Close()
	old, oldRun, oldWait := ollamaURL, ubuntuRun, ollamaWait
	defer func() { ollamaURL, ubuntuRun, ollamaWait, ubuntuOn = old, oldRun, oldWait, false }()
	ollamaURL, ollamaWait, ubuntuOn = "http://127.0.0.1:1", 3*time.Second, false
	n := 0
	ubuntuRun = func(func()) error { n++; ollamaURL = srv.URL; return nil }
	if c, _, _, err := askLocal("think", obj{"messages": []any{}}); err != nil || c != "Ciao" || n != 1 {
		t.Fatal(c, err, n)
	}
	oldSet := current()
	defer func() { stMu.Lock(); st.Set = oldSet; stMu.Unlock() }()
	stMu.Lock()
	st.Set.Brain = "local"
	stMu.Unlock()
	if !preload() {
		t.Fatal("model not loaded at start")
	}
	askLocal("think", obj{"messages": []any{}})
	if n != 1 {
		t.Fatal("started again")
	}
	ollamaURL, ubuntuOn = "http://127.0.0.1:1", false
	ubuntuRun = func(func()) error { return errors.New("no wsl") }
	if _, _, _, err := askLocal("think", obj{"messages": []any{}}); err == nil {
		t.Fatal("no error")
	}
}
