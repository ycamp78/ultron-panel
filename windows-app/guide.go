// guide.go — Guide mode: Altheon as a small Freefall protocol-v1 client (reusing the
// existing ws client from xiaozhi.go) talking to a `freefall serve` brain it starts itself.
// Unlike dry-run/live (freefall.go, which just runs the one-shot `freefall run` and reads
// its printed summary), Guide mode needs a real client: it streams the screen to the brain
// and draws the brain's point/circle/arrow/highlight answers on top of it, and it is built
// to never post a click or a keystroke, not just told not to.
//
// This is modelled directly on Freefall's own official Rust client (clients/core/src/session.rs)
// and its JSON Schema (protocol/freefall-protocol.v1.json), both read from the upstream
// source rather than guessed at: session.create needs only mode+modes; a computer.commands
// event's lines that don't post input (point, circle, arrow, highlight, clear — the only
// ones the brain sends a client that hasn't declared the "draw" capability, which only the
// macOS client has today) are acked as noop and handed to the overlay; every other line is
// refused outright, which is what "Guide mode never acts" means in the client, not only in
// the brain. A client with no UI is also specified to deny every confirm.request, which
// this does too.
//
// What is genuinely tested: the JSON message shapes and the refuse/ack logic, against a
// real `freefall serve` running locally. What is not (and can't be, without a Windows
// desktop): the actual screen capture, the overlay window, and the Esc-twice hook — see
// capture_windows.go, overlay_windows.go and esc_windows.go.
package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"math"
	"os/exec"
	"strings"
	"time"
)

const guideServeURL = "ws://127.0.0.1:8765/v1/session"

type guideEnvelope struct {
	Type    string          `json:"type"`
	ID      string          `json:"id,omitempty"`
	Session string          `json:"session,omitempty"`
	TS      float64         `json:"ts,omitempty"`
	Data    json.RawMessage `json:"data"`
}

type wireCommand struct {
	CmdID string `json:"cmd_id"`
	Line  string `json:"line"`
}
type commandsData struct {
	Cmds []wireCommand `json:"cmds"`
}
type commandResult struct {
	CmdID string `json:"cmd_id"`
	OK    bool   `json:"ok"`
	At    float64 `json:"at"`
	Error string `json:"error,omitempty"`
}

// drawVerbs get rendered on the overlay. inputVerbs are refused outright: this is the
// complete, fixed set of lines that actually post a click or a keystroke, matching
// Freefall's own Rust client (clients/core/src/lines.rs) line-for-line — read directly from
// its source rather than inferred, after a plain "say ..." line (informational, posts
// nothing) was wrongly refused here and broke an otherwise-working session in testing.
// Everything that is not one of these input verbs (say, done, note, task, inspect, wait,
// and anything this hasn't seen before) is acked as a harmless no-op, matching that same
// client's default: it parses into a fixed enum first, so an unrecognized line falls out as
// "no input" rather than being passed through as if it were safe to act on.
var drawVerbs = map[string]bool{"point": true, "circle": true, "arrow": true, "highlight": true, "clear": true}
var inputVerbs = map[string]bool{
	"move": true, "click": true, "double": true, "drag": true, "scroll": true,
	"type": true, "press": true, "hold": true, "release": true, "open": true, "focus": true,
}

// runFreefallGuide starts (or reuses) a local `freefall serve`, connects to it, hands it
// task, streams the screen, draws what it points at, and returns once it says it's done or
// the time limit is reached. It never sends --live and never acts on an input-posting line.
func runFreefallGuide(task string) (string, error) {
	key := current().Key
	if key == "" {
		return "", errors.New("add a Gemini key in Settings first")
	}
	py := pythonPath()
	if py == "" {
		return "", errors.New("needs Python 3.11 or newer installed first — get it free from python.org, and tick \"Add python.exe to PATH\" during setup")
	}
	if err := ensureFreefallInstalled(py); err != nil {
		return "", errors.New("setting up the Freefall helper for the first time failed: " + err.Error())
	}
	proc, err := startFreefallServe(py, key)
	if err != nil {
		return "", err
	}
	defer proc.Process.Kill()
	// Give the server a moment to open its port before the first connection attempt.
	var conn *ws
	for i := 0; i < 20; i++ {
		conn, err = wsDial(guideServeURL, nil)
		if err == nil {
			break
		}
		time.Sleep(250 * time.Millisecond)
	}
	if conn == nil {
		return "", errors.New("the Freefall helper never opened its local connection: " + errStr(err))
	}
	defer conn.c.Close()

	create := guideEnvelope{Type: "session.create", Data: mustJSON(map[string]any{
		"mode": "guide", "modes": []string{"dry-run", "guide"},
		"client": "altheon-windows/1.0", "platform": "windows", "capabilities": []string{"ax.query"},
	})}
	if err := sendEnvelope(conn, create); err != nil {
		return "", errors.New("couldn't start the session: " + err.Error())
	}

	started := false
	overlayClear()
	defer overlayClear()
	stopCapture := make(chan struct{})
	captureDone := make(chan struct{})
	go func() {
		defer close(captureDone)
		captureLoop(conn, stopCapture)
	}()
	defer func() { close(stopCapture); <-captureDone }()

	watching := true
	escCh := escWatch(&watching)
	defer func() { watching = false }()

	deadline := time.Now().Add(3 * time.Minute)
	var said []string
	for time.Now().Before(deadline) {
		select {
		case <-escCh:
			said = append(said, "Stopped.")
			return strings.Join(said, " "), nil
		default:
		}
		conn.c.SetReadDeadline(time.Now().Add(2 * time.Second))
		op, payload, err := conn.read(func([]byte) {})
		if err != nil {
			if started {
				break // the brain closed the connection once it was done talking
			}
			continue // just a read timeout while waiting for session.created
		}
		if op != 1 { // only text (JSON) frames carry events we act on here
			continue
		}
		var env guideEnvelope
		if json.Unmarshal(payload, &env) != nil {
			continue
		}
		switch env.Type {
		case "session.created":
			started = true
			if err := sendEnvelope(conn, guideEnvelope{Type: "input.text.append", Data: mustJSON(map[string]any{"text": task})}); err != nil {
				return "", errors.New("couldn't send the task: " + err.Error())
			}
		case "computer.commands":
			var d commandsData
			json.Unmarshal(env.Data, &d)
			results := handleCommands(d.Cmds)
			sendEnvelope(conn, guideEnvelope{Type: "computer.command.results", Data: mustJSON(map[string]any{"results": results})})
		case "confirm.request":
			// A client with no UI denies every confirmation; that is the protocol's own
			// rule for this case, not a shortcut taken here.
			var d struct {
				ID string `json:"id"`
			}
			json.Unmarshal(env.Data, &d)
			sendEnvelope(conn, guideEnvelope{Type: "confirm.reply", Data: mustJSON(map[string]any{"id": d.ID, "ok": false})})
		case "say":
			var d struct {
				Text string `json:"text"`
			}
			if json.Unmarshal(env.Data, &d) == nil && d.Text != "" {
				said = append(said, d.Text)
			}
		case "task.updated":
			// Field names confirmed against a real running brain, not the schema alone:
			// it's "state", not "status", and a finished task's summary comes back in
			// "notes" rather than as a separate "say" event.
			var d struct {
				State string   `json:"state"`
				Notes []string `json:"notes"`
			}
			json.Unmarshal(env.Data, &d)
			if d.State == "done" || d.State == "finished" || d.State == "error" {
				said = append(said, d.Notes...)
				return strings.Join(said, " "), nil
			}
		case "error":
			var d struct {
				Message string `json:"message"`
			}
			json.Unmarshal(env.Data, &d)
			if d.Message != "" {
				said = append(said, d.Message)
			}
		}
	}
	if len(said) == 0 {
		said = append(said, "Done pointing things out.")
	}
	return strings.Join(said, " "), nil
}

