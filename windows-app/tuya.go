// tuya.go — control for Tuya-based WiFi thermostats (the kind controlled by the Smart Life or
// Tuya Smart phone app; many brands, including Floureon, sell these). Unlike Blink, actual
// control happens entirely over the home network, the same as a camera: a one-time step through
// Tuya's cloud (a free developer account the user links to their own Smart Life account) hands
// over each device's own secret key and its data-point layout; after that, Altheon talks to the
// thermostat directly on the LAN, never through Tuya's servers.
//
// The local wire format (packet framing, AES-128-ECB with the device's own key used directly,
// a short plaintext "3.3" header before the encrypted body) comes from the long-standing
// open-source reverse-engineering of this protocol (tuyapi, pytuya, tinytuya — the same project
// family Home Assistant's own Tuya support is built on).
package main

import (
	"bytes"
	"crypto/aes"
	"crypto/hmac"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"hash/crc32"
	"io"
	"net"
	"net/http"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
)

var tuyaHTTP = &http.Client{Timeout: 15 * time.Second}

// overridable so tests can use a plain-HTTP mock server
var tuyaScheme = "https"

// overridable so tests can point every cloud call at a mock server
var tuyaCloudHost = func(region string) string {
	switch region {
	case "us":
		return "openapi.tuyaus.com"
	case "in":
		return "openapi.tuyain.com"
	case "cn":
		return "openapi.tuyacn.com"
	default: // eu
		return "openapi.tuyaeu.com"
	}
}

// ---- cloud: link the account, list devices, fetch each one's local key and data-point layout ----

func tuyaSign(id, secret, token, method, path string, body []byte) (sign string, ts string) {
	now := time.Now().UnixMilli()
	ts = strconv.FormatInt(now, 10)
	sum := sha256.Sum256(body)
	toSign := method + "\n" + hex.EncodeToString(sum[:]) + "\n" + "\n" + path
	base := id + token + ts + toSign
	mac := hmac.New(sha256.New, []byte(secret))
	mac.Write([]byte(base))
	return strings.ToUpper(hex.EncodeToString(mac.Sum(nil))), ts
}

// a cached token for the linked account; refetched once it is close to expiring
var tuyaTok struct {
	token string
	at    time.Time
	ttl   time.Duration
}

func tuyaToken() (string, string, error) {
	stMu.Lock()
	id, secret, region := st.Tuya.AccessID, unlock(st.Tuya.Secret), st.Tuya.Region
	stMu.Unlock()
	if id == "" || secret == "" {
		return "", "", errors.New("No Tuya account is linked yet. Add it in Settings first.")
	}
	host := tuyaCloudHost(region)
	if tuyaTok.token != "" && time.Since(tuyaTok.at) < tuyaTok.ttl {
		return host, tuyaTok.token, nil
	}
	sign, ts := tuyaSign(id, secret, "", "GET", "/v1.0/token?grant_type=1", nil)
	req, _ := http.NewRequest("GET", tuyaScheme+"://"+host+"/v1.0/token?grant_type=1", nil)
	req.Header.Set("client_id", id)
	req.Header.Set("sign", sign)
	req.Header.Set("t", ts)
	req.Header.Set("sign_method", "HMAC-SHA256")
	req.Header.Set("secret", secret)
	resp, err := tuyaHTTP.Do(req)
	if err != nil {
		return "", "", err
	}
	defer resp.Body.Close()
	b, _ := io.ReadAll(resp.Body)
	var out struct {
		Success bool `json:"success"`
		Msg     string
		Result  struct {
			AccessToken string `json:"access_token"`
			ExpireTime  int    `json:"expire_time"`
		}
	}
	json.Unmarshal(b, &out)
	if !out.Success || out.Result.AccessToken == "" {
		return "", "", fmt.Errorf("Tuya did not accept that access ID and secret. What it said: %s", snippet(b))
	}
	tuyaTok.token, tuyaTok.at = out.Result.AccessToken, time.Now()
	tuyaTok.ttl = time.Duration(out.Result.ExpireTime)*time.Second - time.Minute
	if tuyaTok.ttl < time.Minute {
		tuyaTok.ttl = time.Minute
	}
	return host, out.Result.AccessToken, nil
}

func tuyaGet(path string) ([]byte, error) {
	return tuyaRequest("GET", path, nil)
}

