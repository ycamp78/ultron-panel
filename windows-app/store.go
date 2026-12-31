// store.go — settings, what the user asked to remember, reminders. Kept in the
// user's own Windows folder; the keys are encrypted for this Windows account.
package main

import (
	"encoding/base64"
	"encoding/json"
	"errors"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"
)

type settings struct {
	Key          string               `json:"key"`
	Agent        string               `json:"agent"`
	Always       bool                 `json:"always"`
	Mic          string               `json:"mic"`
	Speaker      string               `json:"speaker"`
	Sens         int                  `json:"sens"` // 0 near, 1 room, 2 far
	Volume       float64              `json:"volume"`
	Text         bool                 `json:"text"`    // show what is said
	NoGuard      bool                 `json:"noGuard"` // true = the noise guard is switched off
	City         string               `json:"city"`
	Name         string               `json:"name"`
	Look         string               `json:"look"`     // ring, face, live or photo
	VR           bool                 `json:"vr"`       // the VR room is served
	PanelIP      string               `json:"panelIp"`  // the panel that gets photos
	PhotoJaw     int                  `json:"photoJaw"` // where the mouth line sits in a photo avatar, percent from the top
	Flirt        bool                 `json:"flirt"`
	Control      bool                 `json:"control"` // may open things on this PC
	XzName       string               `json:"xzName"`
	XzURL        string               `json:"xzUrl"`
	XzToken      string               `json:"xzToken"`
	XzID         string               `json:"xzId"`
	XzMac        string               `json:"xzMac"`
	Popups       bool                 `json:"popups"` // small window for each task
	WeatherOrder []string             `json:"weatherOrder"`
	SpotifyID    string               `json:"spotifyId"`
	Brain        string               `json:"brain"`        // "" or "gemini" = Gemini, "local" = Ollama on this computer
	LocalModel   string               `json:"localModel"`   // Ollama model name
	ClaudeKey    string               `json:"claudeKey"`    // OmniRoute key, or a Claude key; kept encrypted for this Windows account
	GrokKey      string               `json:"grokKey"`      // xAI key; kept encrypted for this Windows account
	GrokCap      int                  `json:"grokCap"`      // most Grok questions a day; 0 = grokCapDefault
	ClaudeModel  string               `json:"claudeModel"`  // one of claudeModels
	Samsung      string               `json:"samsung"`      // address of the user's Samsung TV
	LG           string               `json:"lg"`           // address of the user's LG TV
	Remote       bool                 `json:"remote"`       // the phone remote is switched on
	RemotePIN    string               `json:"remotePin"`    // kept encrypted for this Windows account
	Frigate      string               `json:"frigate"`      // address of the user's Frigate camera system
	Proj         string               `json:"proj"`         // address of the user's Android projector
	Fire         string               `json:"fire"`         // address of the user's Fire TV on the home network
	Roku         string               `json:"roku"`         // address of the user's Roku on the home network
	Loc          string               `json:"loc"`          // weather place: "" = automatic, ip, gps, city
	Country      string               `json:"country"`      // shop country: it, uk, de, fr, es, com
	NoJoin       bool                 `json:"noJoin"`       // true = other agents never add something on their own
	Jarvis       bool                 `json:"jarvis"`       // Jarvis (offline, on this computer) speaks, and hears for the offline brain
	JarvisVoices map[string][2]string `json:"jarvisVoices"` // agent -> Italian, English voice
	Awake        bool                 `json:"awake"`        // 24 hours: the computer does not fall asleep while Altheon is open
	AwakeAuto    bool                 `json:"awakeAuto"`    // "Start with Windows" was switched on by that
	PCDrive      bool                 `json:"pcDrive"`      // may hand the mouse and keyboard to the Freefall helper for a task
	PCDriveMode  string               `json:"pcDriveMode"`  // "" = describe the plan only, "guide" = point at things on screen, "live" = actually click/type
}
type tvKeys struct { // pairing keys the TVs gave this program, kept encrypted for this Windows account
	Samsung string `json:"samsung"`
	LG      string `json:"lg"`
}
type spotTok struct {
	Refresh string `json:"refresh"` // kept encrypted for this Windows account
}
type blinkAccount struct {
	Token   string `json:"token"`   // access token, kept encrypted
	Refresh string `json:"refresh"` // refresh token, kept encrypted
	Expires int64  `json:"expires"` // unix time the access token should be renewed by
	Host    string `json:"host"`    // e.g. rest-prod.immedia-semi.com, found after sign-in
	Acct    int64  `json:"acct"`
	HWID    string `json:"hwid"` // this program's own device id with Blink (a UUID); stays the same once made
}
type tuyaAccount struct {
	AccessID string `json:"accessID"`
	Secret   string `json:"secret"` // kept encrypted for this Windows account
	Region   string `json:"region"` // eu, us, in or cn
}
type heater struct {
	ID      string  `json:"id"` // the device's own Tuya id
	Name    string  `json:"name"`
	Host    string  `json:"host"` // its address on the home network
	Key     string  `json:"key"`  // local key, kept encrypted for this Windows account
	Version string  `json:"version"`
	PowerDP string  `json:"powerDP"`
	SetDP   string  `json:"setDP"`
	CurDP   string  `json:"curDP"`
	SetUnit float64 `json:"setUnit"` // divide the raw target-temperature number by this for °C
	CurUnit float64 `json:"curUnit"` // divide the raw current-temperature number by this for °C

	// Tuya's cloud API names a control by a code (e.g. "switch_1") rather than the raw DP
	// number the local protocol uses; these are fetched once, at the same time as the DP
	// numbers above, so cloud control is ready to go the moment it's needed.
	PowerCode string `json:"powerCode"`
	SetCode   string `json:"setCode"`
	CurCode   string `json:"curCode"`
	// Cloud is set once local control has failed in a way that looks like a newer Tuya
	// protocol (3.4/3.5) this app's local client can't decode, so later calls go straight
	// to Tuya's cloud instead of trying and failing locally every time.
	Cloud bool `json:"cloud"`
}
type reminder struct {
	ID   int64     `json:"id"`
	At   time.Time `json:"at"`
	Text string    `json:"text"`
}
type store struct {
	Set       settings          `json:"settings"`
	Notes     []string          `json:"notes"`
	Reminders []reminder        `json:"reminders"`
	Cams      []camera          `json:"cams"`
	Names     map[string]string `json:"names"`
	Addons    []addon           `json:"addons"`
	WKeys     map[string]string `json:"wkeys"`
	Spot      spotTok           `json:"spot"`
	TV        tvKeys            `json:"tv"`
	Cals      []calSrc          `json:"cals"`
	Blink     blinkAccount      `json:"blink"`
	Tuya      tuyaAccount       `json:"tuya"`
	Heaters   []heater          `json:"heaters"`
	Grok      grokCount         `json:"grok"` // questions asked today
	Mig       int               `json:"mig"`  // settings upgrades already applied
}

