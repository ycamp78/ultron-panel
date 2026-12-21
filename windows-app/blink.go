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
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"net/http/cookiejar"
	"net/url"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"time"
)

var blinkClient = &http.Client{Timeout: 20 * time.Second}

// overridable so tests can point this at a local mock instead of the real Blink servers
var blinkScheme = "https"

// overridable so tests can keep every call on one mock server instead of per-region hosts
var blinkRegionHost = func(tier string) string { return "rest-" + tier + ".immedia-semi.com" }

func blinkSignedIn() bool {
	stMu.Lock()
	defer stMu.Unlock()
	return st.Blink.Host != "" && unlock(st.Blink.Token) != ""
}

// a half-finished sign-in, waiting for the one-time code; kept only in memory, for this run
var bPending struct {
	mu             sync.Mutex
	jar            http.CookieJar
	csrf, verifier string
	hwid           string
	at             time.Time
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

// ---- signing in --------------------------------------------------------------------------
// Blink retired the plain email+password request this used to use (that is the "code 426"
// error). It now goes through a full sign-in page with a one-time code, the same as a browser
// would: open the sign-in page, submit the password there, then the code if asked for one,
// and only then is a usable session issued. The exact page layout and field names are pieced
// together from the current open-source project that does this for Home Assistant (blinkpy);
// if Blink changes the page again, the clearest sign something broke here is which one of the
// steps below the error message names, in the exact wording it gives.
const (
	blinkOAuthClientID = "ios"
	blinkRedirectURI   = "immedia-blink://applinks.blink.com/signin/callback"
	blinkBrowserUA     = "Mozilla/5.0 (iPhone; CPU iPhone OS 18_7 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.1 Mobile/15E148 Safari/604.1"
	blinkTokenUA       = "Blink/2511191620 CFNetwork/3860.200.71 Darwin/25.1.0"
)

// overridable so tests can point every OAuth step at one local mock instead of Blink's real servers
var (
	blinkOAuthBase    = "https://api.oauth.blink.com"
	blinkAuthorizeURL = func() string { return blinkOAuthBase + "/oauth/v2/authorize" }
	blinkSigninURL    = func() string { return blinkOAuthBase + "/oauth/v2/signin" }
	blink2FAVerifyURL = func() string { return blinkOAuthBase + "/oauth/v2/2fa/verify" }
	blinkTokenURL     = func() string { return blinkOAuthBase + "/oauth/token" }
	blinkTierURL      = "https://rest-prod.immedia-semi.com/api/v1/users/tier_info"
)

// a device id in the shape Blink's sign-in expects (a UUID); some other value is flatly refused.
// made once and kept, like the camera's own identity with Blink.
func blinkHardwareID() string {
	stMu.Lock()
	defer stMu.Unlock()
	if len(st.Blink.HWID) != 36 {
		b := make([]byte, 16)
		rand.Read(b)
		b[6] = b[6]&0x0f | 0x40
		b[8] = b[8]&0x3f | 0x80
		h := hex.EncodeToString(b)
		st.Blink.HWID = h[0:8] + "-" + h[8:12] + "-" + h[12:16] + "-" + h[16:20] + "-" + h[20:32]
		saveStore()
	}
	return st.Blink.HWID
}

func pkcePair() (verifier, challenge string) {
	b := make([]byte, 64)
	rand.Read(b)
	verifier = b64url(b)
	h := sha256.Sum256([]byte(verifier))
	challenge = b64url(h[:])
	return
}

// one client per sign-in attempt: it must keep the cookies the sign-in page sets, and it must
// not silently follow a redirect, because the redirect itself (its Location header) is where
// the authorization code comes from.
func blinkOAuthClient() *http.Client {
	jar, _ := cookiejar.New(nil)
	return &http.Client{Timeout: 20 * time.Second, Jar: jar, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
}

func authorizeQuery(hwid, challenge string) string {
	v := url.Values{"client_id": {blinkOAuthClientID}, "code_challenge": {challenge}, "code_challenge_method": {"S256"},
		"redirect_uri": {blinkRedirectURI}, "response_type": {"code"}, "scope": {"client"}, "hardware_id": {hwid}}
	return v.Encode()
}

// a GET that is only ever used to read status and, sometimes, the Location header: the body is
// discarded either way, so this is shared by every "check the status" step below.
func oGet(c *http.Client, u string, ua string) (int, http.Header, []byte, error) {
	req, _ := http.NewRequest("GET", u, nil)
	if ua != "" {
		req.Header.Set("User-Agent", ua)
	}
	r, err := c.Do(req)
	if err != nil {
		return 0, nil, nil, err
	}
	defer r.Body.Close()
	b, _ := io.ReadAll(io.LimitReader(r.Body, 1<<20))
	return r.StatusCode, r.Header, b, nil
}

var csrfPatterns = []*regexp.Regexp{
	regexp.MustCompile(`"csrf_token"\s*:\s*"([^"]+)"`),
	regexp.MustCompile(`"csrfToken"\s*:\s*"([^"]+)"`),
	regexp.MustCompile(`name=["']csrf-token["']\s+content=["']([^"']+)["']`),
}

func extractCSRF(html string) string {
	for _, re := range csrfPatterns {
		if m := re.FindStringSubmatch(html); m != nil {
			return m[1]
		}
	}
	return ""
}

// snippetErr turns a failed step into a message that names the step and shows enough of
// Blink's own answer that, if this ever needs fixing again, the exact spot is obvious rather
// than a bare "it didn't work".
func snippetErr(step string, code int, body []byte) error {
	s := strings.TrimSpace(string(body))
	if len(s) > 200 {
		s = s[:200]
	}
	return errors.New("Blink's \"" + step + "\" step answered in a way this did not expect (code " + strconv.Itoa(code) + "). This unofficial method may be out of date. What it said: " + s)
}

func hBlinkLogin(w http.ResponseWriter, r *http.Request) {
	var in struct{ Email, Password string }
	json.NewDecoder(r.Body).Decode(&in)
	in.Email, in.Password = strings.TrimSpace(in.Email), strings.TrimSpace(in.Password)
	if in.Email == "" || in.Password == "" {
		fail(w, errors.New("Enter the email and password for the Blink account."))
		return
	}
	hwid := blinkHardwareID()
	verifier, challenge := pkcePair()
	c := blinkOAuthClient()
	q := authorizeQuery(hwid, challenge)

	if code, _, body, err := oGet(c, blinkAuthorizeURL()+"?"+q, blinkBrowserUA); err != nil {
		fail(w, err)
		return
	} else if code != 200 {
		fail(w, snippetErr("open sign-in", code, body))
		return
	}
	code, _, body, err := oGet(c, blinkSigninURL(), blinkBrowserUA)
	if err != nil {
		fail(w, err)
		return
	}
	if code != 200 {
		fail(w, snippetErr("load sign-in page", code, body))
		return
	}
	csrf := extractCSRF(string(body))
	if csrf == "" {
		fail(w, errors.New("Could not find the sign-in form's security code on Blink's page. This unofficial method may be out of date; try again later."))
		return
	}

	form := url.Values{"username": {in.Email}, "password": {in.Password}, "csrf-token": {csrf}}
	req, _ := http.NewRequest("POST", blinkSigninURL(), strings.NewReader(form.Encode()))
	req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	req.Header.Set("User-Agent", blinkBrowserUA)
	req.Header.Set("Origin", blinkOAuthBase)
	req.Header.Set("Referer", blinkSigninURL())
	resp, err := c.Do(req)
	if err != nil {
		fail(w, err)
		return
	}
	rb, _ := io.ReadAll(io.LimitReader(resp.Body, 1<<20))
	resp.Body.Close()

	switch {
	case resp.StatusCode == 412 || resp.StatusCode == 202:
		bPending.mu.Lock()
		bPending.jar, bPending.csrf, bPending.verifier, bPending.hwid, bPending.at = c.Jar, csrf, verifier, hwid, time.Now()
		bPending.mu.Unlock()
		reply(w, obj{"need2fa": true})
	case resp.StatusCode == 401 || resp.StatusCode == 400:
		fail(w, errors.New("Blink did not accept that email or password."))
	case resp.StatusCode >= 300 && resp.StatusCode < 400:
		if err := blinkFinishLogin(c, hwid, verifier); err != nil {
			fail(w, err)
			return
		}
		reply(w, obj{"ok": true})
	default:
		fail(w, snippetErr("sign in", resp.StatusCode, rb))
	}
}

func hBlinkVerify(w http.ResponseWriter, r *http.Request) {
	var in struct{ Pin string }
	json.NewDecoder(r.Body).Decode(&in)
	in.Pin = strings.TrimSpace(in.Pin)
	bPending.mu.Lock()
	jar, csrf, verifier, hwid, at := bPending.jar, bPending.csrf, bPending.verifier, bPending.hwid, bPending.at
	bPending.mu.Unlock()
	if jar == nil || time.Since(at) > 10*time.Minute {
		fail(w, errors.New("Sign in again first."))
		return
	}
	if in.Pin == "" {
		fail(w, errors.New("Enter the code Blink sent you."))
		return
	}
	c := &http.Client{Timeout: 20 * time.Second, Jar: jar, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
	b, _ := json.Marshal(obj{"csrf_token": csrf, "code": in.Pin})
	req, _ := http.NewRequest("POST", blink2FAVerifyURL(), bytes.NewReader(b))
	req.Header.Set("Content-Type", "application/json")
	req.Header.Set("User-Agent", blinkBrowserUA)
	resp, err := c.Do(req)
	if err != nil {
		fail(w, err)
		return
	}
	rb, _ := io.ReadAll(io.LimitReader(resp.Body, 1<<20))
	resp.Body.Close()
	if resp.StatusCode < 200 || resp.StatusCode >= 300 {
		if resp.StatusCode == 401 || resp.StatusCode == 400 {
			fail(w, errors.New("That code was not accepted. It may have expired; try signing in again."))
			return
		}
		fail(w, snippetErr("check the code", resp.StatusCode, rb))
		return
	}
	if err := blinkFinishLogin(c, hwid, verifier); err != nil {
		fail(w, err)
		return
	}
	bPending.mu.Lock()
	bPending.jar = nil
	bPending.mu.Unlock()
	reply(w, obj{"ok": true})
}

// gets the authorization code (from the redirect Blink sends once signed in), exchanges it for
// an access token, finds which regional server the account lives on, and stores all of it.
func blinkFinishLogin(c *http.Client, hwid, verifier string) error {
	q := authorizeQuery(hwid, "") // the challenge only matters for the very first authorize call
	code, hdr, body, err := oGet(c, blinkAuthorizeURL()+"?"+q, blinkBrowserUA)
	if err != nil {
		return err
	}
	loc := hdr.Get("Location")
	if code < 300 || code >= 400 || loc == "" {
		return snippetErr("get the authorization code", code, body)
	}
	lu, err := url.Parse(loc)
	authCode := ""
	if err == nil {
		authCode = lu.Query().Get("code")
	}
	if authCode == "" {
		return errors.New("Blink's sign-in finished but did not hand back a code. This unofficial method may be out of date; try again later.")
	}

	form := url.Values{"app_brand": {"blink"}, "client_id": {blinkOAuthClientID}, "code": {authCode}, "code_verifier": {verifier},
		"grant_type": {"authorization_code"}, "hardware_id": {hwid}, "redirect_uri": {blinkRedirectURI}, "scope": {"client"}}
	req, _ := http.NewRequest("POST", blinkTokenURL(), strings.NewReader(form.Encode()))
	req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	req.Header.Set("User-Agent", blinkTokenUA)
	resp, err := blinkClient.Do(req)
	if err != nil {
		return err
	}
	tb, _ := io.ReadAll(io.LimitReader(resp.Body, 1<<20))
	resp.Body.Close()
	if resp.StatusCode != 200 {
		return snippetErr("exchange the code for a token", resp.StatusCode, tb)
	}
	var tok map[string]any
	json.Unmarshal(tb, &tok)
	access := str2(tok, "access_token")
	refresh := str2(tok, "refresh_token")
	expires := int64(3600)
	if e, ok := tok["expires_in"].(float64); ok && e > 0 {
		expires = int64(e)
	}
	if access == "" {
		return snippetErr("exchange the code for a token", resp.StatusCode, tb)
	}

	tireq, _ := http.NewRequest("GET", blinkTierURL, nil)
	tireq.Header.Set("TOKEN-AUTH", access)
	tiresp, err := blinkClient.Do(tireq)
	if err != nil {
		return err
	}
	tib, _ := io.ReadAll(io.LimitReader(tiresp.Body, 1<<20))
	tiresp.Body.Close()
	var ti map[string]any
	json.Unmarshal(tib, &ti)
	tier := str2(ti, "tier")
	acct := i64(ti["account_id"])
	if m := sub(ti, "message"); tier == "" && m != nil {
		tier, acct = str2(m, "tier"), i64(m["account_id"])
	}
	if tiresp.StatusCode != 200 || tier == "" || acct == 0 {
		return snippetErr("find the account's server", tiresp.StatusCode, tib)
	}

	stMu.Lock()
	st.Blink.Token, st.Blink.Refresh = lock(access), lock(refresh)
	st.Blink.Expires = time.Now().Add(time.Duration(expires)*time.Second - time.Minute).Unix()
	st.Blink.Host, st.Blink.Acct, st.Blink.HWID = blinkRegionHost(tier), acct, hwid
	err = saveStore()
	stMu.Unlock()
	return err
}

// refreshes the access token when it is close to expiring, using the refresh token, so a sign-in
// kept across days does not just quietly start failing an hour in.
func blinkEnsureToken() (string, string, int64, error) {
	stMu.Lock()
	host, acct, access, refresh, expires := st.Blink.Host, st.Blink.Acct, unlock(st.Blink.Token), unlock(st.Blink.Refresh), st.Blink.Expires
	hwid := st.Blink.HWID
	stMu.Unlock()
	if host == "" || access == "" {
		return "", "", 0, errors.New("Blink is not signed in. Add it in Settings first.")
	}
	if time.Now().Unix() < expires {
		return host, access, acct, nil
	}
	if refresh == "" {
		return "", "", 0, errors.New("Blink's sign-in has expired. Sign in again in Settings.")
	}
	form := url.Values{"grant_type": {"refresh_token"}, "refresh_token": {refresh}, "client_id": {blinkOAuthClientID}, "scope": {"client"}, "hardware_id": {hwid}}
	req, _ := http.NewRequest("POST", blinkTokenURL(), strings.NewReader(form.Encode()))
	req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	req.Header.Set("User-Agent", blinkTokenUA)
	resp, err := blinkClient.Do(req)
	if err != nil {
		return "", "", 0, err
	}
	tb, _ := io.ReadAll(io.LimitReader(resp.Body, 1<<20))
	resp.Body.Close()
	if resp.StatusCode != 200 {
		return "", "", 0, errors.New("Blink's sign-in has expired. Sign in again in Settings.")
	}
	var tok map[string]any
	json.Unmarshal(tb, &tok)
	access = str2(tok, "access_token")
	if nr := str2(tok, "refresh_token"); nr != "" {
		refresh = nr
	}
	expSecs := int64(3600)
	if e, ok := tok["expires_in"].(float64); ok && e > 0 {
		expSecs = int64(e)
	}
	if access == "" {
		return "", "", 0, errors.New("Blink's sign-in has expired. Sign in again in Settings.")
	}
	stMu.Lock()
	st.Blink.Token, st.Blink.Refresh = lock(access), lock(refresh)
	st.Blink.Expires = time.Now().Add(time.Duration(expSecs)*time.Second - time.Minute).Unix()
	saveStore()
	stMu.Unlock()
	return host, access, acct, nil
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
	host, token, acct, err := blinkEnsureToken()
	if err != nil {
		return nil, "", "", err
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
	host, token, acct, err := blinkEnsureToken()
	if err != nil {
		return nil, err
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
	host, token, acct, err := blinkEnsureToken()
	if err != nil {
		return "", err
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