// tuyaRequest is the general signed-request helper: tuyaGet above is just this with no
// body. Reused for the cloud-control fallback (POST with a JSON body) so there's exactly
// one place that signs a Tuya cloud request.
func tuyaRequest(method, path string, body []byte) ([]byte, error) {
	host, token, err := tuyaToken()
	if err != nil {
		return nil, err
	}
	stMu.Lock()
	id, secret := st.Tuya.AccessID, unlock(st.Tuya.Secret)
	stMu.Unlock()
	sign, ts := tuyaSign(id, secret, token, method, path, body)
	var bodyReader io.Reader
	if body != nil {
		bodyReader = bytes.NewReader(body)
	}
	req, _ := http.NewRequest(method, tuyaScheme+"://"+host+path, bodyReader)
	req.Header.Set("client_id", id)
	req.Header.Set("sign", sign)
	req.Header.Set("t", ts)
	req.Header.Set("sign_method", "HMAC-SHA256")
	req.Header.Set("access_token", token)
	if body != nil {
		req.Header.Set("Content-Type", "application/json")
	}
	resp, err := tuyaHTTP.Do(req)
	if err != nil {
		return nil, err
	}
	defer resp.Body.Close()
	return io.ReadAll(resp.Body)
}

// ---- cloud fallback: for newer (3.4/3.5) devices the local client above can't decode -----------
//
// Reuses the exact same account, token and signing as everything above — nothing new to
// link. This goes through Tuya's own servers rather than straight to the device on the home
// network, so it's used only once local control has genuinely failed for a device, never by
// default.

type tuyaCloudErr struct {
	Success bool   `json:"success"`
	Code    int    `json:"code"`
	Msg     string `json:"msg"`
}

func tuyaCloudExplain(b []byte) error {
	var e tuyaCloudErr
	json.Unmarshal(b, &e)
	switch e.Code {
	case 1004:
		return fmt.Errorf("Tuya's cloud rejected the request signature — check the Access ID/Secret/region in Settings. What it said: %s", e.Msg)
	case 1106:
		return fmt.Errorf("this device is not in your Tuya cloud project. What it said: %s", e.Msg)
	}
	if e.Msg != "" {
		return errors.New(e.Msg)
	}
	return fmt.Errorf("Tuya's cloud did not say why. What it said: %s", snippet(b))
}

// tuyaCloudStatus returns the device's data points keyed by their cloud CODE name (e.g.
// "switch_1"), the way the cloud API reports them — unlike the local protocol, which keys
// by a raw DP number.
func tuyaCloudStatus(deviceID string) (map[string]any, error) {
	b, err := tuyaGet("/v1.0/devices/" + deviceID + "/status")
	if err != nil {
		return nil, err
	}
	var out struct {
		Success bool
		Result  []struct {
			Code  string `json:"code"`
			Value any    `json:"value"`
		}
	}
	json.Unmarshal(b, &out)
	if !out.Success {
		return nil, tuyaCloudExplain(b)
	}
	m := map[string]any{}
	for _, dp := range out.Result {
		m[dp.Code] = dp.Value
	}
	return m, nil
}

// tuyaCloudCommand sends one data-point change through Tuya's cloud, by its code name.
// tuyaCloudCommand sends one command and also returns exactly what Tuya said back — not
// just whether it reports success. This matters here: Tuya's own API can report
// success:true for a command that is correctly *formatted* without it actually reaching or
// changing the device (seen in the wild for devices Tuya calls "DP Instruction" mode), so a
// plain success/failure isn't enough to tell whether control is genuinely working.
func tuyaCloudCommand(deviceID, code string, value any) (raw string, err error) {
	body, _ := json.Marshal(obj{"commands": []obj{{"code": code, "value": value}}})
	b, err := tuyaRequest("POST", "/v1.0/devices/"+deviceID+"/commands", body)
	if err != nil {
		return "", err
	}
	raw = string(b)
	var out struct {
		Success bool
		Result  any
	}
	json.Unmarshal(b, &out)
	if !out.Success {
		return raw, tuyaCloudExplain(b)
	}
	return raw, nil
}

// tuyaLocalFailed reports whether an error from the local protocol means the device
// genuinely didn't understand what was sent — the sign of a newer protocol (3.4/3.5) this
// app's local client can't decode — as opposed to, say, a wrong address, which should keep
// surfacing clearly rather than being quietly masked by a cloud fallback.
func tuyaLocalFailed(err error) bool {
	if err == nil {
		return false
	}
	msg := err.Error()
	for _, s := range []string{"could not make sense", "json obj data unvalid", "did not answer", "i/o timeout", "deadline exceeded"} {
		if strings.Contains(msg, s) {
			return true
		}
	}
	return false
}

// tuyaDeviceStatus gets a device's current state, trying local first (unless it has
// already fallen back to cloud) and falling back to Tuya's cloud only if local genuinely
// fails. The result always comes back keyed by DP NUMBER (h.PowerDP/h.SetDP/h.CurDP), the
// local protocol's own convention, whichever path answered — the caller never needs to
// know which one was used.
func tuyaDeviceStatus(h *heater) (map[string]any, error) {
	if !h.Cloud {
		dps, err := tuyaCall(h.Host, unlock(h.Key), h.Version, h.ID, tuyaCmdQuery, nil)
		if err == nil {
			return dps, nil
		}
		if !tuyaLocalFailed(err) {
			return nil, err
		}
		tuyaMarkCloud(h)
	}
	byCode, err := tuyaCloudStatus(h.ID)
	if err != nil {
		return nil, err
	}
	out := map[string]any{}
	if h.PowerCode != "" {
		out[h.PowerDP] = byCode[h.PowerCode]
	}
	if h.SetCode != "" {
		out[h.SetDP] = byCode[h.SetCode]
	}
	if h.CurCode != "" {
		out[h.CurDP] = byCode[h.CurCode]
	}
	return out, nil
}