var (
	stMu sync.Mutex
	st   store
)

func dataFile() string {
	d, err := os.UserConfigDir()
	if err != nil {
		d = os.TempDir()
	}
	d = filepath.Join(d, "Altheon")
	os.MkdirAll(d, 0o700)
	return filepath.Join(d, "altheon.json")
}
func lock(s string) string {
	if s == "" {
		return ""
	}
	b, err := protect([]byte(s))
	if err != nil {
		return ""
	}
	return base64.StdEncoding.EncodeToString(b)
}
func unlock(s string) string {
	b, err := base64.StdEncoding.DecodeString(s)
	if err != nil || len(b) == 0 {
		return ""
	}
	if b, err = unprotect(b); err != nil {
		return ""
	}
	return string(b)
}
func loadStore() {
	st.Set = settings{Agent: "Altheon", Look: "holo", Brain: "claude", LocalModel: defaultLocalModel, Jarvis: true, Sens: 1, Volume: .8, Text: true, Flirt: true, Control: true, Popups: true, XzName: "Emily", WeatherOrder: defaultWeatherOrder, Country: guessCountry()}
	if b, err := os.ReadFile(dataFile()); err == nil {
		st.Mig = 0
		json.Unmarshal(b, &st)
		if st.Mig < 1 { // 1.9: Meteo.it is the first choice, as asked
			has := false
			for _, id := range st.Set.WeatherOrder {
				has = has || id == "meteoit"
			}
			if !has {
				st.Set.WeatherOrder = append([]string{"meteoit"}, st.Set.WeatherOrder...)
			}
			st.Mig = 1
		}
		if st.Mig < 2 { // 1.18: the living avatars are the look from the start (changeable in Settings)
			st.Set.Look = "live"
			st.Mig = 2
		}
		if st.Mig < 3 { // 2.0: every agent is a hologram, as asked (changeable in Settings)
			st.Set.Look = "holo"
			st.Mig = 3
		}
		if st.Mig < 4 { // 2.1: the offline model in Ubuntu thinks and Jarvis speaks from the start, as asked (changeable in Settings)
			st.Set.Brain, st.Set.LocalModel, st.Set.Jarvis = "local", defaultLocalModel, true
			st.Mig = 4
		}
		if st.Mig < 5 { // 2.3: Gemini and the offline model together, as asked
			st.Set.Brain = "both"
			st.Mig = 5
		}
		if st.Mig < 6 { // 2.4: OmniRoute first; until its key is saved, Gemini and offline answer as before
			if st.Set.Brain == "both" {
				st.Set.Brain = "claude"
			}
			st.Mig = 6
		}
		st.Set.ClaudeKey, st.Set.GrokKey = unlock(st.Set.ClaudeKey), unlock(st.Set.GrokKey)
		st.Set.Key, st.Set.XzToken, st.Set.RemotePIN = unlock(st.Set.Key), unlock(st.Set.XzToken), unlock(st.Set.RemotePIN)
		for i := range st.Cams {
			st.Cams[i].Pass = unlock(st.Cams[i].Pass)
		}
		for k, v := range st.WKeys {
			st.WKeys[k] = unlock(v)
		}
		st.Spot.Refresh = unlock(st.Spot.Refresh)
		st.TV.Samsung, st.TV.LG = unlock(st.TV.Samsung), unlock(st.TV.LG)
		for i := range st.Cals {
			st.Cals[i].URL = unlock(st.Cals[i].URL)
		}
	} else {
		st.Mig = 6 // a new install already has every upgrade
	}
}

