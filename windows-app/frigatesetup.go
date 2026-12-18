// frigatesetup.go — writes the files that install Frigate (the camera program that can put a
// name on a face you taught it) for the user: a Docker Compose file, its settings built from
// the cameras already saved in Altheon, and double-click helpers. It writes only into one
// folder in Documents, never overwrites a settings file the user may have edited, and stores
// camera passwords only inside that folder (Frigate needs them in plain text to log in).
package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"regexp"
	"strings"
)

var frigateDirOverride string

func frigateDir() string {
	if frigateDirOverride != "" {
		return frigateDirOverride
	}
	h, _ := os.UserHomeDir()
	return filepath.Join(h, "Documents", "Altheon Frigate")
}

var nonName = regexp.MustCompile(`[^a-z0-9_]+`)

func camSlug(n string, used map[string]bool, i int) string {
	s := strings.Trim(nonName.ReplaceAllString(strings.ToLower(n), "_"), "_")
	if s == "" {
		s = fmt.Sprintf("camera_%d", i)
	}
	if len(s) > 20 {
		s = s[:20]
	}
	for base, k := s, 2; used[s]; k++ {
		s = fmt.Sprintf("%s_%d", base[:min(len(base), 17)], k)
	}
	used[s] = true
	return s
}

func yq(s string) string { return "'" + strings.ReplaceAll(s, "'", "''") + "'" }

func urlPart(s string) string { return strings.ReplaceAll(url.QueryEscape(s), "+", "%20") }

// the two files; cameras that are not live video streams (pages, still pictures) are listed as skipped
func frigateFiles(cams []camera) (compose, cfg string, used, skipped []string) {
	var cb, env strings.Builder
	slugs := map[string]bool{}
	for i, c := range cams {
		u, err := url.Parse(c.URL)
		if c.Kind != "rtsp" || err != nil || (u.Scheme != "rtsp" && u.Scheme != "rtsps") || u.Host == "" {
			skipped = append(skipped, clean(c.Name, 30))
			continue
		}
		id := camSlug(c.Name, slugs, i+1)
		used = append(used, id)
		auth := ""
		if c.User != "" {
			auth = urlPart(c.User)
			if c.Pass != "" {
				v := fmt.Sprintf("FRIGATE_CAM%d_PASSWORD", len(used))
				auth += ":{" + v + "}"
				fmt.Fprintf(&env, "      %s: %s\n", v, yq(strings.ReplaceAll(urlPart(c.Pass), "$", "$$")))
			}
			auth += "@"
		}
		path := u.Scheme + "://" + auth + u.Host + u.RequestURI()
		fmt.Fprintf(&cb, "  %s:\n    ffmpeg:\n      inputs:\n        - path: %s\n          roles:\n            - detect\n            - record\n    detect:\n      enabled: true\n    objects:\n      track:\n        - person\n        - car\n        - dog\n        - cat\n        - package\n    snapshots:\n      enabled: true\n      retain:\n        default: 7\n", id, yq(path))
	}
	cfg = `# Frigate settings made by Altheon. Edit with Notepad, then run "Restart Frigate.bat".
mqtt:
  enabled: false

cameras:
` + cb.String() + `
# Puts a name on a person's face, but only for faces you add yourself in Frigate's Face Library.
face_recognition:
  enabled: true
  model_size: small
`
	if len(used) == 0 {
		cfg = strings.Replace(cfg, "cameras:\n", "cameras: {}\n# No live video camera was saved in Altheon yet. Add a camera there (Settings, Devices and cameras)\n# or write one here: see docs.frigate.video/configuration/cameras\n", 1)
	}
	compose = `# Docker Compose file made by Altheon. Start it with "Start Frigate.bat".
services:
  frigate:
    container_name: frigate
    restart: unless-stopped
    stop_grace_period: 30s
    image: ghcr.io/blakeblackshear/frigate:stable
    shm_size: "512mb"
    volumes:
      - ./config:/config
      - ./storage:/media/frigate
      - type: tmpfs
        target: /tmp/cache
        tmpfs:
          size: 1000000000
    ports:
      - "127.0.0.1:5000:5000"   # Altheon reads here. Only this computer can reach it (it has no password)
      - "127.0.0.1:8971:8971"   # Frigate's own web page, with a password: https://localhost:8971
    environment:
      TZ: "Europe/Rome"
` + env.String()
	return
}

const frigateStart = `@echo off
cd /d "%~dp0"
docker --version >nul 2>&1
if errorlevel 1 (
  echo Docker is not installed. Install "Docker Desktop" from docker.com, restart the computer, open Docker Desktop once, then run this again.
  pause
  exit /b 1
)
docker info >nul 2>&1
if errorlevel 1 (
  echo Docker Desktop is not running. Open it, wait until it says it is running, then run this again.
  pause
  exit /b 1
)
echo Starting Frigate. The first time it downloads about 2 GB and takes several minutes.
docker compose up -d
if errorlevel 1 (
  echo Something went wrong. Take a photo of this window and show it to Claude.
  pause
  exit /b 1
)
echo.
echo Frigate is starting. In a minute open https://localhost:8971 in your browser (it warns about the certificate: choose Advanced, then Continue).
echo The first password is shown by "Show Frigate password.bat".
pause
`

