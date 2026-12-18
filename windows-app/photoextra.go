package main

import (
	"bytes"
	"encoding/json"
	"io"
	"net/http"
	"os"
	"sort"
	"strings"
	"time"
)

// Next to an agent's picture two more files can live: where the face's lips and eyes are ("meta", so the VR room can
// move them too) and a short silent video of the agent waiting ("video", played in the VR room).
func photoSide(agent, ext string) string {
	f := photoFile(agent)
	if f == "" {
		return ""
	}
	return strings.TrimSuffix(f, ".jpg") + ext
}
func photoSideAgents(ext string) []string {
	out := []string{}
	names := []string{"xiaozhi"}
	for _, a := range agents {
		names = append(names, a.Name)
	}
	for _, n := range names {
		if f := photoSide(n, ext); f != "" {
			if _, err := os.Stat(f); err == nil {
				out = append(out, n)
			}
		}
	}
	sort.Strings(out)
	return out
}

type photoMeta struct {
	IW   float64 `json:"iw"`
	IH   float64 `json:"ih"`
	MX   float64 `json:"mx"`
	MY   float64 `json:"my"`
	W    float64 `json:"W"`
	Eyes [2]struct {
		CX float64 `json:"cx"`
		L  float64 `json:"L"`
		W  float64 `json:"w"`
	} `json:"eyes"`
}

func (m photoMeta) ok() bool {
	in := func(v, a, b float64) bool { return v >= a && v <= b }
	good := in(m.IW, 64, 8192) && in(m.IH, 64, 8192) && in(m.MX, 1, m.IW-1) && in(m.MY, 1, m.IH-1) && in(m.W, 8, m.IW)
	for _, e := range m.Eyes {
		good = good && in(e.CX, 1, m.IW-1) && in(e.L, 1, m.IH-1) && in(e.W, 6, m.IW/2)
	}
	return good
}

const photoVideoMax = 11 << 20

func videoMagic(b []byte) bool {
	return len(b) > 12 && (string(b[4:8]) == "ftyp" || bytes.HasPrefix(b, []byte{0x1A, 0x45, 0xDF, 0xA3}))
}

// handles ?kind=meta and ?kind=video; reports whether it did
func hPhotoExtra(w http.ResponseWriter, r *http.Request, agent string) bool {
	kind := r.URL.Query().Get("kind")
	if kind != "meta" && kind != "video" {
		return false
	}
	ext := map[string]string{"meta": ".json", "video": ".mp4"}[kind]
	f := photoSide(agent, ext)
	switch r.Method {
	case "GET":
		b, err := os.ReadFile(f)
		if err != nil {
			http.NotFound(w, r)
			return true
		}
		if kind == "meta" {
			w.Header().Set("Content-Type", "application/json")
			w.Write(b)
		} else {
			w.Header().Set("Content-Type", "video/mp4")
			http.ServeContent(w, r, "v.mp4", time.Time{}, bytes.NewReader(b))
		}
	case "DELETE":
		os.Remove(f)
		w.Write([]byte("ok"))
	case "POST":
		b, err := io.ReadAll(io.LimitReader(r.Body, photoVideoMax+1))
		if err != nil || len(b) == 0 || len(b) > photoVideoMax {
			http.Error(w, "that file is too big (video up to 11 MB)", 400)
			return true
		}
		if kind == "meta" {
			var m photoMeta
			dec := json.NewDecoder(bytes.NewReader(b))
			dec.DisallowUnknownFields()
			if dec.Decode(&m) != nil || !m.ok() {
				http.Error(w, "bad face data", 400)
				return true
			}
			b, _ = json.Marshal(m)
		} else if !videoMagic(b) {
			http.Error(w, "that is not a video file (use an .mp4)", 400)
			return true
		}
		if err := os.WriteFile(f, b, 0o600); err != nil {
			http.Error(w, "could not save", 500)
			return true
		}
		w.Write([]byte("ok"))
	default:
		http.Error(w, "method", 405)
	}
	return true
}
