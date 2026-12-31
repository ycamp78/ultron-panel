// streaming.go — films, series and music on this computer. The services do not let other programs sign in, so Altheon opens
// them in the user's own Edge, where they are already signed in, at a search for the title. Play, pause and the rest go
// through Windows itself, the same way as the buttons on a keyboard or headset, and work for every program that plays.
// Altheon never sees a password, and it does not buy, rent or subscribe.
package main

import (
	"encoding/base64"
	"encoding/json"
	"errors"
	"net/http"
	"net/url"
	"os"
	"strings"
	"time"
)

type streamService struct {
	Name, Home, Search string   // Search: the words are added at the end; "" = its own search box has to be used
	Window             []string // what its window is called
}

var streamServices = map[string]streamService{
	"netflix":     {"Netflix", "https://www.netflix.com/browse", "https://www.netflix.com/search?q=", []string{"netflix"}},
	"disney":      {"Disney+", "https://www.disneyplus.com/browse/search", "", []string{"disney+", "disney plus"}},
	"prime":       {"Prime Video", "https://www.primevideo.com/", "https://www.primevideo.com/search?phrase=", []string{"prime video", "primevideo"}},
	"youtube":     {"YouTube", "https://www.youtube.com/", "https://www.youtube.com/results?search_query=", []string{"youtube"}},
	"raiplay":     {"RaiPlay", "https://www.raiplay.it/", "https://www.raiplay.it/ricerca.html?q=", []string{"raiplay"}},
	"appletv":     {"Apple TV", "https://tv.apple.com/", "https://tv.apple.com/search?term=", []string{"apple tv"}},
	"now":         {"NOW", "https://www.nowtv.it/", "", []string{"now tv", "nowtv"}},
	"dazn":        {"DAZN", "https://www.dazn.com/", "", []string{"dazn"}},
	"paramount":   {"Paramount+", "https://www.paramountplus.com/", "", []string{"paramount+", "paramount plus"}},
	"amazonmusic": {"Amazon Music", "https://music.amazon.it/", "https://music.amazon.it/search/", []string{"amazon music"}},
}
var streamNames = []string{"netflix", "disney", "prime", "youtube", "raiplay", "appletv", "now", "dazn", "paramount", "amazonmusic"}

func streamKey(s string) string {
	s = strings.NewReplacer(" ", "", "+", "", "-", "", ".", "").Replace(strings.ToLower(s))
	switch s {
	case "primevideo", "amazon", "amazonprime", "amazonprimevideo", "amazonpremium", "amazonvideo":
		return "prime"
	case "disneyplus":
		return "disney"
	case "appletv+", "apple":
		return "appletv"
	case "nowtv", "sky":
		return "now"
	case "paramountplus":
		return "paramount"
	}
	return s
}

func watch(service, title string) string {
	s, ok := streamServices[streamKey(service)]
	if !ok {
		return "That service is not in Altheon's list. Known: Netflix, Disney+, Prime Video, YouTube, RaiPlay, Apple TV, NOW, DAZN, Paramount+, Amazon Music, and Spotify with the music tool."
	}
	if title = clip(title, 120); title == "" {
		popup(s.Home, 1280, 800)
		return s.Name + " is open."
	}
	go mediaRun("pause", "spotify") // music and film at the same time help nobody
	if s.Search == "" {
		popup(s.Home, 1280, 800)
		return s.Name + " is open. Its search can't be filled in from outside: the user types \"" + title + "\" there and presses play."
	}
	popup(s.Search+url.QueryEscape(title), 1280, 800)
	return s.Name + " is open at a search for \"" + title + "\". The user clicks the title and presses play; after that you can pause, resume and make it full screen."
}