// tuyaDeviceControl changes a device's state the same way: local first, cloud only on a
// genuine local failure. dps is keyed by DP NUMBER, same as a local call.
func tuyaDeviceControl(h *heater, dps map[string]any) (map[string]any, error) {
	if !h.Cloud {
		out, err := tuyaCall(h.Host, unlock(h.Key), h.Version, h.ID, tuyaCmdControl, dps)
		if err == nil {
			return out, nil
		}
		if !tuyaLocalFailed(err) {
			return nil, err
		}
		tuyaMarkCloud(h)
	}
	sent := false
	var lastRaw string
	for dp, val := range dps {
		code := ""
		switch dp {
		case h.PowerDP:
			code = h.PowerCode
		case h.SetDP:
			code = h.SetCode
		}
		if code == "" {
			continue
		}
		raw, err := tuyaCloudCommand(h.ID, code, val)
		lastRaw = raw
		if err != nil {
			return nil, fmt.Errorf("via Tuya's cloud: %w", err)
		}
		sent = true
	}
	if !sent {
		// This device was added before Altheon started remembering each control's cloud
		// code name (or Tuya never gave one) — there is nothing to send a command to.
		// Removing and re-adding the device re-fetches it.
		return nil, errors.New("this device has no saved cloud control code to send a command to — try removing it and adding it again so Altheon can look that up fresh")
	}
	out, err := tuyaDeviceStatus(h)
	if err != nil {
		return nil, err
	}
	// TEMPORARY diagnostic (remove once cloud control is confirmed working end to end):
	// show exactly what Tuya's command endpoint said, since "success" there does not
	// always mean the device actually acted on it.
	out["_cloudCmdRaw"] = lastRaw
	return out, nil
}

// tuyaMarkCloud remembers, from now on, that this device needs the cloud fallback, so
// Altheon stops trying and failing locally on every single call.
func tuyaMarkCloud(h *heater) {
	h.Cloud = true
	stMu.Lock()
	for i := range st.Heaters {
		if st.Heaters[i].ID == h.ID {
			st.Heaters[i].Cloud = true
		}
	}
	saveStore()
	stMu.Unlock()
}

func snippet(b []byte) string {
	s := strings.TrimSpace(string(b))
	if len(s) > 200 {
		s = s[:200]
	}
	return s
}

type tuyaDevice struct {
	ID       string `json:"id"`
	Name     string `json:"name"`
	LocalKey string `json:"local_key"`
	Online   bool   `json:"online"`
	Version  string `json:"version"`
}

// the devices linked to this account's Tuya IoT project (via "link app account")
func tuyaListDevices() ([]tuyaDevice, error) {
	b, err := tuyaGet("/v1.0/iot-01/associated-users/devices?size=100")
	if err != nil {
		return nil, err
	}
	var out struct {
		Success bool
		Result  struct {
			Devices []tuyaDevice `json:"devices"`
		}
	}
	json.Unmarshal(b, &out)
	if !out.Success {
		return nil, fmt.Errorf("Tuya would not list your devices. What it said: %s", snippet(b))
	}
	return out.Result.Devices, nil
}

type dpInfo struct {
	Code string
	DP   string // the raw data-point number, as a string
	Min  float64
	Max  float64
	Step float64
	Unit float64 // divide a reported raw value by this to get real units (10 for one decimal place, else 1)
}

// works out which data-point numbers mean "power", "target temperature" and "current
// temperature" for this device, using Tuya's own standard code names rather than guessing numbers.
// tuyaDiscoverSwitchCode is a fallback for devices Tuya's specifications endpoint won't
// describe (error 2009, "not support this device" — seen in practice for devices whose
// Tuya cloud project has them set to "DP Instruction" mode rather than "Standard
// Instruction", or whose product category Tuya never mapped to a standard schema at all).
// It reads the device's current reported state directly and guesses which code is the
// on/off switch from the code names actually present, preferring the most common ones.
func tuyaDiscoverSwitchCode(deviceID string) (string, error) {
	status, err := tuyaCloudStatus(deviceID)
	if err != nil {
		return "", err
	}
	for _, want := range []string{"switch_1", "switch", "switch_led_1", "switch_led"} {
		if _, ok := status[want]; ok {
			return want, nil
		}
	}
	for code, v := range status {
		if _, ok := v.(bool); ok && strings.Contains(code, "switch") {
			return code, nil
		}
	}
	// A device in Tuya's "DP Instruction" mode sometimes reports its codes as plain numbers
	// ("1", "2") rather than names like "switch_1", so a name-based guess finds nothing. If
	// there is exactly one true/false value at all, it's very likely the power state — a
	// basic plug or light rarely reports more than one.
	var boolCode string
	boolCount := 0
	for code, v := range status {
		if _, ok := v.(bool); ok {
			boolCode = code
			boolCount++
		}
	}
	if boolCount == 1 {
		return boolCode, nil
	}
	if len(status) == 0 {
		return "", errors.New("Tuya reports no state at all for this device.")
	}
	var seen []string
	for code, v := range status {
		seen = append(seen, fmt.Sprintf("%s=%v", code, v))
	}
	sort.Strings(seen)
	return "", fmt.Errorf("Tuya reports this device's state, but nothing in it looks like a single clear on/off switch. What it reports: %s", strings.Join(seen, ", "))
}

