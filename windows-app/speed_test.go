package main

import (
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestJarvisRefresh(t *testing.T) {
	if v := jarvisLookVersion(); v == "" {
		t.Fatal("no version in the service")
	}
	health := `{"ok":true,"version":"","models":["m"],"fast_ears":false}`
	s := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { io.WriteString(w, health) }))
	defer s.Close()
	a, b := jarvisURL, jarvisShell
	jarvisURL = s.URL
	defer func() { jarvisURL, jarvisShell = a, b; fastEars.Store(false) }()
	cmds, ans := []string{}, "updated\n"
	jarvisShell = func(c string, in []byte) string {
		cmds = append(cmds, c)
		if c == jarvisPut && len(in) != len(jarvisLookPy) {
			t.Fatal("wrong file")
		}
		return ans
	}
	jarvisRefresh() // an old one is running: replaced and stopped
	if len(cmds) != 2 || strings.ContainsAny(jarvisPut+jarvisEnd, "$\"'") {
		t.Fatal(cmds)
	}
	cmds, health = nil, `{"ok":true,"version":"`+jarvisLookVersion()+`","models":["m"],"fast_ears":true}`
	jarvisRefresh()
	if len(cmds) != 0 || !fastEars.Load() {
		t.Fatal("same version touched", cmds)
	}
	cmds, ans, jarvisURL = nil, "same\n", "http://127.0.0.1:1"
	jarvisRefresh()
	if len(cmds) != 1 {
		t.Fatal("stopped without a reason", cmds)
	}
}

func TestSpeedFile(t *testing.T) {
	speedFile = filepath.Join(t.TempDir(), "s.txt")
	defer func() { speedFile = "" }()
	hSpeed(httptest.NewRecorder(), httptest.NewRequest("POST", "/", strings.NewReader(`{"text":1500,"sound":2300,"spoken":true}`)))
	if b, _ := os.ReadFile(speedFile); !strings.Contains(string(b), "spoken question: text after 1.5 s, voice after 2.3 s") {
		t.Fatal(string(b))
	}
}
