package main

import (
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

func TestFrigateSetupFiles(t *testing.T) {
	dir := t.TempDir()
	frigateDirOverride = dir
	defer func() { frigateDirOverride = "" }()
	stMu.Lock()
	st.Cams = []camera{
		{ID: "1", Name: "Front Door!", Kind: "rtsp", URL: "rtsp://192.168.1.7:554/stream1", User: "admin", Pass: "p@ss:w/o$rd'"},
		{ID: "2", Name: "Front Door!", Kind: "rtsp", URL: "rtsp://192.168.1.8/live"},
		{ID: "3", Name: "Garage page", Kind: "page", URL: "http://192.168.1.9/"},
		{ID: "4", Name: "Bad", Kind: "rtsp", URL: "http://evil/x"},
	}
	stMu.Unlock()
	d, used, skipped, notes, err := writeFrigateSetup()
	if err != nil || d != dir || len(used) != 2 || used[0] != "front_door" || used[1] == used[0] || len(skipped) != 2 || len(notes) != 0 {
		t.Fatal(d, used, skipped, notes, err)
	}
	rd := func(n string) string { b, _ := os.ReadFile(filepath.Join(dir, n)); return string(b) }
	cfg, comp := rd("config/config.yml"), rd("docker-compose.yml")
	// the password lives only in the compose file, encoded; the settings file holds a placeholder
	if strings.Contains(cfg, "p%40ss") || !strings.Contains(cfg, "admin:{FRIGATE_CAM1_PASSWORD}@192.168.1.7:554/stream1") {
		t.Fatal(cfg)
	}
	if !strings.Contains(comp, `FRIGATE_CAM1_PASSWORD: 'p%40ss%3Aw%2Fo%24rd%27'`) || !strings.Contains(comp, `127.0.0.1:5000:5000`) || strings.Contains(comp, `- "5000:5000"`) || strings.Contains(comp, "privileged") {
		t.Fatal(comp)
	}
	if !strings.Contains(cfg, "face_recognition:\n  enabled: true") || !strings.Contains(cfg, "mqtt:\n  enabled: false") {
		t.Fatal(cfg)
	}
	if !strings.Contains(rd("Start Frigate.bat"), "docker compose up -d") || !strings.Contains(rd("Start Frigate.bat"), "\r\n") {
		t.Fatal("bat")
	}
	// a second run never overwrites a file the user may have edited
	os.WriteFile(filepath.Join(dir, "config", "config.yml"), []byte("# mine\n"), 0o600)
	_, _, _, notes, err = writeFrigateSetup()
	if err != nil || len(notes) != 2 || rd("config/config.yml") != "# mine\n" || !strings.Contains(rd("config/config.new.yml"), "cameras:") {
		t.Fatal(notes, err)
	}
	// no cameras: still valid
	stMu.Lock()
	st.Cams = nil
	stMu.Unlock()
	_, cf, u2, _ := frigateFiles(nil)
	if len(u2) != 0 || !strings.Contains(cf, "cameras: {}") {
		t.Fatal(cf)
	}
	// real YAML parsers agree (only when python3 with PyYAML is here)
	if py, err := exec.LookPath("python3"); err == nil {
		for _, f := range []string{filepath.Join(dir, "docker-compose.yml"), filepath.Join(dir, "config", "config.new.yml")} {
			out, err := exec.Command(py, "-I", "-c", "import sys,yaml;d=yaml.safe_load(open(sys.argv[1]));assert d", f).CombinedOutput()
			if err != nil && !strings.Contains(string(out), "No module named") {
				t.Fatal(f, string(out))
			}
		}
	}
	stMu.Lock()
	st.Cams = nil
	stMu.Unlock()
}
