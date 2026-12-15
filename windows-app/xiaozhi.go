// xiaozhi.go — the agent from the owner's xiaozhi account. Linking happens here; a
// conversation is passed through between the window and xiaozhi, which wants headers
// that a page can't send. Protocol: github.com/78/xiaozhi-esp32, docs/.
package main

import (
	"bufio"
	"bytes"
	"crypto/rand"
	"crypto/sha1"
	"crypto/tls"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"strings"
	"sync/atomic"
	"time"
)

var otaURL = "https://api.tenclass.net/xiaozhi/ota/"
var xzTLS *tls.Config
var xzLinking atomic.Bool
var xzRun atomic.Int64

// This installation's own identity (made up, not the computer's real address).
func xzIdentity() (mac, id string) {
	stMu.Lock()
	defer stMu.Unlock()
	if st.Set.XzID == "" || st.Set.XzMac == "" {
		b := make([]byte, 22)
		rand.Read(b)
		b[6], b[8] = b[6]&15|0x40, b[8]&63|0x80
		st.Set.XzID = fmt.Sprintf("%x-%x-%x-%x-%x", b[:4], b[4:6], b[6:8], b[8:10], b[10:16])
		b[16] = b[16]&0xFC | 2
		st.Set.XzMac = fmt.Sprintf("%02x:%02x:%02x:%02x:%02x:%02x", b[16], b[17], b[18], b[19], b[20], b[21])
		saveStore()
	}
	return st.Set.XzMac, st.Set.XzID
}
func xzPost(path string, body []byte) (int, []byte) {
	mac, id := xzIdentity()
	r, _ := http.NewRequest("POST", otaURL+path, bytes.NewReader(body))
	for k, v := range map[string]string{"Device-Id": mac, "Client-Id": id, "Activation-Version": "1", "User-Agent": "altheon-windows/2.0.0", "Accept-Language": "en-US", "Content-Type": "application/json"} {
		r.Header.Set(k, v)
	}
	c := http.Client{Timeout: 40 * time.Second, Transport: &http.Transport{Proxy: http.ProxyFromEnvironment, TLSClientConfig: xzTLS}}
	res, err := c.Do(r)
	if err != nil {
		return -1, nil
	}
	defer res.Body.Close()
	b, _ := io.ReadAll(io.LimitReader(res.Body, 64<<10))
	return res.StatusCode, b
}

// 1 = linked, 0 = a code is waiting, -1 = no answer
func xzQuery() (int, string, bool) {
	mac, id := xzIdentity()
	b, _ := json.Marshal(obj{"version": 2, "language": "en-US", "flash_size": 16777216, "minimum_free_heap_size": "65536", "mac_address": mac, "uuid": id, "chip_model_name": "esp32s3",
		"chip_info": obj{"model": 9, "cores": 2, "revision": 2, "features": 18}, "application": obj{"name": "altheon", "version": "2.0.0"}, "partition_table": []int{}, "ota": obj{"label": "factory"},
		"board": obj{"type": "altheon-windows", "name": "altheon-windows", "mac": mac}})
	code, r := xzPost("", b)
	var o struct {
		Activation struct {
			Code      string
			Challenge *string
		}
		Websocket struct{ URL, Token string }
	}
	if code != 200 || json.Unmarshal(r, &o) != nil {
		return -1, "", false
	}
	if o.Activation.Code != "" {
		return 0, o.Activation.Code, o.Activation.Challenge != nil
	}
	if !strings.HasPrefix(o.Websocket.URL, "ws") {
		return -1, "", false
	}
	stMu.Lock()
	st.Set.XzURL, st.Set.XzToken = o.Websocket.URL, o.Websocket.Token
	saveStore()
	stMu.Unlock()
	return 1, "", false
}
func hXzLink(w http.ResponseWriter, r *http.Request) {
	me := xzRun.Add(1) // a newer request, or "stop", ends this one
	reply(w, "ok")
	if r.URL.Query().Get("stop") != "" {
		return
	}
	go func() {
		say := func(code, text string, done bool) {
			if me == xzRun.Load() {
				emit("xzlink", obj{"code": code, "text": text, "done": done})
			}
		}
		say("", "Asking xiaozhi for a code...", false)
		end, fails := time.Now().Add(10*time.Minute), 0
		for me == xzRun.Load() && time.Now().Before(end) {
			s, code, ch := xzQuery()
			if s == 1 {
				say("", "Linked. Your agent is here now.", true)
				return
			}
			if s < 0 {
				if fails++; fails > 2 {
					say("", "Can't reach xiaozhi. Check the internet connection and try again.", false)
					return
				}
				time.Sleep(3 * time.Second)
				continue
			}
			say(code, "", false)
			for ch && me == xzRun.Load() && time.Now().Before(end) {
				if c, _ := xzPost("activate", []byte("{}")); c == 200 {
					break
				}
				time.Sleep(3 * time.Second)
			}
			if !ch {
				time.Sleep(4 * time.Second)
			}
		}
		say("", "The code has run out. Try again.", false)
	}()
}

