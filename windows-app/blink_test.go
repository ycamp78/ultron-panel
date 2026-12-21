package main

import (
	"bytes"
	"encoding/json"
	"image"
	"image/jpeg"
	"io"
	"net/http"
	"net/http/httptest"
	"net/url"
	"strings"
	"sync"
	"testing"
)

// TestBlinkFlow drives the whole new Blink sign-in: the OAuth2+PKCE dance (authorize, sign-in
// page with a CSRF token, credential POST, a one-time code, a token exchange, finding the
// account's server), then the same camera-listing/thumbnail/liveview calls as before, then a
// forced token refresh, then signing out. One mock server stands in for every Blink host.
func TestBlinkFlow(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	var jpg bytes.Buffer
	jpeg.Encode(&jpg, image.NewRGBA(image.Rect(0, 0, 10, 10)), nil)

	type sess struct{ state string } // "new" -> "pending2fa" -> "verified"
	var mu sync.Mutex
	sessions := map[string]*sess{}
	thumbRequested := false
	refreshed := false

	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		sid := ""
		if c, err := r.Cookie("sess"); err == nil {
			sid = c.Value
		}
		getSess := func() *sess {
			mu.Lock()
			defer mu.Unlock()
			s, ok := sessions[sid]
			if !ok {
				s = &sess{state: "new"}
				sessions[sid] = s
			}
			return s
		}

		switch {
		case r.Method == "GET" && r.URL.Path == "/oauth/v2/authorize":
			hwid := r.URL.Query().Get("hardware_id")
			if len(hwid) != 36 {
				w.WriteHeader(406) // the real Blink gives this for a non-UUID hardware_id
				return
			}
			if sid == "" {
				sid = "newsess1"
				http.SetCookie(w, &http.Cookie{Name: "sess", Value: sid})
			}
			s := getSess()
			if s.state == "verified" {
				loc := blinkRedirectURI + "?code=AUTHCODE123"
				w.Header().Set("Location", loc)
				w.WriteHeader(302)
				return
			}
			w.WriteHeader(200)
		case r.Method == "GET" && r.URL.Path == "/oauth/v2/signin":
			w.Header().Set("Content-Type", "text/html")
			io.WriteString(w, `<html><script id="oauth-args">{"csrf_token":"csrf-abc"}</script></html>`)
		case r.Method == "POST" && r.URL.Path == "/oauth/v2/signin":
			r.ParseForm()
			if r.Form.Get("username") != "me@example.com" || r.Form.Get("password") != "hunter2" {
				w.WriteHeader(401)
				return
			}
			if r.Form.Get("csrf-token") != "csrf-abc" {
				w.WriteHeader(400)
				io.WriteString(w, "missing csrf token")
				return
			}
			getSess().state = "pending2fa"
			w.WriteHeader(412)
		case r.Method == "POST" && r.URL.Path == "/oauth/v2/2fa/verify":
			var body map[string]any
			b, _ := io.ReadAll(r.Body)
			json.Unmarshal(b, &body)
			s := getSess()
			if s.state != "pending2fa" {
				w.WriteHeader(400)
				return
			}
			if body["code"] != "483920" {
				w.WriteHeader(401)
				return
			}
			s.state = "verified"
			w.WriteHeader(200)
		case r.Method == "POST" && r.URL.Path == "/oauth/token":
			r.ParseForm()
			switch r.Form.Get("grant_type") {
			case "authorization_code":
				if r.Form.Get("code") != "AUTHCODE123" || r.Form.Get("code_verifier") == "" {
					w.WriteHeader(400)
					return
				}
				json.NewEncoder(w).Encode(map[string]any{"access_token": "ACCESSTOK1", "refresh_token": "REFRESHTOK1", "expires_in": 3600})
			case "refresh_token":
				if r.Form.Get("refresh_token") != "REFRESHTOK1" {
					w.WriteHeader(400)
					return
				}
				refreshed = true
				json.NewEncoder(w).Encode(map[string]any{"access_token": "ACCESSTOK2", "refresh_token": "REFRESHTOK1", "expires_in": 3600})
			default:
				w.WriteHeader(400)
			}
		case r.Method == "GET" && r.URL.Path == "/api/v1/users/tier_info":
			if r.Header.Get("TOKEN-AUTH") == "" {
				w.WriteHeader(401)
				return
			}
			json.NewEncoder(w).Encode(map[string]any{"tier": "e007", "account_id": 111})
		case r.Method == "GET" && strings.HasSuffix(r.URL.Path, "/homescreen"):
			if r.Header.Get("TOKEN-AUTH") != "ACCESSTOK1" && r.Header.Get("TOKEN-AUTH") != "ACCESSTOK2" {
				w.WriteHeader(401)
				return
			}
			json.NewEncoder(w).Encode(map[string]any{
				"networks": []any{map[string]any{"id": 9, "name": "Home"}},
				"cameras": []any{map[string]any{"id": 55, "network_id": 9, "name": "Kitchen",
					"thumbnail": "/media/thumb_v2"}},
			})
		case r.Method == "POST" && strings.HasSuffix(r.URL.Path, "/thumbnail"):
			thumbRequested = true
			json.NewEncoder(w).Encode(map[string]any{"id": 777})
		case r.Method == "GET" && r.URL.Path == "/media/thumb_v2.jpg":
			if r.Header.Get("TOKEN-AUTH") != "ACCESSTOK1" && r.Header.Get("TOKEN-AUTH") != "ACCESSTOK2" {
				w.WriteHeader(401)
				return
			}
			w.Write(jpg.Bytes())
		case r.Method == "POST" && strings.HasSuffix(r.URL.Path, "/liveview"):
			json.NewEncoder(w).Encode(map[string]any{"server": "immis://nope"})
		default:
			w.WriteHeader(404)
		}
	}))
	defer srv.Close()
	u, _ := url.Parse(srv.URL)

	oldBase, oldScheme, oldTier, oldRegion := blinkOAuthBase, blinkScheme, blinkTierURL, blinkRegionHost
	blinkOAuthBase = srv.URL
	blinkScheme = "http"
	blinkTierURL = srv.URL + "/api/v1/users/tier_info"
	blinkRegionHost = func(string) string { return u.Host }
	defer func() {
		blinkOAuthBase, blinkScheme, blinkTierURL, blinkRegionHost = oldBase, oldScheme, oldTier, oldRegion
	}()

	// wrong password
	w := httptest.NewRecorder()
	hBlinkLogin(w, httptest.NewRequest("POST", "/api/blink/login", strings.NewReader(`{"Email":"me@example.com","Password":"wrong"}`)))
	var out map[string]any
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["error"] == nil {
		t.Fatalf("wrong password accepted: %s", w.Body)
	}

	// right password, needs a one-time code
	w = httptest.NewRecorder()
	hBlinkLogin(w, httptest.NewRequest("POST", "/api/blink/login", strings.NewReader(`{"Email":"me@example.com","Password":"hunter2"}`)))
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["need2fa"] != true {
		t.Fatalf("expected need2fa: %s", w.Body)
	}
	if blinkSignedIn() {
		t.Fatal("signed in before the code was verified")
	}

	// wrong code
	w = httptest.NewRecorder()
	hBlinkVerify(w, httptest.NewRequest("POST", "/api/blink/verify", strings.NewReader(`{"Pin":"000000"}`)))
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["error"] == nil {
		t.Fatalf("wrong code accepted: %s", w.Body)
	}

	// right code
	w = httptest.NewRecorder()
	hBlinkVerify(w, httptest.NewRequest("POST", "/api/blink/verify", strings.NewReader(`{"Pin":"483920"}`)))
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["ok"] != true || !blinkSignedIn() {
		t.Fatalf("verify failed: %s", w.Body)
	}

	// list the account's cameras
	w = httptest.NewRecorder()
	hBlinkCameras(w, httptest.NewRequest("GET", "/api/blink/cameras", nil))
	var list []map[string]any
	json.Unmarshal(w.Body.Bytes(), &list)
	if len(list) != 1 || list[0]["name"] != "Kitchen" || list[0]["added"] != false {
		t.Fatalf("cameras: %s", w.Body)
	}
	id := list[0]["id"].(string)
	if id != "9:55:camera" {
		t.Fatalf("id: %s", id)
	}

	// add it
	w = httptest.NewRecorder()
	hBlinkAdd(w, httptest.NewRequest("POST", "/api/blink/add", strings.NewReader(`{"ID":"`+id+`","Name":"Kitchen"}`)))
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["ok"] != true {
		t.Fatalf("add: %s", w.Body)
	}
	stMu.Lock()
	n := len(st.Cams)
	stMu.Unlock()
	if n != 1 {
		t.Fatalf("camera not stored: %d", n)
	}

	// a fresh picture
	b, err := blinkThumbnail(id)
	if err != nil || !thumbRequested || len(b) < 50 {
		t.Fatalf("thumbnail: %v %d", err, len(b))
	}

	// liveview that isn't a standard address falls back cleanly
	if _, err := blinkLiveURL(id); err == nil {
		t.Fatal("expected the non-rtsp liveview address to be refused")
	}

	// force the access token to look expired, then confirm a call still works by refreshing it
	stMu.Lock()
	st.Blink.Expires = 1
	stMu.Unlock()
	if _, err := blinkThumbnail(id); err != nil {
		t.Fatalf("thumbnail after forced refresh: %v", err)
	}
	if !refreshed {
		t.Fatal("expected the expired token to be refreshed")
	}

	// signing out clears it
	w = httptest.NewRecorder()
	hBlinkLogout(w, httptest.NewRequest("POST", "/api/blink/logout", nil))
	if blinkSignedIn() {
		t.Fatal("still signed in after logout")
	}
}
