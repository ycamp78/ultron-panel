// addons.go — "add-ons": small pages that an agent writes for the user. This is how
// Altheon gains new things without anyone editing the program itself.
//
// An add-on is never run before the user has read what it is and pressed Allow in
// the main window (only that window can: the agent has no way to press it). It runs
// in a closed box: no internet, no files, no camera, no microphone, no keys, and
// no way back into this program.
package main

import (
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"html"
	"net/http"
	"strings"
	"sync"
	"time"
)

type addon struct {
	ID   string `json:"id"`
	Name string `json:"name"`
	Desc string `json:"desc"`
	HTML string `json:"html"`
}

const (
	maxAddonHTML = 60 << 10
	maxAddons    = 30
)

var (
	adMu   sync.Mutex
	adPend *addon
	adOnce = map[string]time.Time{} // one-time addresses: nonce -> add-on id (stored in adIDs)
	adIDs  = map[string]string{}
)

func rnd(n int) string { b := make([]byte, n); rand.Read(b); return hex.EncodeToString(b) }

func addonByName(n string) (addon, bool) {
	n = strings.ToLower(strings.TrimSpace(n))
	stMu.Lock()
	defer stMu.Unlock()
	for _, a := range st.Addons {
		if n != "" && (strings.ToLower(a.Name) == n || strings.Contains(strings.ToLower(a.Name), n)) {
			return a, true
		}
	}
	return addon{}, false
}

// What the agent can ask: only to *propose*.
func proposeAddon(name, desc, html string) string {
	name, desc = strings.TrimSpace(name), strings.TrimSpace(desc)
	switch {
	case name == "" || len(name) > 40 || len(desc) > 400:
		return "Not proposed: it needs a short name (up to 40 letters) and a short description."
	case len(html) < 20 || len(html) > maxAddonHTML:
		return fmt.Sprintf("Not proposed: the page must be a complete HTML page of at most %d KB.", maxAddonHTML>>10)
	}
	stMu.Lock()
	n := len(st.Addons)
	stMu.Unlock()
	if _, replace := addonByName(name); !replace && n >= maxAddons {
		return "Not proposed: there are already 30 add-ons. One has to be removed first."
	}
	a := addon{Name: name, Desc: desc, HTML: html}
	adMu.Lock()
	adPend = &a
	adMu.Unlock()
	_, upd := addonByName(name)
	if !windowOpen() {
		return "Not proposed: the Altheon window must be open so the user can read it and press Allow."
	}
	emit("addon", map[string]any{"name": a.Name, "desc": a.Desc, "html": a.HTML, "update": upd})
	return "Shown to the user for approval. It is not running yet. Tell them to read it and press Allow; it opens by itself after that."
}

// Only the page's own button gets here, and it can only decide the proposal the user was shown.
func hAddonDecide(w http.ResponseWriter, r *http.Request) {
	var in struct{ Yes bool }
	json.NewDecoder(r.Body).Decode(&in)
	adMu.Lock()
	p := adPend
	adPend = nil
	adMu.Unlock()
	if p == nil {
		fail(w, errors.New("There is nothing waiting for an answer."))
		return
	}
	if !in.Yes {
		reply(w, "no")
		return
	}
	stMu.Lock()
	done := false
	for i, a := range st.Addons {
		if strings.EqualFold(a.Name, p.Name) {
			p.ID = a.ID
			st.Addons[i] = *p
			done = true
		}
	}
	if !done {
		p.ID = rnd(6)
		st.Addons = append(st.Addons, *p)
	}
	err := saveStore()
	stMu.Unlock()
	if err != nil {
		fail(w, err)
		return
	}
	openAddon(*p)
	reply(w, "ok")
}

func openAddon(a addon) {
	n := rnd(16)
	adMu.Lock()
	for k, t := range adOnce { // old unused addresses
		if time.Since(t) > time.Minute {
			delete(adOnce, k)
			delete(adIDs, k)
		}
	}
	adOnce[n], adIDs[n] = time.Now(), a.ID
	adMu.Unlock()
	popup("http://localhost:"+port+"/addon/"+n, 480, 640)
}

// The add-on's page is shown inside a frame of ours that has no way to leave: the
// frame cannot navigate the window, open windows, or load any address except its own
// one-time page. Each address works once and carries no secret, so the add-on cannot
// learn how to talk to this program.
func takeNonce(n string) (string, bool) {
	adMu.Lock()
	defer adMu.Unlock()
	t, ok := adOnce[n]
	id := adIDs[n]
	delete(adOnce, n)
	delete(adIDs, n)
	return id, ok && time.Since(t) <= 30*time.Second
}

