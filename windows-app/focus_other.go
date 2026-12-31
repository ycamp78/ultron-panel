//go:build !windows

package main

var focusWindow = func([]string) bool { return false }
