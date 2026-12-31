// speedlog.go — how long each step took, in a small file next to Altheon. Only names of steps and seconds: nothing that was
// said, asked or answered.
package main

import (
	"encoding/json"
	"fmt"
	"net/http"
	"os"
	"path/filepath"
	"sync"
	"time"
)

var speedFile string // empty in tests
var speedMu sync.Mutex

func speedStart() {
	if e, err := os.Executable(); err == nil {
		speedFile = filepath.Join(filepath.Dir(e), "Altheon-speed.txt")
	}
	if i, err := os.Stat(speedFile); err == nil && i.Size() > 60<<10 {
		os.Remove(speedFile)
	}
	speed("--- Altheon %s started", version)
}
func speed(f string, a ...any) {
	speedMu.Lock()
	defer speedMu.Unlock()
	if speedFile == "" {
		return
	}
	w, err := os.OpenFile(speedFile, os.O_APPEND|os.O_CREATE|os.O_WRONLY, 0o600)
	if err != nil {
		return
	}
	defer w.Close()
	fmt.Fprintf(w, "%s  %s\r\n", time.Now().Format("02/01 15:04:05"), fmt.Sprintf(f, a...))
}
func secs(t time.Time) float64 { return time.Since(t).Seconds() }
func how(err error) string {
	switch e := err.(type) {
	case nil:
		return "ok"
	case *claudeErr:
		return fmt.Sprintf("failed (%d)", e.code)
	case *gemErr:
		return fmt.Sprintf("failed (%d)", e.code)
	}
	return "failed"
}

func hSpeed(w http.ResponseWriter, r *http.Request) {
	var in struct {
		Text, Sound float64
		Spoken      bool
	}
	json.NewDecoder(r.Body).Decode(&in)
	k := "typed"
	if in.Spoken {
		k = "spoken"
	}
	speed("TOTAL for a %s question: text after %.1f s, voice after %.1f s", k, in.Text/1000, in.Sound/1000)
	reply(w, "ok")
}
