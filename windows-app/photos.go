package main

import (
	"bytes"
	"errors"
	"fmt"
	"image"
	"image/jpeg"
	_ "image/png"
	"io"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strings"
	"sync"
	"time"
)

// Photo avatars: a picture the user chose for an agent. The picture is decoded and written again as a plain JPEG,
// so nothing but pixels is ever kept, and it is only served back to this app's own page.
var photoName = regexp.MustCompile(`^[A-Za-z0-9][A-Za-z0-9 _-]{0,23}$`)

func photoDir() string {
	d := filepath.Join(filepath.Dir(dataFile()), "photos")
	os.MkdirAll(d, 0o700)
	return d
}
func photoFile(agent string) string {
	if !photoName.MatchString(agent) {
		return ""
	}
	return filepath.Join(photoDir(), strings.ToLower(strings.ReplaceAll(agent, " ", "_"))+".jpg")
}
func photoAgents() []string {
	out := []string{}
	for _, a := range agents {
		if f := photoFile(a.Name); f != "" {
			if _, err := os.Stat(f); err == nil {
				out = append(out, a.Name)
			}
		}
	}
	if _, err := os.Stat(photoFile("xiaozhi")); err == nil {
		out = append(out, "xiaozhi")
	}
	sort.Strings(out)
	return out
}
func knownAgent(n string) bool {
	if n == "xiaozhi" {
		return true
	}
	for _, a := range agents {
		if a.Name == n {
			return true
		}
	}
	return false
}

