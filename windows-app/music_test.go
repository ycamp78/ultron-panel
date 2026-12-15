package main

import (
	"crypto/sha256"
	"encoding/json"
	"fmt"
	"net/http"
	"net/http/httptest"
	"net/url"
	"strings"
	"testing"
)

func TestSpotify(t *testing.T) {
	var challenge, lastPlay string
	noDevice := false
	api := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch {
		case r.URL.Path == "/api/token":
			r.ParseForm()
			switch r.Form.Get("grant_type") {
			case "authorization_code":
				h := sha256.Sum256([]byte(r.Form.Get("code_verifier")))
				if b64url(h[:]) != challenge || r.Form.Get("client_id") != "CLIENTID1234567890abcdef" || r.Form.Get("redirect_uri") != spotRedirect() {
					w.WriteHeader(400)
					fmt.Fprint(w, `{"error":"invalid_grant","error_description":"bad verifier"}`)
					return
				}
				fmt.Fprint(w, `{"access_token":"AT1","refresh_token":"RT1","expires_in":3600}`)
			case "refresh_token":
				if r.Form.Get("refresh_token") != "RT1" {
					w.WriteHeader(400)
					return
				}
				fmt.Fprint(w, `{"access_token":"AT2","expires_in":3600}`)
			}
		case r.Header.Get("Authorization") == "":
			w.WriteHeader(401)
		case r.URL.Path == "/v1/search":
			fmt.Fprintf(w, `{"%ss":{"items":[{"name":"Bad Guy","uri":"spotify:%s:abc"}]}}`, r.URL.Query().Get("type"), r.URL.Query().Get("type"))
		case r.URL.Path == "/v1/me/player/play":
			b := new(strings.Builder)
			buf := make([]byte, 512)
			n, _ := r.Body.Read(buf)
			b.Write(buf[:n])
			lastPlay = r.URL.RawQuery + "|" + b.String()
			if noDevice && r.URL.Query().Get("device_id") == "" {
				w.WriteHeader(404)
				fmt.Fprint(w, `{"error":{"status":404,"reason":"NO_ACTIVE_DEVICE"}}`)
				return
			}
			w.WriteHeader(204)
		case r.URL.Path == "/v1/me/player/devices":
			fmt.Fprint(w, `{"devices":[{"id":"dev9","name":"PC"}]}`)
		case r.URL.Path == "/v1/me/player/currently-playing":
			fmt.Fprint(w, `{"item":{"name":"Bad Guy","artists":[{"name":"Billie Eilish"}]}}`)
		default:
			w.WriteHeader(204)
		}
	}))
	defer api.Close()
	spotAuthURL, spotTokenURL, spotAPI = api.URL, api.URL+"/api/token", api.URL+"/v1"
	st.Set.Control = true

	// connect: the address Altheon would open, then the browser coming back
	if spotConnected() {
		t.Fatal("starts disconnected")
	}
	body := strings.NewReader(`{"clientId":"CLIENTID1234567890abcdef"}`)
	rec := httptest.NewRecorder()
	hSpotConnect(rec, httptest.NewRequest("POST", "/api/spotify", body))
	if strings.Contains(rec.Body.String(), "error") {
		t.Fatal(rec.Body.String())
	}
	var state string
	spMu.Lock()
	for k, p := range spPending {
		state = k
		h := sha256.Sum256([]byte(p.verifier))
		challenge = b64url(h[:])
	}
	spMu.Unlock()
	port := port
	req := func(q string) string {
		r := httptest.NewRequest("GET", "/spotify/callback?"+q, nil)
		r.Host = "127.0.0.1:" + port
		w := httptest.NewRecorder()
		hSpotCallback(w, r)
		return w.Body.String()
	}
	if s := req("code=C&state=forged"); !strings.Contains(s, "not started by Altheon") || spotConnected() {
		t.Fatal("a forged sign-in must be ignored:", s)
	}
	if s := req("code=C&state=" + url.QueryEscape(state)); !strings.Contains(s, "is connected") || !spotConnected() {
		t.Fatal(s)
	}
	if s := req("code=C&state=" + url.QueryEscape(state)); !strings.Contains(s, "not started") {
		t.Fatal("a state works once")
	}
	// play
	if s := music("spotify", "bad guy", "track"); s != "Playing Bad Guy on Spotify." || !strings.Contains(lastPlay, `"uris":["spotify:track:abc"]`) {
		t.Fatal(s, lastPlay)
	}
	if s := music("spotify", "billie", "artist"); !strings.Contains(s, "songs by") || !strings.Contains(lastPlay, `"context_uri":"spotify:artist:abc"`) {
		t.Fatal(s, lastPlay)
	}
	noDevice = true
	if s := music("spotify", "bad guy", ""); s != "Playing Bad Guy on Spotify." || !strings.Contains(lastPlay, "device_id=dev9") {
		t.Fatal("falls back to an open device:", s, lastPlay)
	}
	if s := spotControl("now", 0); s != "Playing now: Bad Guy by Billie Eilish." {
		t.Fatal(s)
	}
	if s := spotControl("pause", 0); s != "Done." {
		t.Fatal(s)
	}
	// token refresh after it expires
	spMu.Lock()
	spAccess = ""
	spMu.Unlock()
	if s := spotControl("next", 0); s != "Done." || spAccess != "AT2" {
		t.Fatal("refresh:", s, spAccess)
	}
	// the refresh token is what is kept, encrypted for this account; the client secret does not exist
	if st.Spot.Refresh != "RT1" {
		t.Fatal(st.Spot)
	}
	b, _ := json.Marshal(publicSettings())
	if strings.Contains(string(b), "RT1") || strings.Contains(string(b), "AT") && strings.Contains(string(b), "access") {
		t.Fatal("the page must never get tokens:", string(b))
	}
	// without a connection: the service's own page opens, no login attempted
	hSpotConnect(httptest.NewRecorder(), httptest.NewRequest("POST", "/", strings.NewReader(`{"off":true}`)))
	if spotConnected() {
		t.Fatal("disconnect")
	}
	if u, n := musicWeb("apple", "Billie Eilish"); u != "https://music.apple.com/it/search?term=Billie+Eilish" && !strings.HasPrefix(u, "https://music.apple.com/") || n != "Apple Music" {
		t.Fatal(u)
	}
	if s := music("icloud", "x", ""); !strings.Contains(s, "Apple Music is open") {
		t.Fatal(s)
	}
}
