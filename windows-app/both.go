// both.go — "Both" brains: Gemini answers, and the offline model takes over when Gemini can't
// (no internet, limit reached, key refused) or when the user asks for a private answer.
package main

import (
	"errors"
	"regexp"
	"sync"
	"time"
)

type gemErr struct {
	code int
	msg  string
}

func (e *gemErr) Error() string { return e.msg }

var bothMu sync.Mutex
var gemPause time.Time

func both() bool        { b := current().Brain; return b == "both" || b == "claude" || b == "grok" }
func usesOffline() bool { return current().Brain == "local" || both() }

// Is the offline model the one to use right now?
func isLocal() bool {
	return noGemini() && !cloudOK()
}

// Gemini also hears, speaks and searches; can it be used right now?
func noGemini() bool {
	s := current()
	if s.Brain != "both" && s.Brain != "claude" && s.Brain != "grok" {
		return s.Brain == "local"
	}
	bothMu.Lock()
	defer bothMu.Unlock()
	return s.Key == "" || time.Now().Before(gemPause)
}

// Gemini failed: use the offline model for a while instead of failing again on every question.
func pauseGemini(err error) (note string, ok bool) {
	var g *gemErr
	if !both() || !errors.As(err, &g) {
		return "", false
	}
	d := time.Minute
	switch {
	case g.code == 429:
		d, note = 3*time.Minute, "Gemini's limit is reached for now"
	case g.code == 400 || g.code == 401 || g.code == 403:
		d, note = 10*time.Minute, "Gemini did not accept the request: check the key in Settings"
	case g.code >= 500:
		note = "Gemini is busy"
	default:
		note = "Gemini can't be reached"
	}
	bothMu.Lock()
	gemPause = time.Now().Add(d)
	bothMu.Unlock()
	return note, true
}
func resumeGemini() { bothMu.Lock(); gemPause = time.Time{}; bothMu.Unlock() }

// "in privato", "offline": that question and its answer stay on this computer.
var privateRe = regexp.MustCompile(`(?i)\b(offline|in privato|privatamente|senza internet|in private|privately|without internet)\b`)
