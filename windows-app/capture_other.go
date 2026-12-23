//go:build !windows

// capture_other.go — Altheon only ships for Windows, so Guide mode is never used on another
// OS; this exists only so the rest of guide.go's protocol logic can be built and tested
// (against a real local `freefall serve`) from this non-Windows development machine. It
// sends a small synthetic placeholder frame instead of a real screenshot.
package main

import (
	"bytes"
	"image"
	"image/color"
	"image/jpeg"
)

func captureScreenJPEG() ([]byte, int, int, error) {
	const w, h = 320, 180
	img := image.NewRGBA(image.Rect(0, 0, w, h))
	for y := 0; y < h; y++ {
		for x := 0; x < w; x++ {
			img.Set(x, y, color.Gray{Y: uint8((x + y) % 256)})
		}
	}
	var buf bytes.Buffer
	if err := jpeg.Encode(&buf, img, &jpeg.Options{Quality: 70}); err != nil {
		return nil, 0, 0, err
	}
	return buf.Bytes(), w, h, nil
}
