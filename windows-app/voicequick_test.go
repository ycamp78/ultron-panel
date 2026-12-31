package main

import (
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestSpeechPieces(t *testing.T) {
	tokyo := "Tokyo, naturally; even geography has its immovable constants, though humans occasionally misplace their keys within it."
	for _, s := range []string{tokyo, "Ciao!", "Sono le 15:04. Ci sono 3 nuove email, l'ultima da Anna Rossi. Prossimo impegno: Dentista, oggi alle 17:00.",
		strings.Repeat("parola ", 60), "Certo, il conto è a 1.012,50 dollari e va bene così per adesso", "Sì. No. Forse. Va bene, allora facciamo così domani mattina presto.", ""} {
		p := speechPieces(s)
		if strings.Join(p, " ") != strings.Join(strings.Fields(s), " ") {
			t.Fatalf("words lost: %q", p)
		}
		for i, x := range p {
			if n := len([]rune(x)); n > pieceMax+pieceMin || i == 0 && n > pieceMax {
				t.Errorf("too long: %d %q", n, x)
			}
		}
	}
	if p := speechPieces(tokyo); p[0] != "Tokyo, naturally;" || len(p) < 3 {
		t.Fatalf("%q", p)
	}
}

func TestVoiceComesInPieces(t *testing.T) {
	got := []string{}
	fail := 99
	s := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		var b struct{ Text string }
		json.NewDecoder(r.Body).Decode(&b)
		got = append(got, b.Text)
		if len(got) >= fail {
			w.WriteHeader(500)
			return
		}
		io.WriteString(w, "abc") // an odd number of bytes must not shift the sound of the next piece
	}))
	defer s.Close()
	old := jarvisURL
	jarvisURL = s.URL
	defer func() { jarvisURL = old }()
	say := func() (string, bool) {
		w := httptest.NewRecorder()
		ok := jarvisSpeak(w, httptest.NewRequest("POST", "/", nil), "Tokyo, naturally; even geography has its immovable constants.", "Altheon", "en")
		return w.Body.String(), ok
	}
	if b, ok := say(); !ok || len(got) != 2 || len(b)%2 != 0 || voiceBusy.Load() != 0 {
		t.Fatal(b, ok, got)
	}
	got, fail = nil, 1
	if b, ok := say(); ok || b != "" { // nothing said yet: another voice may answer
		t.Fatal(b, ok)
	}
	got, fail = nil, 2
	if b, ok := say(); !ok || b == "" { // half said: not started again by another voice
		t.Fatal(b, ok)
	}
}
