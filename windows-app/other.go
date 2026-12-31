//go:build !windows

// other.go — stand-ins, so the program can be tested on other systems.
package main

import (
	"fmt"
	"os/exec"
)

func protect(b []byte) ([]byte, error)               { return b, nil }
func unprotect(b []byte) ([]byte, error)             { return b, nil }
func openPath(p string) error                        { fmt.Println("OPEN", p); return nil }
func pressKey(k, n int)                              { fmt.Println("KEY", k, n) }
func messageBox(t string)                            { fmt.Println("BOX", t) }
func openWindow(u string)                            { fmt.Println("WINDOW", u) }
func autostart() bool                                { return false }
func setAutostart(on bool)                           {}
func openPopup(u string, w, h int)                   { fmt.Println("POPUP", u, w, h) }
func quiet(c *exec.Cmd)                              {}
func runQuiet(n string, a ...string) ([]byte, error) { return exec.Command(n, a...).Output() }
func stayAwake(on bool) bool                         { return true }
