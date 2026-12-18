package main

import (
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func TestOfflineBrain(t *testing.T) {
	var got map[string]any
	created := false
	have := false
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		b, _ := io.ReadAll(r.Body)
		switch r.URL.Path {
		case "/api/tags":
			if have {
				fmt.Fprint(w, `{"models":[{"name":"qwen3.5:2b"},{"name":"altheon-qwen3.5-2b:latest"}]}`)
			} else {
				fmt.Fprint(w, `{"models":[]}`)
			}
		case "/v1/chat/completions":
			json.Unmarshal(b, &got)
			if got["model"] == "missing:1b" {
				w.WriteHeader(404)
				return
			}
			if _, ok := got["tools"]; ok && strings.Contains(string(b), `"calendar"`) && got["model"] == "calls" {
				fmt.Fprint(w, `{"choices":[{"message":{"role":"assistant","content":"","tool_calls":[{"id":"c1","function":{"name":"weather","arguments":"{\"city\":\"Torino\"}"}}]}}]}`)
				return
			}
			fmt.Fprint(w, `{"choices":[{"message":{"role":"assistant","content":"<think>hmm</think>Ciao! Sono qui."}}]}`)
		case "/api/pull":
			fmt.Fprintln(w, `{"status":"pulling manifest"}`)
			fmt.Fprintln(w, `{"status":"downloading","total":100,"completed":40}`)
			fmt.Fprintln(w, `{"status":"success"}`)
			have = true
		case "/api/create":
			created = strings.Contains(string(b), `"num_ctx":8192`) && strings.Contains(string(b), `"from":"qwen3.5:2b"`)
			fmt.Fprint(w, `{"status":"success"}`)
		}
	}))
	defer srv.Close()
	ollamaURL = srv.URL
	st.Set.Brain, st.Set.Control, st.Set.Popups = "local", true, false

	// thinking: reasoning tags are removed, no Gemini key is needed, the tool list is short
	body := obj{"messages": []any{obj{"role": "user", "content": "ciao"}}, "tools": toolList()}
	txt, _, _, err := ask("think", body)
	if err != nil || txt != "Ciao! Sono qui." {
		t.Fatal(txt, err)
	}
	if got["model"] != defaultLocalModel || got["stream"] != false {
		t.Fatal(got["model"], got["stream"])
	}
	names := []string{}
	for _, x := range got["tools"].([]any) {
		names = append(names, x.(map[string]any)["function"].(map[string]any)["name"].(string))
	}
	if len(names) < 8 || len(names) > 16 || strings.Contains(strings.Join(names, ","), "create_addon") || strings.Contains(strings.Join(names, ","), "scan_network") {
		t.Fatal(names)
	}
	// a tool call comes back parsed
	st.Set.LocalModel = "calls"
	_, _, calls, err := ask("think", obj{"messages": []any{}, "tools": toolList()})
	if err != nil || len(calls) != 1 || calls[0].Function.Name != "weather" {
		t.Fatal(calls, err)
	}
	// a model that is not downloaded gives the plain instruction
	st.Set.LocalModel = "missing:1b"
	if _, _, _, err := ask("think", obj{"messages": []any{}}); err == nil || !strings.Contains(err.Error(), "Download model") {
		t.Fatal(err)
	}
	// Ollama not running
	ollamaURL = "http://127.0.0.1:1"
	if _, _, _, err := ask("think", obj{"messages": []any{}}); err == nil || !strings.Contains(err.Error(), "ollama.com") {
		t.Fatal(err)
	}
	ollamaURL = srv.URL
	st.Set.LocalModel = ""
	// web search offline opens a page and says so; the agent is told the truth
	if s := webSearch("who won"); !strings.Contains(s, "Offline mode") {
		t.Fatal(s)
	}
	// download: pull, then the copy with more memory, then the setting
	w := httptest.NewRecorder()
	hLocalPull(w, httptest.NewRequest("POST", "/api/local/pull", strings.NewReader(`{"model":"qwen3.5:2b"}`)))
	for i := 0; i < 100 && pulling(); i++ {
		time.Sleep(20 * time.Millisecond)
	}
	time.Sleep(50 * time.Millisecond)
	if !created || st.Set.LocalModel != "altheon-qwen3.5-2b" {
		t.Fatal(created, st.Set.LocalModel)
	}
	w = httptest.NewRecorder()
	hLocalPull(w, httptest.NewRequest("POST", "/", strings.NewReader(`{"model":"bad name; rm -rf"}`)))
	if !strings.Contains(w.Body.String(), "not a model name") {
		t.Fatal(w.Body.String())
	}
	w = httptest.NewRecorder()
	hLocalStatus(w, httptest.NewRequest("GET", "/", nil))
	if !strings.Contains(w.Body.String(), `"ollama":true`) || !strings.Contains(w.Body.String(), `"modelReady":true`) {
		t.Fatal(w.Body.String())
	}
	// the page is ready without a Gemini key in offline mode
	st.Set.Key = ""
	b, _ := json.Marshal(publicSettings())
	if !strings.Contains(string(b), `"ready":true`) || !strings.Contains(string(b), `"brain":"local"`) {
		t.Fatal(string(b))
	}
}

func TestOfflineHearing(t *testing.T) {
	st.Set.Brain = "local"
	if _, err := localHear(make([]byte, 2000)); err == nil || !strings.Contains(err.Error(), "whisper.cpp") {
		t.Fatal("missing whisper must explain itself:", err)
	}
	// a stand-in whisper-cli that prints a transcript next to the program
	exe, _ := os.Executable()
	d := filepath.Join(filepath.Dir(exe), "whisper")
	os.MkdirAll(d, 0o755)
	defer os.RemoveAll(d)
	os.WriteFile(filepath.Join(d, "ggml-small.bin"), []byte("x"), 0o644)
	os.WriteFile(filepath.Join(d, "whisper-cli"), []byte("#!/bin/sh\nfor a in \"$@\"; do last=$a; done\necho \" Che tempo fa a Torino?\"\n"), 0o755)
	txt, err := localHear(make([]byte, 2000))
	if err != nil || txt != "Che tempo fa a Torino?" {
		t.Fatal(txt, err)
	}
	os.WriteFile(filepath.Join(d, "whisper-cli"), []byte("#!/bin/sh\necho '[BLANK_AUDIO]'\n"), 0o755)
	if txt, err := localHear(make([]byte, 2000)); err != nil || txt != "" {
		t.Fatal("silence must give no text:", txt, err)
	}
	// the hear route answers with the words and which agent was called
	os.WriteFile(filepath.Join(d, "whisper-cli"), []byte("#!/bin/sh\necho 'Altheon che ore sono'\n"), 0o755)
	w := httptest.NewRecorder()
	hHear(w, httptest.NewRequest("POST", "/api/hear", strings.NewReader(strings.Repeat("a", 3000))))
	if !strings.Contains(w.Body.String(), "che ore sono") || !strings.Contains(w.Body.String(), `"called":"Altheon"`) {
		t.Fatal(w.Body.String())
	}
}
