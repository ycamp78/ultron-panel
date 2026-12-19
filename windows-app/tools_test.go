package main

import (
	"bytes"
	"image"
	"image/jpeg"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

// These four tools are handled in runTool but were once missing from toolList(), so the
// model never knew they existed and always said no ("open device kitchen" refused even
// though the code to do it was right there). This guards against that happening again.
func TestCameraToolsAreOffered(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	stMu.Lock()
	st.Set.Control = true
	stMu.Unlock()
	names := map[string]bool{}
	for _, x := range toolList() {
		names[x["function"].(obj)["name"].(string)] = true
	}
	for _, n := range []string{"show_camera", "look_at_camera", "scan_network", "open_router"} {
		if !names[n] {
			t.Fatalf("%s is not offered to the model when Control is on", n)
		}
	}

	stMu.Lock()
	st.Set.Control = false
	stMu.Unlock()
	names = map[string]bool{}
	for _, x := range toolList() {
		names[x["function"].(obj)["name"].(string)] = true
	}
	for _, n := range []string{"show_camera", "look_at_camera", "scan_network", "open_router"} {
		if names[n] {
			t.Fatalf("%s is offered even though Control is off", n)
		}
	}
}

func TestShowCameraByVoice(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	stMu.Lock()
	st.Set.Control = true
	st.Cams = []camera{
		{ID: "1", Name: "Kitchen", Kind: "page", URL: "http://192.168.1.50/"},
		{ID: "2", Name: "Garage", Kind: "page", URL: "http://192.168.1.51/"},
	}
	stMu.Unlock()
	testLAN = "1"
	defer func() { testLAN = "" }()

	if r := runTool("show_camera", map[string]any{"name": "kitchen"}); !strings.Contains(r, "open") {
		t.Fatalf("show_camera: %s", r)
	}
	if r := runTool("show_camera", map[string]any{"name": "bathroom"}); !strings.Contains(r, "Which camera?") {
		t.Fatalf("unknown camera: %s", r)
	}
	stMu.Lock()
	st.Set.Control = false
	stMu.Unlock()
	if r := runTool("show_camera", map[string]any{"name": "kitchen"}); r != "Not allowed in Settings." {
		t.Fatalf("control off: %s", r)
	}
}

func TestLookAtCamera(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	var jpg bytes.Buffer
	jpeg.Encode(&jpg, image.NewRGBA(image.Rect(0, 0, 40, 30)), nil)
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Write(jpg.Bytes())
	}))
	defer srv.Close()
	stMu.Lock()
	st.Set.Control, st.Set.Popups = true, false
	st.Cams = []camera{{ID: "1", Name: "Kitchen", Kind: "snapshot", URL: srv.URL + "/snap.jpg"}}
	stMu.Unlock()
	testLAN = "1"
	defer func() { testLAN = "" }()
	if r := runTool("look_at_camera", map[string]any{"name": "Kitchen"}); !strings.Contains(r, "Kitchen") {
		t.Fatalf("look_at_camera: %s", r)
	}
}
