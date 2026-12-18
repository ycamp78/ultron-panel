// remote.go — the phone remote: a small page, served on the home Wi-Fi only while the user
// has switched it on, with a touchpad, keyboard and shortcut buttons for this computer.
// Safety: off by default; a PIN (six digits, shown only in Altheon's own Settings) is needed
// once per phone; five wrong PINs lock it for five minutes; only home-network addresses are
// served; the page address must be an IP address (so a web page on the internet cannot
// reach it through a name that points to this computer); and the Settings switch
// "control the computer" must be on. The connection is plain http: anyone who can listen to
// your Wi-Fi could read what is typed, so do not type passwords through it.
package main

import (
	"crypto/rand"
	"crypto/subtle"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"math/big"
	"net"
	"net/http"
	"strings"
	"sync"
	"time"
)

var remoteListen = ":47616"

var rem struct {
	mu       sync.Mutex
	srv      *http.Server
	ln       net.Listener
	sess     map[string]time.Time
	fails    int
	lockTill time.Time
}

func newPIN() string {
	n, _ := rand.Int(rand.Reader, big.NewInt(1000000))
	return fmt.Sprintf("%06d", n.Int64())
}

func remoteOn() bool { stMu.Lock(); defer stMu.Unlock(); return st.Set.Remote }

func remoteAddrs() []string {
	var out []string
	ifs, _ := net.Interfaces()
	for _, i := range ifs {
		n := strings.ToLower(i.Name)
		if i.Flags&net.FlagUp == 0 || i.Flags&net.FlagLoopback != 0 || strings.Contains(n, "vethernet") || strings.Contains(n, "virtual") || strings.Contains(n, "vmware") || strings.Contains(n, "docker") {
			continue
		}
		as, _ := i.Addrs()
		for _, a := range as {
			if p, ok := a.(*net.IPNet); ok && p.IP.To4() != nil && isLAN(p.IP) {
				out = append(out, "http://"+p.IP.String()+remoteListen)
			}
		}
	}
	return out
}

// starts or stops the phone page to match the setting
func remoteSync() error {
	rem.mu.Lock()
	defer rem.mu.Unlock()
	if !remoteOn() {
		if rem.srv != nil {
			rem.srv.Close()
			rem.srv, rem.ln = nil, nil
		}
		rem.sess = nil
		return nil
	}
	if rem.srv != nil {
		return nil
	}
	ln, err := net.Listen("tcp4", remoteListen)
	if err != nil {
		return errors.New("The phone remote could not start: another program uses its port (47616).")
	}
	m := http.NewServeMux()
	m.HandleFunc("/", remGate(hRemPage))
	m.HandleFunc("/r/login", remGate(hRemLogin))
	m.HandleFunc("/r/act", remGate(hRemAct))
	rem.srv = &http.Server{Handler: m, ReadHeaderTimeout: 5 * time.Second, ReadTimeout: 10 * time.Second, WriteTimeout: 10 * time.Second}
	rem.ln, rem.sess = ln, map[string]time.Time{}
	go rem.srv.Serve(ln)
	return nil
}

// home network only, and the address in the browser must be an IP number
func remGate(h http.HandlerFunc) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		ra, _, _ := net.SplitHostPort(r.RemoteAddr)
		hn, _, err := net.SplitHostPort(r.Host)
		if ip := net.ParseIP(ra); ip == nil || !isLAN(ip) || err != nil || net.ParseIP(hn) == nil {
			http.Error(w, "forbidden", 403)
			return
		}
		w.Header().Set("Cache-Control", "no-store")
		w.Header().Set("X-Frame-Options", "DENY")
		w.Header().Set("Referrer-Policy", "no-referrer")
		r.Body = http.MaxBytesReader(w, r.Body, 8<<10)
		h(w, r)
	}
}

func hRemPage(w http.ResponseWriter, r *http.Request) {
	if r.URL.Path != "/" {
		http.NotFound(w, r)
		return
	}
	b, _ := web.ReadFile("web/remote.html")
	w.Header().Set("Content-Type", "text/html; charset=utf-8")
	w.Header().Set("Content-Security-Policy", "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'")
	w.Write(b)
}

func remAuthed(r *http.Request) bool {
	c, err := r.Cookie("altr")
	if err != nil {
		return false
	}
	rem.mu.Lock()
	defer rem.mu.Unlock()
	t, ok := rem.sess[c.Value]
	if ok && time.Now().After(t) {
		delete(rem.sess, c.Value)
		return false
	}
	return ok
}