func hAddonPage(w http.ResponseWriter, r *http.Request) {
	raw := strings.HasPrefix(r.URL.Path, "/addon/raw/")
	n := strings.TrimPrefix(strings.TrimPrefix(r.URL.Path, "/addon/"), "raw/")
	id, ok := takeNonce(n)
	if !hostOK(r) || !ok {
		http.NotFound(w, r)
		return
	}
	var a addon
	stMu.Lock()
	for _, x := range st.Addons {
		if x.ID == id {
			a = x
		}
	}
	stMu.Unlock()
	if a.ID == "" {
		http.NotFound(w, r)
		return
	}
	h := w.Header()
	h.Set("Content-Type", "text/html; charset=utf-8")
	h.Set("Referrer-Policy", "no-referrer")
	h.Set("Cache-Control", "no-store")
	h.Set("X-Content-Type-Options", "nosniff")
	if !raw { // the frame around it
		n2 := rnd(16)
		adMu.Lock()
		adOnce[n2], adIDs[n2] = time.Now(), a.ID
		adMu.Unlock()
		h.Set("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; frame-src http://localhost:"+port+"/addon/raw/ http://127.0.0.1:"+port+"/addon/raw/; frame-ancestors 'none'")
		h.Set("X-Frame-Options", "DENY")
		fmt.Fprintf(w, `<!doctype html><meta charset=utf-8><title>%s</title><style>html,body{margin:0;height:100%%;background:#0a0e14}iframe{border:0;width:100%%;height:100%%;display:block}</style><iframe sandbox="allow-scripts" referrerpolicy="no-referrer" src="/addon/raw/%s"></iframe>`, html.EscapeString(a.Name), n2)
		return
	}
	h.Set("Content-Security-Policy", "sandbox allow-scripts; default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; img-src data:; media-src data:; font-src data:; connect-src 'none'; form-action 'none'; base-uri 'none'; frame-src 'none'; frame-ancestors http://localhost:"+port+" http://127.0.0.1:"+port)
	h.Set("Permissions-Policy", "camera=(), microphone=(), geolocation=(), display-capture=(), clipboard-read=(), clipboard-write=(), usb=(), serial=(), hid=(), bluetooth=()")
	fmt.Fprint(w, a.HTML)
}

func hAddons(w http.ResponseWriter, r *http.Request) {
	q := r.URL.Query()
	if d := q.Get("del"); d != "" {
		stMu.Lock()
		k := []addon{}
		for _, a := range st.Addons {
			if a.ID != d {
				k = append(k, a)
			}
		}
		st.Addons = k
		saveStore()
		stMu.Unlock()
	}
	if o := q.Get("open"); o != "" {
		stMu.Lock()
		var hit addon
		for _, a := range st.Addons {
			if a.ID == o {
				hit = a
			}
		}
		stMu.Unlock()
		if hit.ID != "" {
			openAddon(hit)
		}
	}
	stMu.Lock()
	out := []map[string]any{}
	for _, a := range st.Addons {
		out = append(out, map[string]any{"id": a.ID, "name": a.Name, "desc": a.Desc})
	}
	stMu.Unlock()
	reply(w, out)
}

func addonTools() []obj {
	return []obj{
		fn("create_addon", "Make a new small feature for the user (a clock, a timer, a calculator, a notepad, a game, a to-do list...). You write ONE complete self-contained HTML page with inline CSS and JavaScript only. It runs in a closed box: no internet, no files, no camera or microphone, no data from Altheon, so do not promise those. The user must read it and press Allow before anything runs. Dark background, big readable text, fits a 480x640 window. To change an add-on, use the same name.",
			[]string{"name", "description", "html"}, obj{"name": str("short name"), "description": str("one or two plain sentences: what it does, for a non-programmer"), "html": str("the complete page, <!doctype html> ...")}),
		fn("open_addon", "Open one of the add-ons the user already has.", []string{"name"}, obj{"name": str("its name")}),
		fn("list_addons", "List the add-ons the user has.", nil, nil),
		fn("read_addon", "Read the page of an existing add-on, to improve it with create_addon.", []string{"name"}, obj{"name": str("its name")}),
	}
}

func runAddonTool(name string, a map[string]any) (string, bool) {
	switch name {
	case "create_addon":
		return proposeAddon(text(a, "name"), text(a, "description"), text(a, "html")), true
	case "open_addon":
		if !current().Control {
			return "Not allowed in Settings.", true
		}
		x, ok := addonByName(text(a, "name"))
		if !ok {
			return "There is no such add-on. Use list_addons.", true
		}
		openAddon(x)
		return "Opened " + x.Name + ".", true
	case "list_addons":
		stMu.Lock()
		defer stMu.Unlock()
		if len(st.Addons) == 0 {
			return "No add-ons yet.", true
		}
		s := ""
		for _, x := range st.Addons {
			s += "- " + x.Name + ": " + x.Desc + "\n"
		}
		return s, true
	case "read_addon":
		x, ok := addonByName(text(a, "name"))
		if !ok {
			return "There is no such add-on.", true
		}
		return x.HTML, true
	}
	return "", false
}
