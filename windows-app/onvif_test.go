package main

import (
	"bufio"
	"context"
	"crypto/sha1"
	"encoding/base64"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"regexp"
	"strings"
	"testing"
	"time"
)

func TestOnvif(t *testing.T) {
	isLAN = func(ip net.IP) bool { return true }
	camClock := time.Now().Add(-3 * time.Hour) // a camera whose clock is wrong must still work
	var srv *httptest.Server
	srv = httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		b, _ := io.ReadAll(r.Body)
		x := string(b)
		w.Header().Set("Content-Type", "application/soap+xml")
		if strings.Contains(x, "GetSystemDateAndTime") { // answers without a login
			c := camClock.UTC()
			fmt.Fprintf(w, `<s:Envelope xmlns:s="x"><s:Body><tds:GetSystemDateAndTimeResponse><tds:SystemDateAndTime><tt:UTCDateTime><tt:Time><tt:Hour>%d</tt:Hour><tt:Minute>%d</tt:Minute><tt:Second>%d</tt:Second></tt:Time><tt:Date><tt:Year>%d</tt:Year><tt:Month>%d</tt:Month><tt:Day>%d</tt:Day></tt:Date></tt:UTCDateTime></tds:SystemDateAndTime></tds:GetSystemDateAndTimeResponse></s:Body></s:Envelope>`, c.Hour(), c.Minute(), c.Second(), c.Year(), int(c.Month()), c.Day())
			return
		}
		// the login: digest = base64(sha1(nonce + created + password)), created on the CAMERA's clock
		nonce, _ := base64.StdEncoding.DecodeString(regexp.MustCompile(`<Nonce[^>]*>([^<]+)<`).FindStringSubmatch(x)[1])
		created := regexp.MustCompile(`<Created[^>]*>([^<]+)<`).FindStringSubmatch(x)[1]
		d := regexp.MustCompile(`<Password[^>]*>([^<]+)<`).FindStringSubmatch(x)[1]
		h := sha1.Sum(append(append(nonce, created...), "s3cret"...))
		ct, _ := time.Parse("2006-01-02T15:04:05Z", created)
		if d != base64.StdEncoding.EncodeToString(h[:]) || !strings.Contains(x, "<Username>admin</Username>") || ct.Sub(camClock).Abs() > time.Minute {
			w.WriteHeader(400)
			fmt.Fprint(w, `<s:Envelope><s:Body><s:Fault><s:Reason><s:Text>Sender not Authorized</s:Text></s:Reason></s:Fault></s:Body></s:Envelope>`)
			return
		}
		switch {
		case strings.Contains(x, "GetDeviceInformation"):
			fmt.Fprint(w, `<e><tds:Manufacturer>Tapo</tds:Manufacturer><tds:Model>C200</tds:Model></e>`)
		case strings.Contains(x, "GetCapabilities"): // names its own inside address: must not be used
			fmt.Fprintf(w, `<e><tt:Media><tt:XAddr>http://10.99.99.99:%s/onvif/media_service</tt:XAddr></tt:Media></e>`, strings.Split(srv.URL, ":")[2])
		case strings.Contains(x, "GetProfiles"):
			fmt.Fprint(w, `<e><trt:Profiles token="profile_1" fixed="true"><tt:Name>x</tt:Name></trt:Profiles><trt:Profiles token="profile_2"/></e>`)
		case strings.Contains(x, "GetStreamUri") && strings.Contains(x, "profile_1"):
			fmt.Fprint(w, `<e><trt:MediaUri><tt:Uri>rtsp://10.99.99.99:554/stream1</tt:Uri></trt:MediaUri></e>`)
		case strings.Contains(x, "GetSnapshotUri"):
			fmt.Fprint(w, `<e><trt:MediaUri><tt:Uri>http://10.99.99.99:80/snap.jpg</tt:Uri></trt:MediaUri></e>`)
		default:
			w.WriteHeader(500)
		}
	}))
	defer srv.Close()
	ctx := context.Background()
	r, err := onvifStream(ctx, srv.URL+"/onvif/device_service", "admin", "s3cret")
	if err != nil || r.RTSP != "rtsp://127.0.0.1:554/stream1" || r.Snapshot != "http://127.0.0.1:80/snap.jpg" || r.Name != "Tapo C200" {
		t.Fatalf("%+v %v", r, err)
	}
	if _, err := onvifStream(ctx, srv.URL+"/onvif/device_service", "admin", "wrong"); err != errAuth {
		t.Fatal("wrong password must say so:", err)
	}
	if got := onvifCandidates("192.168.1.5"); len(got) < 3 || got[1] != "http://192.168.1.5:8899/onvif/device_service" || got[4] != "http://192.168.1.5:2020/onvif/device_service" {
		t.Fatal(got)
	}
	// discovery: a camera answering the probe
	c, _ := net.ListenUDP("udp4", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	defer c.Close()
	go func() {
		buf := make([]byte, 4096)
		n, from, err := c.ReadFrom(buf)
		if err != nil || !strings.Contains(string(buf[:n]), "NetworkVideoTransmitter") {
			return
		}
		c.WriteTo([]byte(`<e:Envelope><e:Body><d:ProbeMatches><d:ProbeMatch><d:Scopes>onvif://www.onvif.org/name/Front%20Door onvif://www.onvif.org/hardware/C200</d:Scopes><d:XAddrs>http://127.0.0.1:2020/onvif/device_service</d:XAddrs></d:ProbeMatch></d:ProbeMatches></e:Body></e:Envelope>`), from)
	}()
	discoveryAddr = c.LocalAddr().String()
	found := onvifDiscover(ctx)
	if len(found) != 1 || found[0].IP != "127.0.0.1" || found[0].Name != "Front Door" {
		t.Fatalf("%+v", found)
	}
	isLAN = func(ip net.IP) bool { return ip.IsPrivate() }
	if _, err := onvifStream(ctx, "http://8.8.8.8/onvif/device_service", "a", "b"); err == nil {
		t.Fatal("outside the home network must be refused")
	}
}

