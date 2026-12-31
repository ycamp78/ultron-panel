// fast.go — the quickest answer first. With the free models, the same question goes to the quick ones at once and the first
// good answer is used. The strong ones are slow, so they get their say afterwards: they read the question and the answer
// in the background, and another agent speaks up only when there is something better to add (join.go).
package main

import (
	"context"
	"encoding/json"
	"strings"
	"time"
)

type thinker func(step string, body obj) (string, json.RawMessage, []toolCall, error)

// Small, quick models from the providers' own free services. Gemini runs next to them when its key is there.
var fastModels = []string{"groq/openai/gpt-oss-120b", "nvidia/nvidia/nemotron-3.5-lightning-30b-a3b", "groq/qwen/qwen3.8-27b", "zai/glm-4.7-flash"}
var strongModels = []string{"nvidia/moonshotai/kimi-k3.1-pro", "nvidia/nvidia/nemotron-3-ultra-550b-a55b"}

const fastLanes = 3 // at the same time; every lane uses one request of a free allowance

var (
	fastTotal  = 40 * time.Second
	strongWait = 75 * time.Second
	lastAnswer struct { // for Settings; guarded by bothMu
		who string
		ms  int64
	}
)

func noteAnswer(who string, begun time.Time) {
	bothMu.Lock()
	lastAnswer.who, lastAnswer.ms = who, time.Since(begun).Milliseconds()
	bothMu.Unlock()
	speed("  answer from %s after %.1f s", who, secs(begun))
}

func freeMode() bool {
	s := current()
	return s.Brain == "claude" && claudeModel(s) == "free" && !claudeDirect(s)
}
func resting(m string) bool {
	bothMu.Lock()
	defer bothMu.Unlock()
	return time.Now().Before(freeSkip[m])
}
func rest(m string, err error) {
	d := 3 * time.Minute
	if e, _ := err.(*claudeErr); e != nil && (e.code == 401 || e.code == 403 || e.code == 404) {
		d = 10 * time.Minute // not connected, or not offered: no use asking every minute
	}
	bothMu.Lock()
	freeSkip[m] = time.Now().Add(d)
	bothMu.Unlock()
}
func copyBody(b obj) obj {
	c := obj{}
	for k, v := range b {
		c[k] = v
	}
	return c
}

// The first good answer wins. again asks the same brain once more, for the steps after a tool was used.
func askFast(body obj) (text string, msg json.RawMessage, calls []toolCall, again thinker, err error) {
	type lane struct {
		name string
		ask  thinker
	}
	type res struct {
		lane
		text  string
		msg   json.RawMessage
		calls []toolCall
		err   error
	}
	ctx, stop := context.WithTimeout(context.Background(), fastTotal)
	defer stop() // the slower ones are told to stop
	lanes := []lane{}
	if !noGemini() {
		lanes = append(lanes, lane{"Gemini", askGemini})
	}
	for _, m := range append(append([]string{}, fastModels...), strongModels...) {
		if !resting(m) {
			lanes = append(lanes, lane{m, func(_ string, b obj) (string, json.RawMessage, []toolCall, error) {
				return askOmni(context.Background(), m, b, freeWait)
			}})
		}
	}
	out, next, running, begun := make(chan res, len(lanes)), 0, 0, time.Now()
	start := func() {
		if next >= len(lanes) {
			return
		}
		l := lanes[next]
		next++
		running++
		b := copyBody(body)
		go func() {
			r := res{lane: l}
			if l.name == "Gemini" {
				r.text, r.msg, r.calls, r.err = l.ask("think", b)
			} else {
				r.text, r.msg, r.calls, r.err = askOmni(ctx, l.name, b, freeWait)
			}
			if ctx.Err() == nil {
				speed("    %s: %s, %.1f s", l.name, how(r.err), secs(begun))
			}
			out <- r
		}()
	}
	for i := 0; i < fastLanes; i++ {
		start()
	}
	err = &claudeErr{429, ""}
	for running > 0 {
		select {
		case r := <-out:
			running--
			if r.err == nil && (strings.TrimSpace(r.text) != "" || len(r.calls) > 0) {
				noteAnswer(r.name, begun)
				return r.text, r.msg, r.calls, r.ask, nil
			}
			if r.name == "Gemini" {
				pauseGemini(r.err)
			} else if e, _ := r.err.(*claudeErr); e != nil {
				if err = r.err; e.code == -1 { // OmniRoute itself is not there: its other models neither
					next = len(lanes)
					break
				}
				rest(r.name, r.err)
			}
			start()
		case <-ctx.Done():
			return "", nil, nil, nil, err
		}
	}
	return "", nil, nil, nil, err
}

// For the second thoughts: strong and slow is fine here, nobody is waiting.
func askStrong(step string, body obj) (string, json.RawMessage, []toolCall, error) {
	if claudeOK() && freeMode() {
		for _, m := range strongModels {
			if resting(m) {
				continue
			}
			t, msg, c, err := askOmni(context.Background(), m, body, strongWait)
			if err == nil {
				return t, msg, c, nil
			}
			if e, _ := err.(*claudeErr); e != nil && e.code == -1 {
				break
			}
			rest(m, err)
		}
	}
	if noGemini() {
		if grokOK() { // a paid second thought only when nothing free can do it
			return askGrok(step, body)
		}
		return askClaude(step, body)
	}
	return askGemini(step, body)
}

// Another agent may add something through an online brain; then the small offline model need not do it as well.
func joinsOnline() bool { return !current().NoJoin && !isLocal() }
