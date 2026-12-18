// bluetooth.go — pairing Bluetooth speakers, headphones and microphones from inside
// Altheon. Windows does the real work (its own Bluetooth stack, reached through the
// PowerShell that comes with Windows); this only finds the devices and presses "pair".
// The device's id never goes into the script text: it is passed in an environment
// variable after being checked, so nothing typed or heard can run as a command.
package main

import (
	"context"
	"encoding/json"
	"errors"
	"net/http"
	"os"
	"os/exec"
	"regexp"
	"strings"
	"time"
)

const btPrelude = `$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$null=[Windows.Devices.Enumeration.DeviceInformation,Windows.Devices.Enumeration,ContentType=WindowsRuntime]
$null=[Windows.Devices.Bluetooth.BluetoothDevice,Windows.Devices.Bluetooth,ContentType=WindowsRuntime]
$asTask=([System.WindowsRuntimeSystemExtensions].GetMethods()|?{$_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation` + "`" + `1'})[0]
function Await($op,$type){$t=$asTask.MakeGenericMethod($type).Invoke($null,@($op));if(-not $t.Wait(60000)){throw 'timeout'};$t.Result}
`

const btScan = btPrelude + `$props=@('System.Devices.Aep.IsConnected')
$out=@()
foreach($paired in $true,$false){
 $sel=[Windows.Devices.Bluetooth.BluetoothDevice]::GetDeviceSelectorFromPairingState($paired)
 $col=Await ([Windows.Devices.Enumeration.DeviceInformation]::FindAllAsync($sel,$props)) ([Windows.Devices.Enumeration.DeviceInformationCollection])
 foreach($d in $col){ if($d.Name){ $out+=[pscustomobject]@{id=$d.Id;name=$d.Name;paired=$paired;connected=[bool]$d.Properties['System.Devices.Aep.IsConnected']} } }
}
ConvertTo-Json -InputObject @($out) -Compress`

const btPair = btPrelude + `$di=Await ([Windows.Devices.Enumeration.DeviceInformation]::CreateFromIdAsync($env:ALT_BT_ID)) ([Windows.Devices.Enumeration.DeviceInformation])
if($di.Pairing.IsPaired){'AlreadyPaired'}else{(Await ($di.Pairing.PairAsync()) ([Windows.Devices.Enumeration.DevicePairingResult])).Status.ToString()}`

const btUnpair = btPrelude + `$di=Await ([Windows.Devices.Enumeration.DeviceInformation]::CreateFromIdAsync($env:ALT_BT_ID)) ([Windows.Devices.Enumeration.DeviceInformation])
(Await ($di.Pairing.UnpairAsync()) ([Windows.Devices.Enumeration.DeviceUnpairingResult])).Status.ToString()`

var btID = regexp.MustCompile(`^[A-Za-z0-9&#_{}:.\-\\]{1,260}$`)