// --- WebSocket, just enough: both ends are ours to pass through -----------------------
type ws struct {
	c    net.Conn
	r    *bufio.Reader
	mask bool
}

func (w *ws) write(op byte, p []byte) error {
	h := []byte{0x80 | op}
	m := byte(0)
	if w.mask {
		m = 0x80
	}
	switch n := len(p); {
	case n < 126:
		h = append(h, m|byte(n))
	case n < 65536:
		h = binary.BigEndian.AppendUint16(append(h, m|126), uint16(n))
	default:
		h = binary.BigEndian.AppendUint64(append(h, m|127), uint64(n))
	}
	if w.mask {
		k := make([]byte, 4)
		rand.Read(k)
		h = append(h, k...)
		q := make([]byte, len(p))
		for i := range p {
			q[i] = p[i] ^ k[i&3]
		}
		p = q
	}
	w.c.SetWriteDeadline(time.Now().Add(10 * time.Second))
	_, err := w.c.Write(append(h, p...))
	return err
}

// Whole messages; answers pings. Used by one goroutine, while another writes: pongs go through `pong`.
func (w *ws) read(pong func([]byte)) (byte, []byte, error) {
	var op byte
	var msg []byte
	for {
		h := make([]byte, 2)
		if _, err := io.ReadFull(w.r, h); err != nil {
			return 0, nil, err
		}
		n := uint64(h[1] & 127)
		if n == 126 {
			b := make([]byte, 2)
			if _, err := io.ReadFull(w.r, b); err != nil {
				return 0, nil, err
			}
			n = uint64(binary.BigEndian.Uint16(b))
		} else if n == 127 {
			b := make([]byte, 8)
			if _, err := io.ReadFull(w.r, b); err != nil {
				return 0, nil, err
			}
			n = binary.BigEndian.Uint64(b)
		}
		if n > 1<<20 || uint64(len(msg))+n > 1<<20 {
			return 0, nil, errors.New("too long")
		}
		var k []byte
		if h[1]&128 != 0 {
			k = make([]byte, 4)
			if _, err := io.ReadFull(w.r, k); err != nil {
				return 0, nil, err
			}
		}
		p := make([]byte, n)
		if _, err := io.ReadFull(w.r, p); err != nil {
			return 0, nil, err
		}
		for i := range p {
			if k != nil {
				p[i] ^= k[i&3]
			}
		}
		switch o := h[0] & 15; {
		case o == 8:
			return 0, nil, io.EOF
		case o == 9:
			pong(p)
		case o == 10:
		default:
			if o != 0 {
				op, msg = o, nil
			}
			msg = append(msg, p...)
			if h[0]&128 != 0 {
				return op, msg, nil
			}
		}
	}
}
func wsKey(k string) string {
	s := sha1.Sum([]byte(k + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"))
	return base64.StdEncoding.EncodeToString(s[:])
}
func wsDial(u string, hdr map[string]string) (*ws, error) {
	p, err := url.Parse(u)
	if err != nil {
		return nil, err
	}
	addr := p.Host
	if p.Port() == "" {
		addr += map[bool]string{true: ":443", false: ":80"}[p.Scheme == "wss"]
	}
	d := &net.Dialer{Timeout: 10 * time.Second}
	var c net.Conn
	if p.Scheme == "wss" {
		c, err = tls.DialWithDialer(d, "tcp", addr, xzTLS)
	} else {
		c, err = d.Dial("tcp", addr)
	}
	if err != nil {
		return nil, err
	}
	kb := make([]byte, 16)
	rand.Read(kb)
	k := base64.StdEncoding.EncodeToString(kb)
	q := "GET " + p.RequestURI() + " HTTP/1.1\r\nHost: " + p.Host + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " + k + "\r\n"
	for a, b := range hdr {
		q += a + ": " + strings.NewReplacer("\r", "", "\n", "").Replace(b) + "\r\n"
	}
	c.SetDeadline(time.Now().Add(10 * time.Second))
	c.Write([]byte(q + "\r\n"))
	br := bufio.NewReader(c)
	res, err := http.ReadResponse(br, nil)
	if err != nil || res.StatusCode != 101 || res.Header.Get("Sec-WebSocket-Accept") != wsKey(k) {
		c.Close()
		if err == nil {
			err = fmt.Errorf("status %d", res.StatusCode)
		}
		return nil, err
	}
	c.SetDeadline(time.Time{})
	return &ws{c, br, true}, nil
}
func hXzWS(w http.ResponseWriter, r *http.Request) {
	k := r.Header.Get("Sec-WebSocket-Key")
	if k == "" || r.Header.Get("Origin") == "" {
		http.Error(w, "websocket only", 400)
		return
	}
	dial := func() (*ws, error) {
		s := current()
		if s.XzURL == "" {
			return nil, errors.New("not linked")
		}
		h := map[string]string{"Protocol-Version": "1", "Device-Id": s.XzMac, "Client-Id": s.XzID}
		if s.XzToken != "" {
			h["Authorization"] = "Bearer " + s.XzToken
			if strings.Contains(s.XzToken, " ") {
				h["Authorization"] = s.XzToken
			}
		}
		return wsDial(s.XzURL, h)
	}
	far, err := dial()
	if err != nil { // an old key, or the device was removed at xiaozhi
		switch q, _, _ := xzQuery(); q {
		case 1:
			far, err = dial()
		case 0:
			stMu.Lock()
			st.Set.XzURL, st.Set.XzToken = "", ""
			saveStore()
			stMu.Unlock()
			emit("xzgone", nil)
		}
	}
	if err != nil {
		http.Error(w, "xiaozhi can't be reached", 502)
		return
	}
	defer far.c.Close()
	c, br, err := w.(http.Hijacker).Hijack()
	if err != nil {
		return
	}
	defer c.Close()
	c.SetDeadline(time.Time{})
	fmt.Fprintf(c, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n", wsKey(k))
	near := &ws{c, br.Reader, false}
	pipe := func(from, to *ws, back chan []byte, own chan []byte, stop chan bool) {
		in := make(chan [2]any, 16)
		go func() {
			for {
				op, p, err := from.read(func(p []byte) {
					select {
					case back <- p:
					default:
					}
				})
				if err != nil {
					close(in)
					return
				}
				in <- [2]any{op, p}
			}
		}()
		for {
			select {
			case m, ok := <-in:
				if !ok || to.write(m[0].(byte), m[1].([]byte)) != nil {
					to.write(8, nil)
					stop <- true
					return
				}
			case p := <-own: // pings that `to` sent us
				to.write(10, p)
			}
		}
	}
	stop := make(chan bool, 2)
	toFar, toNear := make(chan []byte, 4), make(chan []byte, 4)
	go pipe(near, far, toNear, toFar, stop)
	go pipe(far, near, toFar, toNear, stop)
	<-stop
}