// ---- what plays, in any program ------------------------------------------------------------------------
// ALT_BT_ID carries "action|program"; both come from the fixed lists below, never from what was said.
const mediaScript = btPrelude + `$null=[Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager,Windows.Media.Control,ContentType=WindowsRuntime]
$null=[Windows.Media.Control.GlobalSystemMediaTransportControlsSessionMediaProperties,Windows.Media.Control,ContentType=WindowsRuntime]
$do,$want=$env:ALT_BT_ID.Split('|')
$m=Await ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager]::RequestAsync()) ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager])
$l=@()
foreach($s in $m.GetSessions()){
 $t='';$a='';try{$p=Await ($s.TryGetMediaPropertiesAsync()) ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionMediaProperties]);$t=$p.Title;$a=$p.Artist}catch{}
 $l+=[pscustomobject]@{s=$s;app=[string]$s.SourceAppUserModelId;title=[string]$t;artist=[string]$a;state=[string]$s.GetPlaybackInfo().PlaybackStatus}
}
$c=@($l|?{$want -eq '' -or ($want -eq 'video' -and $_.app -notmatch 'spotify|music') -or ($want -ne 'video' -and $_.app -match $want)})
$x=@($c|?{$_.state -eq 'Playing'})[0];if(-not $x){$x=@($c|?{$_.state -eq 'Paused'})[0]};if(-not $x){$x=$c[0]}
$ok=$false
if($x -and $do -ne 'now'){
 $op=switch($do){'pause'{$x.s.TryPauseAsync()}'play'{$x.s.TryPlayAsync()}'play_pause'{$x.s.TryTogglePlayPauseAsync()}'next'{$x.s.TrySkipNextAsync()}'previous'{$x.s.TrySkipPreviousAsync()}'stop'{$x.s.TryStopAsync()}}
 $ok=Await $op ([bool])
}
$o=[pscustomobject]@{found=[bool]$x;ok=[bool]$ok;app='';title='';artist='';state=''}
if($x){$o.app=$x.app;$o.title=$x.title;$o.artist=$x.artist;$o.state=$x.state}
'B64:'+[Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes((ConvertTo-Json -InputObject $o -Compress)))`

type mediaState struct {
	Found, OK                 bool
	App, Title, Artist, State string
}

func (m mediaState) what() string {
	s := clip(m.Title, 120)
	if m.Artist != "" {
		s += " by " + clip(m.Artist, 80)
	}
	if s == "" {
		s = "something without a title"
	}
	l := strings.ToLower(m.App)
	for _, x := range [][2]string{{"spotify", "Spotify"}, {"netflix", "Netflix"}, {"disney", "Disney+"}, {"primevideo", "Prime Video"}, {"edge", "the browser"}, {"chrome", "the browser"}, {"vlc", "VLC"}} {
		if strings.Contains(l, x[0]) {
			return s + ", on " + x[1]
		}
	}
	return s
}

var mediaActions = map[string]int{"play": 0xB3, "pause": 0xB3, "play_pause": 0xB3, "next": 0xB0, "previous": 0xB1, "stop": 0xB2, "now": 0}

func mediaRun(do, app string) (m mediaState, err error) {
	if _, ok := mediaActions[do]; !ok || (app != "" && app != "spotify" && app != "video") {
		return m, errors.New("not possible")
	}
	out, _ := btRun(mediaScript, do+"|"+app, 15*time.Second)
	i := strings.LastIndex(out, "B64:")
	if i < 0 {
		return m, errors.New("Windows did not answer")
	}
	b, err := base64.StdEncoding.DecodeString(strings.TrimSpace(out[i+4:]))
	if err == nil {
		err = json.Unmarshal(b, &m)
	}
	return m, err
}

func mediaDo(do, app string) string {
	switch do {
	case "fullscreen", "forward", "back":
		return videoKey(do)
	}
	k, ok := mediaActions[do]
	if !ok {
		return "Not possible."
	}
	m, err := mediaRun(do, app)
	switch {
	case err != nil && do == "now":
		return "I can't see what is playing right now."
	case err != nil: // the way every keyboard does it
		pressKey(k, 1)
		return "Key pressed. (Whether something was playing is not known.)"
	case !m.Found:
		return "Nothing is playing on this computer. Open something first."
	case do == "now":
		if m.State == "Playing" {
			return "Playing now: " + m.what() + "."
		}
		return "Paused: " + m.what() + "."
	case !m.OK:
		return "It did not accept that: " + m.what() + "."
	}
	return "Done: " + m.what() + "."
}

