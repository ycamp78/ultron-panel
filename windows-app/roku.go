// roku.go — control of a Roku on the user's own home network through Roku's published
// "External Control Protocol" (plain HTTP on port 8060). It can find the Roku, press the
// remote's buttons, open channels, start a YouTube link and open Roku's search. It cannot
// send this computer's pictures or sound to the Roku: the Roku has no way to be handed a
// stream by an outside program. Only an address on the home network is ever contacted.
package main

import (
	"encoding/json"
	"encoding/xml"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"regexp"
	"strings"
	"time"
)

var (
	rokuSSDP = "239.255.255.250:1900"
	rokuPort = "8060"
)

type rokuDev struct {
	IP   string `json:"ip"`
	Name string `json:"name"`
}

var rokuHTTP = &http.Client{Timeout: 4 * time.Second, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}

// ok only for an address that is on the user's own network
func rokuAddr(s string) (string, error) {
	ip := net.ParseIP(strings.TrimSpace(s))
	if ip == nil || !isLAN(ip) {
		return "", errors.New("That is not an address on your home network (it looks like 192.168.1.20).")
	}
	return ip.String(), nil
}

func rokuCall(ip, method, path string) ([]byte, error) {
	req, _ := http.NewRequest(method, "http://"+net.JoinHostPort(ip, rokuPort)+path, nil)
	resp, err := rokuHTTP.Do(req)
	if err != nil {
		return nil, errors.New("The Roku does not answer. Is it on, on the same Wi-Fi, and is Settings > System > Advanced system settings > Control by mobile apps > Network access set to Default or Permissive?")
	}
	defer resp.Body.Close()
	b, _ := io.ReadAll(io.LimitReader(resp.Body, 1<<20))
	if resp.StatusCode == 403 {
		return nil, errors.New("The Roku refuses control. On the Roku open Settings > System > Advanced system settings > Control by mobile apps > Network access and choose Default or Permissive.")
	}
	if resp.StatusCode >= 300 {
		return nil, fmt.Errorf("The Roku said %d.", resp.StatusCode)
	}
	return b, nil
}

func rokuInfo(ip string) (string, error) {
	b, err := rokuCall(ip, "GET", "/query/device-info")
	if err != nil {
		return "", err
	}
	var d struct {
		XMLName xml.Name `xml:"device-info"`
		User    string   `xml:"user-device-name"`
		Friend  string   `xml:"friendly-device-name"`
		Model   string   `xml:"model-name"`
	}
	if xml.Unmarshal(b, &d) != nil {
		return "", errors.New("That address did not answer like a Roku.")
	}
	n := strings.TrimSpace(d.User)
	if n == "" {
		n = strings.TrimSpace(d.Friend)
	}
	if n == "" {
		n = strings.TrimSpace(d.Model)
	}
	if n == "" {
		n = "Roku"
	}
	if len(n) > 60 {
		n = n[:60]
	}
	return n, nil
}

// Roku boxes answer a multicast question. The address comes from who answered, never from what the answer says.
func rokuDiscover() []rokuDev {
	pc, err := net.ListenPacket("udp4", ":0")
	if err != nil {
		return nil
	}
	defer pc.Close()
	to, err := net.ResolveUDPAddr("udp4", rokuSSDP)
	if err != nil {
		return nil
	}
	msg := []byte("M-SEARCH * HTTP/1.1\r\nHost: 239.255.255.250:1900\r\nMan: \"ssdp:discover\"\r\nST: roku:ecp\r\nMX: 2\r\n\r\n")
	pc.WriteTo(msg, to)
	time.Sleep(150 * time.Millisecond)
	pc.WriteTo(msg, to)
	pc.SetReadDeadline(time.Now().Add(2500 * time.Millisecond))
	seen := map[string]bool{}
	var out []rokuDev
	buf := make([]byte, 2048)
	for len(out) < 8 {
		n, from, err := pc.ReadFrom(buf)
		if err != nil {
			break
		}
		if !strings.Contains(strings.ToLower(string(buf[:n])), "roku:ecp") {
			continue
		}
		ua, ok := from.(*net.UDPAddr)
		if !ok || !isLAN(ua.IP) || seen[ua.IP.String()] {
			continue
		}
		seen[ua.IP.String()] = true
		if name, err := rokuInfo(ua.IP.String()); err == nil {
			out = append(out, rokuDev{ua.IP.String(), name})
		}
	}
	return out
}

func rokuIP() string { stMu.Lock(); defer stMu.Unlock(); return st.Set.Roku }

// The page: {find:true} lists Rokus; {ip:"..."} saves one (checked); {ip:""} forgets it.
func hRoku(w http.ResponseWriter, r *http.Request) {
	var in struct {
		Find bool    `json:"find"`
		IP   *string `json:"ip"`
	}
	json.NewDecoder(r.Body).Decode(&in)
	if in.Find {
		l := rokuDiscover()
		if len(l) == 1 {
			stMu.Lock()
			st.Set.Roku = l[0].IP
			saveStore()
			stMu.Unlock()
		}
		reply(w, obj{"found": l, "ip": rokuIP()})
		return
	}
	if in.IP == nil {
		reply(w, obj{"ip": rokuIP()})
		return
	}
	if strings.TrimSpace(*in.IP) == "" {
		stMu.Lock()
		st.Set.Roku = ""
		saveStore()
		stMu.Unlock()
		reply(w, obj{"ip": ""})
		return
	}
	ip, err := rokuAddr(*in.IP)
	if err != nil {
		fail(w, err)
		return
	}
	name, err := rokuInfo(ip)
	if err != nil {
		fail(w, err)
		return
	}
	stMu.Lock()
	st.Set.Roku = ip
	saveStore()
	stMu.Unlock()
	reply(w, obj{"ip": ip, "name": name})
}

