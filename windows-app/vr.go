// vr.go — the VR room: a page for the Meta Quest browser (or any browser), served on the home Wi-Fi only while the
// user has switched it on. WebXR needs https, so this uses a certificate Altheon makes for itself (the browser warns
// once: "not private" - that is expected; choose to continue). Safety is as for the phone remote: off by default,
// the six digit PIN, five wrong PINs lock it for five minutes, only home-network addresses, the address in the
// browser must be an IP number, cookie SameSite=Strict, and a header the page sets itself. What the room may do is
// talk: hear, chat and speak, the same as the main window. It cannot open programs by itself except through the
// agent's normal tools, which the Settings switch "control the computer" governs, as everywhere else.
package main

import (
	"bytes"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/subtle"
	"crypto/tls"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/hex"
	"encoding/json"
	"encoding/pem"
	"errors"
	"math/big"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"
)

var vrListen = ":47617"

var vr struct {
	mu       sync.Mutex
	srv      *http.Server
	sess     map[string]time.Time
	fails    int
	lockTill time.Time
}

func vrOn() bool { stMu.Lock(); defer stMu.Unlock(); return st.Set.VR }

func lanIPs() []net.IP {
	var out []net.IP
	ifs, _ := net.Interfaces()
	for _, i := range ifs {
		n := strings.ToLower(i.Name)
		if i.Flags&net.FlagUp == 0 || i.Flags&net.FlagLoopback != 0 || strings.Contains(n, "vethernet") || strings.Contains(n, "virtual") || strings.Contains(n, "vmware") || strings.Contains(n, "docker") {
			continue
		}
		as, _ := i.Addrs()
		for _, a := range as {
			if p, ok := a.(*net.IPNet); ok && p.IP.To4() != nil && isLAN(p.IP) {
				out = append(out, p.IP)
			}
		}
	}
	return out
}
func vrAddrs() []string {
	var out []string
	for _, ip := range lanIPs() {
		out = append(out, "https://"+ip.String()+vrListen)
	}
	return out
}

// the certificate is kept between runs (so the browser warns once, not every time) and made again when the
// computer's addresses change or it gets old
func vrCert() (tls.Certificate, error) {
	dir := filepath.Dir(dataFile())
	cp, kp := filepath.Join(dir, "vr-cert.pem"), filepath.Join(dir, "vr-key.pem")
	ips := append(lanIPs(), net.ParseIP("127.0.0.1"))
	if c, err := tls.LoadX509KeyPair(cp, kp); err == nil && len(c.Certificate) > 0 {
		if x, err := x509.ParseCertificate(c.Certificate[0]); err == nil && time.Until(x.NotAfter) > 30*24*time.Hour {
			ok := true
			for _, ip := range ips {
				found := false
				for _, have := range x.IPAddresses {
					found = found || have.Equal(ip)
				}
				ok = ok && found
			}
			if ok {
				return c, nil
			}
		}
	}
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		return tls.Certificate{}, err
	}
	sn, _ := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 100))
	t := &x509.Certificate{SerialNumber: sn, Subject: pkix.Name{CommonName: "Altheon VR room", Organization: []string{"Altheon"}},
		NotBefore: time.Now().Add(-time.Hour), NotAfter: time.Now().Add(365 * 24 * time.Hour),
		KeyUsage: x509.KeyUsageDigitalSignature, ExtKeyUsage: []x509.ExtKeyUsage{x509.ExtKeyUsageServerAuth},
		BasicConstraintsValid: true, IPAddresses: ips}
	der, err := x509.CreateCertificate(rand.Reader, t, t, &key.PublicKey, key)
	if err != nil {
		return tls.Certificate{}, err
	}
	kd, _ := x509.MarshalECPrivateKey(key)
	cpem := pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: der})
	kpem := pem.EncodeToMemory(&pem.Block{Type: "EC PRIVATE KEY", Bytes: kd})
	os.WriteFile(cp, cpem, 0o600)
	os.WriteFile(kp, kpem, 0o600)
	return tls.X509KeyPair(cpem, kpem)
}

