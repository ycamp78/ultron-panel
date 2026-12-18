package main

import (
	"encoding/json"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func TestBluetooth(t *testing.T) {
	old := btRun
	defer func() { btRun = old }()
	var lastID, lastScript string
	status := "Paired"
	btRun = func(script, id string, wait time.Duration) (string, error) {
		lastID, lastScript = id, script
		if script == btScan {
			return `[{"id":"Bluetooth#Bluetooth00:11:22:33:44:55-aa:bb:cc:dd:ee:ff","name":"JBL Flip","paired":false,"connected":false},{"id":"x; calc.exe","name":"Evil","paired":false,"connected":false},{"id":"Bluetooth#Bluetooth00:11:22:33:44:55-11:22:33:44:55:66","name":"Echo Dot","paired":true,"connected":true}]`, nil
		}
		return "noise line\n" + status, nil
	}
	st.Set.Control = true
	l, err := btFind()
	if err != nil || len(l) != 2 || l[0].Name != "JBL Flip" || !l[1].Connected {
		t.Fatal(l, err)
	}
	// ids with shell characters are dropped, and never reach the script text
	if _, err := btAct("x; calc.exe", false); err == nil {
		t.Fatal("bad id accepted")
	}
	if strings.Contains(btPair+btUnpair+btScan, "ALT_BT_ID+") {
		t.Fatal("id spliced into script")
	}
	if s, err := btAct(l[0].ID, false); err != nil || s != "Paired" || lastID != l[0].ID || lastScript != btPair {
		t.Fatal(s, err)
	}
	status = "ConnectionRejected"
	if _, err := btAct(l[0].ID, false); err == nil || !strings.Contains(err.Error(), "pairing mode") {
		t.Fatal(err)
	}
	status = "RequiredHandlerNotRegistered"
	if _, err := btAct(l[0].ID, false); err == nil || !strings.Contains(err.Error(), "Windows Settings") {
		t.Fatal(err)
	}
	status = "Unpaired"
	if s, err := btAct(l[1].ID, true); err != nil || s != "Unpaired" || lastScript != btUnpair {
		t.Fatal(s, err)
	}
	// the page and the tool
	w := httptest.NewRecorder()
	hBT(w, httptest.NewRequest("POST", "/api/bt", strings.NewReader(`{"action":"scan"}`)))
	var o map[string]any
	json.Unmarshal(w.Body.Bytes(), &o)
	if len(o["devices"].([]any)) != 2 {
		t.Fatal(o)
	}
	if r, _ := runBTTool("bluetooth", map[string]any{"action": "scan"}); !strings.Contains(r, "JBL Flip") || !strings.Contains(r, "Echo Dot (connected)") || strings.Contains(r, "Evil") {
		t.Fatal(r)
	}
	status = "Paired"
	if r, _ := runBTTool("bluetooth", map[string]any{"action": "pair", "name": "jbl"}); !strings.Contains(r, "JBL Flip is paired") {
		t.Fatal(r)
	}
	if r, _ := runBTTool("bluetooth", map[string]any{"action": "pair", "name": "toaster"}); !strings.Contains(r, "did not see") {
		t.Fatal(r)
	}
	st.Set.Control = false
	if r, _ := runBTTool("bluetooth", map[string]any{"action": "scan"}); r != "Not allowed in Settings." {
		t.Fatal(r)
	}
	st.Set.Control = true
	// no PowerShell (this machine): a plain explanation, not a crash
	btRun = old
	if _, err := btFind(); err == nil || !strings.Contains(err.Error(), "Windows only") {
		t.Fatal(err)
	}
}