var rokuKeys = map[string]string{"home": "Home", "back": "Back", "play": "Play", "pause": "Play", "select": "Select", "ok": "Select",
	"up": "Up", "down": "Down", "left": "Left", "right": "Right", "forward": "Fwd", "rewind": "Rev", "replay": "InstantReplay",
	"volume_up": "VolumeUp", "volume_down": "VolumeDown", "mute": "VolumeMute", "power_off": "PowerOff", "power_on": "PowerOn", "info": "Info"}

var ytID = regexp.MustCompile(`^[A-Za-z0-9_-]{11}$`)

func youtubeID(s string) string {
	s = strings.TrimSpace(s)
	if ytID.MatchString(s) {
		return s
	}
	u, err := url.Parse(s)
	if err != nil {
		return ""
	}
	h := strings.TrimPrefix(strings.ToLower(u.Hostname()), "www.")
	var id string
	switch {
	case h == "youtu.be":
		id = strings.Trim(u.Path, "/")
	case h == "youtube.com" || h == "m.youtube.com" || h == "music.youtube.com":
		id = u.Query().Get("v")
		if p := strings.Split(strings.Trim(u.Path, "/"), "/"); id == "" && len(p) == 2 && (p[0] == "shorts" || p[0] == "live" || p[0] == "embed") {
			id = p[1]
		}
	}
	if ytID.MatchString(id) {
		return id
	}
	return ""
}

func rokuApps(ip string) (map[string]string, []string, error) {
	b, err := rokuCall(ip, "GET", "/query/apps")
	if err != nil {
		return nil, nil, err
	}
	var d struct {
		Apps []struct {
			ID   string `xml:"id,attr"`
			Name string `xml:",chardata"`
		} `xml:"app"`
	}
	if xml.Unmarshal(b, &d) != nil {
		return nil, nil, errors.New("The Roku sent a list I could not read.")
	}
	m := map[string]string{}
	var names []string
	for _, a := range d.Apps {
		n := strings.TrimSpace(a.Name)
		if n != "" && regexp.MustCompile(`^[0-9]{1,12}$`).MatchString(a.ID) {
			m[strings.ToLower(n)] = a.ID
			names = append(names, n)
		}
	}
	return m, names, nil
}

func roku(action, app, query string, times float64) string {
	ip := rokuIP()
	if ip == "" {
		return "No Roku is set up. Settings > Roku > Find my Roku."
	}
	a := strings.ToLower(strings.TrimSpace(action))
	if k, ok := rokuKeys[a]; ok {
		n := int(times)
		if n < 1 {
			n = 1
		}
		if n > 15 {
			n = 15
		}
		for i := 0; i < n; i++ {
			if _, err := rokuCall(ip, "POST", "/keypress/"+k); err != nil {
				return err.Error()
			}
			if i < n-1 {
				time.Sleep(120 * time.Millisecond)
			}
		}
		return "Done: " + a + "."
	}
	switch a {
	case "apps", "launch":
		m, names, err := rokuApps(ip)
		if err != nil {
			return err.Error()
		}
		if a == "apps" {
			return "Channels on the Roku: " + strings.Join(names, ", ") + "."
		}
		w := strings.ToLower(strings.TrimSpace(app))
		if w == "" {
			return "Which channel?"
		}
		id := m[w]
		if id == "" {
			for n, i := range m {
				if strings.Contains(n, w) || strings.Contains(w, n) {
					id = i
					break
				}
			}
		}
		if id == "" {
			return "No channel like that on the Roku. It has: " + strings.Join(names, ", ") + "."
		}
		if _, err := rokuCall(ip, "POST", "/launch/"+id); err != nil {
			return err.Error()
		}
		return "Opened " + app + " on the Roku."
	case "youtube":
		id := youtubeID(query)
		if id == "" {
			return "I need a YouTube link (or its 11-letter id). To look for something use the search action."
		}
		if _, err := rokuCall(ip, "POST", "/launch/837?contentId="+id+"&mediaType=video"); err != nil {
			return err.Error()
		}
		return "Started that YouTube video on the Roku."
	case "search":
		q := strings.TrimSpace(query)
		if q == "" || len(q) > 100 {
			return "What should I search for?"
		}
		if _, err := rokuCall(ip, "POST", "/search/browse?keyword="+url.QueryEscape(q)); err != nil {
			return err.Error()
		}
		return "Roku's search for \"" + q + "\" is on the TV. The user picks the result with the remote (or ask me to press select)."
	}
	return "Unknown Roku action."
}

func rokuTools() []obj {
	if rokuIP() == "" {
		return nil
	}
	acts := []string{"home", "back", "play", "pause", "select", "up", "down", "left", "right", "forward", "rewind", "replay", "volume_up", "volume_down", "mute", "power_off", "power_on", "info", "apps", "launch", "youtube", "search"}
	return []obj{fn("roku", "Control the user's Roku on the TV: remote buttons, open a channel (launch, app = name like Netflix), start a YouTube link (youtube, query = the link), open Roku's search (search, query). It cannot send this computer's video or sound to the Roku. Volume works only on a Roku TV.", []string{"action"},
		obj{"action": obj{"type": "string", "enum": acts}, "app": str("channel name for launch"), "query": str("search words or YouTube link"), "times": obj{"type": "number", "description": "repeat a button, 1-15 (volume steps)"}})}
}

func runRokuTool(name string, a map[string]any) (string, bool) {
	if name != "roku" {
		return "", false
	}
	if !current().Control {
		return "Not allowed in Settings.", true
	}
	return roku(text(a, "action"), text(a, "app"), text(a, "query"), num(a, "times")), true
}
