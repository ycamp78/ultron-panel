package main

import (
	"net/http/httptest"
	"strings"
	"testing"
)

// control_pc_screen should only appear once the user has specifically turned PCDrive on —
// Control alone (the fixed-menu switch in pc.go) must not be enough, since this is a much
// wider door than that one.
func TestFreefallToolGatedSeparately(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	stMu.Lock()
	st.Set.Control, st.Set.PCDrive = true, false
	stMu.Unlock()
	for _, x := range toolList() {
		if x["function"].(obj)["name"].(string) == "control_pc_screen" {
			t.Fatal("control_pc_screen offered with Control on but PCDrive off")
		}
	}
	stMu.Lock()
	st.Set.PCDrive = true
	stMu.Unlock()
	found := false
	for _, x := range toolList() {
		if x["function"].(obj)["name"].(string) == "control_pc_screen" {
			found = true
		}
	}
	if !found {
		t.Fatal("control_pc_screen not offered with PCDrive on")
	}
}

// Turning PCDrive off must also clear PCDriveMode, so a later re-enable never silently
// starts in guide or live mode without the user choosing that again.
func TestFreefallModeClearsWithDrive(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	stMu.Lock()
	st.Set.PCDrive, st.Set.PCDriveMode = true, "live"
	stMu.Unlock()
	w := httptest.NewRecorder()
	req := httptest.NewRequest("POST", "/api/settings", strings.NewReader(`{"pcDrive":false}`))
	hSettings(w, req)
	if current().PCDriveMode != "" {
		t.Fatal("PCDriveMode stayed set after PCDrive was turned off")
	}
}

// An unrecognized mode value must never be accepted as-is (defense in depth: a stray or
// future-version client sending something odd should fall back to the safest setting).
func TestFreefallModeRejectsUnknown(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	stMu.Lock()
	st.Set.PCDrive = true
	stMu.Unlock()
	w := httptest.NewRecorder()
	req := httptest.NewRequest("POST", "/api/settings", strings.NewReader(`{"pcDriveMode":"sudo"}`))
	hSettings(w, req)
	if current().PCDriveMode != "" {
		t.Fatalf("expected an unknown mode to fall back to \"\", got %q", current().PCDriveMode)
	}
}

func TestFreefallToolRefusedWithoutSetting(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	stMu.Lock()
	st.Set.PCDrive = false
	stMu.Unlock()
	if r := runTool("control_pc_screen", map[string]any{"task": "anything"}); r != "Not allowed in Settings." {
		t.Fatalf("expected a plain refusal, got %q", r)
	}
}

// No Gemini key set is checked before anything else (no Python search, no network), so
// this is deterministic regardless of what's installed on whatever machine runs the tests.
func TestFreefallRefusesWithoutKeyFirst(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	stMu.Lock()
	st.Set.Key = ""
	stMu.Unlock()
	_, err := runFreefall("anything", false)
	if err == nil || !strings.Contains(err.Error(), "Gemini key") {
		t.Fatalf("expected a clear 'add a Gemini key' error, got %v", err)
	}
}
