// keep.go — a newer Altheon may have saved settings this one does not know. They are carried over
// untouched instead of being lost, and the file is copied once before the first change.
package main

import (
	"encoding/json"
	"os"
	"path/filepath"
	"reflect"
	"strings"
)

func knownKeys(v any) map[string]bool {
	m, t := map[string]bool{}, reflect.TypeOf(v)
	for i := 0; i < t.NumField(); i++ {
		n, _, _ := strings.Cut(t.Field(i).Tag.Get("json"), ",")
		if n == "" {
			n = t.Field(i).Name
		}
		m[strings.ToLower(n)] = true
	}
	return m
}

func keepUnknown(b []byte) []byte {
	old, err := os.ReadFile(dataFile())
	if err != nil {
		return b
	}
	if p := filepath.Join(filepath.Dir(dataFile()), "altheon-before-jarvis.json"); !fileOK(p) {
		os.WriteFile(p, old, 0o600)
	}
	var was, is map[string]json.RawMessage
	if json.Unmarshal(old, &was) != nil || json.Unmarshal(b, &is) != nil {
		return b
	}
	add := func(was, is map[string]json.RawMessage, known map[string]bool) (n int) {
		for k, v := range was {
			if !known[strings.ToLower(k)] {
				is[k] = v
				n++
			}
		}
		return
	}
	n := add(was, is, knownKeys(store{}))
	var sw, si map[string]json.RawMessage
	if json.Unmarshal(was["settings"], &sw) == nil && json.Unmarshal(is["settings"], &si) == nil {
		if k := add(sw, si, knownKeys(settings{})); k > 0 {
			n += k
			is["settings"], _ = json.Marshal(si)
		}
	}
	if n == 0 {
		return b
	}
	if x, err := json.MarshalIndent(is, "", " "); err == nil {
		return x
	}
	return b
}