func tuyaSpec(deviceID string) (power, setTemp, curTemp dpInfo, version string, mustUseCloud bool, err error) {
	b, err := tuyaGet("/v1.0/devices/" + deviceID)
	if err != nil {
		return
	}
	var dv struct {
		Success bool
		Result  struct {
			Online  bool   `json:"online"`
			Version string `json:"version"`
		}
	}
	json.Unmarshal(b, &dv)
	version = dv.Result.Version
	if version == "" {
		version = "3.3"
	}

	b, err = tuyaGet("/v1.1/devices/" + deviceID + "/specifications")
	if err != nil {
		return
	}
	var sp struct {
		Success bool
		Result  struct {
			Functions []struct {
				Code   string `json:"code"`
				DPID   int    `json:"dp_id"`
				Values string `json:"values"`
			} `json:"functions"`
		}
	}
	json.Unmarshal(b, &sp)
	if !sp.Success {
		// Fall back to reading the device's own reported state and guessing the switch
		// from that, instead of failing outright — this is the common case for a device
		// Tuya's schema endpoint won't describe (see tuyaDiscoverSwitchCode above).
		if code, dErr := tuyaDiscoverSwitchCode(deviceID); dErr == nil {
			power = dpInfo{Code: code, DP: code}
			mustUseCloud = true
			return
		}
		err = fmt.Errorf("Tuya would not describe this device's controls, and nothing in its reported state looked like an on/off switch either. What Tuya said: %s. This usually means the device is set to \"DP Instruction\" mode rather than \"Standard Instruction\" in the Tuya developer console (Cloud > Devices > this device), which can sometimes be changed there.", snippet(b))
		return
	}
	for _, f := range sp.Result.Functions {
		var meta struct {
			Min, Max, Step, Scale float64
		}
		json.Unmarshal([]byte(f.Values), &meta)
		// Tuya reports "scale" as a count of decimal places (1 means the raw number is ten
		// times the real value, e.g. 215 means 21.5); 0 means the raw number is the real value.
		unit := 1.0
		for i := 0; i < int(meta.Scale); i++ {
			unit *= 10
		}
		info := dpInfo{Code: f.Code, DP: strconv.Itoa(f.DPID), Min: meta.Min, Max: meta.Max, Step: meta.Step, Unit: unit}
		switch {
		case strings.Contains(f.Code, "switch"):
			power = info
		case strings.Contains(f.Code, "temp_set"):
			setTemp = info
		case strings.Contains(f.Code, "temp_current"):
			curTemp = info
		}
	}
	if power.DP == "" {
		err = errors.New("This device does not look like something Altheon can control (no on/off switch control was found).")
	}
	return
}

// ---- local: talk to the thermostat directly on the home network ----

const (
	tuyaPrefix     = 0x000055AA
	tuyaSuffix     = 0x0000AA55
	tuyaCmdControl = 7
	tuyaCmdStatus  = 8
	tuyaCmdQuery   = 10
)

func tuyaPad(b []byte) []byte {
	n := 16 - len(b)%16
	return append(b, bytes.Repeat([]byte{byte(n)}, n)...)
}
func tuyaUnpad(b []byte) []byte {
	if len(b) == 0 {
		return b
	}
	n := int(b[len(b)-1])
	if n > 0 && n <= len(b) {
		return b[:len(b)-n]
	}
	return b
}

func tuyaECB(key []byte, in []byte, encrypt bool) ([]byte, error) {
	block, err := aes.NewCipher(key)
	if err != nil {
		return nil, err
	}
	if len(in)%16 != 0 {
		return nil, errors.New("not a whole number of AES blocks")
	}
	out := make([]byte, len(in))
	for i := 0; i < len(in); i += 16 {
		if encrypt {
			block.Encrypt(out[i:i+16], in[i:i+16])
		} else {
			block.Decrypt(out[i:i+16], in[i:i+16])
		}
	}
	return out, nil
}