const frigatePass = `@echo off
cd /d "%~dp0"
echo Look for the lines with "admin" and "password":
docker logs frigate 2>&1 | findstr /i "password user"
pause
`

const frigateStop = `@echo off
cd /d "%~dp0"
docker compose down
pause
`

const frigateRestart = `@echo off
cd /d "%~dp0"
docker compose restart
pause
`

const frigateRead = `FRIGATE FOR ALTHEON
===================
Frigate is a free camera program that runs on this computer. It watches your cameras, spots people, cars and parcels,
and can put a name on a person's face once YOU have added that person's photo. Altheon then tells you what Frigate saw.
Faces and video stay on this computer.

Please: only add people who agree to it, tell your household and visitors that cameras with face recognition are
running, and do not point cameras at the street or neighbours (in the EU, face data is protected by the GDPR).

STEPS
1. Install Docker Desktop (a free program that runs Frigate in its own box):
   a. In your browser go to  docker.com  and choose Download Docker Desktop, then Windows (the AMD64 version for a normal PC).
   b. Open the downloaded file. Keep "Use WSL 2 instead of Hyper-V" ticked. Press OK and wait.
   c. Press "Close and restart" when it finishes. The computer restarts.
   d. After the restart Docker Desktop opens by itself. Accept the agreement. If it asks you to sign in, you can skip that.
      If Windows asks to install or update "WSL", say yes.
   e. Wait until the bottom left of the Docker window says "Engine running" (a green icon). Leave it open or minimised.
   If it says that virtualization is turned off, restart the computer, open its BIOS (often the Delete or F2 key at
   start-up) and switch on "Virtualization" (also called Intel VT-x or AMD-V). Ask a friend if you are unsure.
   Frigate does not officially support Windows; it works through Docker Desktop, using the processor only (no graphics
   card or Coral stick). Expect the computer to work harder while it watches.
2. Double-click "Start Frigate.bat". The first time it downloads about 2 GB.
3. Double-click "Show Frigate password.bat" and copy the password on the line with "admin".
4. Open https://localhost:8971 in your browser. The warning about the certificate is expected: Advanced, Continue.
   Sign in as admin.
5. Frigate menu, Face Library: Add Face. Give a name and upload one clear photo of the person, facing the camera.
   Later, faces it sees appear on the Train tab: tick the right person to teach it more.
6. In Altheon: Settings, Camera recognition, type  localhost:5000  and press Connect.
7. Ask Altheon: "Who was at the door?"

If a camera is missing: add it in Altheon (Settings, Devices and cameras) as a live video camera, then run "Make the
Frigate setup files" again; your edited settings file is never overwritten (a new one is saved next to it as config.new.yml).
Cameras are best set to a medium resolution in their own app (about 1280 x 720 for the "detect" stream).

Other files: "Stop Frigate.bat", "Restart Frigate.bat".
Your cameras' passwords are inside docker-compose.yml in this folder: do not share the folder.
`

// writes the folder; an existing file the user may have edited is never replaced
func writeFrigateSetup() (dir string, used, skipped, notes []string, err error) {
	stMu.Lock()
	cams := append([]camera(nil), st.Cams...)
	stMu.Unlock()
	dir = frigateDir()
	if err = os.MkdirAll(filepath.Join(dir, "config"), 0o755); err != nil {
		return "", nil, nil, nil, errors.New("Could not make the folder in Documents.")
	}
	os.MkdirAll(filepath.Join(dir, "storage"), 0o755)
	compose, cfg, used, skipped := frigateFiles(cams)
	put := func(name, body string, keep bool, mode os.FileMode) error {
		p := filepath.Join(dir, name)
		if _, e := os.Stat(p); e == nil && keep {
			alt := strings.TrimSuffix(p, filepath.Ext(p)) + ".new" + filepath.Ext(p)
			notes = append(notes, name+" already exists, so the new one was saved as "+filepath.Base(alt))
			p = alt
		}
		return os.WriteFile(p, []byte(body), mode)
	}
	crlf := func(s string) string { return strings.ReplaceAll(s, "\n", "\r\n") }
	for _, f := range []struct {
		n, b string
		keep bool
		m    os.FileMode
	}{
		{"docker-compose.yml", compose, true, 0o600}, {filepath.Join("config", "config.yml"), cfg, true, 0o600},
		{"Start Frigate.bat", crlf(frigateStart), false, 0o644}, {"Show Frigate password.bat", crlf(frigatePass), false, 0o644},
		{"Stop Frigate.bat", crlf(frigateStop), false, 0o644}, {"Restart Frigate.bat", crlf(frigateRestart), false, 0o644},
		{"Read me first.txt", crlf(frigateRead), false, 0o644}} {
		if err = put(f.n, f.b, f.keep, f.m); err != nil {
			return "", nil, nil, nil, errors.New("Could not write " + f.n)
		}
	}
	return
}

func hFrigateSetup(w http.ResponseWriter, r *http.Request) {
	var in struct {
		Open bool `json:"open"`
	}
	json.NewDecoder(r.Body).Decode(&in)
	dir, used, skipped, notes, err := writeFrigateSetup()
	if err != nil {
		fail(w, err)
		return
	}
	if in.Open {
		openPath(dir)
	}
	reply(w, obj{"dir": dir, "cameras": used, "skipped": skipped, "notes": notes})
}