func vrSync() error {
	vr.mu.Lock()
	defer vr.mu.Unlock()
	if !vrOn() {
		if vr.srv != nil {
			vr.srv.Close()
			vr.srv = nil
		}
		vr.sess = nil
		return nil
	}
	if vr.srv != nil {
		return nil
	}
	cert, err := vrCert()
	if err != nil {
		return errors.New("The VR room could not make its certificate: " + err.Error())
	}
	ln, err := net.Listen("tcp4", vrListen)
	if err != nil {
		return errors.New("The VR room could not start: another program uses its port (47617).")
	}
	m := http.NewServeMux()
	m.HandleFunc("/", vrGate(hVRPage, false))
	m.HandleFunc("/v/three.js", vrGate(hVRStatic("web/vr/three.js"), false))
	m.HandleFunc("/v/login", vrGate(hVRLogin, false))
	m.HandleFunc("/v/state", vrGate(hVRState, true))
	m.HandleFunc("/v/photo", vrGate(hVRPhoto, true))
	m.HandleFunc("/v/hear", vrGate(hHear, true))
	m.HandleFunc("/v/chat", vrGate(hChat, true))
	m.HandleFunc("/v/speak", vrGate(hSpeak, true))
	vr.srv = &http.Server{Handler: m, ReadHeaderTimeout: 5 * time.Second, ReadTimeout: 30 * time.Second, WriteTimeout: 120 * time.Second,
		TLSConfig: &tls.Config{Certificates: []tls.Certificate{cert}, MinVersion: tls.VersionTLS12}}
	vr.sess = map[string]time.Time{}
	go vr.srv.Serve(tls.NewListener(ln, vr.srv.TLSConfig))
	return nil
}

func vrAuthed(r *http.Request) bool {
	c, err := r.Cookie("altv")
	if err != nil {
		return false
	}
	vr.mu.Lock()
	defer vr.mu.Unlock()
	t, ok := vr.sess[c.Value]
	if ok && time.Now().After(t) {
		delete(vr.sess, c.Value)
		return false
	}
	return ok
}

// home network only; the address in the browser must be an IP number; signed in where needed;
// anything that changes something must carry the header the page sets
func vrGate(h http.HandlerFunc, auth bool) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		ra, _, _ := net.SplitHostPort(r.RemoteAddr)
		hn, _, err := net.SplitHostPort(r.Host)
		if ip := net.ParseIP(ra); ip == nil || !isLAN(ip) || err != nil || net.ParseIP(hn) == nil {
			http.Error(w, "forbidden", 403)
			return
		}
		if auth && !vrAuthed(r) {
			http.Error(w, "sign in first", 401)
			return
		}
		if r.Method == "POST" && r.Header.Get("X-Alt-R") != "1" {
			http.Error(w, "forbidden", 403)
			return
		}
		w.Header().Set("Cache-Control", "no-store")
		w.Header().Set("X-Frame-Options", "DENY")
		w.Header().Set("Referrer-Policy", "no-referrer")
		w.Header().Set("Strict-Transport-Security", "max-age=0")
		r.Body = http.MaxBytesReader(w, r.Body, 12<<20)
		h(w, r)
	}
}

func hVRPage(w http.ResponseWriter, r *http.Request) {
	if r.URL.Path != "/" {
		http.NotFound(w, r)
		return
	}
	b, _ := web.ReadFile("web/vr.html")
	w.Header().Set("Content-Type", "text/html; charset=utf-8")
	w.Header().Set("Content-Security-Policy", "default-src 'none'; script-src 'self' 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; img-src 'self' blob: data:; media-src 'self' blob:; worker-src blob:; frame-ancestors 'none'")
	w.Write(b)
}
func hVRStatic(name string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		b, err := web.ReadFile(name)
		if err != nil {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("Content-Type", "text/javascript")
		w.Header().Set("Cache-Control", "max-age=3600")
		w.Write(b)
	}
}

