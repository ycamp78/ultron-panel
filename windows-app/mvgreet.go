// mvgreet.go — what Jarvis says about the Mercuvane practice desk in his greeting: the balance, what is open, and what
// has closed since the last time he told it. The numbers of the last visit are kept, so it works before the page is open.
package main

import (
	"encoding/json"
	"math"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"time"
)

type mvNow struct {
	Equity, Start float64
	Open          []struct {
		Sym  string
		Gain float64
	}
	Done, Won    int
	Halt, Paused bool
	At           time.Time
}
type mvKept struct{ Now, Told mvNow } // Told: as it was in the last greeting

var mvKeptMu sync.Mutex
var mvKeptAt time.Time
var mvSym = regexp.MustCompile(`^[A-Za-z0-9]{1,10}$`)

func mvKeptFile() string { return filepath.Join(mvDir(), "last-seen.json") }
func mvLoadKept() (k mvKept) {
	if b, err := os.ReadFile(mvKeptFile()); err == nil {
		json.Unmarshal(b, &k)
	}
	return
}
func mvKeep(n mvNow) {
	mvKeptMu.Lock()
	defer mvKeptMu.Unlock()
	if time.Since(mvKeptAt) < 30*time.Second || n.Start <= 0 || n.Equity < 0 {
		return
	}
	k := mvLoadKept()
	n.At = time.Now()
	k.Now = n
	b, _ := json.Marshal(k)
	if os.WriteFile(mvKeptFile(), b, 0o600) == nil {
		mvKeptAt = time.Now()
	}
}

func mvGreet(it bool) string {
	mvKeptMu.Lock()
	defer mvKeptMu.Unlock()
	k := mvLoadKept()
	n := k.Now
	if n.At.IsZero() || time.Since(n.At) > 7*24*time.Hour {
		return ""
	}
	pick := func(i, e string) string {
		if it {
			return i
		}
		return e
	}
	money := strconv.Itoa(int(math.Round(n.Equity)))
	s := pick(" Mercuvane, con i soldi finti: ", " Mercuvane, in practice money: ") + money + pick(" dollari", " dollars")
	ch := (n.Equity/n.Start - 1) * 100
	pct := strconv.FormatFloat(math.Abs(ch), 'f', 1, 64)
	if it {
		pct = strings.Replace(pct, ".", ",", 1)
	}
	switch {
	case pct == "0.0" || pct == "0,0":
		s += pick(", come all'inizio.", ", same as at the start.")
	case ch > 0:
		s += pick(", in guadagno del ", ", up ") + pct + pick(" per cento.", " percent.")
	default:
		s += pick(", in perdita del ", ", down ") + pct + pick(" per cento.", " percent.")
	}
	if d, w := n.Done-k.Told.Done, n.Won-k.Told.Won; !k.Told.At.IsZero() && d > 0 && w >= 0 && w <= d {
		if d == 1 {
			s += pick(" Dall'ultima volta ha chiuso un'operazione, ", " Since last time it closed one trade, ")
			if w == 1 {
				s += pick("in guadagno.", "with a gain.")
			} else {
				s += pick("in perdita.", "with a loss.")
			}
		} else {
			s += pick(" Dall'ultima volta ha chiuso ", " Since last time it closed ") + strconv.Itoa(d) + pick(" operazioni, ", " trades, ") + strconv.Itoa(w) + pick(" in guadagno.", " with a gain.")
		}
	}
	syms := []string{}
	for _, o := range n.Open {
		if mvSym.MatchString(o.Sym) && len(syms) < 4 {
			syms = append(syms, o.Sym)
		}
	}
	if len(syms) > 0 {
		s += pick(" Aperte: ", " Open: ") + strings.Join(syms, ", ") + "."
	}
	if n.Halt {
		s += pick(" Si è fermato per il limite di sicurezza.", " It stopped at its safety limit.")
	} else if n.Paused {
		s += pick(" È in pausa.", " It is paused.")
	}
	k.Told = n
	b, _ := json.Marshal(k)
	os.WriteFile(mvKeptFile(), b, 0o600)
	return s
}
