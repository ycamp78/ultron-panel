// grok.go — Grok 4.7 (xAI) as the main brain. One key and one daily limit for the whole app: the agents, Jarvis and the
// Mercuvane page all ask through askGrok. Every request is paid, so every request counts, also the ones after a tool was
// used. When Grok can't answer or the limit is used up, Gemini does, and then the offline model.
// Listening and the voices never use Grok.
package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"strings"
	"sync"
	"time"
)

var grokURL = "https://api.grok.com/v1" // docs.grok.com (31 December 2026)

const grokModel = "grok-4.7"
const grokCapDefault = 100

var grokHTTP = &http.Client{CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }} // the key goes to xAI only
var grokWait = 35 * time.Second                                                                                           // a spoken answer; then Gemini takes over
var grokPause time.Time                                                                                                   // guarded by bothMu

type grokCount struct {
	Day string `json:"day"`
	N   int    `json:"n"`
}

// code: the HTTP status; -1 no connection, -2 today's limit, 504 too slow, 502 no usable answer
type grokErr struct {
	code int
	body string
}

func (e *grokErr) Error() string {
	low := strings.ToLower(e.body)
	switch {
	case e.code == -2:
		return "Today's Grok limit is used up"
	case e.code == -1:
		return "Grok can't be reached"
	case e.code == 504:
		return "Grok took too long"
	case e.code == 401 || strings.Contains(low, "api key"):
		return "The Grok key was not accepted: check it in Settings"
	case e.code == 402 || e.code == 403:
		return "xAI refused the question: check the credit and the key's permissions at console.x.ai"
	case e.code == 429:
		return "xAI's own limit is reached for now"
	case e.code == 400 || e.code == 404 || e.code == 422:
		return "Grok did not accept the request"
	}
	return "Grok is busy"
}

func grokCap(s settings) int {
	if s.GrokCap < 1 {
		return grokCapDefault
	}
	return s.GrokCap
}
func today() string { return time.Now().Format("2006-01-02") }
func grokUsed() int {
	stMu.Lock()
	defer stMu.Unlock()
	if st.Grok.Day != today() {
		return 0
	}
	return st.Grok.N
}

// Takes one question from today's allowance before it is sent, so two at the same time can't go over it.
func grokTake() bool {
	stMu.Lock()
	defer stMu.Unlock()
	if d := today(); st.Grok.Day != d {
		st.Grok = grokCount{Day: d}
	}
	if st.Grok.N >= grokCap(st.Set) {
		return false
	}
	st.Grok.N++
	saveStore()
	return true
}
func grokGiveBack() { // it never left this computer
	stMu.Lock()
	defer stMu.Unlock()
	if st.Grok.Day == today() && st.Grok.N > 0 {
		st.Grok.N--
		saveStore()
	}
}

func grokChosen() bool { s := current(); return s.Brain == "grok" && s.GrokKey != "" }
func grokOK() bool {
	if !grokChosen() || grokUsed() >= grokCap(current()) {
		return false
	}
	bothMu.Lock()
	defer bothMu.Unlock()
	return !time.Now().Before(grokPause)
}
func resumeGrok() { bothMu.Lock(); grokPause = time.Time{}; bothMu.Unlock() }

// Grok failed: leave it alone for a while, and say why in plain words.
func pauseGrok(err error) string {
	e, _ := err.(*grokErr)
	if e == nil {
		e = &grokErr{502, ""}
	}
	d := time.Minute
	switch e.code {
	case -2:
		d = 0 // the count itself decides, and a higher limit works at once
	case 401, 402, 403:
		d = 10 * time.Minute
	case 429:
		d = 3 * time.Minute
	case 400, 404, 422: // perhaps only this one question
		d = 20 * time.Second
	}
	bothMu.Lock()
	grokPause = time.Now().Add(d)
	bothMu.Unlock()
	return e.Error()
}

// The online brain chosen in Settings before Gemini: Grok, or OmniRoute.
func cloudOK() bool { return grokOK() || claudeOK() }
func pauseCloud(err error) string {
	var g *grokErr
	if errors.As(err, &g) {
		return pauseGrok(g)
	}
	return pauseClaude(err)
}

// Grok's own notes about its thinking belong to its tool calls; they are given back to it with the tool's result.
var grokMu sync.Mutex
var grokNotes = map[string][]json.RawMessage{} // first call id -> the complete output

func grokRemember(id string, out []json.RawMessage) {
	grokMu.Lock()
	defer grokMu.Unlock()
	if len(grokNotes) > 40 {
		grokNotes = map[string][]json.RawMessage{}
	}
	grokNotes[id] = out
}
func grokRecall(id string) []json.RawMessage {
	grokMu.Lock()
	defer grokMu.Unlock()
	return grokNotes[id]
}

