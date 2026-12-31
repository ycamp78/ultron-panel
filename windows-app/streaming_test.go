package main

import (
	"encoding/base64"
	"strings"
	"testing"
	"time"
)

func TestStreaming(t *testing.T) {
	stMu.Lock()
	set := st.Set
	st.Set.Control, st.Set.Brain = true, "local"
	stMu.Unlock()
	old, asked, ans := btRun, "", ""
	defer func() {
		btRun = old
		stMu.Lock()
		st.Set = set
		stMu.Unlock()
	}()
	btRun = func(_, id string, _ time.Duration) (string, error) {
		asked = id
		return ans, nil
	}
	say := func(j string) { ans = "B64:" + base64.StdEncoding.EncodeToString([]byte(j)) }
	run := func(n string, a map[string]any) string { return runTool(n, a) }
	say(`{"found":true,"ok":true,"app":"Spotify.exe","title":"Volare","artist":"Domenico Modugno","state":"Playing"}`)
	if s := run("media", map[string]any{"action": "now"}); !strings.Contains(s, "Volare by Domenico Modugno, on Spotify") || asked != "now|" {
		t.Fatal(s, asked)
	}
	if s := run("media", map[string]any{"action": "pause", "app": "spotify"}); !strings.HasPrefix(s, "Done") || asked != "pause|spotify" {
		t.Fatal(s, asked)
	}
	asked = "-"
	for _, a := range []map[string]any{{"action": "format c"}, {"action": "pause", "app": "x';calc"}} { // nothing said ever reaches the script
		run("media", a)
		if asked != "-" {
			t.Fatal("passed on", asked)
		}
	}
	say(`{"found":false}`)
	if s := run("media", map[string]any{"action": "pause"}); !strings.Contains(s, "Nothing is playing") {
		t.Fatal(s)
	}
	ans = "PowerShell broke"
	if s := run("media", map[string]any{"action": "pause"}); !strings.Contains(s, "Key pressed") {
		t.Fatal(s)
	}
	if s := run("media", map[string]any{"action": "fullscreen"}); !strings.Contains(s, "No streaming window") {
		t.Fatal(s)
	}
	for in, want := range map[string]string{"Netflix": "Netflix is open at a search", "amazon premium": "Prime Video is open at a search", "Disney+": "types \"Up & Away?\"", "evil.com": "not in Altheon's list"} {
		if s := run("watch", map[string]any{"service": in, "title": "Up & Away?"}); !strings.Contains(s, want) {
			t.Fatal(in, s)
		}
	}
	for k, s := range streamServices {
		if !strings.HasPrefix(s.Home, "https://") || s.Search != "" && !strings.HasPrefix(s.Search, "https://") || len(s.Window) == 0 {
			t.Fatal(k)
		}
	}
	if len(streamNames) != len(streamServices) {
		t.Fatal("a service is missing from the list")
	}
	for q, want := range map[string]string{"Metti un film su Netflix": "watch", "Watch Moana on Disney": "watch", "che canzone è questa": "media"} {
		ok := false
		for _, x := range pickTools(trimTools(toolList()), q) {
			ok = ok || x["function"].(obj)["name"] == want
		}
		if !ok {
			t.Error(q)
		}
	}
	stMu.Lock()
	st.Set.Control = false
	stMu.Unlock()
	if s := run("watch", map[string]any{"service": "netflix"}); !strings.Contains(s, "Not allowed") {
		t.Fatal(s)
	}
}