func hRemLogin(w http.ResponseWriter, r *http.Request) {
	if r.Method != "POST" || r.Header.Get("X-Alt-R") != "1" {
		http.Error(w, "forbidden", 403)
		return
	}
	var in struct {
		PIN string `json:"pin"`
	}
	json.NewDecoder(r.Body).Decode(&in)
	rem.mu.Lock()
	if time.Now().Before(rem.lockTill) {
		rem.mu.Unlock()
		reply(w, obj{"error": "Too many wrong PINs. Wait five minutes."})
		return
	}
	stMu.Lock()
	pin := st.Set.RemotePIN
	stMu.Unlock()
	if pin == "" || subtle.ConstantTimeCompare([]byte(strings.TrimSpace(in.PIN)), []byte(pin)) != 1 {
		if rem.fails++; rem.fails >= 5 {
			rem.fails, rem.lockTill = 0, time.Now().Add(5*time.Minute)
		}
		rem.mu.Unlock()
		reply(w, obj{"error": "Wrong PIN."})
		return
	}
	rem.fails = 0
	b := make([]byte, 24)
	rand.Read(b)
	tok := hex.EncodeToString(b)
	if len(rem.sess) >= 8 { // the oldest goes
		var old string
		var ot time.Time
		for k, t := range rem.sess {
			if old == "" || t.Before(ot) {
				old, ot = k, t
			}
		}
		delete(rem.sess, old)
	}
	if rem.sess == nil {
		rem.sess = map[string]time.Time{}
	}
	rem.sess[tok] = time.Now().Add(8 * time.Hour)
	rem.mu.Unlock()
	http.SetCookie(w, &http.Cookie{Name: "altr", Value: tok, Path: "/", HttpOnly: true, SameSite: http.SameSiteStrictMode, MaxAge: 8 * 3600})
	reply(w, obj{"ok": true})
}

func clampI(v, lim int) int {
	if v > lim {
		return lim
	}
	if v < -lim {
		return -lim
	}
	return v
}

func hRemAct(w http.ResponseWriter, r *http.Request) {
	if r.Method != "POST" || r.Header.Get("X-Alt-R") != "1" || !remAuthed(r) {
		http.Error(w, "forbidden", 403)
		return
	}
	if !current().Control {
		reply(w, obj{"error": "On the computer: Settings, turn on \"Let me control the computer\"."})
		return
	}
	var in struct {
		T      string `json:"t"`
		B      string `json:"b"`
		Double bool   `json:"double"`
		S      string `json:"s"`
		K      string `json:"k"`
		A      string `json:"a"`
		App    string `json:"app"`
	}
	var raw map[string]any
	json.NewDecoder(r.Body).Decode(&raw)
	jb, _ := json.Marshal(raw)
	json.Unmarshal(jb, &in)
	num := func(k string) int { f, _ := raw[k].(float64); return int(f) }
	switch in.T {
	case "move":
		pcMouse(1, int32(clampI(num("dx"), 300)), int32(clampI(num("dy"), 300)), 0)
	case "click":
		f := map[string][2]uint32{"left": {2, 4}, "right": {8, 0x10}, "middle": {0x20, 0x40}}[in.B]
		if f[0] == 0 {
			reply(w, obj{"error": "bad button"})
			return
		}
		for i := 0; i < map[bool]int{false: 1, true: 2}[in.Double]; i++ {
			pcMouse(f[0], 0, 0, 0)
			pcMouse(f[1], 0, 0, 0)
		}
	case "scroll":
		pcMouse(0x800, 0, 0, int32(clampI(num("d"), 20)*120))
	case "text":
		if n := len([]rune(in.S)); n == 0 || n > 200 {
			reply(w, obj{"error": "Up to 200 characters at a time."})
			return
		}
		pcSendText(in.S)
	case "key":
		if err := pcChord(in.K); err != nil {
			reply(w, obj{"error": err.Error()})
			return
		}
	case "do":
		if in.A == "close_app" {
			reply(w, obj{"msg": pcDo("close_app", in.App)})
			return
		}
		ok := map[string]bool{"lock": true, "sleep": true, "shutdown": true, "restart": true, "cancel_shutdown": true, "screenshot": true, "show_desktop": true, "switch_window": true}
		if !ok[in.A] {
			reply(w, obj{"error": "unknown action"})
			return
		}
		reply(w, obj{"msg": pcDo(in.A, "")})
		return
	case "open":
		reply(w, obj{"msg": openApp(clean(in.App, 60))})
		return
	default:
		reply(w, obj{"error": "unknown"})
		return
	}
	reply(w, obj{"ok": true})
}

// Altheon's own Settings: status, switch on/off, new PIN
func hRemoteSettings(w http.ResponseWriter, r *http.Request) {
	var in struct {
		On     *bool `json:"on"`
		NewPIN bool  `json:"newPin"`
	}
	json.NewDecoder(r.Body).Decode(&in)
	stMu.Lock()
	if in.On != nil {
		st.Set.Remote = *in.On
		if *in.On && st.Set.RemotePIN == "" {
			st.Set.RemotePIN = newPIN()
		}
	}
	if in.NewPIN {
		st.Set.RemotePIN = newPIN()
	}
	saveStore()
	stMu.Unlock()
	if in.NewPIN { // everyone has to sign in again
		rem.mu.Lock()
		rem.sess = map[string]time.Time{}
		rem.mu.Unlock()
	}
	if err := remoteSync(); err != nil {
		stMu.Lock()
		st.Set.Remote = false
		saveStore()
		stMu.Unlock()
		fail(w, err)
		return
	}
	on := remoteOn()
	o := obj{"on": on}
	if on {
		stMu.Lock()
		o["pin"], o["urls"] = st.Set.RemotePIN, remoteAddrs()
		stMu.Unlock()
	}
	reply(w, o)
}
