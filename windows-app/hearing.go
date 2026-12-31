// hearing.go — who listens. While Altheon waits for its name, every sound in the room is a candidate: those are judged on this
// computer first, so Google's free limit is not used up by noise. When the user pressed Talk, both listen at once and the
// first good result counts.
package main

import (
	"encoding/base64"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"strings"
	"time"
)

var hearPatience = 2500 * time.Millisecond // Gemini hears a little better, so it gets this much of a head start
var hearTotal = 25 * time.Second

type heardWords struct{ text, lang, by string }

func hearNames() (names []string) {
	for _, a := range agents {
		names = append(names, a.Name)
	}
	if s := current(); s.XzURL != "" {
		names = append(names, s.XzName)
	}
	if jarvisOn() {
		names = append(names, "Jarvis")
	}
	return
}

func hearGemini(wav []byte, names []string) (heardWords, error) {
	begun := time.Now()
	c, _, _, err := askGemini("hear", obj{"messages": []obj{{"role": "user", "content": []obj{
		{"type": "text", "text": "Transcribe the speech in this recording word for word, in the language spoken. Do not answer it or translate it. " +
			"The speaker may call an assistant: " + strings.Join(names, ", ") + ". Reply only with JSON: {\"language\":\"two-letter code\",\"text\":\"the words\"}. If nobody speaks, text is empty."},
		{"type": "input_audio", "input_audio": obj{"format": "wav", "data": base64.StdEncoding.EncodeToString(wav)}}}}}})
	speed("    Gemini listened: %s, %.1f s", how(err), secs(begun))
	if err != nil {
		return heardWords{}, err
	}
	var h struct{ Language, Text string }
	if a, z := strings.Index(c, "{"), strings.LastIndex(c, "}"); a >= 0 && z > a {
		json.Unmarshal([]byte(c[a:z+1]), &h)
	}
	return heardWords{strings.TrimSpace(h.Text), h.Language, "Gemini"}, nil
}

func hearJarvis(wav []byte) (heardWords, error) {
	begun := time.Now()
	t, lang, err := jarvisHear(wav)
	speed("    Jarvis listened: %s, %.1f s", how(err), secs(begun))
	return heardWords{t, lang, "Jarvis"}, err
}

// The last resort: whisper.cpp next to Altheon, or a plain explanation of what is missing.
func hearHere(wav []byte) (heardWords, error) {
	if current().Jarvis {
		if exe, _ := whisperFiles(); exe == "" {
			_, up := jarvisUp()
			if err := startJarvis(); err != nil {
				return heardWords{}, err
			} else if up {
				return heardWords{}, errors.New("Jarvis is on but could not understand that recording. Please say it again.")
			}
			return heardWords{}, errors.New("Jarvis is starting, to do the listening. This takes about a minute. If it never starts, run Installa-Jarvis-Look on your desktop once.")
		}
	}
	t, err := localHear(wav)
	return heardWords{t, "", "whisper"}, err
}

func hearBest(wav []byte, names []string, waiting bool) (heardWords, error) {
	jarvis, online := current().Jarvis, !noGemini()
	if jarvis && online && (waiting || fastEars.Load()) {
		return hearFirstHere(wav, names)
	}
	if jarvis && !online {
		if h, err := hearJarvis(wav); err == nil {
			return h, nil
		}
	}
	if !online {
		return hearHere(wav)
	}
	if !jarvis {
		h, err := hearGemini(wav, names)
		if _, ok := pauseGemini(err); ok {
			return hearHere(wav)
		}
		return h, err
	}
	type res struct {
		h   heardWords
		err error
	}
	g, j := make(chan res, 1), make(chan res, 1)
	go func() { h, e := hearGemini(wav, names); g <- res{h, e} }()
	go func() { h, e := hearJarvis(wav); j <- res{h, e} }()
	head, end := time.After(hearPatience), time.After(hearTotal)
	var local *res
	ready, left := false, 2
	for left > 0 {
		select {
		case r := <-g:
			if left--; r.err == nil {
				return r.h, nil
			}
			pauseGemini(r.err)
			ready = true
		case r := <-j:
			if left--; r.err == nil && r.h.text != "" {
				local = &r
			}
		case <-head:
			ready = true
		case <-end:
			left = 0
		}
		if ready && local != nil {
			return local.h, nil
		}
	}
	if local != nil {
		return local.h, nil
	}
	return hearHere(wav)
}

// This computer listens first; Gemini is asked only when that fails or takes long.
func hearFirstHere(wav []byte, names []string) (heardWords, error) {
	type res struct {
		h   heardWords
		err error
	}
	c := make(chan res, 2)
	left, asked := 1, false
	go func() { h, e := hearJarvis(wav); c <- res{h, e} }()
	ask := func() {
		if !asked {
			asked = true
			left++
			go func() { h, e := hearGemini(wav, names); c <- res{h, e} }()
		}
	}
	late, end := time.After(hearPatience), time.After(hearTotal)
	for left > 0 {
		select {
		case r := <-c:
			if left--; r.err == nil {
				return r.h, nil
			}
			pauseGemini(r.err)
			ask()
		case <-late:
			ask()
		case <-end:
			left = 0
		}
	}
	return hearHere(wav)
}

func hHear(w http.ResponseWriter, r *http.Request) {
	wav, err := io.ReadAll(r.Body)
	if err != nil || len(wav) < 1000 {
		fail(w, errors.New("no sound"))
		return
	}
	names, begun := hearNames(), time.Now()
	h, err := hearBest(wav, names, r.URL.Query().Get("waiting") == "1")
	if err != nil {
		fail(w, err)
		return
	}
	speed("  heard by %s in %.1f s", h.by, secs(begun))
	c := called(h.text, names)
	reply(w, obj{"text": h.text, "lang": h.lang, "called": c, "only": c != "" && onlyName(h.text)})
}

// Just the name, or "hey Jarvis": the user expects to be listened to now.
func onlyName(t string) bool {
	n := 0
	for _, w := range strings.FieldsFunc(strings.ToLower(t), func(r rune) bool { return !(r >= 'a' && r <= 'z' || r > 127) }) {
		switch w {
		case "hey", "ehi", "ei", "hi", "hello", "ciao", "ok", "okay", "senti", "ascolta", "listen", "buongiorno", "buonasera":
			continue
		}
		n++
	}
	return n <= 1
}

// ---- names, also when they are heard a little wrong ----------------------------------------------------
func editGap(a, b string) int {
	x, y := []rune(a), []rune(b)
	p := make([]int, len(y)+1)
	for j := range p {
		p[j] = j
	}
	for i := range x {
		d := p[0]
		p[0] = i + 1
		for j := range y {
			c := d
			if x[i] != y[j] {
				c++
			}
			d = p[j+1]
			p[j+1] = min(c, p[j+1]+1, p[j]+1)
		}
	}
	return p[len(y)]
}

var notNames = map[string]bool{"service": true, "maya": false, "alton": true, "altea": true, "davis": true, "travis": true, "carvi": true, "buddha": true, "daddy": true, "emilia": true, "emilio": true}

func soundsLike(w, name string) bool {
	k := func(s string) string { return strings.ReplaceAll(strings.ToLower(s), "h", "") }
	a, b := k(w), k(name)
	return !notNames[strings.ToLower(w)] && len(b) >= 6 && len(a) >= 5 && a[0] == b[0] && editGap(a, b) <= 1
}
