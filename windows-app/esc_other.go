//go:build !windows

// esc_other.go — stub so guide.go builds and its protocol logic can be tested on a
// non-Windows machine; the channel it returns never fires.
package main

func escWatch(watching *bool) <-chan struct{} { return make(chan struct{}) }