func tuyaEncode(localKey, version string, plain []byte) ([]byte, error) {
	enc, err := tuyaECB([]byte(localKey), tuyaPad(plain), true)
	if err != nil {
		return nil, err
	}
	if version == "3.1" {
		return enc, nil
	}
	// 3.2 and up: a short plaintext header naming the version, ahead of the encrypted body
	head := make([]byte, 15)
	copy(head, version)
	return append(head, enc...), nil
}

func tuyaDecode(localKey string, payload []byte) (map[string]any, error) {
	try := func(body []byte) (map[string]any, bool) {
		if len(body)%16 != 0 || len(body) == 0 {
			return nil, false
		}
		dec, err := tuyaECB([]byte(localKey), body, false)
		if err != nil {
			return nil, false
		}
		dec = tuyaUnpad(dec)
		var m map[string]any
		if json.Unmarshal(dec, &m) == nil {
			return m, true
		}
		return nil, false
	}
	// try the payload as-is, then skip a 4-byte return code, then skip a 15-byte version header,
	// then both — devices are inconsistent about which of these they include on a reply
	for _, skip := range []int{0, 4, 15, 19} {
		if skip > len(payload) {
			continue
		}
		if m, ok := try(payload[skip:]); ok {
			return m, nil
		}
	}
	return nil, fmt.Errorf("could not make sense of the thermostat's answer (%d bytes, starting %x)", len(payload), payload[:min(8, len(payload))])
}

// Tuya devices announce themselves every few seconds with a UDP broadcast on ports
// 6666 (older devices, plain JSON), 6667 (newer, AES-ECB encrypted with one of two
// fixed keys Tuya itself built into every device of that protocol version — not a
// per-device secret, just undocumented), and 7000. Listening for these lets Altheon
// suggest a device's address by itself instead of making the user hunt for it in the
// router page. This is pieced together from several independent, unrelated
// re-implementations of Tuya's protocol that all agree with each other, since Tuya
// publishes none of it; it quietly finds nothing for a device on a newer protocol
// (3.4/3.5) this doesn't try to decrypt, and the person just types the address in
// instead, same as before.
var tuyaUDPKey33 = []byte("yG9shRKIBrIBUjc3")
var tuyaUDPKey34 = []byte{0x6c, 0x1e, 0xc8, 0xe2, 0xbb, 0x9b, 0xb5, 0x9a, 0xb5, 0x0b, 0x0d, 0xaf, 0x64, 0x9b, 0x41, 0x0a}

func tuyaDiscoverIPs(timeout time.Duration) map[string]string {
	found := map[string]string{}
	var mu sync.Mutex
	var wg sync.WaitGroup
	for _, port := range []int{6666, 6667, 7000} {
		conn, err := net.ListenPacket("udp4", fmt.Sprintf(":%d", port))
		if err != nil {
			continue // likely already used by something else, or blocked; just skip it
		}
		wg.Add(1)
		go func(c net.PacketConn) {
			defer wg.Done()
			defer c.Close()
			c.SetReadDeadline(time.Now().Add(timeout))
			buf := make([]byte, 2048)
			for {
				n, _, err := c.ReadFrom(buf)
				if err != nil {
					return
				}
				if id, ip, ok := tuyaParseBroadcast(buf[:n]); ok {
					mu.Lock()
					found[id] = ip
					mu.Unlock()
				}
			}
		}(conn)
	}
	wg.Wait()
	return found
}

func tuyaBroadcastJSON(b []byte) (map[string]any, bool) {
	var m map[string]any
	if json.Unmarshal(bytes.TrimRight(b, "\x00"), &m) == nil {
		return m, true
	}
	return nil, false
}

func tuyaBroadcastIDIP(m map[string]any) (string, string, bool) {
	id, _ := m["gwId"].(string)
	if id == "" {
		id, _ = m["devId"].(string)
	}
	ip, _ := m["ip"].(string)
	if id == "" || ip == "" {
		return "", "", false
	}
	return id, ip, true
}

func tuyaParseBroadcast(b []byte) (id, ip string, ok bool) {
	// 1. plain JSON, no framing at all (older devices broadcasting on port 6666)
	if m, okj := tuyaBroadcastJSON(b); okj {
		if id, ip, okr := tuyaBroadcastIDIP(m); okr {
			return id, ip, true
		}
	}
	// 2. the usual 55AA frame wrapping the payload
	payload := b
	if len(b) >= 16 && binary.BigEndian.Uint32(b[:4]) == tuyaPrefix {
		length := binary.BigEndian.Uint32(b[12:16])
		if int(length) >= 8 && 16+int(length)-8 <= len(b) {
			payload = b[16 : 16+int(length)-8]
		}
	}
	for _, skip := range []int{0, 4, 15} {
		if skip > len(payload) {
			continue
		}
		p := payload[skip:]
		if m, okj := tuyaBroadcastJSON(p); okj {
			if id, ip, okr := tuyaBroadcastIDIP(m); okr {
				return id, ip, true
			}
		}
		for _, key := range [][]byte{tuyaUDPKey33, tuyaUDPKey34} {
			if len(p) == 0 || len(p)%16 != 0 {
				continue
			}
			if dec, err := tuyaECB(key, p, false); err == nil {
				if m, okj := tuyaBroadcastJSON(tuyaUnpad(dec)); okj {
					if id, ip, okr := tuyaBroadcastIDIP(m); okr {
						return id, ip, true
					}
				}
			}
		}
	}
	// 3. last resort: find the first '{' and parse from there, ignoring anything after
	if i := bytes.IndexByte(b, '{'); i >= 0 {
		var m map[string]any
		if json.NewDecoder(bytes.NewReader(b[i:])).Decode(&m) == nil {
			if id, ip, okr := tuyaBroadcastIDIP(m); okr {
				return id, ip, true
			}
		}
	}
	return "", "", false
}

