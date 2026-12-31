package main

import "testing"

func TestAwake(t *testing.T) {
	stMu.Lock()
	old := st.Set
	stMu.Unlock()
	defer func() { stMu.Lock(); st.Set = old; stMu.Unlock() }()
	if err := setAwake(true); err != nil || !current().Awake || !current().AwakeAuto {
		t.Fatal(err, current().Awake)
	}
	setAwake(true) // twice: it still knows that it switched the start with Windows on
	if !current().AwakeAuto {
		t.Fatal("forgot")
	}
	if setAwake(false); current().Awake || current().AwakeAuto {
		t.Fatal("still on")
	}
}
