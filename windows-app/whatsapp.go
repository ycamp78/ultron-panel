// whatsapp.go — new WhatsApp messages, read from the Windows notifications that WhatsApp itself shows.
// Nothing logs in to WhatsApp and nothing is sent: tools that do so break its rules. So this knows only what Windows shows:
// messages that arrived while WhatsApp for Windows was on, until they are read or cleared. The words stay on this computer.
package main

import (
	"encoding/base64"
	"encoding/json"
	"net/http"
	"strings"
	"sync"
	"time"
)

type waMsg struct {
	From string `json:"from"` // person or group
	Text string `json:"text"`
}

// Only WhatsApp's notifications leave this script; the other programs' are skipped inside it.
const waScript = btPrelude + `$null=[Windows.UI.Notifications.Management.UserNotificationListener,Windows.UI.Notifications.Management,ContentType=WindowsRuntime]
$null=[Windows.UI.Notifications.Management.UserNotificationListenerAccessStatus,Windows.UI.Notifications.Management,ContentType=WindowsRuntime]
$null=[Windows.UI.Notifications.NotificationKinds,Windows.UI.Notifications,ContentType=WindowsRuntime]
$null=[Windows.UI.Notifications.UserNotification,Windows.UI.Notifications,ContentType=WindowsRuntime]
$l=[Windows.UI.Notifications.Management.UserNotificationListener]::Current
$a=Await ($l.RequestAccessAsync()) ([Windows.UI.Notifications.Management.UserNotificationListenerAccessStatus])
$out=@()
if("$a" -eq 'Allowed'){
 $all=Await ($l.GetNotificationsAsync([Windows.UI.Notifications.NotificationKinds]::Toast)) ([System.Collections.Generic.IReadOnlyList[Windows.UI.Notifications.UserNotification]])
 foreach($n in $all){
  $app='';try{$app=$n.AppInfo.DisplayInfo.DisplayName}catch{}
  $t=@();try{$b=$n.Notification.Visual.GetBinding('ToastGeneric');foreach($e in $b.GetTextElements()){$t+=[string]$e.Text}}catch{}
  if($t.Count -lt 1){continue}
  if($app -notmatch 'WhatsApp' -and ($t -join ' ') -notmatch 'web\.whatsapp\.com'){continue}
  $body='';if($t.Count -gt 1){$body=$t[1]}
  $out+=[pscustomobject]@{from=$t[0];text=$body}
 }
}
$j=ConvertTo-Json -InputObject ([pscustomobject]@{access="$a";items=@($out)}) -Compress -Depth 4
'B64:'+[Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($j))`

var wa struct {
	sync.Mutex
	at    time.Time
	msgs  []waMsg
	state string // ok, denied, failed
	why   string
}

func waOn() bool { jv.Lock(); defer jv.Unlock(); return jv.set.WhatsApp }

// newest first, as Windows lists them. Kept for a minute: starting PowerShell is slow.
func waRead(fresh bool) (msgs []waMsg, state, why string) {
	if !waOn() {
		return nil, "off", ""
	}
	wa.Lock()
	defer wa.Unlock()
	if !fresh && time.Since(wa.at) < time.Minute {
		return wa.msgs, wa.state, wa.why
	}
	out, _ := btRun(waScript, "", 30*time.Second)
	wa.msgs, wa.state, wa.why, wa.at = nil, "failed", "Windows did not hand over the notifications. "+clip(firstLine(out), 160), time.Now()
	i := strings.LastIndex(out, "B64:")
	if i < 0 {
		return wa.msgs, wa.state, wa.why
	}
	b, err := base64.StdEncoding.DecodeString(strings.TrimSpace(out[i+4:]))
	var o struct {
		Access string
		Items  []waMsg
	}
	if err != nil || json.Unmarshal(b, &o) != nil {
		return wa.msgs, wa.state, wa.why
	}
	if o.Access != "Allowed" {
		wa.state, wa.why = "denied", "Windows does not let programs read notifications yet. Press Open the Windows setting and switch it on."
		return wa.msgs, wa.state, wa.why
	}
	for _, m := range o.Items {
		if m.From = clip(m.From, 60); m.From != "" && !strings.EqualFold(m.From, "WhatsApp") && len(wa.msgs) < 40 {
			wa.msgs = append(wa.msgs, waMsg{m.From, clip(m.Text, 200)})
		}
	}
	wa.state, wa.why = "ok", ""
	return wa.msgs, wa.state, wa.why
}

func waFrom(ms []waMsg, max int) (names []string, more bool) {
	seen := map[string]bool{}
	for _, m := range ms {
		if !seen[m.From] {
			seen[m.From] = true
			if len(names) == max {
				return names, true
			}
			names = append(names, m.From)
		}
	}
	return
}

func hWhatsApp(w http.ResponseWriter, r *http.Request) {
	if r.URL.Query().Get("open") == "1" {
		if err := openPath("ms-settings:privacy-notifications"); err != nil {
			fail(w, err)
			return
		}
		reply(w, "ok")
		return
	}
	m, s, why := waRead(true)
	n, _ := waFrom(m, 5)
	reply(w, obj{"state": s, "why": why, "count": len(m), "from": append([]string{}, n...)})
}

// Opens a page of Windows' own Settings; only these two.
func hWinSetting(w http.ResponseWriter, r *http.Request) {
	p := map[string]string{"microphone": "ms-settings:privacy-microphone", "sound": "ms-settings:sound"}[r.URL.Query().Get("what")]
	if p == "" {
		http.NotFound(w, r)
		return
	}
	if err := openPath(p); err != nil {
		fail(w, err)
		return
	}
	reply(w, "ok")
}
