package main

import "testing"

// Caught by actually running this against a real freefall serve during development: a plain
// informational line such as say/done/note/task/inspect must be acked as a harmless no-op,
// not refused — refusing it aborted the whole task, since the brain treats "the client
// wouldn't even acknowledge this" as a failure, not as "nothing to do here." Only a line
// that would really click, type or drag gets refused in Guide mode.
func TestHandleCommandsAcksInformationalLines(t *testing.T) {
	for _, line := range []string{
		`say "hello"`,
		`done "finished"`,
		`note "fyi"`,
		`inspect`,
		`point 10 20`,
		`circle 10 20 5`,
		`arrow 0 0 10 10`,
		`highlight 0 0 10 10`,
		`clear`,
		`wait 500`,
	} {
		res := handleCommands([]wireCommand{{CmdID: "x", Line: line}})
		if len(res) != 1 || !res[0].OK {
			t.Fatalf("expected %q to be acked, got %+v", line, res)
		}
	}
}

// The actual acting lines must still be refused — this is what "Guide mode never acts"
// means in the client, not only something asked of the brain.
func TestHandleCommandsRefusesInputLines(t *testing.T) {
	for _, line := range []string{
		"click 10 20", "move 10 20", "double 10 20", "drag 0 0 10 10",
		"scroll 10 20 0 5", `type "hello"`, "press enter", "hold shift",
		"release shift", `open "Notepad"`, "focus #1",
	} {
		res := handleCommands([]wireCommand{{CmdID: "x", Line: line}})
		if len(res) != 1 || res[0].OK {
			t.Fatalf("expected %q to be refused, got %+v", line, res)
		}
	}
}

func TestHandleCommandsRejectsEmptyLine(t *testing.T) {
	res := handleCommands([]wireCommand{{CmdID: "x", Line: ""}})
	if len(res) != 1 || res[0].OK {
		t.Fatal("expected an empty line to be rejected, not acked")
	}
}
