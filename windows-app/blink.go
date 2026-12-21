// blink.go — an unofficial connection to a Blink (Amazon) camera account. Blink has no public,
// documented way for another program to sign in and fetch pictures; this uses the same calls the
// Blink phone app itself uses, the way several open-source community projects (blinkpy, used by
// Home Assistant) already do. That means two things the user should know, spelled out in the
// Read me and in error text here rather than hidden: it needs the account's email, password and a
// one-time code the first time; and it can stop working without notice if Amazon changes something,
// since nothing here is guaranteed by Blink to keep working.
//
// What is solid: signing in, listing the account's cameras, and fetching a fresh picture from one
// (a "thumbnail", which is what the Blink app itself shows while waiting for a live view). What is
// not: true live video. Blink's own liveview call sometimes returns a standard rtsps:// address
// (playable the same way as any other camera here) and sometimes a proprietary "immis://" address
// that only Blink's own app understands; this tries the standard address and, if it does not get
// one, falls back to a fresh picture instead of pretending to play something it cannot.
package main

import (
	"bytes"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"net/url"
	"strconv"
	"strings"
	"sync"
	"time"
)

var blinkClient = &http.Client{Timeout: 20 * time.Second}

// overridable so tests can point this at a local mock instead of the real Blink servers
var blinkScheme = "https"
var blinkLoginHost = "rest-prod.immedia-semi.com"

// overridable so tests can keep every call on one mock server instead of per-region hosts
var blinkRegionHost = func(tier string) string { return "rest-" + tier + ".immedia-semi.com" }

func blinkUnitID() string {
	stMu.Lock()
	defer stMu.Unlock()
	if st.Blink.Unit == "" {
		b := make([]byte, 8)
		rand.Read(b)
		st.Blink.Unit = hex.EncodeToString(b)
		saveStore()
	}
	return st.Blink.Unit
}

func blinkSignedIn() bool {
	stMu.Lock()
	defer stMu.Unlock()
	return st.Blink.Host != "" && unlock(st.Blink.Token) != ""
}

// a half-finished sign-in, waiting for the one-time code; kept only in memory, for this run
var bPending struct {
	mu           sync.Mutex
	token, host  string
	acct, client int64
	at           time.Time
}

func sub(m map[string]any, k string) map[string]any { x, _ := m[k].(map[string]any); return x }
func str2(m map[string]any, k string) string        { s, _ := m[k].(string); return s }
func i64(v any) int64 {
	switch x := v.(type) {
	case float64:
		return int64(x)
	case string:
		n, _ := strconv.ParseInt(x, 10, 64)
		return n
	}
	return 0
}

func blinkDo(method, host, path, token string, body any) (map[string]any, int, error) {
	var rdr io.Reader
	if body != nil {
		b, _ := json.Marshal(body)
		rdr = bytes.NewReader(b)
	}
	req, err := http.NewRequest(method, blinkScheme+"://"+host+path, rdr)
	if err != nil {
		return nil, 0, err
	}
	req.Header.Set("Content-Type", "application/json")
	if token != "" {
		req.Header.Set("TOKEN-AUTH", token)
	}
	r, err := blinkClient.Do(req)
	if err != nil {
		return nil, 0, errors.New("Could not reach Blink's servers. Check the internet connection and try again.")
	}
	defer r.Body.Close()
	b, _ := io.ReadAll(io.LimitReader(r.Body, 2<<20))
	var m map[string]any
	json.Unmarshal(b, &m)
	return m, r.StatusCode, nil
}

