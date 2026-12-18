// firetv.go — Amazon Fire TV Stick and Fire TV Cube. Amazon has no remote-control
// service for other programs, only Android's own debug bridge ("adb") that Fire TV
// offers once the user turns on ADB debugging and approves this computer on the TV.
// adb is Google's free helper (platform-tools); it is looked for next to Altheon.exe
// and in the program path. Only an address on the home network is contacted, and only
// fixed commands are sent: no free text ever reaches the device's shell.
package main

import (
	"context"
	"encoding/json"
	"errors"
	"net"
	"net/http"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"time"
)

var adbOverride string

func adbPath() string {
	if adbOverride != "" {
		return adbOverride
	}
	if p, err := exec.LookPath("adb"); err == nil {
		return p
	}
	e, _ := os.Executable()
	for _, p := range []string{filepath.Join(filepath.Dir(e), "adb.exe"), filepath.Join(filepath.Dir(e), "platform-tools", "adb.exe"), filepath.Join(os.Getenv("LOCALAPPDATA"), `Android\Sdk\platform-tools\adb.exe`), `C:\platform-tools\adb.exe`} {
		if _, err := os.Stat(p); err == nil {
			return p
		}
	}
	return ""
}

func fireIP() string { stMu.Lock(); defer stMu.Unlock(); return st.Set.Fire }

var errNoAdb = errors.New("Fire TV and Android projectors need one free helper from Google: download \"SDK Platform-Tools for Windows\" (search that name, developer.android.com), unzip it, and put the folder named platform-tools next to Altheon.exe.")

func adb(args ...string) (string, error) {
	p := adbPath()
	if p == "" {
		return "", errNoAdb
	}
	ctx, cancel := context.WithTimeout(context.Background(), 12*time.Second)
	defer cancel()
	c := exec.CommandContext(ctx, p, args...)
	quiet(c)
	b, err := c.CombinedOutput()
	if len(b) > 4000 {
		b = b[:4000]
	}
	return strings.TrimSpace(string(b)), err
}

func fireTarget(ip string) string { return net.JoinHostPort(ip, "5555") }

// connects (the first time the TV shows an "Allow USB debugging?" question) and runs one shell command
func fireShell(ip string, cmd ...string) (string, error) {
	if adbPath() == "" {
		return "", errNoAdb
	}
	out, _ := adb("connect", fireTarget(ip))
	lo := strings.ToLower(out)
	if strings.Contains(lo, "unauthorized") || strings.Contains(lo, "authenticat") {
		return "", errors.New("The Fire TV is waiting for you: on the TV choose Allow (tick \"Always allow from this computer\"), then ask again.")
	}
	if strings.Contains(lo, "refused") || strings.Contains(lo, "failed") || strings.Contains(lo, "cannot") || strings.Contains(lo, "timed out") {
		return "", errors.New("The Fire TV does not answer. Is it on, on the same Wi-Fi, and is Settings > My Fire TV > Developer options > ADB debugging turned on? (Developer options appears after pressing Select 7 times on Settings > My Fire TV > About > the device name.)")
	}
	res, err := adb(append([]string{"-s", fireTarget(ip), "shell"}, cmd...)...)
	lo = strings.ToLower(res)
	if strings.Contains(lo, "unauthorized") {
		return "", errors.New("The Fire TV is waiting for you: on the TV choose Allow (tick \"Always allow from this computer\"), then ask again.")
	}
	if err != nil {
		return res, errors.New("The Fire TV did not accept that: " + firstLine(res))
	}
	return res, nil
}

func firstLine(s string) string {
	if i := strings.IndexByte(s, '\n'); i >= 0 {
		s = s[:i]
	}
	if len(s) > 120 {
		s = s[:120]
	}
	return s
}