// handleCommands acks every line: a draw verb goes to the overlay, an input verb (the one
// that would actually click, type or drag) is refused outright, and anything else —
// informational lines like say/done/note/task/inspect, or one this has never seen — is
// acked as a harmless no-op, since Guide mode's whole point is that nothing it doesn't
// recognize as safe ever gets a free pass to act.
func handleCommands(cmds []wireCommand) []commandResult {
	out := make([]commandResult, 0, len(cmds))
	for _, c := range cmds {
		verb := strings.Fields(c.Line)
		if len(verb) == 0 {
			out = append(out, commandResult{CmdID: c.CmdID, OK: false, Error: "bad_command"})
			continue
		}
		if inputVerbs[verb[0]] {
			out = append(out, commandResult{CmdID: c.CmdID, OK: false, Error: "guide mode never acts"})
			continue
		}
		if drawVerbs[verb[0]] {
			overlayDraw(c.Line)
		}
		out = append(out, commandResult{CmdID: c.CmdID, OK: true, At: nowSeconds()})
	}
	return out
}

func captureLoop(conn *ws, stop <-chan struct{}) {
	t := time.NewTicker(500 * time.Millisecond)
	defer t.Stop()
	var seq uint32
	for {
		select {
		case <-stop:
			return
		case <-t.C:
			jpeg, w, h, err := captureScreenJPEG()
			if err != nil {
				continue
			}
			seq++
			frame := mediaFrame(1, seq, jpeg)
			if conn.write(2, frame) != nil {
				return
			}
			meta := guideEnvelope{Type: "media.frame.meta", Data: mustJSON(map[string]any{"seq": seq, "width": w, "height": h})}
			sendEnvelope(conn, meta)
		}
	}
}

// mediaFrame builds the 13-byte big-endian header (kind uint8, ts float64, seq uint32) the
// protocol's binary frames need, then the payload after it.
func mediaFrame(kind byte, seq uint32, payload []byte) []byte {
	b := make([]byte, 13+len(payload))
	b[0] = kind
	putFloat64BE(b[1:9], float64(time.Now().UnixNano())/1e9)
	putUint32BE(b[9:13], seq)
	copy(b[13:], payload)
	return b
}

func startFreefallServe(py, key string) (*exec.Cmd, error) {
	c := exec.Command(py, "-m", "freefall", "serve", "--provider", freefallProvider, "--decider", "local")
	c.Env = append(c.Env, "GEMINI_API_KEY="+key, "PYTHONIOENCODING=utf-8")
	quiet(c)
	if err := c.Start(); err != nil {
		return nil, fmt.Errorf("couldn't start the Freefall helper: %w", err)
	}
	return c, nil
}

func sendEnvelope(conn *ws, e guideEnvelope) error {
	if e.Data == nil {
		e.Data = json.RawMessage("{}")
	}
	b, err := json.Marshal(e)
	if err != nil {
		return err
	}
	return conn.write(1, b)
}

func mustJSON(v any) json.RawMessage {
	b, _ := json.Marshal(v)
	return b
}

func nowSeconds() float64 { return float64(time.Now().UnixNano()) / 1e9 }

func errStr(err error) string {
	if err == nil {
		return "unknown error"
	}
	return err.Error()
}

func putFloat64BE(b []byte, f float64) {
	bits := math.Float64bits(f)
	for i := 0; i < 8; i++ {
		b[i] = byte(bits >> (56 - 8*i))
	}
}
func putUint32BE(b []byte, v uint32) {
	b[0], b[1], b[2], b[3] = byte(v>>24), byte(v>>16), byte(v>>8), byte(v)
}
