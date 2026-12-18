// smarttv.go — Samsung (Tizen) and LG (webOS) smart TVs on the user's own network.
// Both TVs have a built-in remote-control service that a program can use: the first
// time, the TV asks on screen "Allow this device?"; the key the TV then hands back is
// kept encrypted for this Windows account. Only home-network addresses are contacted.
package main

import (
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"net/http"
	"net/url"
	"strings"
	"time"
)

var tvPorts = struct{ samsung, lgTLS, lg string }{"8002", "3001", "3000"} // variables so tests can point elsewhere

var errAllow = errors.New("The TV is asking on its screen: choose Allow with the TV remote, then ask me again.")

func tvDown(what string) error {
	return fmt.Errorf("The %s does not answer. Is it on (not fully off), on the same Wi-Fi, and is the network remote control allowed in its settings?", what)
}

// ---------- Samsung ----------

var samKeys = map[string]string{"home": "KEY_HOME", "back": "KEY_RETURN", "play": "KEY_PLAY", "pause": "KEY_PAUSE", "select": "KEY_ENTER", "ok": "KEY_ENTER",
	"up": "KEY_UP", "down": "KEY_DOWN", "left": "KEY_LEFT", "right": "KEY_RIGHT", "forward": "KEY_FF", "rewind": "KEY_REWIND", "menu": "KEY_MENU", "info": "KEY_INFO",
	"volume_up": "KEY_VOLUP", "volume_down": "KEY_VOLDOWN", "mute": "KEY_MUTE", "power_off": "KEY_POWER", "power_on": "KEY_POWER", "source": "KEY_SOURCE",
	"channel_up": "KEY_CHUP", "channel_down": "KEY_CHDOWN", "guide": "KEY_GUIDE"}

var samApps = map[string]string{"netflix": "11101200001", "youtube": "111299001912", "prime video": "3201512006785", "prime": "3201512006785", "amazon prime": "3201512006785",
	"disney": "3201901017640", "disney+": "3201901017640", "spotify": "3201606009684", "apple tv": "3201807016597", "plex": "3201512006963", "rakuten": "3201511006428"}

func samsungConnect(ip string) (*tvWS, error) {
	stMu.Lock()
	tok := st.TV.Samsung
	stMu.Unlock()
	name := base64.StdEncoding.EncodeToString([]byte("Altheon"))
	u := "wss://" + net.JoinHostPort(ip, tvPorts.samsung) + "/api/v2/channels/samsung.remote.control?name=" + name
	if tok != "" {
		u += "&token=" + url.QueryEscape(tok)
	}
	c, err := tvDial(u, 5*time.Second)
	if err != nil {
		return nil, tvDown("Samsung TV")
	}
	wait := 8 * time.Second
	if tok == "" {
		wait = 35 * time.Second // the user has to find the remote and press Allow
	}
	for end := time.Now().Add(wait); time.Now().Before(end); {
		m, err := c.recv(time.Until(end))
		if err != nil {
			break
		}
		var ev struct {
			Event string `json:"event"`
			Data  struct {
				Token any `json:"token"`
			} `json:"data"`
		}
		json.Unmarshal([]byte(m), &ev)
		switch ev.Event {
		case "ms.channel.connect":
			if t := fmt.Sprint(ev.Data.Token); ev.Data.Token != nil && t != "" && t != tok {
				stMu.Lock()
				st.TV.Samsung = t
				saveStore()
				stMu.Unlock()
			}
			return c, nil
		case "ms.channel.timeOut", "ms.error":
			c.Close()
			return nil, errAllow
		}
	}
	c.Close()
	return nil, errAllow
}

