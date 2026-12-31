package main

import (
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestJoin(t *testing.T) {
	ans, asked := "", 0
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		b, _ := io.ReadAll(r.Body)
		asked++
		if !strings.Contains(string(b), "Emily") {
			t.Error("Emily was not offered")
		}
		io.WriteString(w, `{"choices":[{"message":{"role":"assistant","content":`+ans+`}}]}`)
	}))
	defer srv.Close()
	old, oldSet, oldHist := base, current(), history
	base = srv.URL
	set := func(f func(*settings)) { stMu.Lock(); f(&st.Set); stMu.Unlock() }
	defer func() { base, history = old, oldHist; set(func(s *settings) { *s = oldSet }) }()
	set(func(s *settings) {
		s.Brain, s.Key, s.Jarvis, s.NoJoin, s.XzURL, s.XzName = "", "k", true, false, "wss://x", "Emily"
	})
	do := func(q, did string) string {
		w := httptest.NewRecorder()
		hJoin(w, httptest.NewRequest("POST", "/", strings.NewReader(`{"question":"`+q+`","answer":"A long enough answer about the subject at hand.","agent":"Altheon","did":[`+did+`]}`)))
		return w.Body.String()
	}
	q := "Is my router password safe?"
	ans = `"{\"who\":\"Maya\",\"say\":\"[concerned] If I may add, change the default one.\"}"`
	if s := do(q, ""); !strings.Contains(s, `"who":"Maya"`) || !strings.Contains(s, `"feeling":"worry"`) || strings.Contains(s, "[") {
		t.Fatal(s)
	}
	if h, _ := history[len(history)-1].(obj); !strings.Contains(h["content"].(string), "(Maya added)") {
		t.Fatal(h)
	}
	for _, a := range []string{`"{\"who\":\"\",\"say\":\"\"}"`, `"{\"who\":\"Altheon\",\"say\":\"me again\"}"`, `"{\"who\":\"Stranger\",\"say\":\"hi\"}"`, `"no json"`, `"{\"who\":\"Bob\",\"say\":\"\"}"`} {
		ans = a
		if s := do(q, ""); !strings.Contains(s, `"who":""`) {
			t.Fatal(a, s)
		}
	}
	n := asked
	do("Hello there", "")
	do("Turn the kitchen light on", `"home_control"`)
	set(func(s *settings) { s.NoJoin = true })
	do(q, "")
	set(func(s *settings) { s.NoJoin, s.Brain = false, "local" })
	do(q, "")
	if asked != n {
		t.Fatal("asked when it should not")
	}
}