// replaced in tests
var btRun = func(script, id string, wait time.Duration) (string, error) {
	ctx, cancel := context.WithTimeout(context.Background(), wait)
	defer cancel()
	c := exec.CommandContext(ctx, "powershell.exe", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-Command", script)
	c.Env = append(os.Environ(), "ALT_BT_ID="+id)
	quiet(c)
	b, err := c.CombinedOutput()
	return strings.TrimSpace(string(b)), err
}

type btDev struct {
	ID        string `json:"id"`
	Name      string `json:"name"`
	Paired    bool   `json:"paired"`
	Connected bool   `json:"connected"`
}

func btFind() ([]btDev, error) {
	out, err := btRun(btScan, "", 50*time.Second)
	if err != nil && out == "" {
		return nil, errors.New("Bluetooth pairing works on Windows only, and needs Bluetooth switched on (Windows Settings, Bluetooth & devices).")
	}
	var l []btDev
	i := strings.IndexAny(out, "[{")
	if i < 0 || json.Unmarshal([]byte(out[i:]), &l) != nil {
		return nil, errors.New("Windows could not look for Bluetooth devices: " + firstLine(out))
	}
	seen := map[string]bool{}
	var res []btDev
	for _, d := range l {
		if !btID.MatchString(d.ID) || seen[d.ID] {
			continue
		}
		seen[d.ID] = true
		if len(d.Name) > 60 {
			d.Name = d.Name[:60]
		}
		res = append(res, d)
	}
	return res, nil
}

func btAct(id string, unpair bool) (string, error) {
	if !btID.MatchString(id) {
		return "", errors.New("Unknown device.")
	}
	s := btPair
	if unpair {
		s = btUnpair
	}
	out, err := btRun(s, id, 70*time.Second)
	if err != nil && out == "" {
		return "", errors.New("Windows did not answer. Is Bluetooth switched on?")
	}
	st := strings.TrimSpace(out)
	if j := strings.LastIndexByte(st, '\n'); j >= 0 {
		st = strings.TrimSpace(st[j+1:])
	}
	switch st {
	case "Paired", "AlreadyPaired", "Unpaired", "AlreadyUnpaired":
		return st, nil
	case "ConnectionRejected", "Failed", "RejectedByHandler":
		return "", errors.New("The device refused. Put it in pairing mode (usually hold its Bluetooth button until it blinks) and try again. If Windows shows a question in the corner of the screen, answer it.")
	case "RequiredHandlerNotRegistered", "AuthenticationFailure", "AuthenticationTimeout", "ProtectionLevelCouldNotBeMet", "NotReadyToPair", "NotPaired":
		return "", errors.New("This device needs a code or a button press that only Windows can ask for. Pair it once in Windows Settings > Bluetooth & devices, then it works here.")
	}
	return "", errors.New("Pairing did not finish (" + firstLine(st) + ").")
}

// the page: {action:"scan"} | {action:"pair"|"unpair", id}
func hBT(w http.ResponseWriter, r *http.Request) {
	var in struct {
		Action string `json:"action"`
		ID     string `json:"id"`
	}
	json.NewDecoder(r.Body).Decode(&in)
	switch in.Action {
	case "scan":
		l, err := btFind()
		if err != nil {
			fail(w, err)
			return
		}
		reply(w, obj{"devices": l})
	case "pair", "unpair":
		s, err := btAct(in.ID, in.Action == "unpair")
		if err != nil {
			fail(w, err)
			return
		}
		reply(w, obj{"status": s})
	default:
		fail(w, errors.New("unknown action"))
	}
}

func btTools() []obj {
	return []obj{fn("bluetooth", "Find or pair Bluetooth speakers, headphones and microphones. action scan lists nearby and paired devices; pair connects one by its name (the user must have put it in pairing mode first); unpair removes it. After pairing, the user picks it as the speaker in Settings.", []string{"action"},
		obj{"action": obj{"type": "string", "enum": []string{"scan", "pair", "unpair"}}, "name": str("device name from a scan")})}
}

func runBTTool(name string, a map[string]any) (string, bool) {
	if name != "bluetooth" {
		return "", false
	}
	if !current().Control {
		return "Not allowed in Settings.", true
	}
	l, err := btFind()
	if err != nil {
		return err.Error(), true
	}
	act, want := strings.ToLower(text(a, "action")), strings.ToLower(text(a, "name"))
	if act == "scan" || act == "" {
		var parts []string
		for _, d := range l {
			s := d.Name
			if d.Connected {
				s += " (connected)"
			} else if d.Paired {
				s += " (paired)"
			}
			parts = append(parts, s)
		}
		if len(parts) == 0 {
			return "No Bluetooth devices found. Put the device in pairing mode and ask again.", true
		}
		return "Bluetooth devices: " + strings.Join(parts, ", ") + ".", true
	}
	if act != "pair" && act != "unpair" || want == "" {
		return "Which device?", true
	}
	for _, d := range l {
		if strings.Contains(strings.ToLower(d.Name), want) {
			s, err := btAct(d.ID, act == "unpair")
			if err != nil {
				return err.Error(), true
			}
			if act == "unpair" {
				return "Removed " + d.Name + ".", true
			}
			return d.Name + " is paired (" + s + "). Choose it as the speaker in Altheon's Settings if no sound comes out of it.", true
		}
	}
	return "I did not see a device with that name. Is it in pairing mode?", true
}
