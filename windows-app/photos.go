package main

import (
	"bytes"
	"image"
	"image/jpeg"
	_ "image/png"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strings"
)

// Photo avatars: a picture the user chose for an agent. The picture is decoded and written again as a plain JPEG,
// so nothing but pixels is ever kept, and it is only served back to this app's own page.
var photoName = regexp.MustCompile(`^[A-Za-z0-9][A-Za-z0-9 _-]{0,23}$`)

func photoDir() string {
	d := filepath.Join(filepath.Dir(dataFile()), "photos")
	os.MkdirAll(d, 0o700)
	return d
}
func photoFile(agent string) string {
	if !photoName.MatchString(agent) {
		return ""
	}
	return filepath.Join(photoDir(), strings.ToLower(strings.ReplaceAll(agent, " ", "_"))+".jpg")
}
func photoAgents() []string {
	out := []string{}
	for _, a := range agents {
		if f := photoFile(a.Name); f != "" {
			if _, err := os.Stat(f); err == nil {
				out = append(out, a.Name)
			}
		}
	}
	if _, err := os.Stat(photoFile("xiaozhi")); err == nil {
		out = append(out, "xiaozhi")
	}
	sort.Strings(out)
	return out
}
func knownAgent(n string) bool {
	if n == "xiaozhi" {
		return true
	}
	for _, a := range agents {
		if a.Name == n {
			return true
		}
	}
	return false
}

// GET ?agent=Bob gives the picture; POST ?agent=Bob (the picture as the body) saves it; DELETE removes it.
func hPhoto(w http.ResponseWriter, r *http.Request) {
	n := r.URL.Query().Get("agent")
	f := photoFile(n)
	if f == "" || !knownAgent(n) {
		http.Error(w, "unknown agent", 400)
		return
	}
	switch r.Method {
	case "GET":
		b, err := os.ReadFile(f)
		if err != nil {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("Content-Type", "image/jpeg")
		w.Write(b)
	case "DELETE":
		os.Remove(f)
		w.Write([]byte("ok"))
	case "POST":
		b, err := io.ReadAll(io.LimitReader(r.Body, 6<<20))
		if err != nil {
			http.Error(w, "could not read the picture", 400)
			return
		}
		cfg, _, err := image.DecodeConfig(bytes.NewReader(b))
		if err != nil || cfg.Width < 64 || cfg.Height < 64 || cfg.Width > 4096 || cfg.Height > 4096 {
			http.Error(w, "that is not a usable picture (use a JPG or PNG between 64 and 4096 pixels)", 400)
			return
		}
		img, _, err := image.Decode(bytes.NewReader(b))
		if err != nil {
			http.Error(w, "that picture could not be opened", 400)
			return
		}
		var out bytes.Buffer
		if err := jpeg.Encode(&out, img, &jpeg.Options{Quality: 88}); err != nil {
			http.Error(w, "could not save the picture", 500)
			return
		}
		if err := os.WriteFile(f, out.Bytes(), 0o600); err != nil {
			http.Error(w, "could not save the picture", 500)
			return
		}
		w.Write([]byte("ok"))
	default:
		http.Error(w, "method", 405)
	}
}
