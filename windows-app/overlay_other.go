//go:build !windows

// overlay_other.go — Altheon only ships for Windows, so there is nothing to draw on here;
// this exists only so guide.go's protocol logic builds and can be tested on a non-Windows
// development machine against a real local `freefall serve`.
package main

func overlayDraw(string) {}
func overlayClear()      {}