func samsung(action, app, query string, times float64) string {
	ip := samIP()
	if ip == "" {
		return "No Samsung TV is set up. Settings > TVs."
	}
	a := strings.ToLower(strings.TrimSpace(action))
	var cmds []string
	if k, ok := samKeys[a]; ok {
		cmds = append(cmds, fmt.Sprintf(`{"method":"ms.remote.control","params":{"Cmd":"Click","DataOfCmd":%q,"Option":"false","TypeOfRemote":"SendRemoteKey"}}`, k))
		n := int(clampF(times, 1, 15))
		for len(cmds) < n {
			cmds = append(cmds, cmds[0])
		}
	} else if a == "launch" || a == "youtube" {
		w, meta := strings.ToLower(strings.TrimSpace(app)), ""
		if a == "youtube" {
			id := youtubeID(query)
			if id == "" {
				return "I need a YouTube link (or its 11-letter id)."
			}
			w, meta = "youtube", "v="+id
		}
		id := samApps[w]
		for n, i := range samApps {
			if id == "" && w != "" && (strings.Contains(w, n) || strings.Contains(n, w)) {
				id = i
			}
		}
		if id == "" {
			return "I only know these channels on Samsung: Netflix, YouTube, Prime Video, Disney+, Spotify, Apple TV, Plex."
		}
		cmds = append(cmds, fmt.Sprintf(`{"method":"ms.channel.emit","params":{"event":"ed.apps.launch","to":"host","data":{"action_type":"DEEP_LINK","appId":%q,"metaTag":%q}}}`, id, meta))
	} else {
		return "Unknown Samsung action."
	}
	c, err := samsungConnect(ip)
	if err != nil {
		return err.Error()
	}
	defer c.Close()
	for i, m := range cmds {
		if c.send(m) != nil {
			return tvDown("Samsung TV").Error()
		}
		if i < len(cmds)-1 {
			time.Sleep(150 * time.Millisecond)
		}
	}
	time.Sleep(200 * time.Millisecond)
	if a == "power_on" {
		return "Sent the power key. A Samsung that is fully off does not hear the network, so this only wakes one that is in standby."
	}
	return "Done: " + a + "."
}

func clampF(v, lo, hi float64) float64 {
	if v < lo {
		return lo
	}
	if v > hi {
		return hi
	}
	return v
}

func samIP() string { stMu.Lock(); defer stMu.Unlock(); return st.Set.Samsung }
func lgIP() string  { stMu.Lock(); defer stMu.Unlock(); return st.Set.LG }

// ---------- LG ----------

var lgApps = map[string]string{"netflix": "netflix", "youtube": "youtube.leanback.v4", "prime video": "amazon", "prime": "amazon", "amazon prime": "amazon",
	"disney": "com.disney.disneyplus-prod", "disney+": "com.disney.disneyplus-prod", "spotify": "spotify-beehive", "apple tv": "com.apple.appletv", "home": "com.webos.app.home",
	"hdmi 1": "com.webos.app.hdmi1", "hdmi 2": "com.webos.app.hdmi2", "hdmi 3": "com.webos.app.hdmi3", "live tv": "com.webos.app.livetv", "browser": "com.webos.app.browser"}

var lgButtons = map[string]string{"up": "UP", "down": "DOWN", "left": "LEFT", "right": "RIGHT", "select": "ENTER", "ok": "ENTER", "back": "BACK", "home": "HOME", "menu": "MENU", "info": "INFO", "exit": "EXIT"}

const lgManifest = `"manifest":{"manifestVersion":1,"permissions":["LAUNCH","LAUNCH_WEBAPP","APP_TO_APP","CONTROL_AUDIO","CONTROL_POWER","CONTROL_INPUT_MEDIA_PLAYBACK","CONTROL_INPUT_TEXT","CONTROL_MOUSE_AND_KEYBOARD","READ_INSTALLED_APPS","READ_RUNNING_APPS","TEST_OPEN","TEST_PROTECTED","CONTROL_DISPLAY","CONTROL_INPUT_JOYSTICK","CONTROL_INPUT_MEDIA_RECORDING","CONTROL_INPUT_TV","CONTROL_TV_SCREEN","CONTROL_TV_STANBY","CONTROL_BLUETOOTH","CONTROL_TIMER_INFO","READ_CURRENT_CHANNEL","READ_INPUT_DEVICE_LIST","READ_NETWORK_STATE","READ_TV_CHANNEL_LIST","WRITE_NOTIFICATION_TOAST","READ_POWER_STATE","READ_COUNTRY_INFO"]}`

type lgSock struct {
	c *tvWS
	n int
}

func lgConnect(ip string) (*lgSock, error) {
	stMu.Lock()
	key := st.TV.LG
	stMu.Unlock()
	c, err := tvDial("wss://"+net.JoinHostPort(ip, tvPorts.lgTLS), 4*time.Second) // newer sets use TLS
	if err != nil {
		c, err = tvDial("ws://"+net.JoinHostPort(ip, tvPorts.lg), 4*time.Second)
	}
	if err != nil {
		return nil, tvDown("LG TV")
	}
	ck := ""
	if key != "" {
		ck = `"client-key":` + fmt.Sprintf("%q", key) + `,`
	}
	if c.send(`{"type":"register","id":"reg","payload":{`+ck+`"forcePairing":false,"pairingType":"PROMPT",`+lgManifest+`}}`) != nil {
		c.Close()
		return nil, tvDown("LG TV")
	}
	wait := 8 * time.Second
	if key == "" {
		wait = 35 * time.Second
	}
	for end := time.Now().Add(wait); time.Now().Before(end); {
		m, err := c.recv(time.Until(end))
		if err != nil {
			break
		}
		var r struct {
			Type    string `json:"type"`
			Payload struct {
				Key string `json:"client-key"`
			} `json:"payload"`
		}
		json.Unmarshal([]byte(m), &r)
		if r.Type == "registered" {
			if r.Payload.Key != "" && r.Payload.Key != key {
				stMu.Lock()
				st.TV.LG = r.Payload.Key
				saveStore()
				stMu.Unlock()
			}
			return &lgSock{c: c}, nil
		}
		if r.Type == "error" {
			break
		}
	}
	c.Close()
	return nil, errAllow
}

