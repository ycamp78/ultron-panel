// ruview-check — a tiny, standalone listener that proves the Altheon panel
// is actually sending RuView CSI data to this computer, without needing
// RuView's own (much heavier) Rust sensing server installed anywhere.
//
// It does NOT do any sensing (no presence/pose/vitals): it only unpacks the
// 20-byte header Altheon's firmware sends (see components/altheon_ruview/
// altheon_ruview.c, csi_serialize_frame — verified byte-for-byte against
// RuView's own current firmware source) and prints one line per frame.
//
// Run it, then on the panel: hold the RuView row, type this computer's IP,
// tap the row once to switch into RuView mode. Lines should start appearing
// within a second or two if the panel can reach this computer over Wi-Fi.
package main

import (
	"encoding/binary"
	"fmt"
	"net"
	"os"
	"time"
)

const (
	port       = 5005
	magic      = 0xC5110001
	headerSize = 20
)

func main() {
	addr := net.UDPAddr{Port: port, IP: net.IPv4zero}
	conn, err := net.ListenUDP("udp4", &addr)
	if err != nil {
		fmt.Printf("Could not listen on UDP port %d: %v\n", port, err)
		fmt.Println("(Another program may already be using this port, or Windows Firewall may be blocking it.)")
		pause()
		return
	}
	defer conn.Close()

	ip := localIP()
	fmt.Println("RuView check — listening for Altheon panel data")
	fmt.Println("================================================")
	fmt.Printf("This computer's address to type on the panel: %s\n", ip)
	fmt.Printf("Listening on UDP port %d. Leave this window open.\n\n", port)

	buf := make([]byte, 2048)
	n := 0
	start := time.Now()
	lastPrint := time.Now()
	for {
		conn.SetReadDeadline(time.Now().Add(5 * time.Second))
		size, from, err := conn.ReadFromUDP(buf)
		if err != nil {
			if time.Since(lastPrint) > 4900*time.Millisecond {
				fmt.Printf("[%s] still waiting... nothing received yet (%ds so far)\n",
					time.Now().Format("15:04:05"), int(time.Since(start).Seconds()))
				lastPrint = time.Now()
			}
			continue
		}
		if size < headerSize {
			fmt.Printf("[%s] got a %d-byte packet from %s, too short to be a CSI frame — ignoring\n",
				time.Now().Format("15:04:05"), size, from.IP)
			continue
		}
		gotMagic := binary.LittleEndian.Uint32(buf[0:4])
		if gotMagic != magic {
			fmt.Printf("[%s] got a packet from %s but it's not RuView CSI data (wrong magic) — ignoring\n",
				time.Now().Format("15:04:05"), from.IP)
			continue
		}
		nodeID := buf[4]
		nAntennas := buf[5]
		nSubcarriers := binary.LittleEndian.Uint16(buf[6:8])
		freqMHz := binary.LittleEndian.Uint32(buf[8:12])
		seq := binary.LittleEndian.Uint32(buf[12:16])
		rssi := int8(buf[16])
		noiseFloor := int8(buf[17])
		n++
		fmt.Printf("[%s] frame #%-6d from %s  node=%d  %d subcarrier(s)  %d MHz  RSSI %d dBm  noise %d dBm\n",
			time.Now().Format("15:04:05"), seq, from.IP, nodeID, nSubcarriers, freqMHz, rssi, noiseFloor)
		_ = nAntennas
		if n == 1 {
			fmt.Println("\n>>> It's working: the panel is sending real CSI data to this computer. <<<")
		}
	}
}

func localIP() string {
	conn, err := net.Dial("udp4", "8.8.8.8:80")
	if err != nil {
		return "(could not detect automatically — check this computer's Wi-Fi IP yourself)"
	}
	defer conn.Close()
	return conn.LocalAddr().(*net.UDPAddr).IP.String()
}

func pause() {
	fmt.Println("\nPress Enter to close this window.")
	fmt.Scanln()
	os.Exit(1)
}
