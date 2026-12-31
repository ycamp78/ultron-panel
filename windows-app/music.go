// music.go — music. Spotify can be connected to the user's own account (Authorization
// Code with PKCE: no secret is kept in this program, and the password is typed only on
// Spotify's own page). Apple Music and iTunes cannot be connected by any program that is
// not a paid Apple developer; for them, and for Spotify without a connection, the store's
// own search page opens in the user's own browser, where they are already signed in.
package main

import (
	"context"
	"crypto/rand"
	"crypto/sha256"
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"html"
	"io"
	"net/http"
	"net/url"
	"strings"
	"sync"
	"time"
)

var spotAuthURL, spotTokenURL, spotAPI = "https://accounts.spotify.com", "https://accounts.spotify.com/api/token", "https://api.spotify.com/v1"

const spotScopes = "user-modify-playback-state user-read-playback-state user-read-currently-playing"

func spotRedirect() string { return "http://127.0.0.1:" + port + "/spotify/callback" }

var (
	spMu      sync.Mutex
	spPending = map[string]struct { // state -> what the callback needs
		verifier, clientID string
		at                 time.Time
	}{}
	spAccess  string
	spExpires time.Time
)

func b64url(b []byte) string { return base64.RawURLEncoding.EncodeToString(b) }

func spotConnected() bool {
	stMu.Lock()
	defer stMu.Unlock()
	return st.Spot.Refresh != "" && st.Set.SpotifyID != ""
}

// The page's Connect button: builds Spotify's own sign-in address and opens it in the user's browser.
func hSpotConnect(w http.ResponseWriter, r *http.Request) {
	var in struct {
		ClientID string `json:"clientId"`
		Off      bool   `json:"off"`
	}
	json.NewDecoder(r.Body).Decode(&in)
	if in.Off {
		stMu.Lock()
		st.Spot = spotTok{}
		saveStore()
		stMu.Unlock()
		spMu.Lock()
		spAccess = ""
		spMu.Unlock()
		reply(w, "off")
		return
	}
	id := strings.TrimSpace(in.ClientID)
	if len(id) < 16 || len(id) > 64 || strings.ContainsAny(id, " &?=/") {
		fail(w, errors.New("That does not look like a Client ID: it is about 32 letters and digits, from your app at developer.spotify.com/dashboard."))
		return
	}
	v, s := make([]byte, 48), make([]byte, 16)
	rand.Read(v)
	rand.Read(s)
	verifier, state := b64url(v), b64url(s)
	h := sha256.Sum256([]byte(verifier))
	spMu.Lock()
	for k, p := range spPending {
		if time.Since(p.at) > 10*time.Minute {
			delete(spPending, k)
		}
	}
	spPending[state] = struct {
		verifier, clientID string
		at                 time.Time
	}{verifier, id, time.Now()}
	spMu.Unlock()
	stMu.Lock()
	st.Set.SpotifyID = id
	saveStore()
	stMu.Unlock()
	q := url.Values{"client_id": {id}, "response_type": {"code"}, "redirect_uri": {spotRedirect()}, "scope": {spotScopes},
		"code_challenge_method": {"S256"}, "code_challenge": {b64url(h[:])}, "state": {state}}
	if err := openPath(spotAuthURL + "/authorize?" + q.Encode()); err != nil {
		fail(w, err)
		return
	}
	reply(w, "opened")
}

func spotForm(f url.Values) (map[string]any, error) {
	rq, _ := http.NewRequest("POST", spotTokenURL, strings.NewReader(f.Encode()))
	rq.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	r, err := (&http.Client{Timeout: 15 * time.Second}).Do(rq)
	if err != nil {
		return nil, errors.New("Spotify could not be reached")
	}
	defer r.Body.Close()
	var m map[string]any
	json.NewDecoder(io.LimitReader(r.Body, 1<<16)).Decode(&m)
	if r.StatusCode != 200 {
		return m, fmt.Errorf("Spotify said no (%v)", m["error_description"])
	}
	return m, nil
}

func spotStore(m map[string]any) {
	spMu.Lock()
	spAccess, _ = m["access_token"].(string)
	exp, _ := m["expires_in"].(float64)
	spExpires = time.Now().Add(time.Duration(exp-60) * time.Second)
	spMu.Unlock()
	if rt, _ := m["refresh_token"].(string); rt != "" {
		stMu.Lock()
		st.Spot.Refresh = rt
		saveStore()
		stMu.Unlock()
	}
}