// the account and client ids, and the token, may be nested a couple of different ways across the
// Blink app versions this was pieced together from; this checks every place they have been seen
func blinkParseLogin(m map[string]any) (token, host string, acct, client int64, need2fa bool) {
	if a := sub(m, "auth"); a != nil {
		token = str2(a, "token")
	}
	if token == "" {
		token = str2(m, "authtoken")
	}
	acc := sub(m, "account")
	if acc == nil {
		acc = m
	}
	acct = i64(acc["account_id"])
	if acct == 0 {
		acct = i64(m["account_id"])
	}
	client = i64(acc["client_id"])
	if client == 0 {
		client = i64(m["client_id"])
	}
	tier := str2(acc, "tier")
	if tier == "" {
		tier = str2(m, "tier")
	}
	if tier == "" {
		tier = "prod"
	}
	host = blinkRegionHost(tier)
	need2fa, _ = acc["verification_required"].(bool)
	if v, ok := m["verification_required"].(bool); ok {
		need2fa = need2fa || v
	}
	return
}

func hBlinkLogin(w http.ResponseWriter, r *http.Request) {
	var in struct{ Email, Password string }
	json.NewDecoder(r.Body).Decode(&in)
	in.Email, in.Password = strings.TrimSpace(in.Email), strings.TrimSpace(in.Password)
	if in.Email == "" || in.Password == "" {
		fail(w, errors.New("Enter the email and password for the Blink account."))
		return
	}
	m, code, err := blinkDo("POST", blinkLoginHost, "/api/v5/account/login", "", obj{
		"email": in.Email, "password": in.Password, "unique_id": blinkUnitID(),
		"device_identifier": "altheon", "client_name": "Altheon", "client_type": "android",
		"os_version": "13", "reauth": true,
	})
	if err != nil {
		fail(w, err)
		return
	}
	if code == 401 || code == 403 {
		fail(w, errors.New("Blink did not accept that email or password."))
		return
	}
	token, host, acct, client, need2fa := blinkParseLogin(m)
	if token == "" || acct == 0 {
		fail(w, errors.New("Blink's answer was not what was expected (code "+strconv.Itoa(code)+"). This unofficial method may be out of date; try again later."))
		return
	}
	bPending.mu.Lock()
	bPending.token, bPending.host, bPending.acct, bPending.client, bPending.at = token, host, acct, client, time.Now()
	bPending.mu.Unlock()
	if need2fa {
		reply(w, obj{"need2fa": true})
		return
	}
	blinkFinishLogin(token, host, acct, client)
	reply(w, obj{"ok": true})
}

func blinkFinishLogin(token, host string, acct, client int64) {
	stMu.Lock()
	st.Blink.Token, st.Blink.Host, st.Blink.Acct, st.Blink.Client = lock(token), host, acct, client
	saveStore()
	stMu.Unlock()
}

func hBlinkVerify(w http.ResponseWriter, r *http.Request) {
	var in struct{ Pin string }
	json.NewDecoder(r.Body).Decode(&in)
	in.Pin = strings.TrimSpace(in.Pin)
	bPending.mu.Lock()
	token, host, acct, client, at := bPending.token, bPending.host, bPending.acct, bPending.client, bPending.at
	bPending.mu.Unlock()
	if token == "" || time.Since(at) > 10*time.Minute {
		fail(w, errors.New("Sign in again first."))
		return
	}
	if in.Pin == "" {
		fail(w, errors.New("Enter the code Blink sent you."))
		return
	}
	m, code, err := blinkDo("POST", host, "/api/v4/account/"+strconv.FormatInt(acct, 10)+"/client/"+strconv.FormatInt(client, 10)+"/pin/verify", token, obj{"pin": in.Pin})
	if err != nil {
		fail(w, err)
		return
	}
	if ok, _ := m["valid"].(bool); !ok && code != 200 {
		fail(w, errors.New("That code was not accepted. It may have expired; try signing in again."))
		return
	}
	blinkFinishLogin(token, host, acct, client)
	reply(w, obj{"ok": true})
}

func hBlinkLogout(w http.ResponseWriter, r *http.Request) {
	stMu.Lock()
	st.Blink = blinkAccount{}
	saveStore()
	stMu.Unlock()
	reply(w, obj{"ok": true})
}

func hBlinkStatus(w http.ResponseWriter, r *http.Request) {
	reply(w, obj{"signedIn": blinkSignedIn()})
}

