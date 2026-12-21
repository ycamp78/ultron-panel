// devices.go — what is on the home network, the user's cameras, and the small
// windows that open for a task. It only looks at the user's own network: addresses
// outside it are refused. It cannot disconnect anything; that is the router's job.
package main

import (
	"bytes"
	"context"
	"crypto/md5"
	"crypto/rand"
	"crypto/tls"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"sort"
	"strings"
	"sync"
	"syscall"
	"time"
)

// ---- what counts as "the user's own network" -------------------------------------------
var testLAN = "" // only set by the test build, to let a test camera on this machine in
var isLAN = func(ip net.IP) bool {
	return ip.IsPrivate() || ip.IsLinkLocalUnicast() || (testLAN == "1" && ip.IsLoopback())
}

func lanURL(raw string) (*url.URL, error) {
	u, err := url.Parse(raw)
	if err != nil || u.Host == "" || !map[string]bool{"http": true, "https": true, "rtsp": true, "rtsps": true}[u.Scheme] {
		return nil, errors.New("that is not a complete address (http://… or rtsp://…)")
	}
	var ips []net.IP
	if ip := net.ParseIP(u.Hostname()); ip != nil {
		ips = []net.IP{ip}
	} else if ips, err = net.LookupIP(u.Hostname()); err != nil {
		return nil, errors.New("that address was not found on your network")
	}
	for _, ip := range ips {
		if !isLAN(ip) {
			return nil, errors.New("only devices on your own network are allowed")
		}
	}
	return u, nil
}

// ---- small windows --------------------------------------------------------------------------
func popupsOn() bool { s := current(); return s.Control && s.Popups }

// Opens a small window. Used for tasks: weather, search, a camera, the router.
func popup(u string, w, h int) { go openPopup(u, w, h) }
func localView(path string) string {
	return "http://localhost:" + port + path + "&t=" + token
}

// ---- cameras ---------------------------------------------------------------------------------
type camera struct {
	ID   string `json:"id"`
	Name string `json:"name"`
	Kind string `json:"kind"` // page, snapshot, mjpeg, rtsp
	URL  string `json:"url"`
	User string `json:"user"`
	Pass string `json:"pass,omitempty"`
}

func camByID(id string) (camera, bool) {
	stMu.Lock()
	defer stMu.Unlock()
	for _, c := range st.Cams {
		if c.ID == id {
			return c, true
		}
	}
	return camera{}, false
}

// "door" finds "Front door"; one camera is found without a name.
func camByName(n string) (camera, string) {
	stMu.Lock()
	defer stMu.Unlock()
	if len(st.Cams) == 0 {
		return camera{}, "No camera has been added yet. In Settings, open Devices and cameras."
	}
	n = strings.ToLower(strings.TrimSpace(n))
	var hit []camera
	for _, c := range st.Cams {
		l := strings.ToLower(c.Name)
		if n != "" && (strings.Contains(l, n) || strings.Contains(n, l)) {
			hit = append(hit, c)
		}
	}
	if len(hit) == 0 && len(st.Cams) == 1 {
		hit = st.Cams
	}
	if len(hit) == 1 {
		return hit[0], ""
	}
	names := []string{}
	for _, c := range st.Cams {
		names = append(names, c.Name)
	}
	return camera{}, "Which camera? The user has: " + strings.Join(names, ", ") + "."
}

var camClient = &http.Client{Transport: &http.Transport{
	DialContext: (&net.Dialer{Timeout: 5 * time.Second, Control: func(_, addr string, _ syscall.RawConn) error {
		h, _, _ := net.SplitHostPort(addr)
		if ip := net.ParseIP(h); ip == nil || !isLAN(ip) {
			return errors.New("only devices on your own network are allowed")
		}
		return nil
	}}).DialContext,
	TLSClientConfig:       tlsLAN(), // cameras use self-made certificates
	ResponseHeaderTimeout: 8 * time.Second,
}, CheckRedirect: func(r *http.Request, via []*http.Request) error {
	if len(via) > 3 {
		return errors.New("too many redirects")
	}
	return nil
}}

