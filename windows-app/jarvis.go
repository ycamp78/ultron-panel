// jarvis.go — Jarvis, the user's own offline helper (OpenJarvis in Ubuntu on this computer).
// Its service answers on localhost:8770 only. Altheon uses it for voices, and for hearing when the
// offline brain is chosen. Email and calendar stay in Jarvis's own window: they are never handed to
// Altheon, because Altheon may be thinking with an online model.
package main

import (
	"bytes"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"os/exec"
	"regexp"
	"strings"
	"sync"
	"time"
	"unicode"
)

var jarvisURL = "http://localhost:8770"
var jarvisHTTP = &http.Client{Timeout: 4 * time.Minute, Transport: &http.Transport{Proxy: nil}}
var jvRe = regexp.MustCompile(`^(IT|EN)[0-9]{1,2}$`)

// Starting voices per agent: Italian, English. The user changes them in Settings.
var jarvisDefault = map[string][2]string{
	"Altheon": {"IT8", "EN6"}, "Buddy": {"IT7", "EN7"}, "Bob": {"IT7", "EN6"},
	"Faye": {"IT5", "EN2"}, "Maya": {"IT4", "EN4"}, "Cassie": {"IT2", "EN1"}, "Jarvis": {"IT7", "EN6"},
}

type jarvisVoice struct {
	ID    string `json:"id"`
	Label string `json:"label"`
	Lang  string `json:"lang"`
	She   bool   `json:"she"`
}
type jarvisHealth struct {
	OK        bool          `json:"ok"`
	Version   string        `json:"version"`
	FastVoice bool          `json:"fast_voice"`
	FastEars  bool          `json:"fast_ears"`
	EarsNote  string        `json:"ears_note"`
	Models    []string      `json:"models"`
	Voices    []jarvisVoice `json:"voices"`
}

func jarvisReq(method, path string, body []byte) (*http.Request, error) {
	rq, err := http.NewRequest(method, jarvisURL+path, bytes.NewReader(body))
	if err == nil {
		rq.Header.Set("X-Jarvis", "1")
	}
	return rq, err
}
func jarvisUp() (h jarvisHealth, ok bool) {
	rq, err := jarvisReq("GET", "/health", nil)
	if err != nil {
		return
	}
	res, err := (&http.Client{Timeout: 6 * time.Second, Transport: jarvisHTTP.Transport}).Do(rq)
	if err != nil {
		return
	}
	defer res.Body.Close()
	ok = json.NewDecoder(io.LimitReader(res.Body, 1<<20)).Decode(&h) == nil && h.OK
	fastEars.Store(ok && h.FastEars)
	if s := "Jarvis service " + h.Version + ", voice on the graphics card: " + yes(h.FastVoice) + ", hearing on the graphics card: " + yes(h.FastEars) + " (" + clip(h.EarsNote, 300) + ")"; ok && serviceSaid.Swap(s) != s {
		speed("%s", s)
	}
	return h, ok
}

func jarvisVoiceFor(agent, lang string) string {
	i := 1
	if lang == "it" {
		i = 0
	}
	if v, ok := current().JarvisVoices[agent]; ok && jvRe.MatchString(v[i]) {
		return v[i]
	}
	if v, ok := jarvisDefault[agent]; ok {
		return v[i]
	}
	return jarvisDefault["Altheon"][i]
}

// Jarvis speaks Italian and English. Other alphabets, and other languages, go to the usual voice.
func jarvisSpeaks(t, lang string) bool {
	if lang != "it" && lang != "en" {
		return false
	}
	for _, r := range t {
		if unicode.IsLetter(r) && !unicode.Is(unicode.Latin, r) {
			return false
		}
	}
	return true
}

// Speaks through Jarvis. false = nothing was sent, so another voice can still answer.
func jarvisSpeak(w http.ResponseWriter, r *http.Request, t, agent, lang string) (sent bool) {
	voiceBusy.Add(1)
	defer voiceBusy.Add(-1)
	begun := time.Now()
	for _, p := range speechPieces(t) {
		ok := jarvisPiece(w, r, p, agent, lang, !sent)
		if ok && !sent {
			voiceWait.Store(time.Since(begun).Milliseconds())
			speed("  voice: first sound after %.1f s", secs(begun))
		}
		if sent = sent || ok; !ok || r.Context().Err() != nil {
			return
		}
	}
	return
}
func jarvisPiece(w http.ResponseWriter, r *http.Request, t, agent, lang string, first bool) bool {
	b, _ := json.Marshal(obj{"text": t, "lang": lang, "voice": jarvisVoiceFor(agent, lang)})
	rq, err := jarvisReq("POST", "/pcm", b)
	if err != nil {
		return false
	}
	res, err := jarvisHTTP.Do(rq.WithContext(r.Context()))
	if err != nil {
		return false
	}
	defer res.Body.Close()
	if res.StatusCode != 200 {
		return false
	}
	buf, sent, n0 := make([]byte, 16<<10), false, 0
	for {
		n, err := res.Body.Read(buf)
		if n > 0 {
			if !sent && first {
				w.Header().Set("Content-Type", "application/octet-stream")
			}
			sent = true
			n0 += n
			if _, e := w.Write(buf[:n]); e != nil {
				return true
			}
			if f, ok := w.(http.Flusher); ok {
				f.Flush()
			}
		}
		if err != nil {
			if n0%2 == 1 { // two bytes make one point of sound
				w.Write([]byte{0})
			}
			return sent
		}
	}
}

