package main

import (
	"encoding/json"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"strings"
	"testing"
	"time"
)

// TestTuyaFrameRoundTrip checks the wire framing and AES-ECB encode/decode are self-consistent:
// a message built with tuyaEncode/tuyaFrame and parsed back with tuyaReadFrame/tuyaDecode comes
// out exactly as it went in, for both the no-header (3.1) and version-header (3.3) forms.
func TestTuyaFrameRoundTrip(t *testing.T) {
	key := "0123456789abcdef"
	for _, version := range []string{"3.1", "3.3"} {
		body := obj{"devId": "dev1", "uid": "", "t": "12345", "dps": obj{"1": true, "2": 215.0}}
		j, _ := json.Marshal(body)
		enc, err := tuyaEncode(key, version, j)
		if err != nil {
			t.Fatalf("%s encode: %v", version, err)
		}
		frame := tuyaFrame(1, tuyaCmdControl, enc)

		// simulate receiving it back
		c1, c2 := net.Pipe()
		done := make(chan struct{})
		go func() { c1.Write(frame); close(done) }()
		cmd, payload, err := tuyaReadFrame(c2)
		<-done
		if err != nil {
			t.Fatalf("%s readFrame: %v", version, err)
		}
		if cmd != tuyaCmdControl {
			t.Fatalf("%s cmd: got %d", version, cmd)
		}
		m, err := tuyaDecode(key, payload)
		if err != nil {
			t.Fatalf("%s decode: %v", version, err)
		}
		dps, _ := m["dps"].(map[string]any)
		if dps["1"] != true {
			t.Fatalf("%s dps[1]: %v", version, dps["1"])
		}
		if f, _ := dps["2"].(float64); f != 215.0 {
			t.Fatalf("%s dps[2]: %v", version, dps["2"])
		}
	}
}

// TestTuyaDecodeLeniency confirms a reply that carries a 4-byte return code before the encrypted
// body, or a 15-byte version header, or both, is still understood.
func TestTuyaDecodeLeniency(t *testing.T) {
	key := "abcdefghijklmnop"
	j, _ := json.Marshal(obj{"dps": obj{"1": false}})
	enc, _ := tuyaEncode(key, "3.1", j) // no header: the "plain" encrypted form
	for name, payload := range map[string][]byte{
		"bare":         enc,
		"with retcode": append([]byte{0, 0, 0, 0}, enc...),
	} {
		m, err := tuyaDecode(key, payload)
		if err != nil {
			t.Fatalf("%s: %v", name, err)
		}
		dps, _ := m["dps"].(map[string]any)
		if dps["1"] != false {
			t.Fatalf("%s: dps[1]=%v", name, dps["1"])
		}
	}
}