// GET ?agent=Bob gives the picture; POST ?agent=Bob (the picture as the body) saves it; DELETE removes it.
func hPhoto(w http.ResponseWriter, r *http.Request) {
	n := r.URL.Query().Get("agent")
	f := photoFile(n)
	if f == "" || !knownAgent(n) {
		http.Error(w, "unknown agent", 400)
		return
	}
	if hPhotoExtra(w, r, n) {
		return
	}
	switch r.Method {
	case "GET":
		b, err := os.ReadFile(f)
		if err != nil {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("Content-Type", "image/jpeg")
		w.Write(b)
	case "DELETE":
		os.Remove(f)
		os.Remove(photoSide(n, ".json"))
		w.Write([]byte("ok"))
	case "POST":
		b, err := io.ReadAll(io.LimitReader(r.Body, 6<<20))
		if err != nil {
			http.Error(w, "could not read the picture", 400)
			return
		}
		cfg, _, err := image.DecodeConfig(bytes.NewReader(b))
		if err != nil || cfg.Width < 64 || cfg.Height < 64 || cfg.Width > 4096 || cfg.Height > 4096 {
			http.Error(w, "that is not a usable picture (use a JPG or PNG between 64 and 4096 pixels)", 400)
			return
		}
		img, _, err := image.Decode(bytes.NewReader(b))
		if err != nil {
			http.Error(w, "that picture could not be opened", 400)
			return
		}
		var out bytes.Buffer
		if err := jpeg.Encode(&out, img, &jpeg.Options{Quality: 88}); err != nil {
			http.Error(w, "could not save the picture", 500)
			return
		}
		if err := os.WriteFile(f, out.Bytes(), 0o600); err != nil {
			http.Error(w, "could not save the picture", 500)
			return
		}
		os.Remove(photoSide(n, ".json")) // the old face data belongs to the old picture
		w.Write([]byte("ok"))
	default:
		http.Error(w, "method", 405)
	}
}

// The face-finding library (MediaPipe, Apache-2.0) that lives inside Altheon.exe. Plain public files, read-only.
func hFaceLib(w http.ResponseWriter, r *http.Request) {
	n := strings.TrimPrefix(r.URL.Path, "/mp/")
	if n == "" || strings.ContainsAny(n, "/\\") || strings.HasPrefix(n, ".") {
		http.NotFound(w, r)
		return
	}
	b, err := web.ReadFile("web/mp/" + n)
	if err != nil {
		http.NotFound(w, r)
		return
	}
	switch filepath.Ext(n) {
	case ".js":
		w.Header().Set("Content-Type", "text/javascript")
	case ".wasm":
		w.Header().Set("Content-Type", "application/wasm")
	case ".txt":
		w.Header().Set("Content-Type", "text/plain; charset=utf-8")
	default:
		w.Header().Set("Content-Type", "application/octet-stream")
	}
	w.Header().Set("Cache-Control", "max-age=86400")
	w.Header().Set("Access-Control-Allow-Origin", "*") // the finder frame is sealed (no origin of its own); these are public library files
	if n == "finder.html" || n == "eyes.html" {
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		w.Header().Set("Content-Security-Policy", "default-src 'none'; script-src 'self' 'unsafe-inline' 'unsafe-eval' 'wasm-unsafe-eval'; connect-src 'self'; worker-src blob:; img-src blob: data:")
	}
	w.Write(b)
}

// ---- sending a photo to the panel (the panel's firmware keeps it and shows it instead of the drawn face) ----
// The panel listens on port 8081 of the home network. Only home-network addresses are ever contacted; the panel's
// setup password goes along with the picture, unencrypted, like everything else on a home network.
var panelPort = "8081"
var panelKeys = map[string]string{"Altheon": "blue", "Buddy": "cyan", "Bob": "silver", "Faye": "green", "Maya": "red", "Cassie": "violet", "xiaozhi": "pink"}

const panelFileBytes = 32 + 232*232*2

func panelHost(ip string) (string, error) {
	a := net.ParseIP(strings.TrimSpace(ip))
	if a == nil || a.To4() == nil || !isLAN(a) {
		return "", errors.New("Type the panel's address on your home network, for example 192.168.1.40.")
	}
	return a.String(), nil
}
func panelClient() *http.Client {
	return &http.Client{Timeout: 45 * time.Second, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
}

// findPanel asks every address in hosts whether it is a panel that takes photos.
func findPanel(hosts []string) string {
	var mu sync.Mutex
	var found string
	var wg sync.WaitGroup
	sem := make(chan struct{}, 64)
	cl := &http.Client{Timeout: 800 * time.Millisecond, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
	for _, h := range hosts {
		wg.Add(1)
		sem <- struct{}{}
		go func(h string) {
			defer wg.Done()
			defer func() { <-sem }()
			r, err := cl.Get("http://" + h + "/ping")
			if err != nil {
				return
			}
			defer r.Body.Close()
			b, _ := io.ReadAll(io.LimitReader(r.Body, 64))
			if strings.HasPrefix(string(b), "altheon-photo") {
				mu.Lock()
				if found == "" {
					found = strings.Split(h, ":")[0]
				}
				mu.Unlock()
			}
		}(h)
	}
	wg.Wait()
	return found
}
func localScanHosts() []string {
	out := []string{}
	ifs, _ := net.InterfaceAddrs()
	for _, a := range ifs {
		p, ok := a.(*net.IPNet)
		if !ok || p.IP.To4() == nil || p.IP.IsLoopback() || !isLAN(p.IP) {
			continue
		}
		b := p.IP.Mask(net.CIDRMask(24, 32)).To4()
		for i := 1; i < 255; i++ {
			out = append(out, fmt.Sprintf("%d.%d.%d.%d:%s", b[0], b[1], b[2], i, panelPort))
		}
	}
	return out
}

func hPanelPhoto(w http.ResponseWriter, r *http.Request) {
	q := r.URL.Query()
	if q.Get("find") == "1" {
		reply(w, map[string]any{"ip": findPanel(localScanHosts())})
		return
	}
	key, ok := panelKeys[q.Get("agent")]
	if !ok {
		fail(w, errors.New("unknown agent"))
		return
	}
	ip, err := panelHost(q.Get("ip"))
	if err != nil {
		fail(w, err)
		return
	}
	pass := r.Header.Get("X-Pass")
	if pass == "" || len(pass) > 70 || strings.ContainsAny(pass, "\r\n") {
		fail(w, errors.New("Type the panel's setup password (the one of the Altheon-Setup Wi-Fi)."))
		return
	}
	var body io.Reader
	switch r.Method {
	case "POST":
		b, err := io.ReadAll(io.LimitReader(r.Body, panelFileBytes+1))
		if err != nil || len(b) != panelFileBytes || !bytes.HasPrefix(b, []byte("ALTP")) {
			fail(w, errors.New("That is not a panel photo file."))
			return
		}
		body = bytes.NewReader(b)
	case "DELETE":
	default:
		fail(w, errors.New("method"))
		return
	}
	req, _ := http.NewRequest(r.Method, "http://"+ip+":"+panelPort+"/p?key="+key, body)
	req.Header.Set("X-Altheon-Pass", pass)
	resp, err := panelClient().Do(req)
	if err != nil {
		fail(w, errors.New("The panel did not answer at "+ip+". Is it on, on the same Wi-Fi, and updated to the firmware with photo support?"))
		return
	}
	defer resp.Body.Close()
	msg, _ := io.ReadAll(io.LimitReader(resp.Body, 200))
	if resp.StatusCode != 200 {
		m := strings.TrimSpace(string(msg))
		if m == "" || strings.ContainsAny(m, "<>") {
			m = "the panel refused it"
		}
		fail(w, errors.New("The panel said: "+m))
		return
	}
	reply(w, map[string]any{"ok": true})
}