// Spotify sends the browser back here after the user said yes. Only a sign-in that this
// program started (right "state") is accepted.
func hSpotCallback(w http.ResponseWriter, r *http.Request) {
	w.Header().Set("Content-Type", "text/html; charset=utf-8")
	w.Header().Set("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'")
	page := func(t string) {
		fmt.Fprintf(w, `<!doctype html><meta charset=utf-8><title>Altheon</title><body style="font:20px Segoe UI,sans-serif;background:#0a0e14;color:#e8ecf3;padding:40px"><p>%s</p>`, html.EscapeString(t))
	}
	q := r.URL.Query()
	spMu.Lock()
	p, ok := spPending[q.Get("state")]
	delete(spPending, q.Get("state"))
	spMu.Unlock()
	if !hostOK(r) || !ok || time.Since(p.at) > 10*time.Minute {
		page("This sign-in was not started by Altheon, so it was ignored.")
		return
	}
	if q.Get("code") == "" {
		page("Spotify was not connected (" + q.Get("error") + "). You can close this tab.")
		return
	}
	m, err := spotForm(url.Values{"grant_type": {"authorization_code"}, "code": {q.Get("code")}, "redirect_uri": {spotRedirect()}, "client_id": {p.clientID}, "code_verifier": {p.verifier}})
	if err != nil {
		page("Spotify was not connected: " + err.Error() + ". Check that the redirect address in your Spotify app is exactly " + spotRedirect())
		return
	}
	spotStore(m)
	emit("spotify", map[string]any{"connected": true})
	page("Spotify is connected. You can close this tab and go back to Altheon.")
}

func spotToken() (string, error) {
	spMu.Lock()
	if spAccess != "" && time.Now().Before(spExpires) {
		t := spAccess
		spMu.Unlock()
		return t, nil
	}
	spMu.Unlock()
	stMu.Lock()
	rt, id := st.Spot.Refresh, st.Set.SpotifyID
	stMu.Unlock()
	if rt == "" {
		return "", errors.New("Spotify is not connected. In Settings, open Music and press Connect Spotify.")
	}
	m, err := spotForm(url.Values{"grant_type": {"refresh_token"}, "refresh_token": {rt}, "client_id": {id}})
	if err != nil {
		return "", errors.New("Spotify needs to be connected again in Settings (" + err.Error() + ")")
	}
	spotStore(m)
	spMu.Lock()
	defer spMu.Unlock()
	return spAccess, nil
}

func spotReq(method, path string, body any) (int, map[string]any, error) {
	t, err := spotToken()
	if err != nil {
		return 0, nil, err
	}
	var rd io.Reader
	if body != nil {
		b, _ := json.Marshal(body)
		rd = strings.NewReader(string(b))
	}
	rq, _ := http.NewRequestWithContext(context.Background(), method, spotAPI+path, rd)
	rq.Header.Set("Authorization", "Bearer "+t)
	if body != nil {
		rq.Header.Set("Content-Type", "application/json")
	}
	r, err := (&http.Client{Timeout: 15 * time.Second}).Do(rq)
	if err != nil {
		return 0, nil, errors.New("Spotify could not be reached")
	}
	defer r.Body.Close()
	var m map[string]any
	json.NewDecoder(io.LimitReader(r.Body, 1<<20)).Decode(&m)
	return r.StatusCode, m, nil
}

func spotMsg(code int, m map[string]any) string {
	e, _ := m["error"].(map[string]any)
	reason, _ := e["reason"].(string)
	switch {
	case code == 404 || reason == "NO_ACTIVE_DEVICE":
		return "No Spotify is open to play on. Open the Spotify app on this computer or a phone, then ask again."
	case code == 403 && reason == "PREMIUM_REQUIRED":
		return "Spotify only lets other programs play music for Premium accounts."
	case code == 401:
		return "Spotify needs to be connected again in Settings."
	case code == 429:
		return "Spotify is busy; try again in a moment."
	}
	return fmt.Sprintf("Spotify did not do it (error %d).", code)
}

// Plays what the user asked for on the Spotify that is open, via their account.
func spotPlay(query, kind string) string {
	if kind != "playlist" && kind != "album" && kind != "artist" {
		kind = "track"
	}
	code, m, err := spotReq("GET", "/search?type="+kind+"&limit=1&q="+url.QueryEscape(query), nil)
	if err != nil {
		return err.Error()
	}
	if code != 200 {
		return spotMsg(code, m)
	}
	items, _ := (m[kind+"s"].(map[string]any))["items"].([]any)
	if len(items) == 0 || items[0] == nil {
		return "Nothing called \"" + query + "\" was found on Spotify."
	}
	it := items[0].(map[string]any)
	uri, _ := it["uri"].(string)
	name, _ := it["name"].(string)
	if kind == "artist" {
		name = "songs by " + name
	}
	body := map[string]any{"context_uri": uri}
	if kind == "track" {
		body = map[string]any{"uris": []string{uri}}
	}
	code, m, err = spotReq("PUT", "/me/player/play", body)
	if err != nil {
		return err.Error()
	}
	if code == 404 { // no device is "active": use one that is open
		if id := spotDevice(true); id != "" {
			code, m, _ = spotReq("PUT", "/me/player/play?device_id="+url.QueryEscape(id), body)
		}
	}
	if code != 204 && code != 200 {
		return spotMsg(code, m)
	}
	return "Playing " + name + " on Spotify."
}

