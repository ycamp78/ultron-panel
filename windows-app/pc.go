// pc.go — controlling this computer: by voice (the "pc" tool) and from a phone on the home
// Wi-Fi (the remote in remote.go). Both go through the same short list of actions below.
// Nothing here runs a command that somebody typed: every command is fixed, and the only
// text passed on is a program name that has been checked.
package main

import (
	"errors"
	"regexp"
	"strings"
	"time"
)

var pcRun = func(name string, args ...string) error { _, err := runQuiet(name, args...); return err }

var vkNames = map[string]uint16{"enter": 0x0D, "backspace": 0x08, "tab": 0x09, "esc": 0x1B, "escape": 0x1B, "space": 0x20, "delete": 0x2E, "insert": 0x2D,
	"left": 0x25, "up": 0x26, "right": 0x27, "down": 0x28, "home": 0x24, "end": 0x23, "pageup": 0x21, "pagedown": 0x22,
	"win": 0x5B, "alt": 0x12, "ctrl": 0x11, "shift": 0x10, "printscreen": 0x2C,
	"volume_up": 0xAF, "volume_down": 0xAE, "mute": 0xAD, "next": 0xB0, "previous": 0xB1, "stop": 0xB2, "play_pause": 0xB3}

func vkOf(n string) (uint16, bool) {
	n = strings.ToLower(strings.TrimSpace(n))
	if v, ok := vkNames[n]; ok {
		return v, true
	}
	if len(n) == 1 && (n[0] >= 'a' && n[0] <= 'z' || n[0] >= '0' && n[0] <= '9') {
		return uint16(strings.ToUpper(n)[0]), true
	}
	if m := regexp.MustCompile(`^f([1-9]|1[0-2])$`).FindStringSubmatch(n); m != nil {
		k := int(m[1][0] - '0')
		if len(m[1]) == 2 {
			k = 10 + int(m[1][1]-'0')
		}
		return uint16(0x6F + k), true
	}
	return 0, false
}

// "ctrl+c", "alt+tab", "enter": pressed in order, released in reverse
func pcChord(spec string) error {
	parts := strings.Split(spec, "+")
	if len(parts) == 0 || len(parts) > 4 {
		return errors.New("too many keys")
	}
	var vks []uint16
	for _, p := range parts {
		v, ok := vkOf(p)
		if !ok {
			return errors.New("unknown key " + clean(p, 12))
		}
		vks = append(vks, v)
	}
	for _, v := range vks {
		pcSendKey(v, false)
	}
	time.Sleep(20 * time.Millisecond)
	for i := len(vks) - 1; i >= 0; i-- {
		pcSendKey(vks[i], true)
	}
	return nil
}

var protectedProcs = map[string]bool{"explorer": true, "winlogon": true, "csrss": true, "services": true, "lsass": true, "svchost": true, "wininit": true, "smss": true,
	"system": true, "dwm": true, "taskmgr": true, "altheon": true, "msedgewebview2": false, "searchhost": true, "startmenuexperiencehost": true, "sihost": true}

var procName = regexp.MustCompile(`^[A-Za-z0-9][A-Za-z0-9 ._-]{0,38}$`)

// the one list of things that can be done to the computer; arg is only used by close_app
func pcDo(action, arg string) string {
	switch strings.ToLower(strings.TrimSpace(action)) {
	case "lock":
		if pcRun("rundll32.exe", "user32.dll,LockWorkStation") != nil {
			return "Could not lock the computer."
		}
		return "Locked."
	case "sleep":
		if pcRun("rundll32.exe", "powrprof.dll,SetSuspendState", "0,1,0") != nil {
			return "Could not put the computer to sleep."
		}
		return "Going to sleep."
	case "shutdown", "restart":
		f := "/s"
		if strings.EqualFold(action, "restart") {
			f = "/r"
		}
		if pcRun("shutdown", f, "/t", "30", "/c", "Altheon: the computer will switch off in 30 seconds. Ask to cancel the shutdown to stop it.") != nil {
			return "Could not start it."
		}
		return "The computer will " + map[string]string{"/s": "shut down", "/r": "restart"}[f] + " in 30 seconds. Say \"cancel the shutdown\" to stop it."
	case "cancel_shutdown":
		if pcRun("shutdown", "/a") != nil {
			return "Nothing was waiting to shut down."
		}
		return "Cancelled."
	case "screenshot":
		pcChord("win+printscreen")
		return "Screenshot saved in Pictures > Screenshots."
	case "show_desktop":
		pcChord("win+d")
		return "Done."
	case "switch_window":
		pcChord("alt+tab")
		return "Done."
	case "close_app":
		n := strings.TrimSuffix(strings.TrimSpace(arg), ".exe")
		if !procName.MatchString(n) || protectedProcs[strings.ToLower(n)] {
			return "I will not close that."
		}
		if pcRun("taskkill", "/IM", n+".exe") != nil {
			return "That program is not running, or would not close."
		}
		return "Asked " + n + " to close (unsaved work will prompt before it does)."
	}
	return "Unknown action."
}

func pcTools() []obj {
	return []obj{fn("pc", "Control this computer: lock, sleep, shutdown or restart (30 second countdown, cancel_shutdown stops it; only when the user clearly asks), screenshot, show_desktop, switch_window, close_app (app = program name, closes politely). For volume and media use their own tools.", []string{"action"},
		obj{"action": obj{"type": "string", "enum": []string{"lock", "sleep", "shutdown", "restart", "cancel_shutdown", "screenshot", "show_desktop", "switch_window", "close_app"}}, "app": str("program name for close_app, e.g. notepad")})}
}

func runPCTool(name string, a map[string]any) (string, bool) {
	if name != "pc" {
		return "", false
	}
	if !current().Control {
		return "Not allowed in Settings.", true
	}
	return pcDo(text(a, "action"), text(a, "app")), true
}