var dparam = regexp.MustCompile(`(\w+)=(?:"([^"]*)"|([^,\s]*))`)

func digestHeader(h, user, pass string, u *url.URL) string {
	p := map[string]string{}
	for _, m := range dparam.FindAllStringSubmatch(h, -1) {
		p[strings.ToLower(m[1])] = m[2] + m[3]
	}
	md := func(s string) string { x := md5.Sum([]byte(s)); return hex.EncodeToString(x[:]) }
	ha1 := md(user + ":" + p["realm"] + ":" + pass)
	ha2 := md("GET:" + u.RequestURI())
	cn := make([]byte, 8)
	rand.Read(cn)
	cnonce := hex.EncodeToString(cn)
	var resp string
	out := fmt.Sprintf(`Digest username=%q, realm=%q, nonce=%q, uri=%q`, user, p["realm"], p["nonce"], u.RequestURI())
	if strings.Contains(p["qop"], "auth") {
		resp = md(ha1 + ":" + p["nonce"] + ":00000001:" + cnonce + ":auth:" + ha2)
		out += `, qop=auth, nc=00000001, cnonce="` + cnonce + `"`
	} else {
		resp = md(ha1 + ":" + p["nonce"] + ":" + ha2)
	}
	out += fmt.Sprintf(`, response=%q`, resp)
	if p["opaque"] != "" {
		out += fmt.Sprintf(`, opaque=%q`, p["opaque"])
	}
	return out
}

// GET with the camera's own login (basic or digest).
func camFetch(ctx context.Context, c camera) (*http.Response, error) {
	u, err := lanURL(c.URL)
	if err != nil {
		return nil, err
	}
	get := func(auth string) (*http.Response, error) {
		rq, _ := http.NewRequestWithContext(ctx, "GET", u.String(), nil)
		if auth != "" {
			rq.Header.Set("Authorization", auth)
		} else if c.User != "" {
			rq.SetBasicAuth(c.User, c.Pass)
		}
		return camClient.Do(rq)
	}
	r, err := get("")
	if err == nil && r.StatusCode == 401 && c.User != "" {
		if h := r.Header.Get("Www-Authenticate"); strings.HasPrefix(strings.ToLower(h), "digest") {
			r.Body.Close()
			r, err = get(digestHeader(h, c.User, c.Pass, u))
		}
	}
	if err != nil {
		return nil, errors.New("the camera could not be reached")
	}
	if r.StatusCode == 401 || r.StatusCode == 403 {
		r.Body.Close()
		return nil, errors.New("the camera did not accept the user name or password")
	}
	if r.StatusCode != 200 {
		r.Body.Close()
		return nil, fmt.Errorf("the camera answered with error %d", r.StatusCode)
	}
	return r, nil
}

var errNoPlayer = errors.New("Live video from this camera needs a free helper. Easiest: install VLC (videolan.org, a normal installer), then press Watch again. Altheon finds VLC by itself.")

func ffmpegPath() string {
	if p, err := exec.LookPath("ffmpeg"); err == nil {
		return p
	}
	e, _ := os.Executable()
	for _, p := range []string{filepath.Join(filepath.Dir(e), "ffmpeg.exe"), filepath.Join(os.Getenv("ProgramFiles"), `ffmpeg\bin\ffmpeg.exe`), `C:\ffmpeg\bin\ffmpeg.exe`} {
		if _, err := os.Stat(p); err == nil {
			return p
		}
	}
	return ""
}

