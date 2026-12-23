//go:build windows

// esc_windows.go — Esc pressed twice stops a Guide session, the same rule the protocol
// gives every Freefall client ("Esc twice stops everything"). A WH_KEYBOARD_LL low-level
// keyboard hook is the standard way to see a key press regardless of which window has
// focus; it needs its own message-pump thread, the same pattern as overlay_windows.go's
// window. Like the rest of the Windows-only files here, this compiles under a Windows
// cross-build but has not been tried on a real keyboard before this build.
package main

import (
	"sync"
	"syscall"
	"time"
	"unsafe"
)

type kbdllhookstruct struct {
	vkCode      uint32
	scanCode    uint32
	flags       uint32
	time        uint32
	dwExtraInfo uintptr
}

const (
	whKeyboardLL = 13
	wmKeyDown    = 0x0100
	wmSysKeyDown = 0x0104
	vkEscape     = 0x1B
)

var (
	escMu       sync.Mutex
	escLastHit  time.Time
	escTriggerC chan struct{}
	escHookOn   bool
)

// escWatch installs the hook once per process and returns a channel that fires once (then
// closes) the first time Esc is pressed twice within a second while watching is true.
// watching lets runFreefallGuide only react to it during its own 3-minute window rather
// than for the whole lifetime of the process.
func escWatch(watching *bool) <-chan struct{} {
	escMu.Lock()
	escTriggerC = make(chan struct{})
	ch := escTriggerC
	if !escHookOn {
		escHookOn = true
		go escRun(watching)
	}
	escMu.Unlock()
	return ch
}

func escRun(watching *bool) {
	proc := syscall.NewCallback(func(nCode int32, wParam uintptr, lParam uintptr) uintptr {
		if nCode >= 0 && (wParam == wmKeyDown || wParam == wmSysKeyDown) && watching != nil && *watching {
			kb := (*kbdllhookstruct)(unsafe.Pointer(lParam))
			if kb.vkCode == vkEscape {
				escMu.Lock()
				now := time.Now()
				hit := !escLastHit.IsZero() && now.Sub(escLastHit) < time.Second
				escLastHit = now
				if hit && escTriggerC != nil {
					close(escTriggerC)
					escTriggerC = nil
				}
				escMu.Unlock()
			}
		}
		r, _, _ := user32.NewProc("CallNextHookEx").Call(0, uintptr(nCode), wParam, lParam)
		return r
	})
	hHook, _, _ := user32.NewProc("SetWindowsHookExW").Call(whKeyboardLL, proc, 0, 0)
	if hHook == 0 {
		return
	}
	var m msg
	for {
		r, _, _ := user32.NewProc("GetMessageW").Call(uintptr(unsafe.Pointer(&m)), 0, 0, 0)
		if r == 0 {
			return
		}
		user32.NewProc("TranslateMessage").Call(uintptr(unsafe.Pointer(&m)))
		user32.NewProc("DispatchMessageW").Call(uintptr(unsafe.Pointer(&m)))
	}
}
