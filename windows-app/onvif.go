// onvif.go — ONVIF: finds cameras on the home network and asks a camera for its own
// video address, so the user does not have to know it. Also opens streams in VLC.
// Only devices on the user's own network are contacted.
package main

import (
	"context"
	"crypto/rand"
	"crypto/sha1"
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"html"
	"io"
	"net"
	"net/http"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strings"
	"time"
)

var discoveryAddr = "239.255.255.250:3702" // a variable so a test can aim it elsewhere

const probe = `<?xml version="1.0" encoding="UTF-8"?><e:Envelope xmlns:e="http://www.w3.org/2003/05/soap-envelope" xmlns:w="http://schemas.xmlsoap.org/ws/2004/08/addressing" xmlns:d="http://schemas.xmlsoap.org/ws/2005/04/discovery" xmlns:dn="http://www.onvif.org/ver10/network/wsdl"><e:Header><w:MessageID>uuid:%s</w:MessageID><w:To e:mustUnderstand="true">urn:schemas-xmlsoap-org:ws:2005:04:discovery</w:To><w:Action e:mustUnderstand="true">http://schemas.xmlsoap.org/ws/2005/04/discovery/Probe</w:Action></e:Header><e:Body><d:Probe><d:Types>dn:NetworkVideoTransmitter</d:Types></d:Probe></e:Body></e:Envelope>`

type onvifCam struct {
	XAddr string `json:"xaddr"`
	IP    string `json:"ip"`
	Name  string `json:"name"`
}

var (
	reXAddrs = regexp.MustCompile(`(?s)<[\w:]*XAddrs>([^<]+)<`)
	reName   = regexp.MustCompile(`onvif://www\.onvif\.org/(?:name|hardware)/([^\s<]+)`)
)

// Looks for cameras that announce themselves (WS-Discovery), for a few seconds.
func onvifDiscover(ctx context.Context) []onvifCam {
	c, err := net.ListenUDP("udp4", &net.UDPAddr{})
	if err != nil {
		return nil
	}
	defer c.Close()
	id := make([]byte, 16)
	rand.Read(id)
	dst, _ := net.ResolveUDPAddr("udp4", discoveryAddr)
	msg := []byte(fmt.Sprintf(probe, fmt.Sprintf("%x-%x-%x-%x-%x", id[:4], id[4:6], id[6:8], id[8:10], id[10:])))
	for i := 0; i < 2; i++ {
		c.WriteTo(msg, dst)
		time.Sleep(150 * time.Millisecond)
	}
	end := time.Now().Add(3 * time.Second)
	seen, out := map[string]bool{}, []onvifCam{}
	buf := make([]byte, 16<<10)
	for time.Now().Before(end) && ctx.Err() == nil {
		c.SetReadDeadline(end)
		n, _, err := c.ReadFrom(buf)
		if err != nil {
			break
		}
		b := buf[:n]
		m := reXAddrs.FindSubmatch(b)
		if m == nil {
			continue
		}
		for _, x := range strings.Fields(string(m[1])) {
			u, err := url.Parse(x)
			if err != nil || u.Scheme != "http" && u.Scheme != "https" || seen[u.Host] {
				continue
			}
			if ip := net.ParseIP(u.Hostname()); ip == nil || !isLAN(ip) { // IPv4 addresses on this network only
				continue
			}
			seen[u.Host] = true
			name := ""
			if nm := reName.FindSubmatch(b); nm != nil {
				name, _ = url.PathUnescape(string(nm[1]))
			}
			out = append(out, onvifCam{XAddr: x, IP: u.Hostname(), Name: name})
			break
		}
	}
	return out
}

// ---- asking a camera --------------------------------------------------------------------
type soap struct {
	user, pass string
	skew       time.Duration // camera clock minus ours: cameras refuse logins with a wrong clock
}

func esc(s string) string { return html.EscapeString(s) }

func (s soap) header() string {
	if s.user == "" {
		return ""
	}
	nonce := make([]byte, 16)
	rand.Read(nonce)
	created := time.Now().Add(s.skew).UTC().Format("2006-01-02T15:04:05Z")
	h := sha1.New()
	h.Write(nonce)
	h.Write([]byte(created + s.pass))
	return `<Security s:mustUnderstand="1" xmlns="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd"><UsernameToken><Username>` + esc(s.user) +
		`</Username><Password Type="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-username-token-profile-1.0#PasswordDigest">` + base64.StdEncoding.EncodeToString(h.Sum(nil)) +
		`</Password><Nonce EncodingType="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-soap-message-security-1.0#Base64Binary">` + base64.StdEncoding.EncodeToString(nonce) +
		`</Nonce><Created xmlns="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd">` + created + `</Created></UsernameToken></Security>`
}