func rtspCmd(ctx context.Context, c camera, args ...string) (*exec.Cmd, error) {
	u, err := lanURL(c.URL)
	if err != nil {
		return nil, err
	}
	f := ffmpegPath()
	if f == "" {
		return nil, errNoPlayer
	}
	if c.User != "" {
		u.User = url.UserPassword(c.User, c.Pass)
	}
	a := append([]string{"-loglevel", "error", "-rtsp_transport", "tcp", "-timeout", "8000000", "-i", u.String(), "-an"}, args...)
	cmd := exec.CommandContext(ctx, f, a...)
	quiet(cmd)
	return cmd, nil
}

// One still picture from the camera.
func grabFrame(ctx context.Context, c camera) ([]byte, error) {
	switch c.Kind {
	case "blink":
		return blinkThumbnail(c.ID)
	case "snapshot", "mjpeg":
		r, err := camFetch(ctx, c)
		if err != nil {
			return nil, err
		}
		defer r.Body.Close()
		if c.Kind == "snapshot" {
			b, _ := io.ReadAll(io.LimitReader(r.Body, 6<<20))
			if !bytes.HasPrefix(b, []byte{0xFF, 0xD8}) && !bytes.HasPrefix(b, []byte("\x89PNG")) {
				return nil, errors.New("that address does not give a picture")
			}
			return b, nil
		}
		b, _ := io.ReadAll(io.LimitReader(r.Body, 3<<20))
		if i := bytes.Index(b, []byte{0xFF, 0xD8}); i >= 0 {
			if j := bytes.Index(b[i:], []byte{0xFF, 0xD9}); j > 0 {
				return b[i : i+j+2], nil
			}
		}
		return nil, errors.New("no picture came from that address")
	case "rtsp":
		ctx, stop := context.WithTimeout(ctx, 15*time.Second)
		defer stop()
		cmd, err := rtspCmd(ctx, c, "-frames:v", "1", "-f", "image2pipe", "-vcodec", "mjpeg", "-")
		if err != nil {
			return nil, err
		}
		b, err := cmd.Output()
		if err != nil || len(b) < 100 {
			return nil, errors.New("the camera did not give a picture")
		}
		return b, nil
	}
	return nil, errors.New("this camera is opened as a web page or in VLC; it cannot be looked through. A picture address (snapshot) or ffmpeg is needed for that")
}

func mime(b []byte) string { return http.DetectContentType(b) }

// ---- the camera window and its pictures -----------------------------------------------
const camPage = `<!doctype html><meta charset=utf-8><title>Camera</title><meta name=viewport content="width=device-width,initial-scale=1">
<style>html,body{margin:0;height:100%;background:#05080d;color:#e8ecf3;font:15px "Segoe UI",system-ui,sans-serif;overflow:hidden}
#n{position:fixed;left:10px;top:8px;background:#000a;padding:3px 10px;border-radius:10px;z-index:2}
#p{width:100%;height:100%;object-fit:contain;display:block}#m{position:fixed;inset:0;display:grid;place-items:center;text-align:center;padding:20px;color:#ffb4a8}
#rf{position:fixed;right:10px;top:8px;background:#1a2436;color:#e8ecf3;border:1px solid #33405a;border-radius:10px;padding:5px 14px;font:inherit;z-index:2}</style>
<div id=n></div><img id=p alt="Live picture"><div id=m>Connecting...</div><button id=rf hidden>Refresh</button>
<script>
const q=new URLSearchParams(location.search),id=q.get("id"),t=q.get("t"),p=document.getElementById("p"),m=document.getElementById("m"),rf=document.getElementById("rf");
document.getElementById("n").textContent=q.get("n")||"Camera";
const base=k=>"/api/cam/"+k+"?id="+encodeURIComponent(id)+"&t="+t;
let n=0;
function snap(){const i=new Image();i.onload=()=>{p.src=i.src;m.style.display="none";setTimeout(snap,350)};i.onerror=()=>{err();setTimeout(snap,3000)};i.src=base("frame")+"&_="+(n++)}
async function err(){try{const r=await fetch(base("frame")+"&_="+(n++));const j=await r.json();m.textContent=j.error||"Cannot reach the camera"}catch(e){m.textContent="Cannot reach the camera"}m.style.display="grid"}
function once(){m.textContent="Asking the camera for a picture (this can take a few seconds)...";m.style.display="grid";rf.disabled=true;
 const i=new Image();i.onload=()=>{p.src=i.src;m.style.display="none";rf.disabled=false};i.onerror=()=>{err();rf.disabled=false};i.src=base("frame")+"&_="+(n++)}
if(q.get("k")=="blink"){rf.hidden=false;rf.onclick=once;once()}
else if(q.get("k")=="snapshot")snap();
else{p.onload=()=>m.style.display="none";p.onerror=()=>{err();setTimeout(()=>{p.src=base("stream")+"&_="+(n++)},3000)};p.src=base("stream")}
</script>`