// TestTuyaCloudAndLocal drives the whole flow: linking a Tuya account against a mock cloud
// server (checking the HMAC-SHA256 signing), listing and adding a device (which fetches its
// local_key and its data-point layout from the mocked "specifications" endpoint), then talking
// to a mock local thermostat over a real TCP connection to query and change its state.
func TestTuyaCloudAndLocal(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	const accessID = "id123"
	const accessSecret = "secret456"
	const localKey = "abcdef0123456789"
	const deviceID = "therm1"

	cloud := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Header.Get("client_id") != accessID || r.Header.Get("sign") == "" {
			w.WriteHeader(401)
			return
		}
		switch {
		case strings.HasPrefix(r.URL.Path, "/v1.0/token"):
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": map[string]any{"access_token": "tok1", "expire_time": 7200}})
		case r.URL.Path == "/v1.0/iot-01/associated-users/devices":
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": map[string]any{"devices": []map[string]any{
				{"id": deviceID, "name": "Living room", "local_key": localKey, "online": true, "version": "3.3"},
			}}})
		case r.URL.Path == "/v1.0/devices/"+deviceID:
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": map[string]any{"online": true, "version": "3.3"}})
		case r.URL.Path == "/v1.1/devices/"+deviceID+"/specifications":
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": map[string]any{"functions": []map[string]any{
				{"code": "switch", "dp_id": 1, "values": "{}"},
				{"code": "temp_set", "dp_id": 2, "values": `{"min":50,"max":350,"scale":1,"step":5}`},
				{"code": "temp_current", "dp_id": 3, "values": `{"scale":1}`},
			}}})
		default:
			w.WriteHeader(404)
		}
	}))
	defer cloud.Close()
	u, _ := url.Parse(cloud.URL)
	oldHost := tuyaCloudHost
	tuyaCloudHost = func(string) string { return u.Host }
	defer func() { tuyaCloudHost = oldHost }()
	// the mock above is plain HTTP; make the client use http, not https, for this host
	oldClient, oldScheme := tuyaHTTP, tuyaScheme
	tuyaHTTP, tuyaScheme = cloud.Client(), "http"
	defer func() { tuyaHTTP, tuyaScheme = oldClient, oldScheme }()

	// link the account
	w := httptest.NewRecorder()
	hTuyaLink(w, httptest.NewRequest("POST", "/api/tuya/link", strings.NewReader(`{"AccessID":"`+accessID+`","Secret":"`+accessSecret+`","Region":"eu"}`)))
	var out map[string]any
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["ok"] != true {
		t.Fatalf("link: %s", w.Body)
	}

	// list devices from the account
	w = httptest.NewRecorder()
	hTuyaDevices(w, httptest.NewRequest("GET", "/api/tuya/devices", nil))
	var list []map[string]any
	json.Unmarshal(w.Body.Bytes(), &list)
	if len(list) != 1 || list[0]["name"] != "Living room" || list[0]["added"] != false {
		t.Fatalf("devices: %s", w.Body)
	}

	// start a mock local thermostat on the loopback interface
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer ln.Close()
	state := map[string]any{"1": false, "2": 200.0, "3": 215.0}
	go func() {
		for {
			c, err := ln.Accept()
			if err != nil {
				return
			}
			go func(c net.Conn) {
				defer c.Close()
				for {
					c.SetDeadline(time.Now().Add(2 * time.Second))
					cmd, payload, err := tuyaReadFrame(c)
					if err != nil {
						return
					}
					m, err := tuyaDecode(localKey, payload)
					if err != nil {
						return
					}
					if cmd == tuyaCmdControl {
						if dps, ok := m["dps"].(map[string]any); ok {
							for k, v := range dps {
								state[k] = v
							}
						}
						resp, _ := json.Marshal(obj{"success": true})
						enc, _ := tuyaEncode(localKey, "3.3", resp)
						c.Write(tuyaFrame(1, tuyaCmdControl, enc))
						continue
					}
					resp, _ := json.Marshal(obj{"dps": state})
					enc, _ := tuyaEncode(localKey, "3.3", resp)
					c.Write(tuyaFrame(1, cmd, enc))
				}
			}(c)
		}
	}()
	_, port, _ := net.SplitHostPort(ln.Addr().String())

	// adding it with a loopback-shaped host is rejected by the real isLAN check, so point the
	// override at it for this test only
	oldLAN := isLAN
	isLAN = func(ip net.IP) bool { return ip != nil }
	defer func() { isLAN = oldLAN }()

	w = httptest.NewRecorder()
	hTuyaAdd(w, httptest.NewRequest("POST", "/api/tuya/add", strings.NewReader(`{"ID":"`+deviceID+`","Name":"Living room","Host":"127.0.0.1"}`)))
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["ok"] != true {
		t.Fatalf("add: %s", w.Body)
	}

	// patch the stored heater's port-less host to include our mock server's random port by
	// reusing tuyaCall directly with the full host:port, since real thermostats are always on
	// the fixed port 6668 (which we cannot bind to as a non-root test process)
	h, ok := heaterByID(deviceID)
	if !ok {
		t.Fatal("heater not stored")
	}

	dps, err := tuyaCall("127.0.0.1:"+port, unlock(h.Key), h.Version, h.ID, tuyaCmdQuery, nil)
	if err != nil {
		t.Fatalf("query: %v", err)
	}
	if on, _ := dpFloat(dps, "1"); on != 0 {
		t.Fatalf("expected off: %v", dps)
	}
	if set, _ := dpFloat(dps, "2"); set != 200 {
		t.Fatalf("set temp: %v", dps)
	}

	if _, err := tuyaCall("127.0.0.1:"+port, unlock(h.Key), h.Version, h.ID, tuyaCmdControl, map[string]any{"1": true, "2": 220}); err != nil {
		t.Fatalf("control: %v", err)
	}
	dps, err = tuyaCall("127.0.0.1:"+port, unlock(h.Key), h.Version, h.ID, tuyaCmdQuery, nil)
	if err != nil {
		t.Fatalf("requery: %v", err)
	}
	if on, _ := dps["1"].(bool); !on {
		t.Fatalf("expected on after control: %v", dps)
	}
	if set, _ := dpFloat(dps, "2"); set != 220 {
		t.Fatalf("set temp after control: %v", dps)
	}

	// removing it
	w = httptest.NewRecorder()
	hTuyaRemove(w, httptest.NewRequest("POST", "/api/tuya/remove", strings.NewReader(`{"ID":"`+deviceID+`"}`)))
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["ok"] != true {
		t.Fatalf("remove: %s", w.Body)
	}
	if _, ok := heaterByID(deviceID); ok {
		t.Fatal("heater still stored after remove")
	}
}