// call with stMu held
func saveStore() error {
	c := st
	c.Set.ClaudeKey, c.Set.GrokKey = lock(st.Set.ClaudeKey), lock(st.Set.GrokKey)
	c.Set.Key, c.Set.XzToken, c.Set.RemotePIN = lock(st.Set.Key), lock(st.Set.XzToken), lock(st.Set.RemotePIN)
	c.Spot.Refresh = lock(st.Spot.Refresh)
	c.TV = tvKeys{lock(st.TV.Samsung), lock(st.TV.LG)}
	c.Cals = make([]calSrc, len(st.Cals))
	for i, k := range st.Cals {
		c.Cals[i] = calSrc{k.Name, lock(k.URL)}
	}
	c.WKeys = map[string]string{}
	for k, v := range st.WKeys {
		c.WKeys[k] = lock(v)
	}
	c.Cams = make([]camera, len(st.Cams))
	for i, k := range st.Cams {
		k.Pass = lock(k.Pass)
		c.Cams[i] = k
	}
	b, _ := json.MarshalIndent(c, "", " ")
	b = keepUnknown(b)
	t := dataFile() + ".new"
	if err := os.WriteFile(t, b, 0o600); err != nil {
		return err
	}
	return os.Rename(t, dataFile())
}
func current() settings { stMu.Lock(); defer stMu.Unlock(); return st.Set }