func tuyaFrame(seq, cmd uint32, payload []byte) []byte {
	buf := make([]byte, 16+len(payload)+8)
	binary.BigEndian.PutUint32(buf[0:4], tuyaPrefix)
	binary.BigEndian.PutUint32(buf[4:8], seq)
	binary.BigEndian.PutUint32(buf[8:12], cmd)
	binary.BigEndian.PutUint32(buf[12:16], uint32(len(payload)+8))
	copy(buf[16:], payload)
	crc := crc32.ChecksumIEEE(buf[:16+len(payload)])
	binary.BigEndian.PutUint32(buf[16+len(payload):], crc)
	binary.BigEndian.PutUint32(buf[16+len(payload)+4:], tuyaSuffix)
	return buf
}

// reads exactly one framed message from the connection and returns its command and payload.
func tuyaReadFrame(c net.Conn) (uint32, []byte, error) {
	head := make([]byte, 16)
	if _, err := io.ReadFull(c, head); err != nil {
		return 0, nil, err
	}
	if binary.BigEndian.Uint32(head[0:4]) != tuyaPrefix {
		return 0, nil, errors.New("not a Tuya reply (wrong start-of-message marker)")
	}
	cmd := binary.BigEndian.Uint32(head[8:12])
	n := binary.BigEndian.Uint32(head[12:16])
	if n < 8 || n > 16<<10 {
		return 0, nil, errors.New("the thermostat's reply had an unreasonable length")
	}
	rest := make([]byte, n)
	if _, err := io.ReadFull(c, rest); err != nil {
		return 0, nil, err
	}
	payload := rest[:len(rest)-8]
	return cmd, payload, nil
}

func tuyaCall(host, localKey, version, devID string, cmd uint32, dps map[string]any) (map[string]any, error) {
	if !isLAN(net.ParseIP(hostOnly(host))) {
		return nil, errors.New("that address is not on the home network")
	}
	body := obj{"devId": devID, "uid": "", "t": strconv.FormatInt(time.Now().Unix(), 10)}
	if dps != nil {
		body["dps"] = dps
	}
	j, _ := json.Marshal(body)
	enc, err := tuyaEncode(localKey, version, j)
	if err != nil {
		return nil, err
	}
	addr := host
	if !strings.Contains(addr, ":") {
		addr += ":6668" // the fixed port every Tuya device listens on
	}
	c, err := net.DialTimeout("tcp", addr, 6*time.Second)
	if err != nil {
		return nil, fmt.Errorf("could not reach the thermostat at %s: %w", host, err)
	}
	defer c.Close()
	c.SetDeadline(time.Now().Add(6 * time.Second))
	if _, err := c.Write(tuyaFrame(1, cmd, enc)); err != nil {
		return nil, err
	}
	if cmd == tuyaCmdControl {
		// best-effort: a plain acknowledgement, not every device sends one worth parsing
		c.SetDeadline(time.Now().Add(2 * time.Second))
		tuyaReadFrame(c)
		// confirm the result with a fresh query, the way the settings page and voice replies need to
		c.SetDeadline(time.Now().Add(6 * time.Second))
		c.Write(tuyaFrame(2, tuyaCmdQuery, func() []byte {
			q, _ := json.Marshal(obj{"devId": devID, "uid": "", "t": strconv.FormatInt(time.Now().Unix(), 10)})
			e, _ := tuyaEncode(localKey, version, q)
			return e
		}()))
	}
	_, payload, err := tuyaReadFrame(c)
	if err != nil {
		return nil, fmt.Errorf("the thermostat did not answer: %w", err)
	}
	m, err := tuyaDecode(localKey, payload)
	if err != nil {
		return nil, err
	}
	if d, ok := m["dps"].(map[string]any); ok {
		return d, nil
	}
	if data, ok := m["data"].(map[string]any); ok {
		if d, ok := data["dps"].(map[string]any); ok {
			return d, nil
		}
	}
	return m, nil
}

func hostOnly(h string) string {
	if i := strings.IndexByte(h, ':'); i >= 0 {
		return h[:i]
	}
	return h
}

