package main

import (
	"os"
	"testing"
)

func TestLookDefaultAndMigration(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	old := st
	defer func() { st = old }()
	f := dataFile()
	bak, had := os.ReadFile(f)
	defer func() {
		if had == nil {
			os.WriteFile(f, bak, 0o600)
		} else {
			os.Remove(f)
		}
	}()
	os.Remove(f)
	loadStore()
	if st.Set.Look != "holo" || st.Mig != 6 {
		t.Fatalf("fresh install: %q %d", st.Set.Look, st.Mig)
	}
	os.WriteFile(f, []byte(`{"mig":1,"settings":{"look":"ring"}}`), 0o600)
	loadStore()
	if st.Set.Look != "holo" {
		t.Fatalf("old file not migrated: %q", st.Set.Look)
	}
	if st.Set.Brain != "claude" || st.Set.LocalModel != "qwen3.5:2b" || !st.Set.Jarvis {
		t.Fatalf("offline not linked: %+v", st.Set)
	}
	st.Set.Look, st.Set.Brain = "ring", ""
	saveStore()
	loadStore()
	if st.Set.Look != "ring" || st.Set.Brain != "" {
		t.Fatalf("a later choice was overridden: %q", st.Set.Look)
	}
}