func watchCamera(c camera) string {
	if c.Kind == "page" {
		u, err := lanURL(c.URL)
		if err != nil {
			return "Not opened: " + err.Error()
		}
		popup(u.String(), 900, 640)
		return "The camera's own page is open in a small window; the user may have to sign in there."
	}
	if c.Kind == "rtsp" && ffmpegPath() == "" && vlcPath() == "" {
		return "Not opened: " + errNoPlayer.Error()
	}
	if c.Kind == "vlc" || c.Kind == "rtsp" && ffmpegPath() == "" && vlcPath() != "" {
		return openVLC(c)
	}
	if c.Kind == "blink" {
		return blinkWatch(c)
	}
	popup(localView("/view/camera?id="+url.QueryEscape(c.ID)+"&k="+c.Kind+"&n="+url.QueryEscape(c.Name)), 720, 460)
	return "The live picture of " + c.Name + " is open in a small window."
}

func hCamPage(w http.ResponseWriter, r *http.Request) {
	w.Header().Set("Content-Type", "text/html; charset=utf-8")
	w.Header().Set("Content-Security-Policy", "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; img-src 'self'; connect-src 'self'; frame-ancestors 'none'")
	w.Header().Set("X-Frame-Options", "DENY")
	io.WriteString(w, camPage)
}

func hCamFrame(w http.ResponseWriter, r *http.Request) {
	c, ok := camByID(r.URL.Query().Get("id"))
	if !ok {
		fail(w, errors.New("that camera is gone"))
		return
	}
	b, err := grabFrame(r.Context(), c)
	if err != nil {
		w.WriteHeader(502)
		if err == errNoPlayer {
			fail(w, err)
			return
		}
		fail(w, errors.New("Cannot reach the camera: "+err.Error()))
		return
	}
	w.Header().Set("Content-Type", mime(b))
	w.Write(b)
}

func hCamStream(w http.ResponseWriter, r *http.Request) {
	c, ok := camByID(r.URL.Query().Get("id"))
	if !ok {
		fail(w, errors.New("that camera is gone"))
		return
	}
	var src io.ReadCloser
	var done func()
	ct := ""
	switch c.Kind {
	case "mjpeg":
		resp, err := camFetch(r.Context(), c)
		if err != nil {
			w.WriteHeader(502)
			fail(w, err)
			return
		}
		src, ct = resp.Body, resp.Header.Get("Content-Type")
	case "rtsp":
		ctx, stop := context.WithCancel(r.Context())
		cmd, err := rtspCmd(ctx, c, "-f", "mpjpeg", "-q:v", "6", "-r", "6", "-vf", "scale='min(960,iw)':-2", "-")
		if err != nil {
			stop()
			w.WriteHeader(502)
			fail(w, err)
			return
		}
		out, _ := cmd.StdoutPipe()
		if cmd.Start() != nil {
			stop()
			w.WriteHeader(502)
			fail(w, errors.New("ffmpeg did not start"))
			return
		}
		src, ct, done = out, "multipart/x-mixed-replace;boundary=ffmpeg", func() { stop(); cmd.Wait() }
	default:
		w.WriteHeader(400)
		fail(w, errors.New("this camera has no video stream"))
		return
	}
	defer src.Close()
	if done != nil {
		defer done()
	}
	w.Header().Set("Content-Type", ct)
	f, _ := w.(http.Flusher)
	buf := make([]byte, 32<<10)
	for {
		n, err := src.Read(buf)
		if n > 0 {
			if _, e := w.Write(buf[:n]); e != nil {
				return
			}
			if f != nil {
				f.Flush()
			}
		}
		if err != nil {
			return
		}
	}
}