var errAuth = errors.New("the camera did not accept the user name or password")

func (s soap) call(ctx context.Context, endpoint, body string) (string, error) {
	if _, err := lanURL(endpoint); err != nil {
		return "", err
	}
	env := `<?xml version="1.0" encoding="UTF-8"?><s:Envelope xmlns:s="http://www.w3.org/2003/05/soap-envelope"><s:Header>` + s.header() + `</s:Header><s:Body>` + body + `</s:Body></s:Envelope>`
	rq, _ := http.NewRequestWithContext(ctx, "POST", endpoint, strings.NewReader(env))
	rq.Header.Set("Content-Type", "application/soap+xml; charset=utf-8")
	r, err := camClient.Do(rq)
	if err != nil {
		return "", errors.New("the camera could not be reached")
	}
	defer r.Body.Close()
	b, _ := io.ReadAll(io.LimitReader(r.Body, 1<<20))
	t := string(b)
	if r.StatusCode == 401 || strings.Contains(t, "NotAuthorized") || strings.Contains(t, "Sender not Authorized") {
		return "", errAuth
	}
	if r.StatusCode != 200 {
		return "", fmt.Errorf("the camera answered with error %d", r.StatusCode)
	}
	return t, nil
}

func first(re, s string) string {
	if m := regexp.MustCompile(re).FindStringSubmatch(s); m != nil {
		return html.UnescapeString(strings.TrimSpace(m[1]))
	}
	return ""
}

type onvifResult struct {
	RTSP     string `json:"rtsp"`
	Snapshot string `json:"snapshot"`
	Name     string `json:"name"`
}

// Everything a user would otherwise have to look up: the video address (and picture address).
func onvifStream(ctx context.Context, xaddr, user, pass string) (onvifResult, error) {
	var res onvifResult
	u, err := lanURL(xaddr)
	if err != nil {
		return res, err
	}
	s := soap{user: user, pass: pass}
	if t, err := s.call(ctx, xaddr, `<GetSystemDateAndTime xmlns="http://www.onvif.org/ver10/device/wsdl"/>`); err == nil {
		p := func(tag string) int {
			var n int
			fmt.Sscan(first(`<[\w:]*UTCDateTime>.*?<[\w:]*`+tag+`>(\d+)<`, strings.ReplaceAll(t, "\n", "")), &n)
			return n
		}
		if y := p("Year"); y > 2000 {
			cam := time.Date(y, time.Month(p("Month")), p("Day"), p("Hour"), p("Minute"), p("Second"), 0, time.UTC)
			s.skew = time.Until(cam)
		}
	}
	if t, err := s.call(ctx, xaddr, `<GetDeviceInformation xmlns="http://www.onvif.org/ver10/device/wsdl"/>`); err == nil {
		res.Name = strings.TrimSpace(first(`<[\w:]*Manufacturer>([^<]*)<`, t) + " " + first(`<[\w:]*Model>([^<]*)<`, t))
	} else if err == errAuth {
		return res, err
	}
	cap, err := s.call(ctx, xaddr, `<GetCapabilities xmlns="http://www.onvif.org/ver10/device/wsdl"><Category>Media</Category></GetCapabilities>`)
	if err != nil {
		return res, err
	}
	media := first(`(?s)<[\w:]*Media>.*?<[\w:]*XAddr>([^<]+)<`, cap)
	if mu, e := url.Parse(media); media == "" || e != nil {
		media = (&url.URL{Scheme: u.Scheme, Host: u.Host, Path: "/onvif/media_service"}).String()
	} else if mu.Hostname() != u.Hostname() { // the camera may name its own inside address; ours is the one that is reachable
		mu.Host = u.Hostname() + map[bool]string{true: ":" + mu.Port(), false: ""}[mu.Port() != ""]
		media = mu.String()
	}
	pr, err := s.call(ctx, media, `<GetProfiles xmlns="http://www.onvif.org/ver10/media/wsdl"/>`)
	if err != nil {
		return res, err
	}
	tok := first(`<[\w:]*Profiles[^>]*\btoken="([^"]+)"`, pr)
	if tok == "" {
		return res, errors.New("the camera has no video profile")
	}
	su, err := s.call(ctx, media, `<GetStreamUri xmlns="http://www.onvif.org/ver10/media/wsdl"><StreamSetup><Stream xmlns="http://www.onvif.org/ver10/schema">RTP-Unicast</Stream><Transport xmlns="http://www.onvif.org/ver10/schema"><Protocol>RTSP</Protocol></Transport></StreamSetup><ProfileToken>`+esc(tok)+`</ProfileToken></GetStreamUri>`)
	if err != nil {
		return res, err
	}
	res.RTSP = fixHost(first(`<[\w:]*Uri>([^<]+)<`, su), u.Hostname())
	if sn, err := s.call(ctx, media, `<GetSnapshotUri xmlns="http://www.onvif.org/ver10/media/wsdl"><ProfileToken>`+esc(tok)+`</ProfileToken></GetSnapshotUri>`); err == nil {
		res.Snapshot = fixHost(first(`<[\w:]*Uri>([^<]+)<`, sn), u.Hostname())
	}
	if res.RTSP == "" {
		return res, errors.New("the camera did not give a video address")
	}
	return res, nil
}

