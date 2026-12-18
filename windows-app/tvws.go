// tvws.go — a very small WebSocket client (Go's standard library has none), just enough
// to talk to the TVs on the user's own network. TVs answer with a certificate they made
// themselves, so the certificate cannot be checked; that is why only home-network
// addresses are ever dialled (the caller checks) and nothing secret goes through it
// except the TV's own pairing key.
package main

import (
	"bufio"
	"crypto/rand"
	"crypto/sha1"
	"crypto/tls"
	"encoding/base64"
	"encoding/binary"
	"errors"
	"io"
	"net"
	"net/http"
	"net/url"
	"time"
)

type tvWS struct {
	c net.Conn
	r *bufio.Reader
}

func tvDial(raw string, timeout time.Duration) (*tvWS, error) {
	u, err := url.Parse(raw)
	if err != nil || (u.Scheme != "ws" && u.Scheme != "wss") {
		return nil, errors.New("bad address")
	}
	host := u.Host
	d := net.Dialer{Timeout: timeout}
	c, err := d.Dial("tcp", host)
	if err != nil {
		return nil, err
	}
	if u.Scheme == "wss" {
		t := tls.Client(c, &tls.Config{InsecureSkipVerify: true, ServerName: u.Hostname()}) // the TV's own certificate
		c.SetDeadline(time.Now().Add(timeout))
		if err := t.Handshake(); err != nil {
			c.Close()
			return nil, err
		}
		c = t
	}
	k := make([]byte, 16)
	rand.Read(k)
	key := base64.StdEncoding.EncodeToString(k)
	c.SetDeadline(time.Now().Add(timeout))
	req := "GET " + u.RequestURI() + " HTTP/1.1\r\nHost: " + host + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key + "\r\nSec-WebSocket-Version: 13\r\n\r\n"
	if _, err := c.Write([]byte(req)); err != nil {
		c.Close()
		return nil, err
	}
	br := bufio.NewReader(c)
	resp, err := http.ReadResponse(br, nil)
	if err != nil {
		c.Close()
		return nil, err
	}
	h := sha1.Sum([]byte(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"))
	if resp.StatusCode != 101 || resp.Header.Get("Sec-WebSocket-Accept") != base64.StdEncoding.EncodeToString(h[:]) {
		c.Close()
		return nil, errors.New("not a WebSocket answer")
	}
	return &tvWS{c, br}, nil
}

func (w *tvWS) Close() { w.c.Close() }

func (w *tvWS) write(op byte, p []byte) error {
	h := []byte{0x80 | op}
	switch n := len(p); {
	case n < 126:
		h = append(h, 0x80|byte(n))
	case n < 65536:
		h = append(h, 0x80|126, byte(n>>8), byte(n))
	default:
		h = append(h, 0x80|127, 0, 0, 0, 0, byte(n>>24), byte(n>>16), byte(n>>8), byte(n))
	}
	m := make([]byte, 4)
	rand.Read(m)
	h = append(h, m...)
	b := make([]byte, len(p))
	for i := range p {
		b[i] = p[i] ^ m[i%4]
	}
	w.c.SetWriteDeadline(time.Now().Add(5 * time.Second))
	_, err := w.c.Write(append(h, b...))
	return err
}

func (w *tvWS) send(s string) error { return w.write(1, []byte(s)) }

// the next text message; pings are answered, a close ends it
func (w *tvWS) recv(wait time.Duration) (string, error) {
	w.c.SetReadDeadline(time.Now().Add(wait))
	var msg []byte
	for {
		var h [2]byte
		if _, err := io.ReadFull(w.r, h[:]); err != nil {
			return "", err
		}
		fin, op, ln := h[0]&0x80 != 0, h[0]&0x0f, int64(h[1]&0x7f)
		if ln == 126 {
			var b [2]byte
			io.ReadFull(w.r, b[:])
			ln = int64(binary.BigEndian.Uint16(b[:]))
		} else if ln == 127 {
			var b [8]byte
			io.ReadFull(w.r, b[:])
			ln = int64(binary.BigEndian.Uint64(b[:]))
		}
		if ln > 1<<20 || len(msg)+int(ln) > 1<<20 {
			return "", errors.New("message too big")
		}
		var mask [4]byte
		masked := h[1]&0x80 != 0
		if masked {
			io.ReadFull(w.r, mask[:])
		}
		p := make([]byte, ln)
		if _, err := io.ReadFull(w.r, p); err != nil {
			return "", err
		}
		if masked {
			for i := range p {
				p[i] ^= mask[i%4]
			}
		}
		switch op {
		case 8:
			return "", io.EOF
		case 9:
			w.write(10, p)
			continue
		case 10:
			continue
		}
		msg = append(msg, p...)
		if fin {
			return string(msg), nil
		}
	}
}
