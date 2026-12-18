//go:build windows

// pc_windows.go — typing, the mouse and shortcuts, for the PC remote control.
package main

import (
	"time"
	"unicode/utf16"
	"unsafe"
)

// Windows' INPUT record for the keyboard: 40 bytes on 64-bit Windows
type kbdInput struct {
	typ   uint32
	_     uint32
	vk    uint16
	scan  uint16
	flags uint32
	time  uint32
	_     uint32
	extra uintptr
	_     [8]byte
}

func sendKbd(vk, scan uint16, flags uint32) {
	in := kbdInput{typ: 1, vk: vk, scan: scan, flags: flags}
	user32.NewProc("SendInput").Call(1, uintptr(unsafe.Pointer(&in)), unsafe.Sizeof(in))
}

var extendedKeys = map[uint16]bool{0x21: true, 0x22: true, 0x23: true, 0x24: true, 0x25: true, 0x26: true, 0x27: true, 0x28: true, 0x2D: true, 0x2E: true, 0x5B: true, 0x5C: true}

func pcSendKey(vk uint16, up bool) {
	var f uint32
	if extendedKeys[vk] {
		f |= 1
	}
	if up {
		f |= 2
	}
	sendKbd(vk, 0, f)
}

func pcSendText(s string) {
	for _, u := range utf16.Encode([]rune(s)) {
		if u == '\n' {
			pcSendKey(0x0D, false)
			pcSendKey(0x0D, true)
		} else {
			sendKbd(0, u, 4) // a character, whatever the keyboard layout
			sendKbd(0, u, 4|2)
		}
		time.Sleep(4 * time.Millisecond)
	}
}

func pcMouse(flags uint32, dx, dy, data int32) {
	user32.NewProc("mouse_event").Call(uintptr(flags), uintptr(uint32(dx)), uintptr(uint32(dy)), uintptr(uint32(data)), 0)
}
