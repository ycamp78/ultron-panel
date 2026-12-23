//go:build windows

// capture_windows.go — one screen grab as JPEG bytes, for guide.go to stream to the
// Freefall brain. Plain GDI: GetDC the whole screen, BitBlt it into a top-down 32-bit DIB
// section, read the pixels back, encode as JPEG. No scaling: simpler and safer to get right
// than a stretch blit, at the cost of a bigger frame on a very large monitor — fine since
// this only ever travels over the loopback connection to the helper on the same PC.
//
// This file could not be run or tested here (it needs a real Windows desktop): it follows
// the standard, well-documented GDI screen-capture recipe (CreateDIBSection + BitBlt with a
// negative height for top-down rows), the same one used by most Windows screenshot tools,
// but it has not been exercised on a real machine before this build.
package main

import (
	"bytes"
	"errors"
	"image"
	"image/jpeg"
	"syscall"
	"unsafe"
)

var gdi32 = syscall.NewLazyDLL("gdi32.dll")

type bitmapInfoHeader struct {
	biSize          uint32
	biWidth         int32
	biHeight        int32
	biPlanes        uint16
	biBitCount      uint16
	biCompression   uint32
	biSizeImage     uint32
	biXPelsPerMeter int32
	biYPelsPerMeter int32
	biClrUsed       uint32
	biClrImportant  uint32
}

const (
	smCXScreen = 0
	smCYScreen = 1
	srcCopy    = 0x00CC0020
)

func captureScreenJPEG() ([]byte, int, int, error) {
	w, _, _ := user32.NewProc("GetSystemMetrics").Call(smCXScreen)
	h, _, _ := user32.NewProc("GetSystemMetrics").Call(smCYScreen)
	width, height := int(w), int(h)
	if width <= 0 || height <= 0 {
		return nil, 0, 0, errors.New("could not read the screen size")
	}

	hdcScreen, _, _ := user32.NewProc("GetDC").Call(0)
	if hdcScreen == 0 {
		return nil, 0, 0, errors.New("GetDC failed")
	}
	defer user32.NewProc("ReleaseDC").Call(0, hdcScreen)

	hdcMem, _, _ := gdi32.NewProc("CreateCompatibleDC").Call(hdcScreen)
	if hdcMem == 0 {
		return nil, 0, 0, errors.New("CreateCompatibleDC failed")
	}
	defer gdi32.NewProc("DeleteDC").Call(hdcMem)

	var bmi bitmapInfoHeader
	bmi.biSize = uint32(unsafe.Sizeof(bmi))
	bmi.biWidth = int32(width)
	bmi.biHeight = -int32(height) // negative: rows come back top-down
	bmi.biPlanes = 1
	bmi.biBitCount = 32
	bmi.biCompression = 0 // BI_RGB

	var bitsPtr unsafe.Pointer
	hBitmap, _, _ := gdi32.NewProc("CreateDIBSection").Call(
		hdcMem, uintptr(unsafe.Pointer(&bmi)), 0, uintptr(unsafe.Pointer(&bitsPtr)), 0, 0)
	if hBitmap == 0 || bitsPtr == nil {
		return nil, 0, 0, errors.New("CreateDIBSection failed")
	}
	defer gdi32.NewProc("DeleteObject").Call(hBitmap)

	oldObj, _, _ := gdi32.NewProc("SelectObject").Call(hdcMem, hBitmap)
	defer gdi32.NewProc("SelectObject").Call(hdcMem, oldObj)

	r, _, _ := gdi32.NewProc("BitBlt").Call(hdcMem, 0, 0, uintptr(width), uintptr(height), hdcScreen, 0, 0, srcCopy)
	if r == 0 {
		return nil, 0, 0, errors.New("BitBlt failed")
	}

	n := width * height * 4
	raw := unsafe.Slice((*byte)(bitsPtr), n)
	img := image.NewRGBA(image.Rect(0, 0, width, height))
	for i := 0; i < width*height; i++ {
		b, g, rr, a := raw[i*4], raw[i*4+1], raw[i*4+2], byte(255)
		img.Pix[i*4], img.Pix[i*4+1], img.Pix[i*4+2], img.Pix[i*4+3] = rr, g, b, a
	}
	var buf bytes.Buffer
	if err := jpeg.Encode(&buf, img, &jpeg.Options{Quality: 70}); err != nil {
		return nil, 0, 0, err
	}
	return buf.Bytes(), width, height, nil
}