func (s *lgSock) req(uri string, payload string) (map[string]any, error) {
	s.n++
	id := fmt.Sprint("c", s.n)
	if payload == "" {
		payload = "{}"
	}
	if s.c.send(fmt.Sprintf(`{"type":"request","id":%q,"uri":%q,"payload":%s}`, id, uri, payload)) != nil {
		return nil, tvDown("LG TV")
	}
	for end := time.Now().Add(6 * time.Second); time.Now().Before(end); {
		m, err := s.c.recv(time.Until(end))
		if err != nil {
			return nil, tvDown("LG TV")
		}
		var r struct {
			ID      string         `json:"id"`
			Type    string         `json:"type"`
			Error   string         `json:"error"`
			Payload map[string]any `json:"payload"`
		}
		json.Unmarshal([]byte(m), &r)
		if r.ID != id {
			continue
		}
		if r.Type == "error" {
			return nil, errors.New("The LG TV said no: " + firstLine(r.Error))
		}
		return r.Payload, nil
	}
	return nil, tvDown("LG TV")
}

func lg(action, app, query string, times float64) string {
	ip := lgIP()
	if ip == "" {
		return "No LG TV is set up. Settings > TVs."
	}
	a := strings.ToLower(strings.TrimSpace(action))
	s, err := lgConnect(ip)
	if err != nil {
		return err.Error()
	}
	defer s.c.Close()
	fail := func(err error) string { return err.Error() }
	switch a {
	case "volume_up", "volume_down":
		u := "ssap://audio/volumeUp"
		if a == "volume_down" {
			u = "ssap://audio/volumeDown"
		}
		for i := 0; i < int(clampF(times, 1, 15)); i++ {
			if _, err := s.req(u, ""); err != nil {
				return fail(err)
			}
		}
	case "mute", "unmute":
		if _, err := s.req("ssap://audio/setMute", fmt.Sprintf(`{"mute":%v}`, a == "mute")); err != nil {
			return fail(err)
		}
	case "play", "pause", "forward", "rewind":
		u := map[string]string{"play": "play", "pause": "pause", "forward": "fastForward", "rewind": "rewind"}[a]
		if _, err := s.req("ssap://media.controls/"+u, ""); err != nil {
			return fail(err)
		}
	case "power_off":
		if _, err := s.req("ssap://system/turnOff", ""); err != nil {
			return fail(err)
		}
	case "power_on":
		return "An LG that is fully off does not hear the network, so I cannot switch it on from here. Use its remote."
	case "channel_up", "channel_down":
		u := "ssap://tv/channelUp"
		if a == "channel_down" {
			u = "ssap://tv/channelDown"
		}
		if _, err := s.req(u, ""); err != nil {
			return fail(err)
		}
	case "launch", "youtube":
		w, extra := strings.ToLower(strings.TrimSpace(app)), ""
		if a == "youtube" {
			id := youtubeID(query)
			if id == "" {
				return "I need a YouTube link (or its 11-letter id)."
			}
			w, extra = "youtube", `,"contentId":"`+id+`"`
		}
		id := lgApps[w]
		for n, i := range lgApps {
			if id == "" && w != "" && (strings.Contains(w, n) || strings.Contains(n, w)) {
				id = i
			}
		}
		if id == "" {
			return "I only know these on LG: Netflix, YouTube, Prime Video, Disney+, Spotify, Apple TV, Live TV, HDMI 1-3, Browser."
		}
		if _, err := s.req("ssap://system.launcher/launch", `{"id":`+fmt.Sprintf("%q", id)+extra+`}`); err != nil {
			return fail(err)
		}
	case "message":
		q := strings.TrimSpace(query)
		if q == "" || len(q) > 120 {
			return "What should the message say?"
		}
		b, _ := json.Marshal(map[string]string{"message": q})
		if _, err := s.req("ssap://system.notifications/createToast", string(b)); err != nil {
			return fail(err)
		}
	default:
		b, ok := lgButtons[a]
		if !ok {
			return "Unknown LG action."
		}
		p, err := s.req("ssap://com.webos.service.networkinput/getPointerInputSocket", "")
		if err != nil {
			return fail(err)
		}
		path, _ := p["socketPath"].(string)
		u, perr := url.Parse(path)
		if perr != nil || path == "" || u.Hostname() != ip { // the button socket must be the TV itself
			return "The LG TV did not give a button channel."
		}
		pc, err := tvDial(path, 4*time.Second)
		if err != nil {
			return tvDown("LG TV").Error()
		}
		defer pc.Close()
		for i := 0; i < int(clampF(times, 1, 15)); i++ {
			if pc.send("type:button\nname:"+b+"\n\n") != nil {
				return tvDown("LG TV").Error()
			}
			time.Sleep(120 * time.Millisecond)
		}
	}
	return "Done: " + a + "."
}