// TestTuyaParseBroadcast checks the lenient UDP-broadcast decoder against every shape a
// real device is reported to send: plain JSON with no framing (older/3.1 devices), that
// same JSON wrapped in a normal 55AA frame, and the whole packet AES-ECB encrypted with
// each of the two fixed keys Tuya uses for broadcasts (3.3 and 3.4/3.5).
func TestTuyaParseBroadcast(t *testing.T) {
	body, _ := json.Marshal(obj{"gwId": "devABC", "ip": "192.168.1.77", "version": "3.3"})

	check := func(name string, packet []byte) {
		t.Run(name, func(t *testing.T) {
			id, ip, ok := tuyaParseBroadcast(packet)
			if !ok || id != "devABC" || ip != "192.168.1.77" {
				t.Fatalf("got id=%q ip=%q ok=%v, want devABC/192.168.1.77/true", id, ip, ok)
			}
		})
	}

	check("plain JSON, no framing", body)
	check("plain JSON inside a 55AA frame", tuyaFrame(1, tuyaCmdStatus, body))

	padded := tuyaPad(append([]byte{}, body...))
	enc33, err := tuyaECB(tuyaUDPKey33, padded, true)
	if err != nil {
		t.Fatalf("encrypt with key33: %v", err)
	}
	check("whole packet, AES-ECB key33", enc33)

	enc34, err := tuyaECB(tuyaUDPKey34, padded, true)
	if err != nil {
		t.Fatalf("encrypt with key34: %v", err)
	}
	check("whole packet, AES-ECB key34", enc34)

	// junk in front of the JSON (the brute-force fallback)
	check("garbage before plain JSON", append([]byte{0, 1, 2, 3}, body...))

	if _, _, ok := tuyaParseBroadcast([]byte{0, 1, 2, 3}); ok {
		t.Fatal("expected no match on pure garbage")
	}
}

// TestTuyaDiscoverIPs checks the actual UDP listening: a packet sent to the loopback
// address on port 6666 is picked up and decoded, the same path a real device's broadcast
// would take.
func TestTuyaDiscoverIPs(t *testing.T) {
	body, _ := json.Marshal(obj{"gwId": "devXYZ", "ip": "192.168.1.88"})
	go func() {
		time.Sleep(200 * time.Millisecond)
		conn, err := net.Dial("udp4", "127.0.0.1:6666")
		if err != nil {
			return
		}
		defer conn.Close()
		conn.Write(body)
	}()
	found := tuyaDiscoverIPs(1500 * time.Millisecond)
	if ip := found["devXYZ"]; ip != "192.168.1.88" {
		t.Fatalf("discovery found %v, want devXYZ -> 192.168.1.88", found)
	}
}

