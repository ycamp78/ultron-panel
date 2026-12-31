package main

import (
	"encoding/base64"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func TestGreetExtras(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	defer func() { mvKeptAt = time.Time{}; wa.at = time.Time{} }()
	if s := mvGreet(true); s != "" {
		t.Fatal("news without data", s)
	}
	post := func(b string) {
		mvKeptAt = time.Time{}
		hMvState(httptest.NewRecorder(), httptest.NewRequest("POST", "/", strings.NewReader(b)))
	}
	post(`{"text":"x","now":{"equity":1012.4,"start":1000,"open":[{"sym":"SOL","gain":3},{"sym":"<b>x","gain":1}],"done":4,"won":2}}`)
	if s := mvGreet(true); !strings.Contains(s, "soldi finti: 1012 dollari, in guadagno del 1,2 per cento") || !strings.Contains(s, "Aperte: SOL.") || strings.Contains(s, "ultima volta") {
		t.Fatal(s)
	}
	post(`{"text":"x","now":{"equity":990,"start":1000,"done":6,"won":3}}`)
	if s := mvGreet(false); !strings.Contains(s, "practice money: 990 dollars, down 1.0 percent") || !strings.Contains(s, "closed 2 trades, 1 with a gain") {
		t.Fatal(s)
	}

	old := btRun
	defer func() { btRun = old }()
	ans := func(j string) {
		wa.at = time.Time{}
		btRun = func(string, string, time.Duration) (string, error) {
			return "noise\r\nB64:" + base64.StdEncoding.EncodeToString([]byte(j)), nil
		}
	}
	jv.Lock()
	was := jv.set.WhatsApp
	jv.set.WhatsApp = true
	jv.Unlock()
	defer func() { jv.Lock(); jv.set.WhatsApp = was; jv.Unlock() }()
	ans(`{"access":"Allowed","items":[{"from":"Luca","text":"ciao"},{"from":"Famiglia ❤","text":"Zia: a che ora?"},{"from":"Luca","text":"ci sei?"}]}`)
	m, s, _ := waRead(true)
	if g := greetExtra(jarvisDayData{wa: m}, true); s != "ok" || !strings.Contains(g, "Su WhatsApp hai 3 nuovi messaggi, da Luca e Famiglia ❤.") {
		t.Fatal(s, g)
	}
	if f := (jarvisDayData{wa: m}).facts(); !strings.Contains(f, "a che ora") {
		t.Fatal(f)
	}
	ans(`{"access":"Denied","items":[]}`)
	if _, s, why := waRead(true); s != "denied" || !strings.Contains(why, "Windows setting") {
		t.Fatal(s, why)
	}
	btRun = func(string, string, time.Duration) (string, error) { return "Element not found", nil }
	if _, s, why := waRead(true); s != "failed" || !strings.Contains(why, "Element not found") {
		t.Fatal(s, why)
	}
	for _, q := range []string{"Leggimi i messaggi WhatsApp", "Any new WhatsApp messages?", "ho messaggi nuovi?"} {
		if !jarvisDayQ(q) {
			t.Error(q)
		}
	}
	if jarvisDayQ("Manda un messaggio WhatsApp a Luca") {
		t.Error("sending is not reading")
	}
}
