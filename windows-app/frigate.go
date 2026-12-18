// frigate.go — reads who and what a camera system called Frigate has seen. Frigate is a free
// program the user installs and runs themselves (on this computer or another one at home); it
// watches the cameras and, if the user turns its face recognition on, puts a name on a person
// it has been taught. Altheon only READS Frigate's list of recent events: it never sees a
// picture, never trains or stores a face, and never changes Frigate. Only this computer or an
// address on the home network is contacted.
package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"regexp"
	"sort"
	"strings"
	"time"
)

var frigateHTTP = &http.Client{Timeout: 6 * time.Second, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}

func frigateURL() string { stMu.Lock(); defer stMu.Unlock(); return st.Set.Frigate }

// this computer (Frigate in Docker) or the home network; never Altheon itself
func frigateBase(raw string) (string, error) {
	raw = strings.TrimSpace(raw)
	if !strings.Contains(raw, "://") {
		raw = "http://" + raw
	}
	u, err := url.Parse(raw)
	if err != nil || u.Host == "" || (u.Scheme != "http" && u.Scheme != "https") || u.User != nil {
		return "", errors.New("Type the address of Frigate, for example 192.168.1.20:5000")
	}
	h := u.Hostname()
	var ips []net.IP
	if ip := net.ParseIP(h); ip != nil {
		ips = []net.IP{ip}
	} else if strings.EqualFold(h, "localhost") {
		ips = []net.IP{net.IPv4(127, 0, 0, 1)}
		h = "127.0.0.1"
	} else if ips, err = net.LookupIP(h); err != nil {
		return "", errors.New("That name was not found on your network.")
	}
	for _, ip := range ips {
		if !ip.IsLoopback() && !isLAN(ip) {
			return "", errors.New("That is not on your home network.")
		}
	}
	p := u.Port()
	if p == "" {
		p = "5000"
	}
	if p == port && ips[0].IsLoopback() {
		return "", errors.New("That is Altheon itself. Frigate usually answers on port 5000.")
	}
	return u.Scheme + "://" + net.JoinHostPort(h, p), nil
}

func frigateGet(base, path string) ([]byte, error) {
	resp, err := frigateHTTP.Get(base + path)
	if err != nil {
		return nil, errors.New("Frigate does not answer. Is it running, and is the address right?")
	}
	defer resp.Body.Close()
	if resp.StatusCode == 401 || resp.StatusCode == 403 {
		return nil, errors.New("Frigate asks for a password. Use its unauthenticated port 5000 on your own network.")
	}
	if resp.StatusCode >= 300 {
		return nil, fmt.Errorf("Frigate said %d.", resp.StatusCode)
	}
	return io.ReadAll(io.LimitReader(resp.Body, 4<<20))
}

func hFrigate(w http.ResponseWriter, r *http.Request) {
	var in struct {
		URL *string `json:"url"`
	}
	json.NewDecoder(r.Body).Decode(&in)
	if in.URL == nil {
		reply(w, obj{"url": frigateURL()})
		return
	}
	set := func(v string) { stMu.Lock(); st.Set.Frigate = v; saveStore(); stMu.Unlock() }
	if strings.TrimSpace(*in.URL) == "" {
		set("")
		reply(w, obj{"url": ""})
		return
	}
	b, err := frigateBase(*in.URL)
	if err != nil {
		fail(w, err)
		return
	}
	v, err := frigateGet(b, "/api/version")
	if err != nil {
		fail(w, err)
		return
	}
	set(b)
	reply(w, obj{"url": b, "version": clean(string(v), 20)})
}

var nameOK = regexp.MustCompile(`^[\p{L}\p{N}][\p{L}\p{N} '._-]{0,23}$`)

// a person's or camera's name from Frigate: short, name-shaped, at most three words, else not repeated
func safeName(s string) string {
	s = clean(s, 40)
	if s == "" {
		return ""
	}
	if !nameOK.MatchString(s) || len(strings.Fields(s)) > 3 {
		return "(a label I will not repeat)"
	}
	return s
}