// Keeps the camera's path and port but uses the address we reached it on.
func fixHost(raw, host string) string {
	u, err := url.Parse(raw)
	if err != nil || u.Host == "" {
		return ""
	}
	u.User = nil // the user name and password are kept apart, never in the address
	u.Host = host
	if p := mustPort(raw); p != "" {
		u.Host = net.JoinHostPort(host, p)
	}
	return u.String()
}
func mustPort(raw string) string {
	u, err := url.Parse(raw)
	if err != nil {
		return ""
	}
	return u.Port()
}

// A bare address (192.168.1.50) is tried on the usual ONVIF ports.
func onvifCandidates(host string) []string {
	if strings.HasPrefix(host, "http") {
		return []string{host}
	}
	if strings.Contains(host, ":") && !strings.HasPrefix(host, "[") && strings.Count(host, ":") == 1 {
		return []string{"http://" + host + "/onvif/device_service"}
	}
	out := []string{}
	for _, p := range []string{"80", "2020", "8000", "8080", "5000"} {
		out = append(out, "http://"+net.JoinHostPort(host, p)+"/onvif/device_service")
	}
	return out
}

func hOnvif(w http.ResponseWriter, r *http.Request) {
	ctx, stop := context.WithTimeout(r.Context(), 40*time.Second)
	defer stop()
	if r.URL.Query().Get("find") != "" {
		reply(w, map[string]any{"cameras": onvifDiscover(ctx)})
		return
	}
	var in struct{ Host, User, Pass string }
	json.NewDecoder(r.Body).Decode(&in)
	in.Host = strings.TrimSpace(in.Host)
	if in.Host == "" {
		fail(w, errors.New("Type the camera's address first (for example 192.168.1.50)."))
		return
	}
	var last error
	for _, x := range onvifCandidates(in.Host) {
		res, err := onvifStream(ctx, x, in.User, in.Pass)
		if err == nil {
			reply(w, map[string]any{"rtsp": res.RTSP, "snapshot": res.Snapshot, "name": res.Name, "ffmpeg": ffmpegPath() != "", "vlc": vlcPath() != ""})
			return
		}
		if err == errAuth {
			fail(w, errors.New("The camera did not accept the user name or password. Many cameras (Tapo, IPC360) have a separate camera account in their app: make one there and use it here."))
			return
		}
		last = err
	}
	if last == nil {
		last = errors.New("not found")
	}
	fail(w, errors.New("This camera did not answer as an ONVIF camera ("+last.Error()+"). Turn ONVIF on in the camera's own app, then try again."))
}

// ---- VLC ----------------------------------------------------------------------------------
func vlcPath() string {
	if p, err := exec.LookPath("vlc"); err == nil {
		return p
	}
	for _, d := range []string{"ProgramFiles", "ProgramFiles(x86)", "LocalAppData"} {
		if b := os.Getenv(d); b != "" {
			p := filepath.Join(b, `VideoLAN\VLC\vlc.exe`)
			if _, err := os.Stat(p); err == nil {
				return p
			}
		}
	}
	return ""
}

// Plays a stream in VLC's own window. Only fixed options and the camera's address are passed.
func openVLC(c camera) string {
	v := vlcPath()
	if v == "" {
		return "VLC is not installed. It is free at videolan.org."
	}
	u, err := lanURL(c.URL)
	if err != nil {
		return "Not opened: " + err.Error()
	}
	if c.User != "" {
		u.User = url.UserPassword(c.User, c.Pass)
	}
	args := []string{"--no-video-title-show", "--network-caching=400", "--meta-title=" + strings.Map(func(r rune) rune {
		if r < 32 || r == '"' {
			return -1
		}
		return r
	}, c.Name), u.String()}
	if exec.Command(v, args...).Start() != nil {
		return "VLC did not start."
	}
	return "The live picture of " + c.Name + " is open in VLC."
}