func jarvisHear(wav []byte) (text, lang string, err error) {
	rq, err := jarvisReq("POST", "/hear", wav)
	if err != nil {
		return
	}
	res, err := jarvisHTTP.Do(rq)
	if err != nil {
		return
	}
	defer res.Body.Close()
	var h struct{ Text, Lang string }
	if res.StatusCode != 200 || json.NewDecoder(io.LimitReader(res.Body, 1<<20)).Decode(&h) != nil {
		return "", "", errors.New("Jarvis could not understand the recording.")
	}
	return strings.TrimSpace(h.Text), h.Lang, nil
}

// ---- starting it -------------------------------------------------------------------------------
var jarvisMu sync.Mutex
var jarvisTried time.Time
var jarvisRun = func() error { // fixed command: nothing from outside goes into it
	c := exec.Command("wsl.exe", "-d", "Ubuntu-24.04", "-e", "bash", "-c", "test -f ~/.openjarvis/jarvis_look.py || exit 3; exec ~/.openjarvis/.venv/bin/python ~/.openjarvis/jarvis_look.py >> ~/.openjarvis/jarvis_look.log 2>&1")
	quiet(c)
	if err := c.Start(); err != nil {
		return errors.New("Jarvis could not start: Ubuntu (WSL) was not found on this computer.")
	}
	go c.Wait()
	return nil
}

func startJarvis() error {
	if _, ok := jarvisUp(); ok {
		return nil
	}
	jarvisMu.Lock()
	defer jarvisMu.Unlock()
	if time.Since(jarvisTried) < 25*time.Second {
		return nil // already starting
	}
	jarvisTried = time.Now()
	return jarvisRun()
}

func hJarvis(w http.ResponseWriter, r *http.Request) {
	if r.Method != "POST" {
		h, up := jarvisUp()
		v := map[string][2]string{}
		for n := range jarvisDefault {
			v[n] = [2]string{jarvisVoiceFor(n, "it"), jarvisVoiceFor(n, "en")}
		}
		reply(w, obj{"fastVoice": h.FastVoice, "fastEars": h.FastEars, "wait": voiceWait.Load(), "up": up, "on": current().Jarvis, "models": h.Models, "voices": h.Voices, "chosen": v})
		return
	}
	var in struct{ Do string }
	json.NewDecoder(r.Body).Decode(&in)
	if err := startJarvis(); err != nil {
		fail(w, err)
		return
	}
	if in.Do == "open" {
		openJarvis("")
	}
	reply(w, "ok")
}

func openJarvis(hash string) {
	go func() {
		for i := 0; i < 40; i++ {
			if _, ok := jarvisUp(); ok {
				popup(jarvisURL+"/"+hash, 1280, 780)
				return
			}
			time.Sleep(time.Second)
		}
		messageBox("Jarvis did not start. Run Installa-Jarvis-Look once, then try again.")
	}()
}

func jarvisTools() []obj {
	if !current().Jarvis {
		return nil
	}
	return []obj{fn("jarvis", "Jarvis, the user's private offline helper on this computer. 'briefing' lets him answer the user himself about their own email, new WhatsApp messages, appointments or day: use it for every such question, you do not receive the contents, so never guess them. He can only read, not send or book. 'open' opens his separate briefing window; to go to the Jarvis page use open_page.",
		[]string{"action"}, obj{"action": obj{"type": "string", "enum": []string{"briefing", "open"}}, "language": obj{"type": "string", "enum": []string{"it", "en"}}})}
}
func runJarvisTool(name string, a map[string]any) (string, bool) {
	if name != "jarvis" {
		return "", false
	}
	if !current().Jarvis {
		return "Jarvis is switched off in Settings.", true
	}
	if err := startJarvis(); err != nil {
		return err.Error(), true
	}
	if text(a, "action") != "briefing" {
		openJarvis("")
		return "Opening Jarvis's window.", true
	}
	return "Jarvis can answer that only on the computer itself.", true // normally hChat hands the question over to him
}