// ---- HTTP handlers --------------------------------------------------------------------------

func hTuyaLink(w http.ResponseWriter, r *http.Request) {
	var in struct{ AccessID, Secret, Region string }
	json.NewDecoder(r.Body).Decode(&in)
	in.AccessID, in.Secret = strings.TrimSpace(in.AccessID), strings.TrimSpace(in.Secret)
	if in.AccessID == "" || in.Secret == "" {
		fail(w, errors.New("Enter the access ID and secret from your Tuya IoT project."))
		return
	}
	if in.Region == "" {
		in.Region = "eu"
	}
	stMu.Lock()
	st.Tuya = tuyaAccount{AccessID: in.AccessID, Secret: lock(in.Secret), Region: in.Region}
	stMu.Unlock()
	tuyaTok.token = "" // force a fresh token with the new credentials
	if _, _, err := tuyaToken(); err != nil {
		fail(w, err)
		return
	}
	saveStore()
	reply(w, obj{"ok": true})
}

func hTuyaStatusAccount(w http.ResponseWriter, r *http.Request) {
	stMu.Lock()
	linked := st.Tuya.AccessID != ""
	stMu.Unlock()
	reply(w, obj{"linked": linked})
}

func hTuyaDevices(w http.ResponseWriter, r *http.Request) {
	devs, err := tuyaListDevices()
	if err != nil {
		fail(w, err)
		return
	}
	// Listen a few seconds for each device to announce its own address on the home
	// network, so most people never have to type it in. A device on a newer protocol
	// this doesn't decrypt, or one that just hasn't broadcast yet, simply won't have
	// a suggested address — the address field is still there to type into by hand.
	ips := tuyaDiscoverIPs(6 * time.Second)
	stMu.Lock()
	have := map[string]bool{}
	for _, h := range st.Heaters {
		have[h.ID] = true
	}
	stMu.Unlock()
	out := []obj{}
	for _, d := range devs {
		e := obj{"id": d.ID, "name": d.Name, "online": d.Online, "added": have[d.ID]}
		if ip, found := ips[d.ID]; found {
			e["host"] = ip
		}
		out = append(out, e)
	}
	reply(w, out)
}

func hTuyaAdd(w http.ResponseWriter, r *http.Request) {
	var in struct{ ID, Name, Host string }
	json.NewDecoder(r.Body).Decode(&in)
	in.ID, in.Name, in.Host = strings.TrimSpace(in.ID), strings.TrimSpace(in.Name), strings.TrimSpace(in.Host)
	if in.ID == "" || in.Name == "" || in.Host == "" {
		fail(w, errors.New("A name and the thermostat's address on your home network are both needed."))
		return
	}
	if !isLAN(net.ParseIP(in.Host)) {
		fail(w, errors.New("That does not look like an address on your home network."))
		return
	}
	stMu.Lock()
	if len(st.Heaters) >= 10 {
		stMu.Unlock()
		fail(w, errors.New("That's enough heaters for now (10)."))
		return
	}
	for _, h := range st.Heaters {
		if h.ID == in.ID {
			stMu.Unlock()
			fail(w, errors.New("That one is already added."))
			return
		}
	}
	stMu.Unlock()

	devs, err := tuyaListDevices()
	if err != nil {
		fail(w, err)
		return
	}
	var key string
	for _, d := range devs {
		if d.ID == in.ID {
			key = d.LocalKey
		}
	}
	if key == "" {
		fail(w, errors.New("Tuya did not give this device's key. It may need a few minutes after being added to your account, or may not support local control."))
		return
	}
	power, setTemp, curTemp, version, mustUseCloud, err := tuyaSpec(in.ID)
	if err != nil {
		fail(w, err)
		return
	}
	h := heater{
		ID: in.ID, Name: in.Name, Host: in.Host, Key: lock(key), Version: version,
		PowerDP: power.DP, SetDP: setTemp.DP, CurDP: curTemp.DP,
		SetUnit: setTemp.Unit, CurUnit: curTemp.Unit,
		PowerCode: power.Code, SetCode: setTemp.Code, CurCode: curTemp.Code,
		Cloud: mustUseCloud,
	}
	if h.SetUnit == 0 {
		h.SetUnit = 1
	}
	if h.CurUnit == 0 {
		h.CurUnit = 1
	}
	stMu.Lock()
	st.Heaters = append(st.Heaters, h)
	err = saveStore()
	stMu.Unlock()
	if err != nil {
		fail(w, err)
		return
	}
	reply(w, obj{"ok": true})
}

func hTuyaRemove(w http.ResponseWriter, r *http.Request) {
	var in struct{ ID string }
	json.NewDecoder(r.Body).Decode(&in)
	stMu.Lock()
	out := st.Heaters[:0]
	for _, h := range st.Heaters {
		if h.ID != in.ID {
			out = append(out, h)
		}
	}
	st.Heaters = out
	err := saveStore()
	stMu.Unlock()
	if err != nil {
		fail(w, err)
		return
	}
	reply(w, obj{"ok": true})
}