// ---- finding what is on the network ------------------------------------------------------
type device struct {
	IP     string `json:"ip"`
	MAC    string `json:"mac"`
	Vendor string `json:"vendor"`
	Host   string `json:"host"`
	Kind   string `json:"kind"`
	Name   string `json:"name"`
	Ports  []int  `json:"ports"`
	Me     bool   `json:"me"`
	Router bool   `json:"router"`
}

// A few makers that are certain; anything else stays unnamed rather than guessed.
var ouis = map[string]string{
	"b8:27:eb": "Raspberry Pi", "dc:a6:32": "Raspberry Pi", "e4:5f:01": "Raspberry Pi", "00:17:88": "Philips Hue",
	"c0:56:e3": "Hikvision", "44:19:b6": "Hikvision", "bc:ad:28": "Hikvision", "28:57:be": "Hikvision",
	"3c:ef:8c": "Dahua", "4c:11:bf": "Dahua", "e0:50:8b": "Dahua", "ec:71:db": "Reolink",
}
var cameraWords = []string{"cam", "ipc", "hikvision", "dahua", "reolink", "tapo", "wyze", "blink", "ring-", "arlo", "nvr", "dvr"}
var phoneWords = []string{"iphone", "ipad", "android", "galaxy", "pixel", "oneplus", "redmi", "xiaomi", "huawei", "oppo"}

var scanLock sync.Mutex
var (
	lastMu   sync.Mutex
	lastDevs []device
)

func localIPv4() (net.IP, *net.IPNet) {
	ifs, _ := net.Interfaces()
	for _, i := range ifs {
		n := strings.ToLower(i.Name)
		if i.Flags&net.FlagUp == 0 || i.Flags&net.FlagLoopback != 0 || strings.Contains(n, "vethernet") || strings.Contains(n, "virtual") || strings.Contains(n, "vmware") || strings.Contains(n, "docker") {
			continue
		}
		as, _ := i.Addrs()
		for _, a := range as {
			if p, ok := a.(*net.IPNet); ok && p.IP.To4() != nil && isLAN(p.IP) {
				m := p.Mask
				if ones, _ := m.Size(); ones < 24 {
					m = net.CIDRMask(24, 32)
				}
				return p.IP.To4(), &net.IPNet{IP: p.IP.To4().Mask(m), Mask: m}
			}
		}
	}
	return nil, nil
}

func routerIP() string {
	if b, err := os.ReadFile("/proc/net/route"); err == nil {
		for _, l := range strings.Split(string(b), "\n")[1:] {
			f := strings.Fields(l)
			if len(f) > 3 && f[1] == "00000000" && len(f[2]) == 8 {
				var x [4]byte
				fmt.Sscanf(f[2], "%02x%02x%02x%02x", &x[3], &x[2], &x[1], &x[0])
				return net.IP(x[:]).String()
			}
		}
	}
	if b, err := runQuiet("route", "print", "-4", "0.0.0.0"); err == nil {
		for _, l := range strings.Split(string(b), "\n") {
			if f := strings.Fields(l); len(f) >= 5 && f[0] == "0.0.0.0" && f[1] == "0.0.0.0" && net.ParseIP(f[2]) != nil {
				return f[2]
			}
		}
	}
	return ""
}

var macRe = regexp.MustCompile(`(?i)\b([0-9a-f]{2}[:-]){5}[0-9a-f]{2}\b`)