var fireKeys = map[string]string{"home": "KEYCODE_HOME", "back": "KEYCODE_BACK", "play": "KEYCODE_MEDIA_PLAY_PAUSE", "pause": "KEYCODE_MEDIA_PLAY_PAUSE",
	"select": "KEYCODE_DPAD_CENTER", "ok": "KEYCODE_DPAD_CENTER", "up": "KEYCODE_DPAD_UP", "down": "KEYCODE_DPAD_DOWN", "left": "KEYCODE_DPAD_LEFT", "right": "KEYCODE_DPAD_RIGHT",
	"forward": "KEYCODE_MEDIA_FAST_FORWARD", "rewind": "KEYCODE_MEDIA_REWIND", "menu": "KEYCODE_MENU", "input": "KEYCODE_TV_INPUT",
	"volume_up": "KEYCODE_VOLUME_UP", "volume_down": "KEYCODE_VOLUME_DOWN", "mute": "KEYCODE_VOLUME_MUTE", "power_off": "KEYCODE_SLEEP", "power_on": "KEYCODE_WAKEUP"}

// the usual channels; the names are what people say
var fireApps = map[string]string{"netflix": "com.netflix.ninja", "youtube": "com.amazon.firetv.youtube", "prime video": "com.amazon.avod", "prime": "com.amazon.avod", "amazon prime": "com.amazon.avod",
	"disney": "com.disney.disneyplus", "disney+": "com.disney.disneyplus", "spotify": "com.spotify.tv.android", "plex": "com.plexapp.android", "kodi": "org.xbmc.kodi",
	"hulu": "com.hulu.plus", "apple tv": "com.apple.atve.amazon.appletv", "paramount": "com.cbs.ott", "max": "com.wbd.stream", "twitch": "tv.twitch.android.app", "vlc": "org.videolan.vlc"}

func projIP() string { stMu.Lock(); defer stMu.Unlock(); return st.Set.Proj }

func firetv(action, app, query string, times float64) string {
	return androidCtl(fireIP(), "com.amazon.firetv.youtube", "No Fire TV is set up. Settings > TVs.", action, app, query, times)
}

func projector(action, app, query string, times float64) string {
	return androidCtl(projIP(), "com.google.android.youtube.tv", "No Android projector is set up. Settings > TVs.", action, app, query, times)
}

// one Android box or projector, reached through adb
func androidCtl(ip, ytPkg, none, action, app, query string, times float64) string {
	if ip == "" {
		return none
	}
	a := strings.ToLower(strings.TrimSpace(action))
	if k, ok := fireKeys[a]; ok {
		n := int(times)
		if n < 1 {
			n = 1
		}
		if n > 15 {
			n = 15
		}
		for i := 0; i < n; i++ {
			if _, err := fireShell(ip, "input", "keyevent", k); err != nil {
				return err.Error()
			}
		}
		return "Done: " + a + "."
	}
	switch a {
	case "launch":
		w := strings.ToLower(strings.TrimSpace(app))
		pkg := fireApps[w]
		if pkg == "" {
			for n, p := range fireApps {
				if w != "" && (strings.Contains(w, n) || strings.Contains(n, w)) {
					pkg = p
					break
				}
			}
		}
		if pkg == "" {
			return "I only know these channels on Fire TV: Netflix, YouTube, Prime Video, Disney+, Spotify, Plex, Kodi, Hulu, Apple TV, Paramount+, Max, Twitch, VLC."
		}
		out, err := fireShell(ip, "monkey", "-p", pkg, "-c", "android.intent.category.LAUNCHER", "1")
		if err != nil {
			return err.Error()
		}
		if strings.Contains(strings.ToLower(out), "no activities found") {
			return "That channel is not installed on the Fire TV."
		}
		return "Opened " + app + "."
	case "settings":
		if _, err := fireShell(ip, "am", "start", "-a", "android.settings.SETTINGS"); err != nil {
			return err.Error()
		}
		return "Opened the Android settings."
	case "youtube":
		id := youtubeID(query)
		if id == "" {
			return "I need a YouTube link (or its 11-letter id)."
		}
		if _, err := fireShell(ip, "am", "start", "-a", "android.intent.action.VIEW", "-d", "'https://www.youtube.com/watch?v="+id+"'", ytPkg); err != nil {
			return err.Error()
		}
		return "Sent that YouTube video to the TV."
	case "search":
		q := strings.TrimSpace(query)
		if q == "" || len(q) > 100 {
			return "What should I search for?"
		}
		if _, err := fireShell(ip, "am", "start", "-a", "android.intent.action.VIEW", "-d", "'https://www.youtube.com/results?search_query="+url.QueryEscape(q)+"'", ytPkg); err != nil {
			return err.Error()
		}
		return "YouTube's search for \"" + q + "\" is on the TV. The user picks with the remote."
	}
	return "Unknown action."
}

