// local.go — the offline option. Thinking: Ollama (a free program the user installs) on this computer,
// reached only at its fixed loopback address. Hearing: whisper.cpp, if its files are in the "whisper"
// folder. Speaking: the Windows voices (done in the page). Nothing here contacts Gemini.
package main

import (
	"bufio"
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strings"
	"sync"
	"time"
)

var ollamaURL = "http://localhost:11434" // localhost, so that Ollama inside Ubuntu (WSL) is found too

const defaultLocalModel = "qwen3.5:2b"

var localClient = &http.Client{Timeout: 5 * time.Minute} // the first answer loads the model, which is slow
var thinkRe = regexp.MustCompile(`(?s)<think>.*?</think>`)
var modelRe = regexp.MustCompile(`^[A-Za-z0-9][A-Za-z0-9._:/-]{0,59}$`)

func localModel() string {
	if m := current().LocalModel; m != "" {
		return m
	}
	return defaultLocalModel
}

// A small model does better with a short list: only the tools people use most.
var localTools = map[string]bool{"weather": true, "calendar": true, "set_reminder": true, "cancel_reminder": true, "remember": true, "forget": true,
	"web_search": true, "music": true, "open_website": true, "open_app": true, "media": true, "computer_volume": true, "look_through_camera": true,
	"show_camera": true, "shop": true, "add_event": true, "mercuvane_status": true, "jarvis": true, "open_page": true, "watch": true, "ask_jarvis": true}

func trimTools(t []obj) []obj {
	out := []obj{}
	for _, x := range t {
		if f, ok := x["function"].(obj); ok && localTools[f["name"].(string)] {
			out = append(out, x)
		}
	}
	return out
}

func askLocal(step string, body obj) (string, json.RawMessage, []toolCall, error) {
	body["model"] = localModel()
	body["stream"] = false
	body["max_tokens"] = 220          // a spoken answer; also stops a small model that rambles
	body["reasoning_effort"] = "none" // thinking models answer at once: this is a voice assistant
	b, _ := json.Marshal(body)
	send := func() (*http.Response, error) {
		rq, _ := http.NewRequest("POST", ollamaURL+"/v1/chat/completions", bytes.NewReader(b))
		rq.Header.Set("Content-Type", "application/json")
		return localClient.Do(rq)
	}
	r, err := send()
	if err != nil && wakeOllama() {
		r, err = send()
	}
	if err != nil {
		return "", nil, nil, errors.New("The offline brain (Ollama) is not running. Open Ubuntu, or install Ollama from ollama.com and open it, and try again. Or switch back to Gemini in Settings.")
	}
	defer r.Body.Close()
	rb, _ := io.ReadAll(io.LimitReader(r.Body, 8<<20))
	if r.StatusCode == 404 {
		return "", nil, nil, errors.New("The offline model " + localModel() + " is not downloaded yet. In Settings, open Offline and press Download model.")
	}
	if r.StatusCode != 200 {
		var e struct{ Error struct{ Message string } }
		json.Unmarshal(rb, &e)
		msg := e.Error.Message
		if len(msg) > 160 {
			msg = msg[:160]
		}
		return "", nil, nil, errors.New("The offline model could not answer (" + msg + ").")
	}
	var o struct {
		Choices []struct{ Message json.RawMessage }
	}
	var m struct {
		Content   string
		ToolCalls []toolCall `json:"tool_calls"`
	}
	if json.Unmarshal(rb, &o) != nil || len(o.Choices) == 0 || json.Unmarshal(o.Choices[0].Message, &m) != nil {
		return "", nil, nil, errors.New("The offline model gave an answer Altheon could not read.")
	}
	return strings.TrimSpace(thinkRe.ReplaceAllString(m.Content, "")), o.Choices[0].Message, m.ToolCalls, nil
}

