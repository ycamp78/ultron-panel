// jarvisupdate.go — keeps Jarvis's small service in Ubuntu at the version that belongs to this Altheon, so the user does not
// have to run an installer for every improvement. It only replaces a file that Installa-Jarvis-Look put there before.
package main

import (
	"bytes"
	"context"
	_ "embed"
	"os/exec"
	"regexp"
	"strconv"
	"strings"
	"sync/atomic"
	"time"
)

//go:embed jarvis/jarvis_look.py
var jarvisLookPy []byte

var jarvisVersionRe = regexp.MustCompile(`(?m)^VERSION = "([0-9.]+)"`)
var fastEars atomic.Bool // he listens on the graphics card: quicker than sending the recording away

func jarvisLookVersion() string {
	if m := jarvisVersionRe.FindSubmatch(jarvisLookPy); m != nil {
		return string(m[1])
	}
	return ""
}

// No quotes and no $ in here: wsl.exe does not pass those on reliably. The new file comes in through stdin.
const jarvisPut = "cd ~/.openjarvis && test -f jarvis_look.py && cat > jarvis_look_new.py && .venv/bin/python -m py_compile jarvis_look_new.py && { cmp -s jarvis_look.py jarvis_look_new.py && echo same || { mv jarvis_look_new.py jarvis_look.py && echo updated; }; }; rm -f jarvis_look_new.py; true"
const jarvisEnd = "pkill -f openjarvis/jarvis_look[.]py; true"

var jarvisShell = func(cmd string, in []byte) string {
	ctx, stop := context.WithTimeout(context.Background(), 90*time.Second)
	defer stop()
	c := exec.CommandContext(ctx, "wsl.exe", "-d", "Ubuntu-24.04", "-e", "bash", "-c", cmd)
	c.Stdin = bytes.NewReader(in)
	quiet(c)
	b, _ := c.Output()
	return string(b)
}

func jarvisRefresh() {
	h, up := jarvisUp()
	if up {
		have, _ := strconv.ParseFloat(h.Version, 64)
		mine, _ := strconv.ParseFloat(jarvisLookVersion(), 64)
		if have >= mine {
			return
		}
	}
	if !strings.Contains(jarvisShell(jarvisPut, jarvisLookPy), "updated") && !up {
		return
	}
	jarvisShell(jarvisEnd, nil) // the old one stops; the new one is started below or by the next check
	jarvisMu.Lock()
	jarvisTried = time.Time{}
	jarvisMu.Unlock()
}

var serviceSaid atomic.Value // the last state that was written down

func yes(b bool) string {
	if b {
		return "yes"
	}
	return "no"
}
