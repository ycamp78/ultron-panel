package main

import (
	"bytes"
	"image"
	"image/png"
	"net/http"
	"net/http/httptest"
	"os"
	"strings"
	"testing"
)

func TestPhotoEndpoint(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	do := func(method, q string, body []byte) *httptest.ResponseRecorder {
		r := httptest.NewRequest(method, "/api/photo?"+q, bytes.NewReader(body))
		w := httptest.NewRecorder()
		hPhoto(w, r)
		return w
	}
	var good bytes.Buffer
	png.Encode(&good, image.NewRGBA(image.Rect(0, 0, 200, 300)))
	var tiny bytes.Buffer
	png.Encode(&tiny, image.NewRGBA(image.Rect(0, 0, 10, 10)))
	for _, bad := range []string{"agent=../../x", "agent=", "agent=Nobody", "agent=Bob/../x", "agent=..%5Cx"} {
		if w := do("POST", bad, good.Bytes()); w.Code != 400 {
			t.Fatalf("%s accepted: %d", bad, w.Code)
		}
	}
	if w := do("POST", "agent=Altheon", []byte("<html>not a picture")); w.Code != 400 {
		t.Fatalf("junk accepted: %d", w.Code)
	}
	if w := do("POST", "agent=Altheon", tiny.Bytes()); w.Code != 400 {
		t.Fatalf("tiny accepted: %d", w.Code)
	}
	if w := do("POST", "agent=Altheon", good.Bytes()); w.Code != 200 {
		t.Fatalf("good refused: %d %s", w.Code, w.Body)
	}
	w := do("GET", "agent=Altheon", nil)
	if w.Code != 200 || w.Header().Get("Content-Type") != "image/jpeg" || !bytes.HasPrefix(w.Body.Bytes(), []byte{0xff, 0xd8}) {
		t.Fatalf("get: %d %s", w.Code, w.Header().Get("Content-Type"))
	}
	if l := photoAgents(); len(l) != 1 || l[0] != "Altheon" {
		t.Fatalf("list %v", l)
	}
	if w := do("PUT", "agent=Altheon", nil); w.Code != http.StatusMethodNotAllowed {
		t.Fatal("put")
	}
	do("DELETE", "agent=Altheon", nil)
	if _, err := os.Stat(photoFile("Altheon")); err == nil {
		t.Fatal("not removed")
	}
	if strings.Contains(photoFile("Altheon"), "..") {
		t.Fatal("path")
	}
}