// From the chat form the rest of Altheon uses to the one of the Responses API.
func grokInput(msgs any) []any {
	b, _ := json.Marshal(msgs)
	var in []struct {
		Role, Content json.RawMessage
		ToolCalls     []struct {
			ID       string
			Function struct{ Name, Arguments string }
		} `json:"tool_calls"`
		ToolCallID string `json:"tool_call_id"`
	}
	json.Unmarshal(b, &in)
	out := []any{}
	for _, m := range in {
		var role, text string
		json.Unmarshal(m.Role, &role)
		plainText := json.Unmarshal(m.Content, &text) == nil
		if role == "tool" {
			out = append(out, obj{"type": "function_call_output", "call_id": m.ToolCallID, "output": text})
			continue
		}
		if len(m.ToolCalls) > 0 {
			if old := grokRecall(m.ToolCalls[0].ID); old != nil {
				for _, x := range old {
					out = append(out, x)
				}
				continue
			}
			if text != "" {
				out = append(out, obj{"role": role, "content": text})
			}
			for _, c := range m.ToolCalls {
				out = append(out, obj{"type": "function_call", "call_id": c.ID, "name": c.Function.Name, "arguments": c.Function.Arguments})
			}
			continue
		}
		if plainText {
			out = append(out, obj{"role": role, "content": text})
			continue
		}
		var parts []struct {
			Type, Text string
			ImageURL   struct{ URL string } `json:"image_url"`
		}
		json.Unmarshal(m.Content, &parts)
		p := []obj{}
		for _, x := range parts {
			if x.Type == "text" {
				p = append(p, obj{"type": "input_text", "text": x.Text})
			} else if x.Type == "image_url" {
				p = append(p, obj{"type": "input_image", "image_url": x.ImageURL.URL})
			}
		}
		out = append(out, obj{"role": role, "content": p})
	}
	return out
}
func grokTools(v any) (out []obj) {
	t, _ := v.([]obj)
	for _, x := range t {
		if f, ok := x["function"].(obj); ok {
			out = append(out, obj{"type": "function", "name": f["name"], "description": f["description"], "parameters": f["parameters"]})
		}
	}
	return
}

func askGrok(_ string, body obj) (string, json.RawMessage, []toolCall, error) {
	return askGrokFor(context.Background(), body, grokWait)
}

func askGrokFor(ctx context.Context, body obj, wait time.Duration) (string, json.RawMessage, []toolCall, error) {
	no := func(code int, b string) (string, json.RawMessage, []toolCall, error) {
		return "", nil, nil, &grokErr{code, clip(b, 2000)}
	}
	key := current().GrokKey
	if key == "" {
		return no(401, "")
	}
	q := obj{"model": grokModel, "input": grokInput(body["messages"]), "reasoning": obj{"effort": "low"}, "store": false}
	if t := grokTools(body["tools"]); len(t) > 0 {
		q["tools"] = t
	}
	b, err := json.Marshal(q)
	if err != nil {
		return no(400, "")
	}
	ctx, stop := context.WithTimeout(ctx, wait)
	defer stop()
	rq, err := http.NewRequestWithContext(ctx, "POST", grokURL+"/responses", bytes.NewReader(b))
	if err != nil {
		return no(-1, "")
	}
	rq.Header.Set("Content-Type", "application/json")
	rq.Header.Set("Authorization", "Bearer "+key)
	if !grokTake() {
		return no(-2, "")
	}
	r, err := grokHTTP.Do(rq)
	if err != nil {
		if ctx.Err() != nil { // it may have been answered, and paid
			return no(504, "")
		}
		grokGiveBack()
		return no(-1, "")
	}
	defer r.Body.Close()
	rb, err := io.ReadAll(io.LimitReader(r.Body, 8<<20))
	if r.StatusCode != 200 {
		return no(r.StatusCode, string(rb))
	}
	if err != nil {
		return no(504, "")
	}
	var o struct{ Output []json.RawMessage }
	if json.Unmarshal(rb, &o) != nil {
		return no(502, "")
	}
	text, calls, back := "", []toolCall{}, []obj{}
	for _, x := range o.Output {
		var it struct {
			Type, Name, Arguments string
			CallID                string `json:"call_id"`
			Content               []struct{ Type, Text string }
		}
		if json.Unmarshal(x, &it) != nil {
			continue
		}
		switch it.Type {
		case "message":
			for _, c := range it.Content {
				if c.Type == "output_text" {
					text += c.Text
				}
			}
		case "function_call":
			c := toolCall{ID: it.CallID}
			c.Function.Name, c.Function.Arguments = it.Name, it.Arguments
			calls = append(calls, c)
			// the signature is the one Google documents for calls that another model made: Gemini may have to finish this
			back = append(back, obj{"id": it.CallID, "type": "function", "function": obj{"name": it.Name, "arguments": it.Arguments},
				"extra_content": obj{"google": obj{"thought_signature": "skip_thought_signature_validator"}}})
		}
	}
	if strings.TrimSpace(text) == "" && len(calls) == 0 {
		return no(502, "")
	}
	m := obj{"role": "assistant", "content": text}
	if len(calls) > 0 {
		m["tool_calls"] = back
		grokRemember(calls[0].ID, o.Output)
	}
	msg, _ := json.Marshal(m)
	return text, msg, calls, nil
}

// One short question, as a test of the key. It counts like any other.
func hGrokTest(w http.ResponseWriter, r *http.Request) {
	if r.Method != "POST" {
		http.Error(w, "not allowed", 405)
		return
	}
	begun := time.Now()
	_, _, _, err := askGrokFor(r.Context(), obj{"messages": []obj{{"role": "user", "content": "Reply with the single word OK."}}}, 45*time.Second)
	if err != nil {
		reply(w, obj{"ok": false, "why": err.Error(), "used": grokUsed()})
		return
	}
	resumeGrok()
	reply(w, obj{"ok": true, "ms": time.Since(begun).Milliseconds(), "used": grokUsed()})
}

// For the Mercuvane page: text in, text out.
func mvGrok(ctx context.Context, t string) (string, error) {
	if !grokChosen() {
		return "", errors.New("Grok is not chosen in Altheon's Settings")
	}
	if t == "" || len(t) > 60000 {
		return "", errors.New("bad request")
	}
	if !grokOK() {
		if grokUsed() >= grokCap(current()) {
			return "", &grokErr{-2, ""}
		}
		return "", errors.New("Grok has a short pause after a problem")
	}
	a, _, _, err := askGrokFor(ctx, obj{"messages": []obj{{"role": "user", "content": t}}}, 90*time.Second)
	if err != nil && ctx.Err() == nil {
		pauseGrok(err)
	}
	return a, err
}
