// voicequick.go — the voice should start soon on an old processor. The text goes to Jarvis's voice in pieces: a short first
// one, so there is sound quickly, and the next pieces are made while that one is playing.
package main

import (
	"strings"
	"sync/atomic"
	"time"
	"unicode"
)

const (
	pieceFirst = 45  // about two seconds of speech
	pieceMax   = 130 // and then not more than about seven at a time
	pieceMin   = 12  // shorter ones sound chopped
)

// Cuts only where a speaker would breathe: after . ! ? ; : and, when needed, a comma or a dash.
func speechPieces(t string) (out []string) {
	r := []rune(strings.Join(strings.Fields(t), " "))
	for len(r) > 0 {
		max := pieceMax
		if len(out) == 0 {
			max = pieceFirst
		}
		cut, soft, space := 0, 0, 0
		for i := 0; i < len(r)-1; i++ {
			if !unicode.IsSpace(r[i+1]) || i+1 < pieceMin {
				continue
			}
			switch {
			case strings.ContainsRune(".!?…;:", r[i]):
				if cut == 0 || i < max {
					cut = i + 1
				}
			case strings.ContainsRune(",–—)", r[i]):
				if soft == 0 || i < max {
					soft = i + 1
				}
			default:
				if i < pieceMax {
					space = i + 1
				}
			}
			if i >= max && cut > 0 {
				break
			}
		}
		n := len(r)
		switch {
		case cut > 0 && cut <= max:
			n = cut
		case soft > 0 && soft <= max:
			n = soft
		case len(r) <= max || len(out) == 0 && len(r) <= pieceMax && cut == 0 && soft == 0:
		case cut > 0 && cut <= pieceMax:
			n = cut
		case soft > 0 && soft <= pieceMax:
			n = soft
		case len(r) > pieceMax && space > 0:
			n = space
		}
		if len(r)-n < pieceMin { // no tiny last word
			n = len(r)
		}
		if s := strings.TrimSpace(string(r[:n])); s != "" {
			out = append(out, s)
		}
		r = []rune(strings.TrimSpace(string(r[n:])))
	}
	return
}

var voiceBusy atomic.Int32 // the voice is being made: nothing else heavy meanwhile
var voiceWait atomic.Int64 // milliseconds until the last first sound

var voicePatience = 1500 * time.Millisecond

func waitForVoice() { // the page asks for the voice a moment after the answer
	time.Sleep(voicePatience)
	for i := 0; i < 300 && voiceBusy.Load() > 0; i++ {
		time.Sleep(200 * time.Millisecond)
	}
}
