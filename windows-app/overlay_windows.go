//go:build windows

// overlay_windows.go — a transparent, click-through, always-on-top window that draws what
// Guide mode points at: a dot, a circle, an arrow, a highlighted box. Uses the standard
// "color-key" recipe for a see-through window (SetLayeredWindowAttributes with
// LWA_COLORKEY) rather than a per-pixel alpha layered window, because it needs no manual
// alpha blending at all: the window paints its background in one exact, never-otherwise-
// used color and Windows itself makes just that color see-through, so a plain WM_PAINT
// handler with ordinary GDI pens is enough.
//
// Like capture_windows.go, this is written from the documented Win32 APIs and could not be
// run here (no Windows desktop in this sandbox) — it compiles under a Windows cross-build,
// but the window itself has not been seen on a real screen before this build. If it doesn't
// show anything, or shows but never disappears, that is the first place to look.
package main

import (
	"strconv"
	"strings"
	"sync"
	"syscall"
	"unsafe"
)

type point struct{ X, Y int32 }
type rect struct{ Left, Top, Right, Bottom int32 }
type wndClassEx struct {
	cbSize        uint32
	style         uint32
	lpfnWndProc   uintptr
	cbClsExtra    int32
	cbWndExtra    int32
	hInstance     syscall.Handle
	hIcon         syscall.Handle
	hCursor       syscall.Handle
	hbrBackground syscall.Handle
	lpszMenuName  *uint16
	lpszClassName *uint16
	hIconSm       syscall.Handle
}
type msg struct {
	hwnd    syscall.Handle
	message uint32
	wParam  uintptr
	lParam  uintptr
	time    uint32
	pt      point
}
type paintStruct struct {
	hdc         syscall.Handle
	fErase      int32
	rcPaint     rect
	fRestore    int32
	fIncUpdate  int32
	rgbReserved [32]byte
}

const (
	wsPopup           = 0x80000000
	wsExLayered       = 0x00080000
	wsExTransparent   = 0x00000020
	wsExTopMost       = 0x00000008
	wsExToolWindow    = 0x00000080
	lwaColorKey       = 0x1
	wmPaint           = 0x000F
	wmDestroy         = 0x0002
	smXVirtualScreen  = 76
	smYVirtualScreen  = 77
	smCXVirtualScreen = 78
	smCYVirtualScreen = 79
)

// The magic "never otherwise drawn" background color Windows will make fully transparent.
const colorKeyR, colorKeyG, colorKeyB = 1, 2, 3

type overlayShape struct {
	kind         string // point, circle, arrow, highlight
	x, y, r      int32
	x2, y2, w, h int32
}

var (
	overlayMu     sync.Mutex
	overlayShapes []overlayShape
	overlayHwnd   syscall.Handle
	overlayOnce   sync.Once
)

func overlayEnsureWindow() {
	overlayOnce.Do(func() {
		go overlayRun()
	})
}

