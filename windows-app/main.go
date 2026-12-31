// Altheon for Windows. One program: it serves the window's page on this computer
// only (127.0.0.1), talks to Gemini and xiaozhi, and does things on the PC.
package main

import (
	"bytes"
	"crypto/rand"
	"embed"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/http"
	"os"
	"strings"
	"sync"
	"time"
)

//go:embed web/index.html web/mercuvane.html web/guide web/remote.html web/vr.html web/mp web/vr
var web embed.FS

const port = "47615" // fixed: Windows remembers the microphone permission for this address

var version = "dev"
var token string

// --- messages to the window -------------------------------------------------
var (
	evMu    sync.Mutex
	evSubs  = map[chan []byte]bool{}
	evEver  bool
	evEmpty time.Time
)

func emit(kind string, v any) {
	b, _ := json.Marshal(map[string]any{"kind": kind, "data": v})
	evMu.Lock()
	defer evMu.Unlock()
	for c := range evSubs {
		select {
		case c <- b:
		default:
		}
	}
}
func windowOpen() bool { evMu.Lock(); defer evMu.Unlock(); return len(evSubs) > 0 }

func hEvents(w http.ResponseWriter, r *http.Request) {
	w.Header().Set("Content-Type", "text/event-stream")
	f := w.(http.Flusher)
	c := make(chan []byte, 32)
	evMu.Lock()
	evSubs[c], evEver = true, true
	evMu.Unlock()
	defer func() {
		evMu.Lock()
		delete(evSubs, c)
		evEmpty = time.Now()
		evMu.Unlock()
	}()
	fmt.Fprint(w, ": hello\n\n")
	f.Flush()
	t := time.NewTicker(15 * time.Second)
	defer t.Stop()
	for {
		select {
		case b := <-c:
			fmt.Fprintf(w, "data: %s\n\n", b)
		case <-t.C:
			fmt.Fprint(w, ": \n\n")
		case <-r.Context().Done():
			return
		}
		f.Flush()
	}
}

// The program ends when its window has been closed for a while.
func watchWindow() {
	start := time.Now()
	for {
		time.Sleep(time.Second)
		evMu.Lock()
		gone := len(evSubs) == 0 && ((evEver && time.Since(evEmpty) > 8*time.Second) || (!evEver && time.Since(start) > 3*time.Minute))
		evMu.Unlock()
		if gone {
			os.Exit(0)
		}
	}
}

// --- web server -----------------------------------------------------------------
// Other web pages must not reach this: right host name, and the secret that only
// our own page knows.
func guard(h http.HandlerFunc) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if !hostOK(r) || (r.Header.Get("X-Altheon") != token && r.URL.Query().Get("t") != token) {
			http.Error(w, "forbidden", 403)
			return
		}
		w.Header().Set("Cache-Control", "no-store")
		r.Body = http.MaxBytesReader(w, r.Body, 12<<20)
		h(w, r)
	}
}
func hostOK(r *http.Request) bool {
	o := r.Header.Get("Origin")
	return (r.Host == "localhost:"+port || r.Host == "127.0.0.1:"+port) && (o == "" || o == "http://localhost:"+port || o == "http://127.0.0.1:"+port)
}
func reply(w http.ResponseWriter, v any) {
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(v)
}
func fail(w http.ResponseWriter, err error) { reply(w, map[string]any{"error": err.Error()}) }

func hPage(w http.ResponseWriter, r *http.Request) {
	if !hostOK(r) || r.URL.Path != "/" {
		http.NotFound(w, r)
		return
	}
	b, _ := web.ReadFile("web/index.html")
	b = bytes.Replace(b, []byte("%TOKEN%"), []byte(token), 1)
	b = bytes.Replace(b, []byte("%VERSION%"), []byte(version), 1)
	w.Header().Set("Content-Type", "text/html; charset=utf-8")
	w.Header().Set("Cache-Control", "no-store")
	w.Header().Set("X-Frame-Options", "DENY")
	w.Header().Set("Content-Security-Policy", "default-src 'none'; script-src 'unsafe-inline' blob:; worker-src blob:; style-src 'unsafe-inline'; connect-src 'self' ws://localhost:"+port+" ws://127.0.0.1:"+port+"; media-src blob: mediastream:; img-src 'self' data: blob:; frame-src 'self'; frame-ancestors 'none'")
	w.Write(b)
}