func arpTable() map[string]string {
	m := map[string]string{}
	var lines []string
	if b, err := os.ReadFile("/proc/net/arp"); err == nil {
		lines = strings.Split(string(b), "\n")
	} else if b, err := runQuiet("arp", "-a"); err == nil {
		lines = strings.Split(string(b), "\n")
	}
	for _, l := range lines {
		f := strings.Fields(l)
		if len(f) < 2 {
			continue
		}
		ip := net.ParseIP(f[0])
		mac := macRe.FindString(l)
		if ip == nil || mac == "" {
			continue
		}
		mac = strings.ToLower(strings.ReplaceAll(mac, "-", ":"))
		if mac == "ff:ff:ff:ff:ff:ff" || mac == "00:00:00:00:00:00" || strings.HasPrefix(mac, "01:00:5e") {
			continue
		}
		m[ip.String()] = mac
	}
	return m
}

func scanNetwork(ctx context.Context) ([]device, error) {
	if !scanLock.TryLock() {
		return nil, errors.New("a scan is already running")
	}
	defer scanLock.Unlock()
	me, nw := localIPv4()
	if nw == nil {
		return nil, errors.New("this computer is not on a home network (Wi-Fi or cable)")
	}
	ports := []int{80, 443, 554, 8554, 8080, 8000, 8008, 62078, 445}
	alive, open := map[string]bool{}, map[string][]int{}
	var mu sync.Mutex
	sem := make(chan struct{}, 96)
	var wg sync.WaitGroup
	base := nw.IP.To4()
	for h := 1; h < 255; h++ {
		ip := net.IPv4(base[0], base[1], base[2], byte(h))
		if ip.Equal(me) {
			continue
		}
		for _, p := range ports {
			wg.Add(1)
			sem <- struct{}{}
			go func(ip string, p int) {
				defer wg.Done()
				defer func() { <-sem }()
				c, err := net.DialTimeout("tcp", net.JoinHostPort(ip, fmt.Sprint(p)), 400*time.Millisecond)
				mu.Lock()
				defer mu.Unlock()
				if err == nil {
					c.Close()
					alive[ip] = true
					open[ip] = append(open[ip], p)
				} else if strings.Contains(err.Error(), "refused") {
					alive[ip] = true // something answered "closed": the device is there
				}
			}(ip.String(), p)
		}
	}
	wg.Wait()
	if ctx.Err() != nil {
		return nil, ctx.Err()
	}
	arp := arpTable()
	gw := routerIP()
	var out []device
	add := func(ip string, isMe bool) {
		d := device{IP: ip, MAC: arp[ip], Ports: open[ip], Me: isMe, Router: ip == gw}
		sort.Ints(d.Ports)
		if d.MAC != "" {
			d.Vendor = ouis[d.MAC[:8]]
		}
		out = append(out, d)
	}
	add(me.String(), true)
	for ip := range alive {
		add(ip, false)
	}
	for ip := range arp { // asleep devices still answer ARP
		if p := net.ParseIP(ip).To4(); p != nil && nw.Contains(p) && !alive[ip] && !p.Equal(me) && p[3] != 255 {
			add(ip, false)
		}
	}
	var hw sync.WaitGroup
	for i := range out {
		hw.Add(1)
		go func(d *device) {
			defer hw.Done()
			c, stop := context.WithTimeout(ctx, 900*time.Millisecond)
			defer stop()
			if n, err := (&net.Resolver{}).LookupAddr(c, d.IP); err == nil && len(n) > 0 {
				d.Host = strings.TrimSuffix(n[0], ".")
				if i := strings.IndexByte(d.Host, '.'); i > 0 && !strings.Contains(d.Host[:i], "-") {
					d.Host = d.Host[:i]
				}
			}
		}(&out[i])
	}
	hw.Wait()
	stMu.Lock()
	names := st.Names
	stMu.Unlock()
	for i := range out {
		d := &out[i]
		d.Kind = kindOf(*d)
		d.Name = names[d.MAC]
		if d.MAC == "" || d.Name == "" {
			d.Name = names[d.IP]
		}
	}
	sort.Slice(out, func(i, j int) bool {
		a, b := net.ParseIP(out[i].IP).To4(), net.ParseIP(out[j].IP).To4()
		return bytes.Compare(a, b) < 0
	})
	lastMu.Lock()
	lastDevs = out
	lastMu.Unlock()
	return out, nil
}

