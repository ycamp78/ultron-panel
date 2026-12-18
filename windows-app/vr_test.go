package main

import (
	"bytes"
	"crypto/tls"
	"encoding/json"
	"image"
	"image/png"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestVRRoom(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	t.Setenv("APPDATA", t.TempDir())
	old := isLAN
	isLAN = func(ip net.IP) bool { return ip.IsLoopback() }
	defer func() { isLAN = old }()
	vrListen = "127.0.0.1:47698"
	defer func() { vrListen = ":47617" }()

	// off by default: nothing listens
	if _, err := net.Dial("tcp", vrListen); err == nil {
		t.Fatal("listening while off")
	}
	// the settings endpoint switches it on and makes a PIN
	w := httptest.NewRecorder()
	hVRSettings(w, httptest.NewRequest("POST", "/api/vr", strings.NewReader(`{"on":true}`)))
	var o map[string]any
	json.Unmarshal(w.Body.Bytes(), &o)
	pin, _ := o["pin"].(string)
	if o["on"] != true || len(pin) != 6 {
		t.Fatalf("settings: %s", w.Body)
	}
	defer vrSync2(t)
	cl := &http.Client{Transport: &http.Transport{TLSClientConfig: &tls.Config{InsecureSkipVerify: true}}, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
	base := "https://" + vrListen
	do := func(method, path string, body []byte, hdr bool, cookie *http.Cookie) (int, []byte, []*http.Cookie) {
		r, _ := http.NewRequest(method, base+path, bytes.NewReader(body))
		if hdr {
			r.Header.Set("X-Alt-R", "1")
		}
		if cookie != nil {
			r.AddCookie(cookie)
		}
		resp, err := cl.Do(r)
		if err != nil {
			t.Fatal(err)
		}
		defer resp.Body.Close()
		b, _ := io.ReadAll(resp.Body)
		return resp.StatusCode, b, resp.Cookies()
	}
	// the page and the 3D library open without signing in; everything else does not
	if c, b, _ := do("GET", "/", nil, false, nil); c != 200 || !bytes.Contains(b, []byte("Altheon VR room")) {
		t.Fatalf("page %d", c)
	}
	if c, b, _ := do("GET", "/v/three.js", nil, false, nil); c != 200 || len(b) < 100000 {
		t.Fatalf("three %d %d", c, len(b))
	}
	for _, p := range []string{"/v/state", "/v/photo?agent=Faye"} {
		if c, _, _ := do("GET", p, nil, false, nil); c != 401 {
			t.Fatalf("%s without sign-in: %d", p, c)
		}
	}
	for _, p := range []string{"/v/hear", "/v/chat", "/v/speak"} {
		if c, _, _ := do("POST", p, []byte("{}"), true, nil); c != 401 {
			t.Fatalf("%s without sign-in: %d", p, c)
		}
	}
	// a POST without the page's own header is refused even before the PIN is looked at
	if c, _, _ := do("POST", "/v/login", []byte(`{"pin":"`+pin+`"}`), false, nil); c != 403 {
		t.Fatalf("no header: %d", c)
	}
	// a host name instead of an IP number is refused (DNS rebinding)
	r, _ := http.NewRequest("GET", base+"/", nil)
	r.Host = "evil.example:47698"
	if resp, err := cl.Do(r); err != nil || resp.StatusCode != 403 {
		t.Fatalf("host name accepted")
	}
	// five wrong PINs lock it, even for the right PIN
	for i := 0; i < 5; i++ {
		_, b, _ := do("POST", "/v/login", []byte(`{"pin":"000000x"}`), true, nil)
		if !bytes.Contains(b, []byte("Wrong PIN")) && i < 4 {
			t.Fatalf("wrong pin reply: %s", b)
		}
	}
	if _, b, ck := do("POST", "/v/login", []byte(`{"pin":"`+pin+`"}`), true, nil); !bytes.Contains(b, []byte("Too many")) || len(ck) != 0 {
		t.Fatalf("lock failed: %s", b)
	}
	vr.mu.Lock()
	vr.lockTill = vr.lockTill.Add(-6 * 60 * 1e9)
	vr.mu.Unlock()
	_, b, ck := do("POST", "/v/login", []byte(`{"pin":"`+pin+`"}`), true, nil)
	if len(ck) != 1 || ck[0].Name != "altv" || !ck[0].HttpOnly || !ck[0].Secure || ck[0].SameSite != http.SameSiteStrictMode {
		t.Fatalf("login: %s %v", b, ck)
	}
	c := ck[0]
	code, b, _ := do("GET", "/v/state", nil, false, c)
	if code != 200 || !bytes.Contains(b, []byte(`"Faye"`)) || !bytes.Contains(b, []byte(`"photos"`)) {
		t.Fatalf("state %d %s", code, b)
	}
	// pictures: only for agents that exist, only what was saved
	var good bytes.Buffer
	png.Encode(&good, image.NewRGBA(image.Rect(0, 0, 200, 300)))
	rec := httptest.NewRecorder()
	hPhoto(rec, httptest.NewRequest("POST", "/api/photo?agent=Faye", bytes.NewReader(good.Bytes())))
	if rec.Code != 200 {
		t.Fatal(rec.Body)
	}
	if code, b, _ = do("GET", "/v/photo?agent=Faye", nil, false, c); code != 200 || !bytes.HasPrefix(b, []byte{0xff, 0xd8}) {
		t.Fatalf("photo %d", code)
	}
	for _, p := range []string{"/v/photo?agent=Nobody", "/v/photo?agent=../x", "/v/photo?agent=Faye&kind=video", "/v/photo?agent=Faye&kind=meta", "/v/photo?agent=Faye&kind=zip"} {
		if code, _, _ = do("GET", p, nil, false, c); code != 404 {
			t.Fatalf("%s: %d", p, code)
		}
	}
	// face data and idle video through Altheon's own endpoint
	px := func(method, q string, body []byte) *httptest.ResponseRecorder {
		w := httptest.NewRecorder()
		hPhoto(w, httptest.NewRequest(method, "/api/photo?"+q, bytes.NewReader(body)))
		return w
	}
	meta := `{"iw":200,"ih":300,"mx":100,"my":170,"W":40,"eyes":[{"cx":80,"L":120,"w":20},{"cx":120,"L":120,"w":20}]}`
	for _, bad := range []string{`{"iw":200}`, `{"iw":200,"ih":300,"mx":1e9,"my":1,"W":1,"eyes":[{"cx":1,"L":1,"w":1},{"cx":1,"L":1,"w":1}]}`, `{"x":1}`, `nope`, `{"iw":200,"ih":300,"mx":100,"my":170,"W":40,"eyes":[{"cx":80,"L":120,"w":20},{"cx":120,"L":120,"w":20}],"extra":1}`} {
		if w := px("POST", "agent=Faye&kind=meta", []byte(bad)); w.Code != 400 {
			t.Fatalf("bad meta accepted: %s", bad)
		}
	}
	if w := px("POST", "agent=Faye&kind=meta", []byte(meta)); w.Code != 200 {
		t.Fatalf("meta: %d %s", w.Code, w.Body)
	}
	if code, b, _ = do("GET", "/v/photo?agent=Faye&kind=meta", nil, false, c); code != 200 || !bytes.Contains(b, []byte(`"W":40`)) {
		t.Fatalf("meta get %d %s", code, b)
	}
	if w := px("POST", "agent=Faye&kind=video", []byte("this is not a video, it is plain text long enough")); w.Code != 400 {
		t.Fatalf("junk video accepted")
	}
	if w := px("POST", "agent=Faye&kind=video", append([]byte{0, 0, 0, 24, 'f', 't', 'y', 'p', 'i', 's', 'o', 'm', 0, 0, 2, 0}, make([]byte, 100)...)); w.Code != 200 {
		t.Fatalf("video refused: %d %s", w.Code, w.Body)
	}
	if w := px("POST", "agent=Faye&kind=video", append([]byte{0, 0, 0, 24, 'f', 't', 'y', 'p'}, make([]byte, photoVideoMax)...)); w.Code != 400 {
		t.Fatalf("huge video accepted")
	}
	if code, _, _ = do("GET", "/v/photo?agent=Faye&kind=video", nil, false, c); code != 200 {
		t.Fatalf("video get %d", code)
	}
	// replacing the picture drops the old face data (it would no longer fit); deleting drops the video's picture too
	px("POST", "agent=Faye", good.Bytes())
	if code, _, _ = do("GET", "/v/photo?agent=Faye&kind=meta", nil, false, c); code != 404 {
		t.Fatalf("stale meta kept: %d", code)
	}
	// a new PIN signs everyone out
	w = httptest.NewRecorder()
	hVRSettings(w, httptest.NewRequest("POST", "/api/vr", strings.NewReader(`{"newPin":true}`)))
	if code, _, _ = do("GET", "/v/state", nil, false, c); code != 401 {
		t.Fatalf("old session survived the new PIN: %d", code)
	}
	// switching off closes the door
	w = httptest.NewRecorder()
	hVRSettings(w, httptest.NewRequest("POST", "/api/vr", strings.NewReader(`{"on":false}`)))
	if _, err := net.Dial("tcp", vrListen); err == nil {
		t.Fatal("still listening after off")
	}
}

func vrSync2(t *testing.T) {
	stMu.Lock()
	st.Set.VR = false
	stMu.Unlock()
	vrSync()
}