func main() {
	url := "http://localhost:" + port + "/"
	// Already running? Then only show its window again.
	if c := (&http.Client{Timeout: time.Second}); len(os.Args) < 2 || os.Args[1] != "--server" {
		if r, err := c.Get(url + "ping"); err == nil {
			b, _ := io.ReadAll(io.LimitReader(r.Body, 32))
			r.Body.Close()
			if strings.HasPrefix(string(b), "altheon") {
				openWindow(url)
				return
			}
		}
	}
	b := make([]byte, 16)
	rand.Read(b)
	token = hex.EncodeToString(b)
	loadStore()
	loadJarvis()
	loadEyes()
	speedStart()
	go awakeLoop()
	m := http.NewServeMux()
	m.HandleFunc("/", hPage)
	m.HandleFunc("/ping", func(w http.ResponseWriter, r *http.Request) { fmt.Fprint(w, "altheon "+version) })
	m.HandleFunc("/api/events", guard(hEvents))
	m.HandleFunc("/mp/", hFaceLib)
	m.HandleFunc("/api/settings", guard(hSettings))
	m.HandleFunc("/api/photo", guard(hPhoto))
	m.HandleFunc("/api/panelphoto", guard(hPanelPhoto))
	m.HandleFunc("/api/vr", guard(hVRSettings))
	m.HandleFunc("/api/hear", guard(hHear))
	m.HandleFunc("/api/chat", guard(hChat))
	m.HandleFunc("/api/speak", guard(hSpeak))
	m.HandleFunc("/api/new", guard(func(w http.ResponseWriter, r *http.Request) { forgetChat(); reply(w, "ok") }))
	m.HandleFunc("/api/xz/link", guard(hXzLink))
	m.HandleFunc("/api/xz/ws", guard(hXzWS))
	m.HandleFunc("/api/scan", guard(hScan))
	m.HandleFunc("/api/cams", guard(hCams))
	m.HandleFunc("/api/names", guard(hNames))
	m.HandleFunc("/api/popup", guard(hPopup))
	m.HandleFunc("/api/onvif", guard(hOnvif))
	m.HandleFunc("/api/cam/frame", guard(hCamFrame))
	m.HandleFunc("/api/cam/stream", guard(hCamStream))
	m.HandleFunc("/view/camera", guard(hCamPage))
	m.HandleFunc("/api/home", guard(hHome))
	m.HandleFunc("/api/roku", guard(hRoku))
	m.HandleFunc("/api/fire", guard(hFire))
	m.HandleFunc("/api/projector", guard(hProj))
	m.HandleFunc("/api/tv", guard(hTV))
	m.HandleFunc("/api/device/action", guard(hDeviceAction))
	m.HandleFunc("/api/bt", guard(hBT))
	m.HandleFunc("/api/frigate", guard(hFrigate))
	m.HandleFunc("/api/frigate/setup", guard(hFrigateSetup))
	m.HandleFunc("/api/remote", guard(hRemoteSettings))
	m.HandleFunc("/api/local/status", guard(hLocalStatus))
	m.HandleFunc("/api/local/pull", guard(hLocalPull))
	m.HandleFunc("/api/cals", guard(hCals))
	m.HandleFunc("/api/spotify", guard(hSpotConnect))
	m.HandleFunc("/api/blink/login", guard(hBlinkLogin))
	m.HandleFunc("/api/blink/verify", guard(hBlinkVerify))
	m.HandleFunc("/api/blink/logout", guard(hBlinkLogout))
	m.HandleFunc("/api/blink/status", guard(hBlinkStatus))
	m.HandleFunc("/api/blink/cameras", guard(hBlinkCameras))
	m.HandleFunc("/api/blink/add", guard(hBlinkAdd))
	m.HandleFunc("/api/tuya/link", guard(hTuyaLink))
	m.HandleFunc("/api/tuya/status", guard(hTuyaStatusAccount))
	m.HandleFunc("/api/tuya/devices", guard(hTuyaDevices))
	m.HandleFunc("/api/tuya/add", guard(hTuyaAdd))
	m.HandleFunc("/api/tuya/remove", guard(hTuyaRemove))
	m.HandleFunc("/api/tuya/list", guard(hTuyaList))
	m.HandleFunc("/api/tuya/heater/status", guard(hTuyaStatus))
	m.HandleFunc("/api/tuya/heater/set", guard(hTuyaSet))
	m.HandleFunc("/spotify/callback", hSpotCallback)
	m.HandleFunc("/mercuvane", guard(hMercuvane))
	m.HandleFunc("/api/grok/test", guard(hGrokTest))
	m.HandleFunc("/api/awake", guard(hAwake))
	m.HandleFunc("/api/mv/beat", guard(hMvBeat))
	m.HandleFunc("/mercuvane-guide", guard(hMvGuide))
	m.HandleFunc("/api/mv/get", guard(hMvGet))
	m.HandleFunc("/api/mv/news", guard(hMvNews))
	m.HandleFunc("/api/mv/ai", guard(hMvAI))
	m.HandleFunc("/api/mv/state", guard(hMvState))
	m.HandleFunc("/api/jarvispage", guard(hJb))
	m.HandleFunc("/api/jarvispage/chat", guard(hJbChat))
	m.HandleFunc("/api/jarvisday", guard(hJarvisDay))
	m.HandleFunc("/api/greet", guard(hGreet))
	m.HandleFunc("/api/eyes", guard(hEyes))
	m.HandleFunc("/api/whatsapp", guard(hWhatsApp))
	m.HandleFunc("/api/winsetting", guard(hWinSetting))
	m.HandleFunc("/api/stream", guard(hStream))
	m.HandleFunc("/api/speed", guard(hSpeed))
	m.HandleFunc("/api/jarvis", guard(hJarvis))
	m.HandleFunc("/api/join", guard(hJoin))
	m.HandleFunc("/api/addons", guard(hAddons))
	m.HandleFunc("/api/addon/decide", guard(hAddonDecide))
	m.HandleFunc("/addon/", hAddonPage)
	if testLAN == "1" { // test build only
		m.HandleFunc("/api/test/propose", guard(func(w http.ResponseWriter, r *http.Request) {
			var in map[string]any
			json.NewDecoder(r.Body).Decode(&in)
			reply(w, proposeAddon(text(in, "name"), text(in, "desc"), text(in, "html")))
		}))
	}
	l, err := net.Listen("tcp", "127.0.0.1:"+port)
	if err != nil {
		messageBox("Altheon could not start: another program uses port " + port + ". Restart the computer and try again.")
		return
	}
	go runReminders()
	if current().Jarvis {
		go func() { jarvisRefresh(); startJarvis() }()
	}
	go keepJarvis(10 * time.Second)
	go keepOfflineReady()
	go claudeReady()
	go remoteSync()
	go vrSync()
	if len(os.Args) < 2 || os.Args[1] != "--server" {
		go watchWindow()
		go openWindow(url)
	}
	http.Serve(l, m)
}
