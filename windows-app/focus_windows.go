//go:build windows

package main

import (
	"strings"
	"syscall"
	"unsafe"
)

// Brings the first window whose title holds one of the names to the front.
func focusWindow(names []string) bool {
	var found uintptr
	cb := syscall.NewCallback(func(h, _ uintptr) uintptr {
		if v, _, _ := user32.NewProc("IsWindowVisible").Call(h); v == 0 {
			return 1
		}
		buf := make([]uint16, 300)
		user32.NewProc("GetWindowTextW").Call(h, uintptr(unsafe.Pointer(&buf[0])), 300)
		t := strings.ToLower(syscall.UTF16ToString(buf))
		if strings.HasPrefix(t, "altheon") {
			return 1
		}
		for _, n := range names {
			if strings.Contains(t, n) {
				found = h
				return 0
			}
		}
		return 1
	})
	user32.NewProc("EnumWindows").Call(cb, 0)
	if found == 0 {
		return false
	}
	if m, _, _ := user32.NewProc("IsIconic").Call(found); m != 0 {
		user32.NewProc("ShowWindow").Call(found, 9)
	}
	pressKey(0x12, 1) // Windows lets a program change the front window only right after a key
	user32.NewProc("SetForegroundWindow").Call(found)
	f, _, _ := user32.NewProc("GetForegroundWindow").Call()
	return f == found
}