type blinkDevice struct {
	Network int64
	Camera  int64
	Kind    string // camera, mini or doorbell: which Blink API path this device uses
	Name    string
}

func blinkID(d blinkDevice) string {
	return strconv.FormatInt(d.Network, 10) + ":" + strconv.FormatInt(d.Camera, 10) + ":" + d.Kind
}
func blinkParseID(id string) (blinkDevice, bool) {
	p := strings.Split(id, ":")
	if len(p) != 3 {
		return blinkDevice{}, false
	}
	return blinkDevice{Network: i64(p[0]), Camera: i64(p[1]), Kind: p[2]}, true
}

func blinkHomescreen() (map[string]any, string, string, error) {
	stMu.Lock()
	host, token, acct := st.Blink.Host, unlock(st.Blink.Token), st.Blink.Acct
	stMu.Unlock()
	if host == "" || token == "" {
		return nil, "", "", errors.New("Blink is not signed in. Add it in Settings first.")
	}
	m, code, err := blinkDo("GET", host, "/api/v3/accounts/"+strconv.FormatInt(acct, 10)+"/homescreen", token, nil)
	if err != nil {
		return nil, "", "", err
	}
	if code == 401 {
		return nil, "", "", errors.New("Blink's sign-in has expired. Sign in again in Settings.")
	}
	return m, host, token, nil
}

func blinkDevices(m map[string]any) []blinkDevice {
	names := map[int64]string{}
	for _, n := range sliceOf(m["networks"]) {
		names[i64(n["id"])] = str2(n, "name")
	}
	var out []blinkDevice
	add := func(key, kind string) {
		for _, c := range sliceOf(m[key]) {
			out = append(out, blinkDevice{Network: i64(c["network_id"]), Camera: i64(c["id"]), Kind: kind, Name: str2(c, "name")})
		}
	}
	add("cameras", "camera")
	add("owls", "mini")
	add("doorbells", "doorbell")
	_ = names
	return out
}
func sliceOf(v any) []map[string]any {
	a, _ := v.([]any)
	var out []map[string]any
	for _, x := range a {
		if mm, ok := x.(map[string]any); ok {
			out = append(out, mm)
		}
	}
	return out
}

func hBlinkCameras(w http.ResponseWriter, r *http.Request) {
	m, _, _, err := blinkHomescreen()
	if err != nil {
		fail(w, err)
		return
	}
	stMu.Lock()
	have := map[string]bool{}
	for _, c := range st.Cams {
		if c.Kind == "blink" {
			have[c.ID] = true
		}
	}
	stMu.Unlock()
	out := []obj{}
	for _, d := range blinkDevices(m) {
		id := blinkID(d)
		out = append(out, obj{"id": id, "name": d.Name, "added": have[id]})
	}
	reply(w, out)
}

func hBlinkAdd(w http.ResponseWriter, r *http.Request) {
	var in struct{ ID, Name string }
	json.NewDecoder(r.Body).Decode(&in)
	if _, ok := blinkParseID(in.ID); !ok {
		fail(w, errors.New("unknown Blink camera"))
		return
	}
	in.Name = strings.TrimSpace(in.Name)
	if in.Name == "" || len(in.Name) > 40 {
		fail(w, errors.New("Please give the camera a name."))
		return
	}
	stMu.Lock()
	if len(st.Cams) >= 20 {
		stMu.Unlock()
		fail(w, errors.New("There are already 20 cameras."))
		return
	}
	for _, c := range st.Cams {
		if c.ID == in.ID {
			stMu.Unlock()
			fail(w, errors.New("That camera is already added."))
			return
		}
	}
	st.Cams = append(st.Cams, camera{ID: in.ID, Name: in.Name, Kind: "blink"})
	err := saveStore()
	stMu.Unlock()
	if err != nil {
		fail(w, err)
		return
	}
	reply(w, obj{"ok": true})
}

