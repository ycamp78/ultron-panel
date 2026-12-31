// awake.go — "24 hours": while it is on and Altheon is open, Windows does not go to sleep or hibernate by itself, so the
// Mercuvane desk keeps its hourly meetings. The screen may still go dark. No Windows setting is changed: when Altheon
// closes, the computer sleeps as before. Altheon also starts with Windows while this is on.
package main

import (
	"encoding/json"
	"net/http"
	"runtime"
	"sync"
	"time"
)

var awakeNow = make(chan bool, 1)
var mvBeatMu sync.Mutex
var mvBeatAt, mvBeatLog time.Time

func awakeLoop() {
	runtime.LockOSThread() // Windows remembers the wish for one thread
	was := false
	if current().Awake && !autostart() { // a newer Altheon was opened: from now on this one starts with Windows
		setAutostart(true)
	}
	for {
		on := current().Awake
		if on || was {
			ok := stayAwake(on)
			if on != was {
				speed("24 hours: %s, Windows agreed: %s", yes(on), yes(ok))
			}
		}
		was = on
		select {
		case <-awakeNow:
		case <-time.After(30 * time.Second):
		}
	}
}

func setAwake(on bool) error {
	stMu.Lock()
	s := &st.Set
	auto := s.AwakeAuto
	if on && !s.Awake {
		auto = !autostart() // remember who switched it on
	}
	change := on != s.Awake
	s.Awake, s.AwakeAuto = on, on && auto
	err := saveStore()
	stMu.Unlock()
	if change && on {
		setAutostart(true)
	} else if change && auto {
		setAutostart(false)
	}
	select {
	case awakeNow <- true:
	default:
	}
	return err
}

func hAwake(w http.ResponseWriter, r *http.Request) {
	if r.Method == "POST" {
		var in struct{ On bool }
		if err := json.NewDecoder(r.Body).Decode(&in); err != nil {
			fail(w, err)
			return
		}
		if err := setAwake(in.On); err != nil {
			fail(w, err)
			return
		}
	}
	reply(w, obj{"on": current().Awake})
}

// The desk says every minute that it is working. Once an hour that is written down, and every silence of more than
// ten minutes too, so a night can be checked afterwards.
func mvBeat() {
	mvBeatMu.Lock()
	defer mvBeatMu.Unlock()
	n := time.Now().Round(0)
	if !mvBeatAt.IsZero() && n.Sub(mvBeatAt) > 10*time.Minute {
		speed("Mercuvane was asleep for %.0f minutes", n.Sub(mvBeatAt).Minutes())
	}
	mvBeatAt = n
	if n.Sub(mvBeatLog) > time.Hour {
		mvBeatLog = n
		speed("Mercuvane is working")
	}
}
func hMvBeat(w http.ResponseWriter, r *http.Request) { mvBeat(); reply(w, "ok") }