func spotControl(action string, vol float64) string {
	var code int
	var m map[string]any
	var err error
	switch action {
	case "pause":
		code, m, err = spotReq("PUT", "/me/player/pause", nil)
	case "play", "resume":
		code, m, err = spotReq("PUT", "/me/player/play", nil)
	case "next":
		code, m, err = spotReq("POST", "/me/player/next", nil)
	case "previous":
		code, m, err = spotReq("POST", "/me/player/previous", nil)
	case "volume":
		code, m, err = spotReq("PUT", fmt.Sprintf("/me/player/volume?volume_percent=%d", int(max(0, min(100, vol)))), nil)
	case "now":
		code, m, err = spotReq("GET", "/me/player/currently-playing", nil)
		if err == nil && code == 200 {
			it, _ := m["item"].(map[string]any)
			n, _ := it["name"].(string)
			as, _ := it["artists"].([]any)
			a := ""
			if len(as) > 0 {
				a, _ = as[0].(map[string]any)["name"].(string)
			}
			if n == "" {
				return "Nothing is playing on Spotify."
			}
			return "Playing now: " + n + " by " + a + "."
		}
		if err == nil && code == 204 {
			return "Nothing is playing on Spotify."
		}
	default:
		return "Unknown action."
	}
	if err != nil {
		return err.Error()
	}
	if code >= 300 {
		return spotMsg(code, m)
	}
	return "Done."
}

// ---- the choice the agent makes: connected Spotify, or the service's own page ----------------------
func musicWeb(service, q string) (string, string) {
	e := url.QueryEscape(q)
	cc := map[string]string{"it": "it", "uk": "gb", "de": "de", "fr": "fr", "es": "es", "com": "us"}[strings.ToLower(current().Country)]
	if cc == "" {
		cc = "us"
	}
	switch service {
	case "apple":
		return "https://music.apple.com/" + cc + "/search?term=" + e, "Apple Music"
	case "amazon":
		return "https://music.amazon." + map[string]string{"it": "it", "gb": "co.uk", "de": "de", "fr": "fr", "es": "es", "us": "com"}[cc] + "/search/" + url.PathEscape(q), "Amazon Music"
	case "youtube":
		return "https://music.youtube.com/search?q=" + e, "YouTube Music"
	}
	return "https://open.spotify.com/search/" + url.PathEscape(q), "Spotify"
}

func music(service, query, kind string) string {
	service = strings.ToLower(strings.TrimSpace(service))
	if service == "" {
		service = "spotify"
	}
	if service == "itunes" || service == "apple music" || service == "icloud" {
		service = "apple"
	}
	if service == "spotify" && spotConnected() {
		return spotPlay(query, kind)
	}
	if service == "spotify" {
		if s := spotOpenSearch(query); s != "" {
			return s
		}
	}
	u, name := musicWeb(service, query)
	popup(u, 1000, 720)
	return name + " is open at a search for \"" + query + "\" in a small window, in the user's own browser. They press play there. (Altheon cannot sign in to " + name + " by itself" + map[bool]string{true: "; Spotify can be connected in Settings, which needs Spotify Premium.", false: ".)"}[service == "spotify"]
}

func musicTools() []obj {
	t := []obj{fn("music", "Play music. service: spotify (the default), apple (Apple Music, iTunes), amazon (Amazon Music) or youtube. Spotify that is connected plays at once; otherwise the service's search page opens in a small window and the user presses play. Do not promise more.", []string{"query"},
		obj{"query": str("song, artist, album or playlist"), "service": obj{"type": "string", "enum": []string{"spotify", "apple", "youtube", "amazon"}}, "kind": obj{"type": "string", "enum": []string{"track", "artist", "album", "playlist"}}})}
	if spotConnected() {
		t = append(t, fn("spotify_control", "Control the user's Spotify: pause, play, next, previous, volume (0-100) or now (what is playing).", []string{"action"},
			obj{"action": obj{"type": "string", "enum": []string{"pause", "play", "next", "previous", "volume", "now"}}, "volume": obj{"type": "number", "description": "0-100"}}))
	}
	return t
}

func runMusicTool(name string, a map[string]any) (string, bool) {
	switch name {
	case "music":
		if !current().Control {
			return "Not allowed in Settings.", true
		}
		return music(text(a, "service"), text(a, "query"), text(a, "kind")), true
	case "spotify_control":
		if !current().Control {
			return "Not allowed in Settings.", true
		}
		return spotControl(text(a, "action"), num(a, "volume")), true
	}
	return "", false
}
