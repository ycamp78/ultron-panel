package main

import "testing"

func TestLean(t *testing.T) {
	stMu.Lock()
	old := st.Set
	st.Set.Brain, st.Set.Control, st.Set.Jarvis = "local", true, true
	stMu.Unlock()
	defer func() { stMu.Lock(); st.Set = old; stMu.Unlock() }()
	for q, want := range map[string]string{"Ciao, come stai?": "", "Che tempo fa domani?": "weather", "Alza il volume": "computer_volume", "Remind me in 10 minutes to call": "set_reminder",
		"Leggimi la posta": "jarvis", "Come va Mercuvane?": "mercuvane_status", "Apri la pagina di Jarvis": "open_page", "Raccontami una storia": "", "What is the capital of France?": ""} {
		got := pickTools(trimTools(toolList()), q)
		ok := want == "" && len(got) == 0
		for _, x := range got {
			ok = ok || x["function"].(obj)["name"] == want
		}
		if !ok || len(got) > 4 {
			t.Error(q, len(got), got)
		}
	}
	for _, a := range agents {
		if n := len(leanPrompt(a)); n > 900 {
			t.Error(a.Name, n)
		}
	}
}
