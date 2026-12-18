//go:build !windows

package main

import (
	"fmt"
	"sync"
)

// stand-ins for testing on other systems: they only write down what they were asked
var (
	pcMu  sync.Mutex
	pcLog []string
)

func pcNote(s string) { pcMu.Lock(); pcLog = append(pcLog, s); pcMu.Unlock() }
func pcSendKey(vk uint16, up bool) {
	pcNote(fmt.Sprintf("key %02X up=%v", vk, up))
}
func pcSendText(s string) { pcNote("text " + s) }
func pcMouse(flags uint32, dx, dy, data int32) {
	pcNote(fmt.Sprintf("mouse %X %d %d %d", flags, dx, dy, data))
}
