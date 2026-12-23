// freefall.go — hands the mouse and keyboard to the bundled Freefall helper for one task
// ("open the invoice in my downloads folder and email it to Marco", say) when a fixed menu
// of actions (pc.go) isn't enough. This is a much bigger door than pc.go's: Freefall can
// click and type in anything visible on screen, not just a short list of checked actions.
// That is why it needs its own separate Settings switch (PCDrive) on top of Control, and a
// second switch (PCDriveLive) before it is allowed to actually move the mouse at all — until
// then it only describes the steps it would take.
//
// Freefall (github.com/virajverse/freefall) is a separate, already-sandboxed open-source
// program, not something this file reimplements. It needs one free helper on the user's own
// computer first, the same way live camera video needs VLC: Python 3.11 or newer from
// python.org, with "Add python.exe to PATH" ticked. Once that is there, Altheon fetches the
// one reviewed, pinned copy of Freefall from GitHub and installs it with that Python's own
// pip — no separate download of ours to keep current, and no compiler needed on the user's
// PC, since every one of Freefall's own dependencies ships a ready-made Windows wheel.
//
// Freefall's own safety rules (not this file's) still apply once it is running: a
// send/delete/pay/credential-entry step asks to be confirmed, and since Altheon runs it with
// no terminal attached to answer that, those always come back refused rather than silently
// going through (confirmed by reading Freefall's own source: a failed or absent terminal
// answer is treated as "no", never as a hang or a silent yes). Esc pressed twice stops it
// mid-task.
package main

import (
	"archive/zip"
	"bytes"
	"context"
	"errors"
	"io"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"time"
)

// The exact commit of virajverse/freefall this was built and tested against. Pinned so an
// upstream change can never silently change what gets installed on the user's PC without
// this being reviewed and bumped on purpose.
const freefallCommit = "5a7c114466317405913871e296779a846a07789e"

// freefallProvider is a var, not a const, only so a test can point it at Freefall's own
// no-key, no-network demo model ("fake:demo") instead of Gemini.
var freefallProvider = "gemini:gemini-3.1-flash"
const freefallZipURL = "https://github.com/virajverse/freefall/archive/" + freefallCommit + ".zip"

func freefallSrcDir() string {
	d, err := os.UserConfigDir()
	if err != nil {
		d = os.TempDir()
	}
	return filepath.Join(d, "Altheon", "freefall-src")
}

// pythonPath finds a Python 3.11+ the way vlcPath finds VLC: PATH first, then the usual
// install spots, since "Add python.exe to PATH" is easy for a new user to miss at install time.
func pythonPath() string {
	for _, name := range []string{"py", "python", "python3"} {
		if p, err := exec.LookPath(name); err == nil {
			return p
		}
	}
	for _, d := range []string{"LocalAppData", "ProgramFiles", "ProgramFiles(x86)"} {
		base := os.Getenv(d)
		if base == "" {
			continue
		}
		matches, _ := filepath.Glob(filepath.Join(base, "Programs", "Python", "Python3*", "python.exe"))
		more, _ := filepath.Glob(filepath.Join(base, "Python3*", "python.exe"))
		for _, p := range append(matches, more...) {
			if _, err := os.Stat(p); err == nil {
				return p
			}
		}
	}
	return ""
}

// freefallReady reports whether Python is there at all; it does not check whether Freefall
// itself is installed yet, since that check needs a slow subprocess call and Settings asks
// this on every page load. runFreefall installs Freefall itself on first real use instead.
func freefallReady() bool { return pythonPath() != "" }

func freefallImportable(py string) bool {
	c := exec.Command(py, "-c", "import freefall")
	quiet(c)
	return c.Run() == nil
}

