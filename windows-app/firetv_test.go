package main

import (
	"net"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestFireTV(t *testing.T) {
	if _, err := os.Stat("/bin/sh"); err != nil {
		t.Skip("needs a shell")
	}
	dir := t.TempDir()
	logf := filepath.Join(dir, "log")
	mode := filepath.Join(dir, "mode")
	script := "#!/bin/sh\necho \"$@\" >> " + logf + "\nm=$(cat " + mode + " 2>/dev/null)\n" +
		"if [ \"$1\" = connect ]; then if [ \"$m\" = off ]; then echo \"failed to connect to $2\"; elif [ \"$m\" = auth ]; then echo \"failed to authenticate to $2\"; else echo \"connected to $2\"; fi; exit 0; fi\n" +
		"case \"$*\" in *monkey*com.plexapp*) echo \"** No activities found\";; *echo*) echo ok;; esac\nexit 0\n"
	fake := filepath.Join(dir, "adb")
	os.WriteFile(fake, []byte(script), 0o755)
	adbOverride = fake
	defer func() { adbOverride = "" }()
	oldLAN := isLAN
	isLAN = func(ip net.IP) bool { return ip.IsLoopback() }
	defer func() { isLAN = oldLAN }()
	st.Set.Control, st.Set.Fire = true, ""
	read := func() string { b, _ := os.ReadFile(logf); os.Remove(logf); return string(b) }

	if len(fireTools()) != 0 || !strings.Contains(firetv("home", "", "", 1), "Settings") {
		t.Fatal("unset")
	}
	if ip, err := rokuAddr("8.8.8.8"); err == nil {
		t.Fatal("public accepted", ip)
	}
	st.Set.Fire = "127.0.0.1"
	if len(fireTools()) != 1 {
		t.Fatal("tool missing")
	}
	if r := firetv("volume_up", "", "", 2); !strings.HasPrefix(r, "Done") || strings.Count(read(), "KEYCODE_VOLUME_UP") != 2 {
		t.Fatal(r)
	}
	if r := firetv("launch", "Netflix", "", 0); !strings.Contains(r, "Opened") || !strings.Contains(read(), "monkey -p com.netflix.ninja") {
		t.Fatal(r)
	}
	if r := firetv("launch", "plex", "", 0); !strings.Contains(r, "not installed") {
		t.Fatal(r)
	}
	if r := firetv("launch", "$(reboot)", "", 0); !strings.Contains(r, "only know") || strings.Contains(read(), "reboot") {
		t.Fatal(r)
	}
	read()
	if r := firetv("youtube", "", "https://youtu.be/dQw4w9WgXcQ", 0); !strings.Contains(r, "Sent") || !strings.Contains(read(), "watch?v=dQw4w9WgXcQ'") {
		t.Fatal(r)
	}
	if r := firetv("youtube", "", "x'; reboot; '", 0); strings.Contains(read(), "reboot") || strings.Contains(r, "Sent") {
		t.Fatal(r)
	}
	if r := firetv("search", "", "cats'; reboot #", 0); !strings.Contains(read(), "search_query=cats%27%3B+reboot+%23'") || !strings.Contains(r, "search") {
		t.Fatal(r)
	}
	os.WriteFile(mode, []byte("auth"), 0o644)
	if r := firetv("home", "", "", 1); !strings.Contains(r, "choose Allow") {
		t.Fatal(r)
	}
	os.WriteFile(mode, []byte("off"), 0o644)
	if r := firetv("home", "", "", 1); !strings.Contains(r, "ADB debugging") {
		t.Fatal(r)
	}
	adbOverride = filepath.Join(dir, "missing")
	adbOverride = ""
	if p := adbPath(); p == "" {
		if r := firetv("home", "", "", 1); !strings.Contains(r, "Platform-Tools") {
			t.Fatal(r)
		}
	}
	// the projector uses the same road with its own address and the standard Android YouTube
	adbOverride = fake
	os.WriteFile(mode, []byte(""), 0o644)
	st.Set.Proj = "127.0.0.1"
	read()
	if r := projector("input", "", "", 1); !strings.HasPrefix(r, "Done") || !strings.Contains(read(), "KEYCODE_TV_INPUT") {
		t.Fatal(r)
	}
	if r := projector("youtube", "", "dQw4w9WgXcQ", 0); !strings.Contains(r, "Sent") || !strings.Contains(read(), "com.google.android.youtube.tv") {
		t.Fatal(r)
	}
	if r := projector("settings", "", "", 0); !strings.Contains(r, "settings") || !strings.Contains(read(), "android.settings.SETTINGS") {
		t.Fatal(r)
	}
	if len(fireTools()) != 1 && len(fireTools()) != 2 {
		t.Fatal("tools")
	}
	st.Set.Proj = ""
	st.Set.Control = false
	if r, _ := runFireTool("firetv", map[string]any{"action": "home"}); r != "Not allowed in Settings." {
		t.Fatal(r)
	}
	st.Set.Control, st.Set.Fire = true, ""
}