func overlayRun() {
	cls, _ := syscall.UTF16PtrFromString("AltheonGuideOverlay")
	proc := syscall.NewCallback(overlayWndProc)
	var wc wndClassEx
	wc.cbSize = uint32(unsafe.Sizeof(wc))
	wc.lpfnWndProc = proc
	wc.lpszClassName = cls
	user32.NewProc("RegisterClassExW").Call(uintptr(unsafe.Pointer(&wc)))

	x, _, _ := user32.NewProc("GetSystemMetrics").Call(smXVirtualScreen)
	y, _, _ := user32.NewProc("GetSystemMetrics").Call(smYVirtualScreen)
	w, _, _ := user32.NewProc("GetSystemMetrics").Call(smCXVirtualScreen)
	h, _, _ := user32.NewProc("GetSystemMetrics").Call(smCYVirtualScreen)

	hwnd, _, _ := user32.NewProc("CreateWindowExW").Call(
		uintptr(wsExLayered|wsExTransparent|wsExTopMost|wsExToolWindow),
		uintptr(unsafe.Pointer(cls)), uintptr(unsafe.Pointer(cls)),
		uintptr(wsPopup), x, y, w, h, 0, 0, 0, 0)
	if hwnd == 0 {
		return
	}
	overlayMu.Lock()
	overlayHwnd = syscall.Handle(hwnd)
	overlayMu.Unlock()
	user32.NewProc("SetLayeredWindowAttributes").Call(hwnd, uintptr(rgbVal(colorKeyR, colorKeyG, colorKeyB)), 0, lwaColorKey)
	user32.NewProc("ShowWindow").Call(hwnd, 8 /*SW_SHOWNA*/)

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

func rgbVal(r, g, b byte) uint32 { return uint32(r) | uint32(g)<<8 | uint32(b)<<16 }

func overlayWndProc(hwnd syscall.Handle, message uint32, wParam, lParam uintptr) uintptr {
	switch message {
	case wmPaint:
		var ps paintStruct
		hdc, _, _ := user32.NewProc("BeginPaint").Call(uintptr(hwnd), uintptr(unsafe.Pointer(&ps)))
		overlayPaint(hdc)
		user32.NewProc("EndPaint").Call(uintptr(hwnd), uintptr(unsafe.Pointer(&ps)))
		return 0
	case wmDestroy:
		user32.NewProc("PostQuitMessage").Call(0)
		return 0
	}
	r, _, _ := user32.NewProc("DefWindowProcW").Call(uintptr(hwnd), uintptr(message), wParam, lParam)
	return r
}

func overlayPaint(hdc uintptr) {
	w, _, _ := user32.NewProc("GetSystemMetrics").Call(smCXVirtualScreen)
	h, _, _ := user32.NewProc("GetSystemMetrics").Call(smCYVirtualScreen)
	bg, _, _ := gdi32.NewProc("CreateSolidBrush").Call(uintptr(rgbVal(colorKeyR, colorKeyG, colorKeyB)))
	defer gdi32.NewProc("DeleteObject").Call(bg)
	var full rect
	full.Right, full.Bottom = int32(w), int32(h)
	user32.NewProc("FillRect").Call(hdc, uintptr(unsafe.Pointer(&full)), bg)

	pen, _, _ := gdi32.NewProc("CreatePen").Call(0 /*PS_SOLID*/, 3, uintptr(rgbVal(255, 60, 60)))
	defer gdi32.NewProc("DeleteObject").Call(pen)
	oldPen, _, _ := gdi32.NewProc("SelectObject").Call(hdc, pen)
	defer gdi32.NewProc("SelectObject").Call(hdc, oldPen)
	oldBrush, _, _ := gdi32.NewProc("SelectObject").Call(hdc, mustNullBrush())
	defer gdi32.NewProc("SelectObject").Call(hdc, oldBrush)

	overlayMu.Lock()
	shapes := append([]overlayShape{}, overlayShapes...)
	overlayMu.Unlock()
	for _, s := range shapes {
		switch s.kind {
		case "point":
			gdi32.NewProc("Ellipse").Call(hdc, uintptr(s.x-6), uintptr(s.y-6), uintptr(s.x+6), uintptr(s.y+6))
		case "circle":
			gdi32.NewProc("Ellipse").Call(hdc, uintptr(s.x-s.r), uintptr(s.y-s.r), uintptr(s.x+s.r), uintptr(s.y+s.r))
		case "highlight":
			gdi32.NewProc("Rectangle").Call(hdc, uintptr(s.x), uintptr(s.y), uintptr(s.x+s.w), uintptr(s.y+s.h))
		case "arrow":
			gdi32.NewProc("MoveToEx").Call(hdc, uintptr(s.x), uintptr(s.y), 0)
			gdi32.NewProc("LineTo").Call(hdc, uintptr(s.x2), uintptr(s.y2))
		}
	}
}

var nullBrush uintptr

func mustNullBrush() uintptr {
	if nullBrush == 0 {
		nullBrush, _, _ = gdi32.NewProc("GetStockObject").Call(5) // NULL_BRUSH
	}
	return nullBrush
}

// overlayDraw parses one of the five lines a draw-capability-less client ever receives
// (point, circle, arrow, highlight, clear — see the x-draw section of the protocol doc)
// and redraws. Anything it can't parse is ignored rather than crashing the session over a
// cosmetic miss.
func overlayDraw(line string) {
	f := strings.Fields(line)
	if len(f) == 0 {
		return
	}
	n := func(i int) int32 {
		if i >= len(f) {
			return 0
		}
		v, _ := strconv.Atoi(f[i])
		return int32(v)
	}
	var s overlayShape
	switch f[0] {
	case "clear":
		overlayMu.Lock()
		overlayShapes = nil
		overlayMu.Unlock()
		overlayRedraw()
		return
	case "point":
		s = overlayShape{kind: "point", x: n(1), y: n(2)}
	case "circle":
		s = overlayShape{kind: "circle", x: n(1), y: n(2), r: n(3)}
	case "highlight":
		s = overlayShape{kind: "highlight", x: n(1), y: n(2), w: n(3), h: n(4)}
	case "arrow":
		s = overlayShape{kind: "arrow", x: n(1), y: n(2), x2: n(3), y2: n(4)}
	default:
		return
	}
	overlayEnsureWindow()
	overlayMu.Lock()
	overlayShapes = append(overlayShapes, s)
	overlayMu.Unlock()
	overlayRedraw()
}

func overlayRedraw() {
	overlayMu.Lock()
	h := overlayHwnd
	overlayMu.Unlock()
	if h != 0 {
		user32.NewProc("InvalidateRect").Call(uintptr(h), 0, 1)
	}
}

func overlayClear() {
	overlayMu.Lock()
	overlayShapes = nil
	h := overlayHwnd
	overlayMu.Unlock()
	if h != 0 {
		user32.NewProc("InvalidateRect").Call(uintptr(h), 0, 1)
	}
}