// ---------- shared: the page and the tools ----------

// {kind:"samsung"|"lg", ip:"..."} pairs and saves (the TV asks on its screen); ip "" forgets
func hTV(w http.ResponseWriter, r *http.Request) {
	var in struct {
		Kind string  `json:"kind"`
		IP   *string `json:"ip"`
	}
	json.NewDecoder(r.Body).Decode(&in)
	if in.Kind != "samsung" && in.Kind != "lg" || in.IP == nil {
		fail(w, errors.New("unknown TV"))
		return
	}
	set := func(ip string) {
		stMu.Lock()
		if in.Kind == "samsung" {
			st.Set.Samsung = ip
			if ip == "" {
				st.TV.Samsung = ""
			}
		} else {
			st.Set.LG = ip
			if ip == "" {
				st.TV.LG = ""
			}
		}
		saveStore()
		stMu.Unlock()
	}
	if strings.TrimSpace(*in.IP) == "" {
		set("")
		reply(w, obj{"ip": ""})
		return
	}
	ip, err := rokuAddr(*in.IP)
	if err != nil {
		fail(w, err)
		return
	}
	set(ip)
	var e error
	if in.Kind == "samsung" {
		var c *tvWS
		if c, e = samsungConnect(ip); c != nil {
			c.Close()
		}
	} else {
		var c *lgSock
		if c, e = lgConnect(ip); c != nil {
			c.c.Close()
		}
	}
	if e != nil {
		fail(w, e)
		return
	}
	reply(w, obj{"ip": ip, "paired": true})
}

func tvTools() []obj {
	var t []obj
	acts := []string{"home", "back", "play", "pause", "select", "up", "down", "left", "right", "forward", "rewind", "menu", "info", "volume_up", "volume_down", "mute", "power_off", "channel_up", "channel_down", "launch", "youtube"}
	props := obj{"action": obj{"type": "string", "enum": acts}, "app": str("channel name for launch"), "query": str("YouTube link"), "times": obj{"type": "number", "description": "repeat a button, 1-15 (volume steps)"}}
	if samIP() != "" {
		t = append(t, fn("samsung_tv", "Control the user's Samsung smart TV: remote buttons, volume, open a channel (launch, app = Netflix, YouTube...), YouTube link. Cannot send this computer's video to the TV. power_off works; power_on only from standby.", []string{"action"}, props))
	}
	if lgIP() != "" {
		a2 := append(append([]string{}, acts...), "unmute", "message")
		p2 := obj{"action": obj{"type": "string", "enum": a2}, "app": str("channel name for launch"), "query": str("YouTube link, or the words for a message shown on the TV"), "times": obj{"type": "number", "description": "repeat a button, 1-15"}}
		t = append(t, fn("lg_tv", "Control the user's LG webOS smart TV: remote buttons, volume, open a channel (launch, app = Netflix, YouTube, HDMI 1, Live TV...), YouTube link, or show a short message on screen. Cannot send this computer's video to the TV.", []string{"action"}, p2))
	}
	return t
}

func runTVTool(name string, a map[string]any) (string, bool) {
	if name != "samsung_tv" && name != "lg_tv" {
		return "", false
	}
	if !current().Control {
		return "Not allowed in Settings.", true
	}
	if name == "samsung_tv" {
		return samsung(text(a, "action"), text(a, "app"), text(a, "query"), num(a, "times")), true
	}
	if strings.ToLower(text(a, "action")) == "message" {
		return lg("message", "", text(a, "query"), 0), true
	}
	return lg(text(a, "action"), text(a, "app"), text(a, "query"), num(a, "times")), true
}