func hasPort(d device, p ...int) bool {
	for _, x := range d.Ports {
		for _, y := range p {
			if x == y {
				return true
			}
		}
	}
	return false
}
func kindOf(d device) string {
	h := strings.ToLower(d.Host + " " + d.Vendor)
	has := func(ws []string) bool {
		for _, w := range ws {
			if strings.Contains(h, w) {
				return true
			}
		}
		return false
	}
	switch {
	case d.Me:
		return "this computer"
	case d.Router:
		return "router"
	case hasPort(d, 554, 8554) || has(cameraWords):
		return "camera"
	case hasPort(d, 62078) || has(phoneWords):
		return "phone or tablet"
	case d.MAC != "" && len(d.MAC) > 1 && strings.ContainsAny(d.MAC[1:2], "26aeAE"):
		return "phone or tablet (private Wi-Fi address)"
	case hasPort(d, 8008):
		return "TV or speaker"
	case hasPort(d, 445):
		return "computer"
	}
	return "other device"
}

func hScan(w http.ResponseWriter, r *http.Request) {
	ctx, stop := context.WithTimeout(r.Context(), 45*time.Second)
	defer stop()
	d, err := scanNetwork(ctx)
	if err != nil {
		fail(w, err)
		return
	}
	reply(w, map[string]any{"devices": d, "router": routerIP()})
}

func scanSummary() string {
	d, err := scanNetwork(context.Background())
	if err != nil {
		return "The scan did not work: " + err.Error()
	}
	s := fmt.Sprintf("%d devices on the network:", len(d))
	for i, x := range d {
		if i >= 40 {
			break
		}
		n := x.Name
		if n == "" {
			n = x.Host
		}
		if n == "" {
			n = x.Vendor
		}
		s += fmt.Sprintf("\n- %s (%s, %s)", strings.TrimSpace(n), x.Kind, x.IP)
	}
	return s + "\nThe full list with buttons is in Settings > Devices and cameras."
}

// ---- pages for the window's lists ------------------------------------------------------------
func hCams(w http.ResponseWriter, r *http.Request) {
	if r.Method == "POST" && r.URL.Query().Get("del") == "" {
		var in camera
		if json.NewDecoder(r.Body).Decode(&in) != nil || strings.TrimSpace(in.Name) == "" || len(in.Name) > 40 {
			fail(w, errors.New("Please give the camera a name."))
			return
		}
		if !map[string]bool{"page": true, "snapshot": true, "mjpeg": true, "rtsp": true, "vlc": true}[in.Kind] {
			fail(w, errors.New("unknown camera type"))
			return
		}
		if _, err := lanURL(in.URL); err != nil {
			fail(w, err)
			return
		}
		if (in.Kind == "rtsp") != strings.HasPrefix(in.URL, "rtsp") && in.Kind != "page" && in.Kind != "vlc" {
			fail(w, errors.New("an rtsp:// address goes with the rtsp type; the others start with http"))
			return
		}
		stMu.Lock()
		if in.ID != "" {
			for i, c := range st.Cams {
				if c.ID == in.ID {
					if in.Pass == "" {
						in.Pass = c.Pass
					}
					st.Cams[i] = in
				}
			}
		} else {
			if len(st.Cams) >= 20 {
				stMu.Unlock()
				fail(w, errors.New("There are already 20 cameras."))
				return
			}
			b := make([]byte, 6)
			rand.Read(b)
			in.ID = hex.EncodeToString(b)
			st.Cams = append(st.Cams, in)
		}
		err := saveStore()
		stMu.Unlock()
		if err != nil {
			fail(w, err)
			return
		}
	}
	if r.URL.Query().Get("del") != "" {
		stMu.Lock()
		k := []camera{}
		for _, c := range st.Cams {
			if c.ID != r.URL.Query().Get("del") {
				k = append(k, c)
			}
		}
		st.Cams = k
		saveStore()
		stMu.Unlock()
	}
	stMu.Lock()
	out := []map[string]any{}
	for _, c := range st.Cams {
		out = append(out, map[string]any{"id": c.ID, "name": c.Name, "kind": c.Kind, "url": c.URL, "user": c.User, "hasPass": c.Pass != ""})
	}
	stMu.Unlock()
	reply(w, out)
}