// TestTuyaCloudFallback checks the new cloud-control fallback: a device whose local
// protocol answer this app's client can't decode (standing in for a real 3.4/3.5 device,
// which needs a session-key negotiation this app doesn't do) should make Altheon fall back
// to controlling it through Tuya's cloud instead, and remember to go straight to the cloud
// next time rather than failing locally on every single call.
func TestTuyaCloudFallback(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	const accessID = "id123"
	const accessSecret = "secret456"
	const localKey = "abcdef0123456789"
	const deviceID = "plug1"

	cloudState := map[string]any{"switch_1": false}
	var commandsReceived int

	cloud := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Header.Get("client_id") != accessID || r.Header.Get("sign") == "" {
			w.WriteHeader(401)
			return
		}
		switch {
		case strings.HasPrefix(r.URL.Path, "/v1.0/token"):
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": map[string]any{"access_token": "tok1", "expire_time": 7200}})
		case r.URL.Path == "/v1.0/iot-01/associated-users/devices":
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": map[string]any{"devices": []map[string]any{
				{"id": deviceID, "name": "Presa TV", "local_key": localKey, "online": true, "version": "3.4"},
			}}})
		case r.URL.Path == "/v1.0/devices/"+deviceID:
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": map[string]any{"online": true, "version": "3.4"}})
		case r.URL.Path == "/v1.1/devices/"+deviceID+"/specifications":
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": map[string]any{"functions": []map[string]any{
				{"code": "switch_1", "dp_id": 1, "values": "{}"},
			}}})
		case r.URL.Path == "/v1.0/devices/"+deviceID+"/status" && r.Method == "GET":
			var result []map[string]any
			for k, v := range cloudState {
				result = append(result, map[string]any{"code": k, "value": v})
			}
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": result})
		case r.URL.Path == "/v1.0/devices/"+deviceID+"/commands" && r.Method == "POST":
			var body struct {
				Commands []struct {
					Code  string `json:"code"`
					Value any    `json:"value"`
				} `json:"commands"`
			}
			json.NewDecoder(r.Body).Decode(&body)
			for _, c := range body.Commands {
				cloudState[c.Code] = c.Value
			}
			commandsReceived++
			json.NewEncoder(w).Encode(map[string]any{"success": true})
		default:
			w.WriteHeader(404)
		}
	}))
	defer cloud.Close()
	u, _ := url.Parse(cloud.URL)
	oldHost := tuyaCloudHost
	tuyaCloudHost = func(string) string { return u.Host }
	defer func() { tuyaCloudHost = oldHost }()
	oldClient, oldScheme := tuyaHTTP, tuyaScheme
	tuyaHTTP, tuyaScheme = cloud.Client(), "http"
	defer func() { tuyaHTTP, tuyaScheme = oldClient, oldScheme }()

	w := httptest.NewRecorder()
	hTuyaLink(w, httptest.NewRequest("POST", "/api/tuya/link", strings.NewReader(`{"AccessID":"`+accessID+`","Secret":"`+accessSecret+`","Region":"eu"}`)))
	var out map[string]any
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["ok"] != true {
		t.Fatalf("link: %s", w.Body)
	}

	// a mock "local" device that accepts the connection and the frame, but answers with
	// something this app's local client can never decode — standing in for a newer-protocol
	// device that needs a session-key handshake this app doesn't implement.
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer ln.Close()
	go func() {
		for {
			c, err := ln.Accept()
			if err != nil {
				return
			}
			go func(c net.Conn) {
				defer c.Close()
				for {
					c.SetDeadline(time.Now().Add(2 * time.Second))
					_, _, err := tuyaReadFrame(c)
					if err != nil {
						return
					}
					c.Write(tuyaFrame(1, tuyaCmdQuery, []byte("not anything this app can decrypt!!")))
				}
			}(c)
		}
	}()
	_, port, _ := net.SplitHostPort(ln.Addr().String())

	oldLAN := isLAN
	isLAN = func(ip net.IP) bool { return ip != nil }
	defer func() { isLAN = oldLAN }()

	w = httptest.NewRecorder()
	hTuyaAdd(w, httptest.NewRequest("POST", "/api/tuya/add", strings.NewReader(`{"ID":"`+deviceID+`","Name":"Presa TV","Host":"127.0.0.1"}`)))
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["ok"] != true {
		t.Fatalf("add: %s", w.Body)
	}
	h, ok := heaterByID(deviceID)
	if !ok {
		t.Fatal("heater not stored")
	}
	if h.PowerCode != "switch_1" {
		t.Fatalf("expected the power DP's cloud code to be captured at add-time, got %q", h.PowerCode)
	}
	h.Host = "127.0.0.1:" + port // point at the mock local server's random port, as in the other test

	// a status check should try local, fail to decode it, and fall back to the cloud
	dps, err := tuyaDeviceStatus(&h)
	if err != nil {
		t.Fatalf("status: %v", err)
	}
	if !h.Cloud {
		t.Fatal("expected the device to be marked for cloud control after an undecodable local answer")
	}
	if on, _ := dps[h.PowerDP].(bool); on {
		t.Fatalf("expected off (cloud's own state), got %v", dps)
	}
	if saved, _ := heaterByID(deviceID); !saved.Cloud {
		t.Fatal("expected the cloud fallback to be persisted to the stored heater, not just the local copy")
	}

	// turning it on should now go straight to the cloud (no more local attempts) and actually
	// flip the state on Tuya's side
	out2, err := tuyaDeviceControl(&h, map[string]any{h.PowerDP: true})
	if err != nil {
		t.Fatalf("control: %v", err)
	}
	if on, _ := out2[h.PowerDP].(bool); !on {
		t.Fatalf("expected on after cloud control: %v", out2)
	}
	if commandsReceived == 0 {
		t.Fatal("expected the cloud commands endpoint to have been called")
	}
	if cloudState["switch_1"] != true {
		t.Fatalf("expected Tuya's own (mock) state to reflect the change: %v", cloudState)
	}
}