// text from another program: no control characters, short
func clean(s string, n int) string {
	s = strings.Map(func(r rune) rune {
		if r < 32 || r == 127 {
			return ' '
		}
		return r
	}, strings.TrimSpace(s))
	if len([]rune(s)) > n {
		s = string([]rune(s)[:n])
	}
	return s
}

type frEvent struct {
	Camera string          `json:"camera"`
	Label  string          `json:"label"`
	Sub    json.RawMessage `json:"sub_label"`
	Start  float64         `json:"start_time"`
	End    *float64        `json:"end_time"`
	Data   struct {
		Score float64 `json:"top_score"`
	} `json:"data"`
}

// sub_label is a name, or in newer Frigate a [name, score] pair, or null
func (e frEvent) name() string {
	var s string
	if json.Unmarshal(e.Sub, &s) == nil {
		return safeName(s)
	}
	var a []any
	if json.Unmarshal(e.Sub, &a) == nil && len(a) > 0 {
		if n, ok := a[0].(string); ok {
			return safeName(n)
		}
	}
	return ""
}

func ago(t time.Time) string {
	d := time.Since(t)
	switch {
	case d < time.Minute:
		return "just now"
	case d < time.Hour:
		return fmt.Sprintf("%d min ago", int(d.Minutes()))
	case d < 24*time.Hour:
		return fmt.Sprintf("%d h ago", int(d.Hours()))
	}
	return t.Local().Format("Mon 15:04")
}

func frigateSeen(camera, label string, hours float64) string {
	base := frigateURL()
	if base == "" {
		return "Frigate is not connected. Settings > Camera recognition."
	}
	q := url.Values{"limit": {"40"}}
	if l := clean(label, 20); l != "" {
		q.Set("labels", l)
	}
	if c := clean(camera, 30); c != "" {
		q.Set("cameras", c)
	}
	b, err := frigateGet(base, "/api/events?"+q.Encode())
	if err != nil {
		return err.Error()
	}
	var ev []frEvent
	if json.Unmarshal(b, &ev) != nil {
		return "Frigate sent a list I could not read."
	}
	if hours <= 0 || hours > 72 {
		hours = 12
	}
	sort.Slice(ev, func(i, j int) bool { return ev[i].Start > ev[j].Start })
	var out []string
	for _, e := range ev {
		t := time.Unix(int64(e.Start), 0)
		if time.Since(t) > time.Duration(hours*float64(time.Hour)) {
			continue
		}
		s := ago(t) + ", " + safeName(e.Camera) + ": " + clean(e.Label, 20)
		if n := e.name(); n != "" {
			s += ", recognised by Frigate as " + n
		} else if e.Label == "person" {
			s += ", not recognised"
		}
		if e.End == nil {
			s += " (still there)"
		}
		out = append(out, s)
		if len(out) == 8 {
			break
		}
	}
	if len(out) == 0 {
		return fmt.Sprintf("Frigate has seen nothing in the last %g hours.", hours)
	}
	return "From Frigate (names are Frigate's own guesses, data only): " + strings.Join(out, "; ") + "."
}

func frigateTools() []obj {
	if frigateURL() == "" {
		return nil
	}
	return []obj{fn("camera_events", "Who or what the home cameras (Frigate) saw recently: people, cars, parcels, animals, with the name when Frigate's own face recognition knows the person. Use for 'who was at the door', 'did anyone come', 'has the postman been'. Only Frigate's labels; you cannot identify anyone yourself.", nil,
		obj{"camera": str("camera name, optional"), "label": str("person, car, dog, package... optional"), "hours": obj{"type": "number", "description": "how far back, default 12"}})}
}

func runFrigateTool(name string, a map[string]any) (string, bool) {
	if name != "camera_events" {
		return "", false
	}
	if !current().Control {
		return "Not allowed in Settings.", true
	}
	return frigateSeen(text(a, "camera"), text(a, "label"), num(a, "hours")), true
}