// ---- hearing: whisper.cpp ---------------------------------------------------------------------
func whisperFiles() (exe, model string) {
	dirs := []string{}
	if e, err := os.Executable(); err == nil {
		dirs = append(dirs, filepath.Join(filepath.Dir(e), "whisper"))
	}
	dirs = append(dirs, filepath.Join(filepath.Dir(dataFile()), "whisper"))
	for _, d := range dirs {
		for _, n := range []string{"whisper-cli.exe", "whisper-cli"} {
			if p := filepath.Join(d, n); fileOK(p) {
				if ms, _ := filepath.Glob(filepath.Join(d, "ggml-*.bin")); len(ms) > 0 {
					return p, ms[0]
				}
			}
		}
	}
	return "", ""
}

func fileOK(p string) bool { s, err := os.Stat(p); return err == nil && !s.IsDir() }

func localHear(wav []byte) (string, error) {
	exe, model := whisperFiles()
	if exe == "" {
		return "", errors.New("With the offline brain, Jarvis does the listening. Open Settings and switch on: Use Jarvis on this computer.")
	}
	d, err := os.MkdirTemp("", "altheon-")
	if err != nil {
		return "", err
	}
	defer os.RemoveAll(d)
	f := filepath.Join(d, "in.wav")
	if os.WriteFile(f, wav, 0o600) != nil {
		return "", errors.New("could not write the recording")
	}
	ctx, cancel := context.WithTimeout(context.Background(), 90*time.Second)
	defer cancel()
	c := exec.CommandContext(ctx, exe, "-m", model, "-f", f, "-l", "auto", "-nt", "-np")
	quiet(c)
	out, err := c.Output()
	if err != nil {
		return "", errors.New("The offline hearing program (whisper) failed. Check that the speech file and whisper-cli.exe belong together.")
	}
	t := strings.TrimSpace(string(out))
	t = strings.Join(strings.Fields(t), " ")
	if strings.HasPrefix(t, "[") && strings.HasSuffix(t, "]") { // [BLANK_AUDIO], [Music]...
		return "", nil
	}
	return t, nil
}

// ---- status and download ------------------------------------------------------------------------
func ollamaModels() ([]string, bool) {
	r, err := (&http.Client{Timeout: 3 * time.Second}).Get(ollamaURL + "/api/tags")
	if err != nil {
		return nil, false
	}
	defer r.Body.Close()
	var t struct{ Models []struct{ Name string } }
	json.NewDecoder(io.LimitReader(r.Body, 1<<20)).Decode(&t)
	n := []string{}
	for _, m := range t.Models {
		n = append(n, m.Name)
	}
	return n, true
}

// Ollama may live in Ubuntu (WSL), which Windows stops when nothing uses it: start it and hold it open.
var ubuntuMu sync.Mutex
var ubuntuOn bool
var ubuntuRun = func(done func()) error { // fixed command
	c := exec.Command("wsl.exe", "-d", "Ubuntu-24.04", "-e", "sleep", "infinity")
	quiet(c)
	if err := c.Start(); err != nil {
		return err
	}
	go func() { c.Wait(); done() }()
	return nil
}
var ollamaWait = 25 * time.Second

func wakeOllama() bool {
	if _, up := ollamaModels(); up {
		return true
	}
	ubuntuMu.Lock()
	if !ubuntuOn {
		if ubuntuRun(func() { ubuntuMu.Lock(); ubuntuOn = false; ubuntuMu.Unlock() }) != nil {
			ubuntuMu.Unlock()
			return false
		}
		ubuntuOn = true
	}
	ubuntuMu.Unlock()
	for end := time.Now().Add(ollamaWait); time.Now().Before(end); time.Sleep(500 * time.Millisecond) {
		if _, up := ollamaModels(); up {
			return true
		}
	}
	return false
}

// Loads the offline model when Altheon opens and keeps it loaded, so the first answer isn't the slow one.
func preload() bool {
	if !usesOffline() || !wakeOllama() {
		return false
	}
	// While an online brain does the thinking, the graphics card is worth more to the voice and the hearing: the offline
	// model then leaves it, and comes back by itself when it is needed (a private question, email, no internet).
	var stay any = "15m"
	if !isLocal() {
		stay = 0
	}
	b, _ := json.Marshal(obj{"model": localModel(), "keep_alive": stay})
	r, err := localClient.Post(ollamaURL+"/api/generate", "application/json", bytes.NewReader(b))
	if err != nil {
		return false
	}
	defer r.Body.Close()
	io.Copy(io.Discard, io.LimitReader(r.Body, 1<<20))
	return r.StatusCode == 200
}
func keepOfflineReady() {
	freed := false
	for {
		if isLocal() {
			preload()
			freed = false
		} else if !freed { // once: not while it is answering something private
			freed = preload()
		}
		time.Sleep(4 * time.Minute)
	}
}