func TestVLC(t *testing.T) {
	if p := vlcPath(); p != "" {
		t.Log("vlc found:", p)
	}
	isLAN = func(ip net.IP) bool { return true }
	if m := openVLC(camera{Name: "x", URL: "file:///etc/passwd"}); strings.Contains(m, "is open") {
		t.Fatal(m)
	}
}

func TestRTSPFind(t *testing.T) {
	isLAN = func(ip net.IP) bool { return true }
	l, err := net.Listen("tcp", "127.0.0.1:554")
	if err != nil {
		t.Skip("port 554 not available here:", err)
	}
	defer l.Close()
	md := func(s string) string { return md5s(s) }
	go func() {
		for {
			c, e := l.Accept()
			if e != nil {
				return
			}
			go func() {
				defer c.Close()
				rd := bufio.NewReader(c)
				for {
					line, err := rd.ReadString('\n')
					if err != nil {
						return
					}
					var m, uri string
					fmt.Sscanf(line, "%s %s", &m, &uri)
					auth := ""
					for {
						h, _ := rd.ReadString('\n')
						if strings.TrimSpace(h) == "" {
							break
						}
						if strings.HasPrefix(strings.ToLower(h), "authorization:") {
							auth = h
						}
					}
					ok := strings.HasSuffix(uri, "/live/ch0")
					want := md(md("admin:cam:123456") + ":N0NC3:" + md("DESCRIBE:"+uri))
					switch {
					case !ok:
						fmt.Fprint(c, "RTSP/1.0 404 Not Found\r\nCSeq: 1\r\n\r\n")
					case !strings.Contains(auth, want):
						fmt.Fprint(c, "RTSP/1.0 401 Unauthorized\r\nCSeq: 1\r\nWWW-Authenticate: Digest realm=\"cam\", nonce=\"N0NC3\"\r\n\r\n")
					default:
						fmt.Fprint(c, "RTSP/1.0 200 OK\r\nCSeq: 2\r\nContent-Length: 0\r\n\r\n")
					}
				}
			}()
		}
	}()
	ctx := context.Background()
	if u, _ := rtspFind(ctx, "127.0.0.1", "admin", "123456"); u != "rtsp://127.0.0.1:554/live/ch0" {
		t.Fatal("found:", u)
	}
	if u, st := rtspFind(ctx, "127.0.0.1", "admin", "wrong"); u != "" || st != 401 {
		t.Fatal("wrong password:", u, st)
	}
}

func TestVLCArgsCarryLogin(t *testing.T) {
	u, _ := url.Parse("rtsp://192.168.1.9:554/stream1")
	args := vlcArgs(camera{Name: "Kitchen", User: "admin", Pass: "s3cret"}, u)
	joined := strings.Join(args, " ")
	if !strings.Contains(joined, "--rtsp-user=admin") || !strings.Contains(joined, "--rtsp-pwd=s3cret") {
		t.Fatalf("missing explicit login flags: %v", args)
	}
	if !strings.Contains(args[len(args)-1], "admin:s3cret@") {
		t.Fatalf("address does not also carry the login: %v", args)
	}
	// no saved login: nothing invented, address untouched
	u2, _ := url.Parse("rtsp://192.168.1.9:554/stream1")
	args2 := vlcArgs(camera{Name: "Kitchen"}, u2)
	for _, a := range args2 {
		if strings.Contains(a, "rtsp-user") || strings.Contains(a, "rtsp-pwd") || strings.Contains(a, "@") {
			t.Fatalf("invented a login with none saved: %v", args2)
		}
	}
}
