// win_windows.go — the few things that need Windows itself.
package main

import (
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"time"
	"unsafe"
)

var (
	crypt32  = syscall.NewLazyDLL("crypt32.dll")
	kernel32 = syscall.NewLazyDLL("kernel32.dll")
	user32   = syscall.NewLazyDLL("user32.dll")
	shell32  = syscall.NewLazyDLL("shell32.dll")
	advapi   = syscall.NewLazyDLL("advapi32.dll")
)

type blob struct {
	n uint32
	p *byte
}

func dpapi(name string, in []byte) ([]byte, error) {
	if len(in) == 0 {
		return nil, errors.New("empty")
	}
	a, b := blob{uint32(len(in)), &in[0]}, blob{}
	r, _, err := crypt32.NewProc(name).Call(uintptr(unsafe.Pointer(&a)), 0, 0, 0, 0, 1, uintptr(unsafe.Pointer(&b)))
	if r == 0 {
		return nil, err
	}
	defer kernel32.NewProc("LocalFree").Call(uintptr(unsafe.Pointer(b.p)))
	return append([]byte{}, unsafe.Slice(b.p, b.n)...), nil
}
func protect(b []byte) ([]byte, error)   { return dpapi("CryptProtectData", b) }
func unprotect(b []byte) ([]byte, error) { return dpapi("CryptUnprotectData", b) }

func wide(s string) uintptr { p, _ := syscall.UTF16PtrFromString(s); return uintptr(unsafe.Pointer(p)) }

// Opens a web address, a Start menu shortcut or a ms-...: page the way Explorer would.
func openPath(p string) error {
	r, _, _ := shell32.NewProc("ShellExecuteW").Call(0, wide("open"), wide(p), 0, 0, 1)
	if r <= 32 {
		return errors.New("Windows could not open it")
	}
	return nil
}
func pressKey(k, n int) {
	p := user32.NewProc("keybd_event")
	for i := 0; i < n; i++ {
		p.Call(uintptr(k), 0, 1, 0)
		p.Call(uintptr(k), 0, 3, 0)
		time.Sleep(15 * time.Millisecond)
	}
}
func messageBox(t string) { user32.NewProc("MessageBoxW").Call(0, wide(t), wide("Altheon"), 0x30) }

// The window: Edge is part of Windows; Chrome works as well.
func openWindow(url string)          { openApp2(url, 560, 820) }
func openPopup(url string, w, h int) { openApp2(url, w, h) }
func quiet(c *exec.Cmd) {
	c.SysProcAttr = &syscall.SysProcAttr{HideWindow: true, CreationFlags: 0x08000000}
}
func runQuiet(n string, a ...string) ([]byte, error) {
	c := exec.Command(n, a...)
	quiet(c)
	return c.Output()
}
func openApp2(url string, w, h int) {
	for _, x := range []string{`Microsoft\Edge\Application\msedge.exe`, `Google\Chrome\Application\chrome.exe`} {
		for _, d := range []string{"ProgramFiles(x86)", "ProgramFiles", "LocalAppData"} {
			p := filepath.Join(os.Getenv(d), x)
			if _, err := os.Stat(p); os.Getenv(d) != "" && err == nil {
				if exec.Command(p, "--autoplay-policy=no-user-gesture-required", "--app="+url, fmt.Sprintf("--window-size=%d,%d", w, h)).Start() == nil {
					return
				}
			}
		}
	}
	if openPath(url) != nil {
		messageBox("No web browser was found. Altheon needs Microsoft Edge or Google Chrome.")
	}
}

const runKey = `Software\Microsoft\Windows\CurrentVersion\Run`

func autostart() bool {
	var h syscall.Handle
	if syscall.RegOpenKeyEx(syscall.HKEY_CURRENT_USER, (*uint16)(unsafe.Pointer(wide(runKey))), 0, syscall.KEY_READ, &h) != nil {
		return false
	}
	defer syscall.RegCloseKey(h)
	buf := make([]uint16, 1024)
	n := uint32(2048)
	if syscall.RegQueryValueEx(h, (*uint16)(unsafe.Pointer(wide("Altheon"))), nil, nil, (*byte)(unsafe.Pointer(&buf[0])), &n) != nil {
		return false
	}
	e, _ := os.Executable()
	return strings.EqualFold(syscall.UTF16ToString(buf), `"`+e+`"`)
}
func setAutostart(on bool) {
	var h syscall.Handle
	if syscall.RegOpenKeyEx(syscall.HKEY_CURRENT_USER, (*uint16)(unsafe.Pointer(wide(runKey))), 0, syscall.KEY_READ|syscall.KEY_WRITE, &h) != nil {
		return
	}
	defer syscall.RegCloseKey(h)
	if !on {
		advapi.NewProc("RegDeleteValueW").Call(uintptr(h), wide("Altheon"))
		return
	}
	e, _ := os.Executable()
	v, _ := syscall.UTF16FromString(`"` + e + `"`)
	advapi.NewProc("RegSetValueExW").Call(uintptr(h), wide("Altheon"), 0, 1, uintptr(unsafe.Pointer(&v[0])), uintptr(len(v)*2))
}

// ES_CONTINUOUS, and ES_SYSTEM_REQUIRED while it is on. The screen is not asked for, so it may switch off.
func stayAwake(on bool) bool {
	f := uintptr(0x80000000)
	if on {
		f |= 1
	}
	r, _, _ := kernelAwake.Call(f)
	return r != 0
}

var kernelAwake = syscall.NewLazyDLL("kernel32.dll").NewProc("SetThreadExecutionState")
