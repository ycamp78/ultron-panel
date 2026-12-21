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
	"testing"
)

func TestBlinkFlow(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	var jpg bytes.Buffer
	jpeg.Encode(&jpg, image.NewRGBA(image.Rect(0, 0, 10, 10)), nil)

	thumbRequested := false
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		var body map[string]any
		if r.Body != nil {
			b, _ := io.ReadAll(r.Body)
			json.Unmarshal(b, &body)
		}
		switch {
		case r.Method == "POST" && r.URL.Path == "/api/v5/account/login":
			if body["email"] != "me@example.com" || body["password"] != "hunter2" {
				w.WriteHeader(401)
				return
			}
			json.NewEncoder(w).Encode(map[string]any{
				"auth":    map[string]any{"token": "tok1"},
				"account": map[string]any{"account_id": 111, "client_id": 222, "tier": "e007", "verification_required": true},
			})
		case r.Method == "POST" && strings.Contains(r.URL.Path, "/pin/verify"):
			if body["pin"] != "483920" {
				w.WriteHeader(400)
				json.NewEncoder(w).Encode(map[string]any{"valid": false})
				return
			}
			json.NewEncoder(w).Encode(map[string]any{"valid": true})
		case r.Method == "GET" && strings.HasSuffix(r.URL.Path, "/homescreen"):
			json.NewEncoder(w).Encode(map[string]any{
				"networks": []any{map[string]any{"id": 9, "name": "Home"}},
				"cameras": []any{map[string]any{"id": 55, "network_id": 9, "name": "Kitchen",
					"thumbnail": "/media/thumb_v2"}},
			})
		case r.Method == "POST" && strings.HasSuffix(r.URL.Path, "/thumbnail"):
			thumbRequested = true
			json.NewEncoder(w).Encode(map[string]any{"id": 777})
		case r.Method == "GET" && r.URL.Path == "/media/thumb_v2.jpg":
			if r.Header.Get("TOKEN-AUTH") != "tok1" {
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
	blinkScheme, blinkLoginHost = "http", u.Host
	oldRegion := blinkRegionHost
	blinkRegionHost = func(string) string { return u.Host }
	defer func() {
		blinkScheme, blinkLoginHost, blinkRegionHost = "https", "rest-prod.immedia-semi.com", oldRegion
	}()

	// wrong password
	w := httptest.NewRecorder()
	hBlinkLogin(w, httptest.NewRequest("POST", "/api/blink/login", strings.NewReader(`{"Email":"me@example.com","Password":"wrong"}`)))
	var out map[string]any
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["error"] == nil {
		t.Fatalf("wrong password accepted: %s", w.Body)
	}

	// right password, needs a code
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

	// signing out clears it
	w = httptest.NewRecorder()
	hBlinkLogout(w, httptest.NewRequest("POST", "/api/blink/logout", nil))
	if blinkSignedIn() {
		t.Fatal("still signed in after logout")
	}
}