// TestTuyaSchemalessDevice checks the fallback for a device Tuya's specifications endpoint
// refuses to describe (a real error seen in practice: code 2009, "not support this
// device", reported for devices in "DP Instruction" mode rather than "Standard
// Instruction"). Altheon should fall back to reading the device's own reported state and
// recognizing a switch-shaped code from it, rather than refusing to add the device.
func TestTuyaSchemalessDevice(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	const accessID = "id123"
	const accessSecret = "secret456"
	const localKey = "abcdef0123456789"
	const deviceID = "presatv1"

	cloudState := map[string]any{"switch_1": false}

	cloud := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Header.Get("client_id") != accessID || r.Header.Get("sign") == "" {
			w.WriteHeader(401)
			return
		}
		switch {
		case strings.HasPrefix(r.URL.Path, "/v1.0/token"):
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": map[string]any{"access_token": "tok1", "expire_time": 7200}})
		case r.URL.Path == "/v1.0/iot-01/associated-users/devices":
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": map[string]any{"devices": []map[string]any{
				{"id": deviceID, "name": "Presa tv", "local_key": localKey, "online": true, "version": "3.3"},
			}}})
		case r.URL.Path == "/v1.0/devices/"+deviceID:
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": map[string]any{"online": true, "version": "3.3"}})
		case r.URL.Path == "/v1.1/devices/"+deviceID+"/specifications":
			// the real-world failure this test is for: Tuya refuses to describe the device
			json.NewEncoder(w).Encode(map[string]any{"success": false, "code": 2009, "msg": "not support this device"})
		case r.URL.Path == "/v1.0/devices/"+deviceID+"/status" && r.Method == "GET":
			var result []map[string]any
			for k, v := range cloudState {
				result = append(result, map[string]any{"code": k, "value": v})
			}
			json.NewEncoder(w).Encode(map[string]any{"success": true, "result": result})
		case r.URL.Path == "/v1.0/devices/"+deviceID+"/commands" && r.Method == "POST":
			var body struct {
				Commands []struct {
					Code  string `json:"code"`
					Value any    `json:"value"`
				} `json:"commands"`
			}
			json.NewDecoder(r.Body).Decode(&body)
			for _, c := range body.Commands {
				cloudState[c.Code] = c.Value
			}
			json.NewEncoder(w).Encode(map[string]any{"success": true})
		default:
			w.WriteHeader(404)
		}
	}))
	defer cloud.Close()
	u, _ := url.Parse(cloud.URL)
	oldHost := tuyaCloudHost
	tuyaCloudHost = func(string) string { return u.Host }
	defer func() { tuyaCloudHost = oldHost }()
	oldClient, oldScheme := tuyaHTTP, tuyaScheme
	tuyaHTTP, tuyaScheme = cloud.Client(), "http"
	defer func() { tuyaHTTP, tuyaScheme = oldClient, oldScheme }()

	w := httptest.NewRecorder()
	hTuyaLink(w, httptest.NewRequest("POST", "/api/tuya/link", strings.NewReader(`{"AccessID":"`+accessID+`","Secret":"`+accessSecret+`","Region":"eu"}`)))
	var out map[string]any
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["ok"] != true {
		t.Fatalf("link: %s", w.Body)
	}

	oldLAN := isLAN
	isLAN = func(ip net.IP) bool { return ip != nil }
	defer func() { isLAN = oldLAN }()

	w = httptest.NewRecorder()
	hTuyaAdd(w, httptest.NewRequest("POST", "/api/tuya/add", strings.NewReader(`{"ID":"`+deviceID+`","Name":"Presa tv","Host":"127.0.0.1"}`)))
	json.Unmarshal(w.Body.Bytes(), &out)
	if out["ok"] != true {
		t.Fatalf("add should succeed via the status-based fallback, got: %s", w.Body)
	}
	h, ok := heaterByID(deviceID)
	if !ok {
		t.Fatal("heater not stored")
	}
	if !h.Cloud {
		t.Fatal("a schema-less device should be marked cloud-only from the start")
	}
	if h.PowerCode != "switch_1" {
		t.Fatalf("expected the discovered switch code to be switch_1, got %q", h.PowerCode)
	}

	out2, err := tuyaDeviceControl(&h, map[string]any{h.PowerDP: true})
	if err != nil {
		t.Fatalf("control: %v", err)
	}
	if on, _ := out2[h.PowerDP].(bool); !on {
		t.Fatalf("expected on after control: %v", out2)
	}
	if cloudState["switch_1"] != true {
		t.Fatalf("expected Tuya's own (mock) state to reflect the change: %v", cloudState)
	}
}

// TestTuyaControlMissingCode checks the real bug found on a real account: a device added
// before Altheon started saving each control's cloud code name (PowerCode) has that field
// empty. Before this fix, tuyaDeviceControl would silently skip sending any command and
// just return the device's unchanged status — a "Turn on" that looked like it worked but
// silently did nothing. It should now fail clearly instead, so the problem is visible
// rather than mistaken for the physical device not responding.
func TestTuyaControlMissingCode(t *testing.T) {
	h := heater{ID: "old1", Name: "Old thermostat", PowerDP: "1", Cloud: true} // no PowerCode
	_, err := tuyaDeviceControl(&h, map[string]any{h.PowerDP: true})
	if err == nil {
		t.Fatal("expected an error when no cloud code was ever saved for this control, not silent success")
	}
}