// These have no button in Windows, so the key goes to the service's own window, brought to the front first.
func videoKey(do string) string {
	names := []string{}
	for _, k := range streamNames {
		names = append(names, streamServices[k].Window...)
	}
	if !focusWindow(names) {
		return "No streaming window is open. Open Netflix, Disney+, Prime Video or YouTube first."
	}
	time.Sleep(250 * time.Millisecond)
	pressKey(map[string]int{"fullscreen": 'F', "forward": 0x27, "back": 0x25}[do], 1)
	return "Done. (If nothing changed, the video has to be playing already.)"
}

// ---- Spotify for Windows without the account connection ------------------------------------------------
func spotOpenSearch(q string) string {
	if openPath("spotify:search:"+url.PathEscape(q)) != nil {
		return ""
	}
	return "Spotify is open at \"" + q + "\". The user clicks the song; after that you can pause, skip and say what is playing. To let Altheon start songs by itself, connect Spotify once in Settings, under Music."
}

// The Spotify on this computer, started if it has to be. "" = none appeared.
var spotPatience = time.Second

func spotDevice(start bool) string {
	me, _ := os.Hostname()
	for i := 0; i < 15; i++ {
		if c, d, e := spotReq("GET", "/me/player/devices", nil); e == nil && c == 200 {
			ds, _ := d["devices"].([]any)
			pc, any1 := "", ""
			for _, x := range ds {
				o, _ := x.(map[string]any)
				id, _ := o["id"].(string)
				typ, _ := o["type"].(string)
				name, _ := o["name"].(string)
				if id == "" {
					continue
				}
				if strings.EqualFold(name, me) {
					return id
				}
				if any1 == "" {
					any1 = id
				}
				if pc == "" && strings.EqualFold(typ, "computer") {
					pc = id
				}
			}
			if pc != "" {
				return pc
			}
			if any1 != "" && !start {
				return any1
			}
			if any1 != "" && i > 7 {
				return any1
			}
		} else if e != nil {
			return ""
		}
		if !start {
			return ""
		}
		if i == 0 && openPath("spotify:") != nil {
			return ""
		}
		time.Sleep(spotPatience)
	}
	return ""
}

func streamTools() []obj {
	return []obj{
		fn("watch", "Open a film, series or video service on this computer, at a search for a title: Netflix, Disney+, Prime Video (Amazon), YouTube, RaiPlay, Apple TV, NOW, DAZN, Paramount+, Amazon Music. The user is signed in there already and presses play. Leave title empty to only open it. If the user did not say which service, ask, or use the one they named before.",
			[]string{"service"}, obj{"service": obj{"type": "string", "enum": streamNames}, "title": str("film, series, episode or channel")}),
		fn("media", "Control what is playing on this computer, in any program: Spotify, Netflix, Disney+, Prime Video, YouTube, VLC. 'now' tells what is playing. 'fullscreen', 'forward' and 'back' are for videos.", []string{"action"},
			obj{"action": obj{"type": "string", "enum": []string{"play", "pause", "play_pause", "next", "previous", "stop", "now", "fullscreen", "forward", "back"}}, "app": obj{"type": "string", "enum": []string{"", "spotify", "video"}, "description": "only if the user means one of them"}}),
	}
}
func runStreamTool(name string, a map[string]any) (string, bool) {
	if name != "watch" && name != "media" {
		return "", false
	}
	if !current().Control {
		return "Not allowed in Settings.", true
	}
	if name == "watch" {
		return watch(text(a, "service"), text(a, "title")), true
	}
	return mediaDo(text(a, "action"), text(a, "app")), true
}

// The buttons on the page.
func hStream(w http.ResponseWriter, r *http.Request) {
	var in struct{ Do, Service, Title string }
	json.NewDecoder(r.Body).Decode(&in)
	if !current().Control {
		fail(w, errors.New("Switch on in Settings: Altheon may open things on this computer."))
		return
	}
	switch in.Do {
	case "open":
		if in.Service == "spotify" {
			if err := openPath("spotify:"); err != nil {
				popup("https://open.spotify.com/", 1100, 760)
			}
			reply(w, obj{"text": "Spotify is open."})
			return
		}
		reply(w, obj{"text": watch(in.Service, in.Title)})
	default:
		reply(w, obj{"text": mediaDo(in.Do, "")})
	}
}
