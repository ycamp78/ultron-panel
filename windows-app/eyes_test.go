package main

import (
	"encoding/json"
	"net/http/httptest"
	"os"
	"strings"
	"testing"
	"time"
)

func TestEyes(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	reset := func() {
		eyes.set = eyesSet{}
		eyes.last, eyes.streak, eyes.greetKey, eyes.first = map[string]time.Time{}, map[string]int{}, map[string]bool{}, time.Time{}
		greeted.done, greeted.began = false, time.Time{}
	}
	reset()
	defer reset()
	face := func(i int, off float32) []float32 { f := make([]float32, 128); f[i] = 1; f[127] = off; return f }
	learn := func(name string, me bool, i int) string {
		b, _ := json.Marshal(obj{"do": "learn", "name": name, "me": me, "faces": [][]float32{face(i, 0), face(i, .1), face(i, .2), face(i, .05)}})
		w := httptest.NewRecorder()
		hEyes(w, httptest.NewRequest("POST", "/", strings.NewReader(string(b))))
		return w.Body.String()
	}
	if s := learn("Yan", true, 1); !strings.Contains(s, `"Yan"`) || strings.Contains(s, "faces") {
		t.Fatal(s)
	}
	learn("Maria", false, 2)
	// he pressed the button and was still in view at first: only her face is learned
	b, _ := json.Marshal(obj{"do": "learn", "name": "Anna", "faces": [][]float32{face(1, 0), face(1, .1), face(1, .2), face(7, 0), face(7, .1), face(7, .05), face(7, .2), face(7, .15)}})
	w := httptest.NewRecorder()
	hEyes(w, httptest.NewRequest("POST", "/", strings.NewReader(string(b))))
	if p := eyes.set.People[len(eyes.set.People)-1]; p.Name != "Anna" || len(p.Faces) != 5 {
		t.Fatal(w.Body.String())
	}
	if s := learn("Copy", false, 1); !strings.Contains(s, "already know") {
		t.Fatal(s)
	}
	eyes.set.People = eyes.set.People[:len(eyes.set.People)-1]
	// a few odd pictures of one person are dropped; a real second person is refused
	mix := func(n int, odd ...[]float32) [][]float32 {
		l := [][]float32{}
		for i := 0; i < n; i++ {
			l = append(l, face(1, float32(i)*.02))
		}
		return append(l, odd...)
	}
	if g, two := samePerson(mix(7, face(1, .7), face(1, -.8), face(5, 0))); two || len(g) != 7 {
		t.Fatal("turned head", len(g), two)
	}
	if _, two := samePerson(mix(6, face(2, 0), face(2, .05), face(2, .1), face(2, .02))); !two {
		t.Fatal("second person not noticed")
	}
	if b, _ := os.ReadFile(eyesFile()); len(b) == 0 || strings.Contains(string(b), "Maria") {
		t.Fatal("faces saved readable")
	}
	now := time.Now()
	see := func(at time.Time, f ...[]float32) (a []string) {
		eyes.Lock()
		defer eyes.Unlock()
		eyesSee(f, at.Add(-time.Second))
		a = eyesSee(f, at)
		return
	}
	for _, c := range []struct {
		f       [][]float32
		who     string
		private bool
	}{{[][]float32{face(1, .1)}, "Yan", true}, {[][]float32{face(2, .1)}, "Maria", false}, {[][]float32{face(1, 0), face(2, 0)}, "Yan Maria", false}, {[][]float32{face(1, 0), face(9, 0)}, "Yan", false}} {
		eyes.last, eyes.streak, eyes.greetKey = map[string]time.Time{}, map[string]int{}, map[string]bool{}
		see(now, c.f...)
		due, _, names, private := greetFor("seen", now)
		if !due || strings.Join(names, " ") != c.who || private != c.private {
			t.Fatal(c.who, due, names, private)
		}
		greetDone(names, now)
		if due, _, _, _ := greetFor("seen", now); due {
			t.Fatal("greeted twice")
		}
	}
	// she comes in while he is there and already greeted: his email stays unread
	eyes.last, eyes.streak, eyes.greetKey = map[string]time.Time{}, map[string]int{}, map[string]bool{}
	see(now, face(1, 0))
	greetDone([]string{"Yan"}, now)
	see(now, face(1, 0), face(2, 0))
	if due, _, names, private := greetFor("seen", now); !due || private || names[0] != "Maria" {
		t.Fatal(due, names, private)
	}
	// only she is there: Jarvis does not read his email to her, and the agents know
	eyes.last, eyes.streak = map[string]time.Time{}, map[string]int{}
	see(now, face(2, 0))
	if _, say := jarvisDayPrompt("Leggimi la posta"); !strings.Contains(say, "proprietario") || !strings.Contains(eyesPrompt(), "Maria") {
		t.Fatal(say)
	}
	if s := greetText(jarvisDayData{}, true, true, []string{"Maria"}, false); !strings.Contains(s, "Maria") || strings.Contains(s, "email") {
		t.Fatal(s)
	}
	// a stranger alone: known to nobody, stored nowhere, not greeted by name
	eyes.last, eyes.streak = map[string]time.Time{}, map[string]int{}
	see(now, face(9, 0))
	if due, _, _, _ := greetFor("seen", now); due || !strings.Contains(eyesPrompt(), "don't know") {
		t.Fatal("stranger")
	}
	// the first touch in the morning, once a day
	eyes.last, eyes.greetKey = map[string]time.Time{}, map[string]bool{}
	am := time.Date(2026, 12, 31, 8, 0, 0, 0, time.Local)
	if due, _, names, private := greetFor("morning", am); !due || !private || names[0] != "Yan" {
		t.Fatal(due, names)
	}
	greetDone([]string{"Yan"}, am)
	if a, _, _, _ := greetFor("morning", am.Add(time.Hour)); a {
		t.Fatal("twice in one morning")
	}
	if a, _, _, _ := greetFor("morning", am.Add(8*time.Hour)); a {
		t.Fatal("morning greeting in the afternoon")
	}
	// off means off
	eyes.set.On = false
	see(now, face(1, 0))
	if n, _, _ := eyesNow(); len(n) > 0 || eyesPrompt() != "" {
		t.Fatal("still looking")
	}
}