func hTuyaList(w http.ResponseWriter, r *http.Request) {
	stMu.Lock()
	out := []obj{}
	for _, h := range st.Heaters {
		out = append(out, obj{"id": h.ID, "name": h.Name, "hasTemp": h.SetDP != ""})
	}
	stMu.Unlock()
	reply(w, out)
}

func heaterByID(id string) (heater, bool) {
	stMu.Lock()
	defer stMu.Unlock()
	for _, h := range st.Heaters {
		if h.ID == id {
			return h, true
		}
	}
	return heater{}, false
}
func heaterByName(name string) (heater, string) {
	stMu.Lock()
	all := append([]heater{}, st.Heaters...)
	stMu.Unlock()
	name = strings.ToLower(strings.TrimSpace(name))
	for _, h := range all {
		if strings.ToLower(h.Name) == name {
			return h, ""
		}
	}
	var hit []heater
	for _, h := range all {
		if strings.Contains(strings.ToLower(h.Name), name) {
			hit = append(hit, h)
		}
	}
	if len(hit) == 1 {
		return hit[0], ""
	}
	if len(hit) == 0 && len(all) == 1 {
		return all[0], ""
	}
	names := make([]string, len(all))
	for i, h := range all {
		names[i] = h.Name
	}
	if len(all) == 0 {
		return heater{}, "No heaters have been added in Settings yet."
	}
	return heater{}, "Which heater? The user has: " + strings.Join(names, ", ")
}

func dpFloat(dps map[string]any, dp string) (float64, bool) {
	v, ok := dps[dp]
	if !ok {
		return 0, false
	}
	switch x := v.(type) {
	case float64:
		return x, true
	case json.Number:
		f, _ := x.Float64()
		return f, true
	}
	return 0, false
}

func heaterStatusText(h heater, dps map[string]any) string {
	on, _ := dps[h.PowerDP].(bool)
	s := h.Name + ": "
	if on {
		s += "on"
	} else {
		s += "off"
	}
	if h.SetDP != "" {
		set, _ := dpFloat(dps, h.SetDP)
		s += fmt.Sprintf(", set to %.1f°C", set/h.SetUnit)
	}
	if h.CurDP != "" {
		if cur, haveCur := dpFloat(dps, h.CurDP); haveCur {
			s += fmt.Sprintf(", room is %.1f°C", cur/h.CurUnit)
		}
	}
	return s
}

func hTuyaStatus(w http.ResponseWriter, r *http.Request) {
	var in struct{ ID string }
	json.NewDecoder(r.Body).Decode(&in)
	h, ok := heaterByID(in.ID)
	if !ok {
		fail(w, errors.New("unknown heater"))
		return
	}
	dps, err := tuyaDeviceStatus(&h)
	if err != nil {
		fail(w, err)
		return
	}
	on, _ := dps[h.PowerDP].(bool)
	out := obj{"power": on, "hasTemp": h.SetDP != "", "viaCloud": h.Cloud}
	if h.SetDP != "" {
		set, _ := dpFloat(dps, h.SetDP)
		out["setTemp"] = set / h.SetUnit
	}
	if h.CurDP != "" {
		cur, _ := dpFloat(dps, h.CurDP)
		out["curTemp"] = cur / h.CurUnit
	}
	reply(w, out)
}

func hTuyaSet(w http.ResponseWriter, r *http.Request) {
	var in struct {
		ID    string
		Power *bool
		Temp  *float64
	}
	json.NewDecoder(r.Body).Decode(&in)
	h, ok := heaterByID(in.ID)
	if !ok {
		fail(w, errors.New("unknown heater"))
		return
	}
	dps := map[string]any{}
	if in.Power != nil {
		dps[h.PowerDP] = *in.Power
	}
	if in.Temp != nil && h.SetDP != "" {
		dps[h.SetDP] = int(*in.Temp*h.SetUnit + 0.5)
	}
	if len(dps) == 0 {
		fail(w, errors.New("Nothing to change."))
		return
	}
	out, err := tuyaDeviceControl(&h, dps)
	if err != nil {
		fail(w, err)
		return
	}
	on, _ := out[h.PowerDP].(bool)
	reply2 := obj{"power": on, "hasTemp": h.SetDP != "", "viaCloud": h.Cloud}
	if h.SetDP != "" {
		set, _ := dpFloat(out, h.SetDP)
		reply2["setTemp"] = set / h.SetUnit
	}
	if h.CurDP != "" {
		cur, _ := dpFloat(out, h.CurDP)
		reply2["curTemp"] = cur / h.CurUnit
	}
	if raw, ok := out["_cloudCmdRaw"].(string); ok && raw != "" {
		reply2["debugRaw"] = raw
	}
	reply(w, reply2)
}