// {ip:"..."} saves (checked by connecting); {ip:""} forgets
func hFire(w http.ResponseWriter, r *http.Request) { hAndroid(w, r, false) }
func hProj(w http.ResponseWriter, r *http.Request) { hAndroid(w, r, true) }

func hAndroid(w http.ResponseWriter, r *http.Request, proj bool) {
	get := fireIP
	set := func(ip string) { st.Set.Fire = ip }
	if proj {
		get = projIP
		set = func(ip string) { st.Set.Proj = ip }
	}
	var in struct {
		IP *string `json:"ip"`
	}
	json.NewDecoder(r.Body).Decode(&in)
	if in.IP == nil {
		reply(w, obj{"ip": get(), "adb": adbPath() != ""})
		return
	}
	if strings.TrimSpace(*in.IP) == "" {
		stMu.Lock()
		set("")
		saveStore()
		stMu.Unlock()
		reply(w, obj{"ip": ""})
		return
	}
	ip, err := rokuAddr(*in.IP)
	if err != nil {
		fail(w, err)
		return
	}
	if _, err := fireShell(ip, "echo", "ok"); err != nil {
		if errors.Is(err, errNoAdb) || strings.Contains(err.Error(), "waiting for you") {
			stMu.Lock() // saved anyway: the helper or the TV's question is what is missing
			set(ip)
			saveStore()
			stMu.Unlock()
		}
		fail(w, err)
		return
	}
	stMu.Lock()
	set(ip)
	saveStore()
	stMu.Unlock()
	reply(w, obj{"ip": ip})
}

func androidProps() obj {
	acts := []string{"home", "back", "play", "pause", "select", "up", "down", "left", "right", "forward", "rewind", "menu", "input", "volume_up", "volume_down", "mute", "power_off", "power_on", "launch", "youtube", "search", "settings"}
	return obj{"action": obj{"type": "string", "enum": acts}, "app": str("channel name for launch"), "query": str("search words or YouTube link"), "times": obj{"type": "number", "description": "repeat a button, 1-15"}}
}

func fireTools() []obj {
	var t []obj
	if fireIP() != "" {
		t = append(t, fn("firetv", "Control the user's Amazon Fire TV Stick or Fire TV Cube: remote buttons, open a channel (launch, app = name like Netflix), start a YouTube link (youtube, query = link), YouTube search (search). It cannot send this computer's video or sound to the TV. Volume and power only work if the TV answers the Fire TV.", []string{"action"}, androidProps()))
	}
	if projIP() != "" {
		t = append(t, fn("projector", "Control the user's Android projector: remote buttons, input (HDMI source key), volume, open a channel (launch), YouTube link or search, Android settings. It cannot send this computer's video to the projector. Power off puts it to sleep; a fully off projector cannot be switched on.", []string{"action"}, androidProps()))
	}
	return t
}

func runFireTool(name string, a map[string]any) (string, bool) {
	if name != "firetv" && name != "projector" {
		return "", false
	}
	if !current().Control {
		return "Not allowed in Settings.", true
	}
	if name == "projector" {
		return projector(text(a, "action"), text(a, "app"), text(a, "query"), num(a, "times")), true
	}
	return firetv(text(a, "action"), text(a, "app"), text(a, "query"), num(a, "times")), true
}