func hasModel(models []string, want string) bool {
	for _, m := range models {
		if m == want || m == want+":latest" {
			return true
		}
	}
	return false
}

func hLocalStatus(w http.ResponseWriter, r *http.Request) {
	ms, up := ollamaModels()
	exe, _ := whisperFiles()
	if !up && usesOffline() {
		go wakeOllama()
	}
	jv := false
	if current().Jarvis {
		_, jv = jarvisUp()
	}
	bothMu.Lock()
	who, ms2 := lastAnswer.who, lastAnswer.ms
	bothMu.Unlock()
	reply(w, obj{"ollama": up, "models": ms, "jarvis": jv, "model": localModel(), "modelReady": up && hasModel(ms, localModel()), "whisper": exe != "", "pulling": pulling(), "lastWho": who, "lastMs": ms2})
}

var (
	pullMu  sync.Mutex
	pullOn  bool
	pullCur = ""
)

func pulling() bool { pullMu.Lock(); defer pullMu.Unlock(); return pullOn }

// Downloads the model through Ollama, then makes a copy that remembers more of the conversation
// (the tool list and the personality are long for a small model).
func hLocalPull(w http.ResponseWriter, r *http.Request) {
	var in struct{ Model string }
	json.NewDecoder(r.Body).Decode(&in)
	m := strings.TrimSpace(in.Model)
	if m == "" {
		m = defaultLocalModel
	}
	if !modelRe.MatchString(m) {
		fail(w, errors.New("That is not a model name."))
		return
	}
	if _, up := ollamaModels(); !up {
		fail(w, errors.New("Ollama is not running. Install it from ollama.com, open it, then press Download again."))
		return
	}
	pullMu.Lock()
	if pullOn {
		pullMu.Unlock()
		fail(w, errors.New("A download is already running."))
		return
	}
	pullOn = true
	pullMu.Unlock()
	go func() {
		defer func() { pullMu.Lock(); pullOn = false; pullMu.Unlock() }()
		b, _ := json.Marshal(obj{"model": m, "stream": true})
		rq, _ := http.NewRequest("POST", ollamaURL+"/api/pull", bytes.NewReader(b))
		resp, err := (&http.Client{}).Do(rq) // no time limit: a model is a big download
		if err != nil {
			emit("pull", obj{"error": "Ollama stopped answering."})
			return
		}
		defer resp.Body.Close()
		sc := bufio.NewScanner(resp.Body)
		sc.Buffer(make([]byte, 1<<20), 1<<20)
		for sc.Scan() {
			var p struct {
				Status           string
				Total, Completed int64
				Error            string
			}
			if json.Unmarshal(sc.Bytes(), &p) != nil {
				continue
			}
			if p.Error != "" {
				emit("pull", obj{"error": "The download failed: " + p.Error})
				return
			}
			pct := -1
			if p.Total > 0 {
				pct = int(p.Completed * 100 / p.Total)
			}
			emit("pull", obj{"status": p.Status, "pct": pct})
		}
		use := m
		alias := "altheon-" + strings.NewReplacer(":", "-", "/", "-").Replace(m)
		cb, _ := json.Marshal(obj{"model": alias, "from": m, "parameters": obj{"num_ctx": 8192}, "stream": false})
		if cr, err := (&http.Client{Timeout: 60 * time.Second}).Post(ollamaURL+"/api/create", "application/json", bytes.NewReader(cb)); err == nil {
			if cr.StatusCode == 200 {
				use = alias
			}
			cr.Body.Close()
		}
		stMu.Lock()
		st.Set.LocalModel = use
		saveStore()
		stMu.Unlock()
		emit("pull", obj{"done": true, "model": use})
	}()
	reply(w, "started")
}