// The page never gets the keys back, only whether they are there.
func publicSettings() map[string]any {
	s := current()
	names := []string{}
	for _, a := range agents {
		names = append(names, a.Name)
	}
	return map[string]any{"jarvis": s.Jarvis, "join": !s.NoJoin, "hasKey": s.Key != "", "hasClaude": s.ClaudeKey != "", "hasGrok": s.GrokKey != "", "grokCap": grokCap(s), "grokUsed": grokUsed(), "claudeModel": claudeModel(s), "agent": s.Agent, "always": s.Always, "mic": s.Mic, "speaker": s.Speaker, "sens": s.Sens, "volume": s.Volume,
		"text": s.Text, "guard": !s.NoGuard, "city": s.City, "name": s.Name, "flirt": s.Flirt, "look": s.Look, "photoJaw": jawPct(s.PhotoJaw), "panelIp": s.PanelIP, "photos": photoAgents(), "photoMeta": photoSideAgents(".json"), "photoVideo": photoSideAgents(".mp4"), "control": s.Control, "popups": s.Popups, "country": s.Country, "spotifyId": s.SpotifyID, "brain": s.Brain, "localModel": localModel(), "ready": s.Key != "" || s.Brain != "", "loc": s.Loc, "roku": s.Roku, "fire": s.Fire, "proj": s.Proj, "remote": s.Remote, "vr": s.VR, "frigate": s.Frigate, "samsung": s.Samsung, "lg": s.LG, "spotifyOn": spotConnected(), "weather": weatherInfo(s), "xzName": s.XzName, "xzLinked": s.XzURL != "", "agents": names, "autostart": autostart(), "version": version, "pcDrive": s.PCDrive, "pcDriveMode": s.PCDriveMode, "pcDriveReady": freefallReady()}
}
func hSettings(w http.ResponseWriter, r *http.Request) {
	if r.Method == "POST" {
		var in map[string]json.RawMessage
		if json.NewDecoder(r.Body).Decode(&in) != nil {
			fail(w, errors.New("bad settings"))
			return
		}
		if v, ok := in["autostart"]; ok {
			setAutostart(string(v) == "true")
		}
		stMu.Lock()
		s := &st.Set
		get := func(k string, p any) {
			if v, ok := in[k]; ok {
				json.Unmarshal(v, p)
			}
		}
		get("agent", &s.Agent)
		get("always", &s.Always)
		get("mic", &s.Mic)
		get("speaker", &s.Speaker)
		get("sens", &s.Sens)
		get("volume", &s.Volume)
		get("text", &s.Text)
		get("noGuard", &s.NoGuard)
		get("city", &s.City)
		get("name", &s.Name)
		get("flirt", &s.Flirt)
		get("look", &s.Look)
		get("photoJaw", &s.PhotoJaw)
		get("panelIp", &s.PanelIP)
		if a := net.ParseIP(s.PanelIP); a == nil || a.To4() == nil {
			s.PanelIP = ""
		}
		if s.PhotoJaw < 45 || s.PhotoJaw > 90 {
			s.PhotoJaw = 68
		}
		if s.Look != "ring" && s.Look != "face" && s.Look != "live" && s.Look != "photo" && s.Look != "holo" {
			s.Look = "live"
		}
		get("control", &s.Control)
		get("pcDrive", &s.PCDrive)
		get("pcDriveMode", &s.PCDriveMode)
		if s.PCDriveMode != "guide" && s.PCDriveMode != "live" {
			s.PCDriveMode = ""
		}
		if !s.PCDrive {
			s.PCDriveMode = ""
		}
		get("popups", &s.Popups)
		get("jarvis", &s.Jarvis)
		get("noJoin", &s.NoJoin)
		if v, ok := in["jarvisVoice"]; ok { // one choice at a time
			var c struct{ Agent, Voice string }
			json.Unmarshal(v, &c)
			if _, known := jarvisDefault[c.Agent]; known && jvRe.MatchString(c.Voice) {
				m := map[string][2]string{}
				for k, x := range s.JarvisVoices {
					m[k] = x
				}
				x, ok := m[c.Agent]
				if !ok {
					x = jarvisDefault[c.Agent]
				}
				if strings.HasPrefix(c.Voice, "IT") {
					x[0] = c.Voice
				} else {
					x[1] = c.Voice
				}
				m[c.Agent] = x
				s.JarvisVoices = m
			}
		}
		get("country", &s.Country)
		get("loc", &s.Loc)
		get("brain", &s.Brain)
		if s.Brain != "local" && s.Brain != "both" && s.Brain != "claude" && s.Brain != "grok" {
			s.Brain = ""
		}
		if v, ok := in["localModel"]; ok {
			var m string
			json.Unmarshal(v, &m)
			if m = strings.TrimSpace(m); m == "" || modelRe.MatchString(m) {
				s.LocalModel = m
			}
		}
		if s.Loc != "" && s.Loc != "ip" && s.Loc != "gps" && s.Loc != "city" {
			s.Loc = ""
		}
		if v, ok := in["weatherOrder"]; ok {
			var o []string
			json.Unmarshal(v, &o)
			s.WeatherOrder = cleanOrder(o)
		}
		if v, ok := in["wkeys"]; ok {
			var k map[string]string
			json.Unmarshal(v, &k)
			if st.WKeys == nil {
				st.WKeys = map[string]string{}
			}
			for id, x := range k {
				if _, ok := wFuncs[id]; ok {
					if x = strings.Join(strings.Fields(x), ""); x == "" {
						delete(st.WKeys, id)
					} else {
						st.WKeys[id] = x
					}
				}
			}
		}
		get("xzName", &s.XzName)
		if v, ok := in["key"]; ok {
			var k string
			json.Unmarshal(v, &k)
			s.Key = strings.Join(strings.Fields(k), "")
			resumeGemini()
		}
		get("claudeModel", &s.ClaudeModel)
		s.ClaudeModel = claudeModel(*s)
		if v, ok := in["grokCap"]; ok {
			var n int
			if json.Unmarshal(v, &n) == nil {
				s.GrokCap = min(max(n, 1), 5000)
			}
		}
		if v, ok := in["grokKey"]; ok { // saving a key also chooses Grok; without one, Gemini and the offline model go on
			var k string
			json.Unmarshal(v, &k)
			if s.GrokKey = strings.Join(strings.Fields(k), ""); s.GrokKey != "" {
				s.Brain = "grok"
			} else if s.Brain == "grok" {
				s.Brain = "both"
			}
			resumeGrok()
		}
		if v, ok := in["claudeKey"]; ok {
			var k string
			json.Unmarshal(v, &k)
			s.ClaudeKey = strings.Join(strings.Fields(k), "")
			resumeClaude()
		}
		if string(in["xzUnlink"]) == "true" {
			s.XzURL, s.XzToken = "", ""
			if s.Agent == "xiaozhi" {
				s.Agent = "Altheon"
			}
		}
		if s.XzName = strings.TrimSpace(s.XzName); s.XzName == "" {
			s.XzName = "Emily"
		}
		err := saveStore()
		stMu.Unlock()
		if err != nil {
			fail(w, errors.New("Windows did not let me save: "+err.Error()))
			return
		}
	}
	go claudeReady()
	reply(w, publicSettings())
}

func runReminders() {
	for {
		time.Sleep(time.Second)
		if !windowOpen() {
			continue
		}
		stMu.Lock()
		keep, due := []reminder{}, []reminder{}
		for _, r := range st.Reminders {
			if time.Now().After(r.At) {
				due = append(due, r)
			} else {
				keep = append(keep, r)
			}
		}
		if len(due) > 0 {
			st.Reminders = keep
			saveStore()
		}
		stMu.Unlock()
		for _, r := range due {
			emit("reminder", map[string]any{"text": r.Text, "late": time.Since(r.At) > 2*time.Minute, "at": r.At.Format("Mon 15:04")})
		}
	}
}

func jawPct(v int) int {
	if v < 45 || v > 90 {
		return 68
	}
	return v
}