func blinkDevPath(d blinkDevice, acct int64, suffix string) string {
	kind := map[string]string{"camera": "cameras", "mini": "owls", "doorbell": "doorbells"}[d.Kind]
	return "/api/v1/accounts/" + strconv.FormatInt(acct, 10) + "/networks/" + strconv.FormatInt(d.Network, 10) + "/" + kind + "/" + strconv.FormatInt(d.Camera, 10) + "/" + suffix
}

// Asks the camera to take a fresh picture, waits for it, and fetches it. Blink's cameras are often
// battery powered, so this is on request, not something to poll every second the way the other
// cameras here are.
func blinkThumbnail(id string) ([]byte, error) {
	d, ok := blinkParseID(id)
	if !ok {
		return nil, errors.New("unknown Blink camera")
	}
	stMu.Lock()
	host, token, acct := st.Blink.Host, unlock(st.Blink.Token), st.Blink.Acct
	stMu.Unlock()
	if host == "" || token == "" {
		return nil, errors.New("Blink is not signed in. Add it in Settings first.")
	}
	if _, code, err := blinkDo("POST", host, blinkDevPath(d, acct, "thumbnail"), token, nil); err != nil {
		return nil, err
	} else if code >= 300 {
		return nil, errors.New("Blink would not take a picture right now (the camera may be offline or asleep).")
	}
	time.Sleep(3 * time.Second)
	m, host2, token2, err := blinkHomescreen()
	if err != nil {
		return nil, err
	}
	var path string
	for _, c := range sliceOf(m[map[string]string{"camera": "cameras", "mini": "owls", "doorbell": "doorbells"}[d.Kind]]) {
		if i64(c["id"]) == d.Camera {
			path = str2(c, "thumbnail")
		}
	}
	if path == "" {
		return nil, errors.New("Blink did not give a picture back.")
	}
	req, _ := http.NewRequest("GET", blinkScheme+"://"+host2+path+".jpg", nil)
	req.Header.Set("TOKEN-AUTH", token2)
	resp, err := blinkClient.Do(req)
	if err != nil {
		return nil, err
	}
	defer resp.Body.Close()
	b, _ := io.ReadAll(io.LimitReader(resp.Body, 6<<20))
	if !bytes.HasPrefix(b, []byte{0xFF, 0xD8}) {
		return nil, errors.New("Blink did not give a picture back.")
	}
	return b, nil
}

// Tries for a standard, playable video address. Blink does not always give one (newer camera
// generations use their own protocol instead); when it does not, the caller falls back to a
// fresh picture rather than opening something that will not play.
func blinkLiveURL(id string) (string, error) {
	d, ok := blinkParseID(id)
	if !ok {
		return "", errors.New("unknown Blink camera")
	}
	stMu.Lock()
	host, token, acct := st.Blink.Host, unlock(st.Blink.Token), st.Blink.Acct
	stMu.Unlock()
	if host == "" || token == "" {
		return "", errors.New("Blink is not signed in.")
	}
	m, code, err := blinkDo("POST", host, blinkDevPath(d, acct, "liveview"), token, nil)
	if err != nil {
		return "", err
	}
	if code >= 300 {
		return "", errors.New("Blink refused to start live video.")
	}
	server := str2(m, "server")
	if !strings.HasPrefix(server, "rtsp") {
		return "", errors.New("This camera does not offer standard live video through this method; showing a fresh picture instead.")
	}
	return server, nil
}

func blinkWatch(c camera) string {
	if u, err := blinkLiveURL(c.ID); err == nil {
		return watchCamera(camera{ID: c.ID, Name: c.Name, Kind: "rtsp", URL: u})
	}
	popup(localView("/view/camera?id="+url.QueryEscape(c.ID)+"&k=blink&n="+url.QueryEscape(c.Name)), 720, 460)
	return "A fresh picture from " + c.Name + " is open in a small window (Blink cameras do not give continuous live video here, only pictures on request)."
}