func hNames(w http.ResponseWriter, r *http.Request) {
	var in struct{ Key, Name string }
	if json.NewDecoder(r.Body).Decode(&in) != nil || in.Key == "" || len(in.Name) > 40 {
		fail(w, errors.New("bad name"))
		return
	}
	stMu.Lock()
	if st.Names == nil {
		st.Names = map[string]string{}
	}
	if n := strings.TrimSpace(in.Name); n == "" {
		delete(st.Names, in.Key)
	} else if len(st.Names) < 300 {
		st.Names[in.Key] = n
	}
	err := saveStore()
	stMu.Unlock()
	if err != nil {
		fail(w, err)
		return
	}
	reply(w, "ok")
}

// What the window's buttons ask for: watch a camera, open a device's page, open the router.
func hPopup(w http.ResponseWriter, r *http.Request) {
	var in struct{ Camera, URL, Router string }
	json.NewDecoder(r.Body).Decode(&in)
	switch {
	case in.Camera != "":
		c, ok := camByID(in.Camera)
		if !ok {
			fail(w, errors.New("that camera is gone"))
			return
		}
		m := watchCamera(c)
		if strings.HasPrefix(m, "Not opened: ") {
			fail(w, errors.New(strings.TrimPrefix(m, "Not opened: ")))
			return
		}
		reply(w, m)
	case in.Router != "":
		reply(w, openRouter())
	default:
		u, err := lanURL(in.URL)
		if err != nil || strings.HasPrefix(u.Scheme, "rtsp") {
			fail(w, errors.New("Only web pages of devices on your own network can be opened."))
			return
		}
		popup(u.String(), 900, 640)
		reply(w, "ok")
	}
}

func openRouter() string {
	g := routerIP()
	if g == "" {
		return "The router's address was not found. It is usually on the sticker under the router (often 192.168.1.1)."
	}
	popup("http://"+g+"/", 960, 700)
	return "The router's page is open. Disconnecting a device is done there (look for 'blocked devices', 'parental control' or 'MAC filter'); Altheon cannot do it by itself."
}

// A picture from a camera, handed to the model on the next round.
var (
	camMu   sync.Mutex
	camShot string
)

func takeCamShot() string { camMu.Lock(); defer camMu.Unlock(); s := camShot; camShot = ""; return s }

func lookAtCamera(name string) string {
	c, msg := camByName(name)
	if msg != "" {
		return msg
	}
	ctx, stop := context.WithTimeout(context.Background(), 20*time.Second)
	defer stop()
	b, err := grabFrame(ctx, c)
	if err != nil {
		return "No picture from " + c.Name + ": " + err.Error()
	}
	camMu.Lock()
	camShot = "data:" + mime(b) + ";base64," + base64.StdEncoding.EncodeToString(b)
	camMu.Unlock()
	if popupsOn() {
		watchCamera(c)
	}
	return "The picture from " + c.Name + " follows."
}

func tlsLAN() *tls.Config { return &tls.Config{InsecureSkipVerify: true} } // only used for devices on the home network
