// lean.go — the offline model runs on a small graphics card, where every word it has to read costs time.
// So it gets a short version of the character, and only the tools the question seems to need.
package main

import (
	"regexp"
	"strings"
	"time"
)

func words(s string) *regexp.Regexp { return regexp.MustCompile(`(?i)(^|[^\p{L}])(` + s + `)`) }

var toolWords = map[string]*regexp.Regexp{
	"weather":             words(`meteo|tempo (fa|che|domani|oggi)|che tempo|piov|pioggia|neve|nevic|sole\b|temperatur|fredd|cald|ombrell|weather|rain|snow|sunny|forecast|cold|umbrella`),
	"calendar":            words(`calendari|appuntament|impegn|riunion|agenda|calendar|appointment|meeting|schedule`),
	"add_event":           words(`aggiung|segna|metti in calendario|fissa|add|schedule|book`),
	"set_reminder":        words(`ricorda|promemoria|sveglia|svegliami|timer|avvisami|fra \d|tra \d|remind|alarm|wake me|in \d+ min`),
	"cancel_reminder":     words(`annulla|cancella|togli|cancel|remove`),
	"remember":            words(`ricorda(ti)? che|tieni a mente|remember that|keep in mind`),
	"forget":              words(`dimentica|forget`),
	"web_search":          words(`cerca|ricerca|notizi|ultime|prezz|costa|risultat|chi ha vinto|search|look up|news|latest|price|who won`),
	"music":               words(`music|canzon|radio|suona|ascolta|playlist|spotify|song|play`),
	"media":               words(`pausa|riprendi|prossim|successiv|ferma|stop|pause|resume|next|previous|skip|schermo intero|full ?screen|cosa sta suonando|che canzone|what.s playing|what is playing`),
	"watch":               words(`netflix|disney|prime|amazon video|raiplay|dazn|paramount|apple tv|now tv|youtube|film|movie|serie|series|episod|puntata|guardar|watch`),
	"computer_volume":     words(`volume|muto|alza|abbassa|mute|louder|quieter`),
	"open_website":        words(`apri|sito|youtube|google|open|website|video`),
	"open_app":            words(`apri|avvia|lancia|programma|open|start|launch`),
	"show_camera":         words(`camera|telecamer|webcam|mostra|cam\b|show`),
	"look_through_camera": words(`guarda|vedi|cosa ho in mano|look|see`),
	"shop":                words(`compra|acquist|amazon|negozio|prezz|buy|shop|price`),
	"mercuvane_status":    words(`mercuvane|mercuri|mercat|borsa|crypto|cripto|bitcoin|trading|market`),
	"open_page":           words(`(apri|mostra|vai a|vai su|torna a|torna su|open|show|go to|back to|switch to)( \S+){0,3} (mercuvane|jarvis|altheon)|pagina|page`),
	"ask_jarvis":          words(`(chiedi|domanda|senti|ask)( \S+){0,3} jarvis`),
	"jarvis":              words(`jarvis|email|e-mail|mail|posta|briefing|riepilogo|messagg|whats`),
}

func pickTools(t []obj, said string) []obj {
	out := []obj{}
	for _, x := range t {
		if f, ok := x["function"].(obj); ok {
			n, _ := f["name"].(string)
			if re := toolWords[n]; re != nil && re.MatchString(said) {
				out = append(out, x)
			}
		}
	}
	return out
}

// The user's last two messages: "and tomorrow?" still means the weather.
func lastSaid(turn []any) string {
	s, n := "", 0
	for _, l := range [][]any{turn, history} {
		for i := len(l) - 1; i >= 0 && n < 2; i-- {
			if o, ok := l[i].(obj); ok && o["role"] == "user" {
				if c, ok := o["content"].(string); ok {
					s += " " + c
					n++
				}
			}
		}
	}
	return s
}

func leanPrompt(a agent) string {
	p := a.Prompt
	if i := strings.Index(p, "\nBeneath"); i > 0 {
		p = p[:i]
	}
	if len(p) > 420 {
		if i := strings.LastIndex(p[:420], ". "); i > 0 {
			p = p[:i+1]
		}
	}
	s := current()
	p += "\nYour words are read aloud: answer in one or two short sentences, no lists, no symbols, in the language the user just spoke. " +
		"If you don't know something, say so. Only claim something is done when a tool said so. For an emergency, tell them to call 112."
	if s.Name != "" {
		p += " The user is called " + s.Name + "."
	}
	if s.City != "" {
		p += " They live in " + s.City + "."
	}
	p += eyesPrompt()
	stMu.Lock()
	defer stMu.Unlock()
	for i := len(st.Notes) - 1; i >= 0 && i >= len(st.Notes)-8; i-- {
		p += "\nRemembered: " + clip(st.Notes[i], 160)
	}
	// the clock comes last: everything before it stays the same, and the model can reuse it
	return p + "\nNow: " + time.Now().Format("Monday 2 January 2006, 15:04")
}

func clip(s string, n int) string {
	s = strings.Join(strings.Fields(s), " ")
	if r := []rune(s); len(r) > n {
		return string(r[:n]) + "…"
	}
	return s
}