// ensureFreefallInstalled downloads the pinned source zip straight from GitHub (plain
// HTTPS, nothing special) and installs it with the user's own pip, the first time it's
// needed. Later calls are a fast no-op once `import freefall` already succeeds.
func ensureFreefallInstalled(py string) error {
	if freefallImportable(py) {
		return nil
	}
	dir := freefallSrcDir()
	extracted := filepath.Join(dir, "freefall-"+freefallCommit)
	if _, err := os.Stat(extracted); err != nil {
		if err := os.MkdirAll(dir, 0o700); err != nil {
			return errors.New("couldn't make a folder for it: " + err.Error())
		}
		zipPath := filepath.Join(dir, "src.zip")
		if err := downloadFile(freefallZipURL, zipPath); err != nil {
			return errors.New("couldn't download it: " + err.Error())
		}
		if err := unzip(zipPath, dir); err != nil {
			os.Remove(zipPath)
			return errors.New("couldn't unpack it: " + err.Error())
		}
		os.Remove(zipPath)
	}
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Minute)
	defer cancel()
	c := exec.CommandContext(ctx, py, "-m", "pip", "install", "--user", "--upgrade", extracted)
	quiet(c)
	var out bytes.Buffer
	c.Stdout, c.Stderr = &out, &out
	if err := c.Run(); err != nil {
		msg := strings.TrimSpace(out.String())
		if len(msg) > 400 {
			msg = msg[len(msg)-400:]
		}
		return errors.New("pip could not install it: " + msg)
	}
	return nil
}

func downloadFile(url, dest string) error {
	resp, err := http.Get(url)
	if err != nil {
		return err
	}
	defer resp.Body.Close()
	if resp.StatusCode != 200 {
		return errors.New(resp.Status)
	}
	f, err := os.Create(dest)
	if err != nil {
		return err
	}
	defer f.Close()
	_, err = io.Copy(f, resp.Body)
	return err
}

func unzip(src, destDir string) error {
	r, err := zip.OpenReader(src)
	if err != nil {
		return err
	}
	defer r.Close()
	for _, f := range r.File {
		path := filepath.Join(destDir, f.Name)
		if !strings.HasPrefix(path, filepath.Clean(destDir)+string(os.PathSeparator)) {
			continue // zip-slip guard
		}
		if f.FileInfo().IsDir() {
			os.MkdirAll(path, 0o755)
			continue
		}
		os.MkdirAll(filepath.Dir(path), 0o755)
		rc, err := f.Open()
		if err != nil {
			return err
		}
		out, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o644)
		if err != nil {
			rc.Close()
			return err
		}
		_, err = io.Copy(out, rc)
		out.Close()
		rc.Close()
		if err != nil {
			return err
		}
	}
	return nil
}

// runFreefall asks the Freefall helper to carry out task in plain words. live controls
// whether it may actually act (--live --yes-live) or only plan and describe (dry-run,
// Freefall's own default). It always runs with stdin closed, which is what makes every one
// of Freefall's own send/delete/pay/credential confirmations come back "no" instead of
// hanging: there is no terminal for Altheon to type "yes" into, by design (see the doc
// comment at the top of this file).
func runFreefall(task string, live bool) (string, error) {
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
	args := []string{"-m", "freefall", "run",
		"--provider", freefallProvider,
		"--decider", "local",
		"--text", task,
		"--quiet",
	}
	if live {
		args = append(args, "--live", "--yes-live")
	}
	ctx, cancel := context.WithTimeout(context.Background(), 3*time.Minute)
	defer cancel()
	c := exec.CommandContext(ctx, py, args...)
	c.Env = append(os.Environ(), "GEMINI_API_KEY="+key, "PYTHONIOENCODING=utf-8")
	c.Stdin = nil // closed: see the doc comment above
	quiet(c)
	var out bytes.Buffer
	c.Stdout, c.Stderr = &out, &out
	err := c.Run()
	txt := strings.TrimSpace(out.String())
	if ctx.Err() == context.DeadlineExceeded {
		return "", errors.New("that took too long and was stopped after 3 minutes")
	}
	if err != nil && txt == "" {
		return "", errors.New("the Freefall helper didn't run: " + err.Error())
	}
	if txt == "" {
		txt = "Done, nothing to report."
	}
	return txt, nil
}