func hVRLogin(w http.ResponseWriter, r *http.Request) {
	if r.Method != "POST" {
		http.Error(w, "forbidden", 403)
		return
	}
	var in struct {
		PIN string `json:"pin"`
	}
	json.NewDecoder(r.Body).Decode(&in)
	vr.mu.Lock()
	if time.Now().Before(vr.lockTill) {
		vr.mu.Unlock()
		reply(w, obj{"error": "Too many wrong PINs. Wait five minutes."})
		return
	}
	stMu.Lock()
	pin := st.Set.RemotePIN
	stMu.Unlock()
	if pin == "" || subtle.ConstantTimeCompare([]byte(strings.TrimSpace(in.PIN)), []byte(pin)) != 1 {
		if vr.fails++; vr.fails >= 5 {
			vr.fails, vr.lockTill = 0, time.Now().Add(5*time.Minute)
		}
		vr.mu.Unlock()
		reply(w, obj{"error": "Wrong PIN."})
		return
	}
	vr.fails = 0
	b := make([]byte, 24)
	rand.Read(b)
	tok := hex.EncodeToString(b)
	if len(vr.sess) >= 8 {
		var old string
		var ot time.Time
		for k, t := range vr.sess {
			if old == "" || t.Before(ot) {
				old, ot = k, t
			}
		}
		delete(vr.sess, old)
	}
	if vr.sess == nil {
		vr.sess = map[string]time.Time{}
	}
	vr.sess[tok] = time.Now().Add(8 * time.Hour)
	vr.mu.Unlock()
	http.SetCookie(w, &http.Cookie{Name: "altv", Value: tok, Path: "/", HttpOnly: true, Secure: true, SameSite: http.SameSiteStrictMode, MaxAge: 8 * 3600})
	reply(w, obj{"ok": true})
}

var vrColors = map[string]string{"Altheon": "#4f8ff7", "Buddy": "#35d4e8", "Bob": "#b9c3d1", "Faye": "#4fe08a", "Maya": "#ff4438", "Cassie": "#ab87ff"}

func hVRState(w http.ResponseWriter, r *http.Request) {
	list := []obj{}
	for _, a := range agents {
		c := vrColors[a.Name]
		if c == "" {
			c = "#8899aa"
		}
		list = append(list, obj{"name": a.Name, "color": c})
	}
	s := current()
	reply(w, obj{"agents": list, "agent": s.Agent, "photos": photoAgents(), "meta": photoSideAgents(".json"), "videos": photoSideAgents(".mp4"), "ready": s.Key != "" || s.Brain == "local", "local": s.Brain == "local"})
}

// the pictures, face data and videos, only for agents that exist
func hVRPhoto(w http.ResponseWriter, r *http.Request) {
	n := r.URL.Query().Get("agent")
	if !knownAgent(n) || n == "xiaozhi" || r.Method != "GET" {
		http.NotFound(w, r)
		return
	}
	var f string
	switch r.URL.Query().Get("kind") {
	case "":
		f = photoFile(n)
		w.Header().Set("Content-Type", "image/jpeg")
	case "meta":
		f = photoSide(n, ".json")
		w.Header().Set("Content-Type", "application/json")
	case "video":
		f = photoSide(n, ".mp4")
		b, err := os.ReadFile(f)
		if err != nil {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("Content-Type", "video/mp4")
		http.ServeContent(w, r, "v.mp4", time.Time{}, bytes.NewReader(b))
		return
	default:
		http.NotFound(w, r)
		return
	}
	b, err := os.ReadFile(f)
	if err != nil {
		http.NotFound(w, r)
		return
	}
	w.Write(b)
}

// Altheon's own Settings: status, switch on/off, new PIN (the PIN is the phone remote's PIN)
func hVRSettings(w http.ResponseWriter, r *http.Request) {
	var in struct {
		On     *bool `json:"on"`
		NewPIN bool  `json:"newPin"`
	}
	json.NewDecoder(r.Body).Decode(&in)
	stMu.Lock()
	if in.On != nil {
		st.Set.VR = *in.On
		if *in.On && st.Set.RemotePIN == "" {
			st.Set.RemotePIN = newPIN()
		}
	}
	if in.NewPIN {
		st.Set.RemotePIN = newPIN()
	}
	saveStore()
	stMu.Unlock()
	if in.NewPIN {
		vr.mu.Lock()
		vr.sess = map[string]time.Time{}
		vr.mu.Unlock()
		rem.mu.Lock()
		rem.sess = map[string]time.Time{}
		rem.mu.Unlock()
	}
	if err := vrSync(); err != nil {
		stMu.Lock()
		st.Set.VR = false
		saveStore()
		stMu.Unlock()
		fail(w, err)
		return
	}
	o := obj{"on": vrOn()}
	if vrOn() {
		stMu.Lock()
		o["pin"], o["urls"] = st.Set.RemotePIN, vrAddrs()
		stMu.Unlock()
	}
	reply(w, o)
}
