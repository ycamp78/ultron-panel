// claude.go — OmniRoute as the main brain: the best free models, or Claude (paid). The key saved here is either an OmniRoute key (OmniRoute runs in
// Ubuntu on this computer and holds the Claude key itself) or a Claude key, used directly.
// When Claude can't answer, Gemini does, and then the offline model.
package main

import (
	"bytes"
	"context"
	"encoding/json"
	"io"
	"net/http"
	"os/exec"
	"strings"
	"sync"
	"time"
)

var omniURL, claudeURL = "http://localhost:20128/v1", "https://api.anthropic.com/v1"

// Only these; the first is used when nothing is chosen. "free" = the ones in fast.go.
var claudeModels = []string{"free", "claude-haiku-5-5", "claude-sonnet-5-6", "claude-opus-5-6"}

var omniHTTP = &http.Client{}
var claudePause time.Time // guarded by bothMu

// Which free models there are is in fast.go. The user makes the accounts; one that is not connected, busy or over its
// limit is skipped for a while.
var freeSkip = map[string]time.Time{} // guarded by bothMu
var freeWait = 20 * time.Second       // a spoken answer can't wait longer for one model

type claudeErr struct {
	code int
	body string
}

func (e *claudeErr) Error() string { return "Claude could not answer." }

func claudeModel(s settings) string {
	for _, m := range claudeModels {
		if m == s.ClaudeModel {
			return m
		}
	}
	return claudeModels[0]
}
func claudeDirect(s settings) bool { return strings.HasPrefix(s.ClaudeKey, "sk-ant-") }

func claudeOK() bool {
	s := current()
	bothMu.Lock()
	defer bothMu.Unlock()
	return s.Brain == "claude" && s.ClaudeKey != "" && !time.Now().Before(claudePause)
}
func resumeClaude() {
	bothMu.Lock()
	claudePause, freeSkip = time.Time{}, map[string]time.Time{}
	bothMu.Unlock()
}

func askClaude(step string, body obj) (string, json.RawMessage, []toolCall, error) {
	s := current()
	if m := claudeModel(s); m != "free" {
		return askOmni(context.Background(), m, body, 2*time.Minute)
	} else if claudeDirect(s) { // a Claude key has no free models
		return askOmni(context.Background(), "claude-haiku-5-5", body, 2*time.Minute)
	}
	t, msg, calls, _, err := askFast(body)
	return t, msg, calls, err
}

func askOmni(ctx context.Context, model string, body obj, wait time.Duration) (string, json.RawMessage, []toolCall, error) {
	s := current()
	b2 := obj{}
	for k, v := range body {
		b2[k] = v
	}
	delete(b2, "reasoning_effort")
	b2["stream"], b2["max_tokens"] = false, 3000
	u, m := omniURL, model
	if strings.HasPrefix(model, "claude-") {
		m = "anthropic/" + model
	}
	if claudeDirect(s) {
		u, m = claudeURL, model
	} else {
		b2["reasoning_effort"] = "low" // a voice answer should come quickly
	}
	b2["model"] = m
	b, _ := json.Marshal(b2)
	ctx, stop := context.WithTimeout(ctx, wait)
	defer stop()
	rq, err := http.NewRequestWithContext(ctx, "POST", u+"/chat/completions", bytes.NewReader(b))
	if err != nil {
		return "", nil, nil, &claudeErr{-1, ""}
	}
	rq.Header.Set("Content-Type", "application/json")
	rq.Header.Set("Authorization", "Bearer "+s.ClaudeKey)
	r, err := omniHTTP.Do(rq)
	if err != nil {
		if ctx.Err() != nil {
			return "", nil, nil, &claudeErr{504, ""}
		}
		if !claudeDirect(s) {
			startOmni()
		}
		return "", nil, nil, &claudeErr{-1, ""}
	}
	defer r.Body.Close()
	rb, _ := io.ReadAll(io.LimitReader(r.Body, 8<<20))
	if r.StatusCode != 200 {
		return "", nil, nil, &claudeErr{r.StatusCode, clip(string(rb), 2000)}
	}
	var o struct {
		Choices []struct{ Message json.RawMessage }
	}
	var a struct {
		Content   string
		ToolCalls []toolCall `json:"tool_calls"`
	}
	if json.Unmarshal(rb, &o) != nil || len(o.Choices) == 0 || json.Unmarshal(o.Choices[0].Message, &a) != nil || (a.Content == "" && len(a.ToolCalls) == 0) {
		return "", nil, nil, &claudeErr{502, ""}
	}
	return a.Content, o.Choices[0].Message, a.ToolCalls, nil
}

// Claude failed: leave it alone for a while, and say why in plain words.
func pauseClaude(err error) string {
	e, _ := err.(*claudeErr)
	if e == nil {
		e = &claudeErr{502, ""}
	}
	d, note := time.Minute, "Claude is busy"
	low := strings.ToLower(e.body)
	switch {
	case strings.Contains(low, "credit balance"):
		d, note = 10*time.Minute, "Your Claude API credit is used up"
	case strings.Contains(low, "provider_not_configured"):
		note = "Claude is not connected in OmniRoute yet: add your Claude key there"
	case e.code == -1 && claudeDirect(current()):
		note = "Claude can't be reached"
	case e.code == -1:
		d, note = 15*time.Second, "OmniRoute is starting"
	case e.code == 401 || e.code == 403:
		d, note = 10*time.Minute, "The Claude key was not accepted: check it in Settings"
	case e.code == 429:
		d, note = 3*time.Minute, "Claude's limit is reached for now"
	case e.code == 400 || e.code == 404:
		d, note = 5*time.Minute, "Claude did not accept the request: check that Claude is connected in OmniRoute"
	}
	if claudeModel(current()) == "free" && !claudeDirect(current()) && e.code != -1 {
		note = "The free models can't answer now"
		if strings.Contains(low, "provider_not_configured") {
			note = "No free provider is connected in OmniRoute yet"
		}
		d = time.Minute
	}
	bothMu.Lock()
	claudePause = time.Now().Add(d)
	bothMu.Unlock()
	return note
}

// OmniRoute lives in Ubuntu: start it when it is needed, without a window.
var omniMu sync.Mutex
var omniOn bool
var omniRun = func(done func()) error { // fixed command
	c := exec.Command("wsl.exe", "-d", "Ubuntu-24.04", "-e", "bash", "-c", "exec ~/.omniroute-app/start.sh")
	quiet(c)
	if err := c.Start(); err != nil {
		return err
	}
	go func() { c.Wait(); done() }()
	return nil
}

func omniUp() bool {
	r, err := (&http.Client{Timeout: 4 * time.Second}).Get(omniURL + "/models")
	if err != nil {
		return false
	}
	r.Body.Close()
	return true
}
func startOmni() {
	omniMu.Lock()
	defer omniMu.Unlock()
	if omniOn || omniUp() {
		return
	}
	omniOn = omniRun(func() { omniMu.Lock(); omniOn = false; omniMu.Unlock() }) == nil
}
func claudeReady() {
	if s := current(); s.Brain == "claude" && s.ClaudeKey != "" && !claudeDirect(s) {
		startOmni()
	}
}
