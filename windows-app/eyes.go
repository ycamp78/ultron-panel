// eyes.go — Altheon and Jarvis can see who is in front of the computer, if the user switches it on.
// The page turns a camera picture into 128 numbers per face and throws the picture away; only the numbers of the people
// who were added are kept, encrypted for this Windows account. Nobody else is stored, and nothing goes online except,
// in a question to an online brain, the name of the person who is there.
// This is for greetings, not a lock: a good photo could fool it.
package main

import (
	"encoding/json"
	"errors"
	"math"
	"net/http"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"sync"
	"time"
)

type eyesPerson struct {
	Name  string      `json:"name"`
	Me    bool        `json:"me"` // the owner: only for this person email is read out unasked
	Faces [][]float32 `json:"faces"`
}
type eyesSet struct {
	On     bool         `json:"on"`
	Cam    string       `json:"cam"`
	People []eyesPerson `json:"people"`
}

const (
	eyesNear = .48              // face-api's own advice is .6; stricter, so a stranger is rather "unknown"
	eyesGone = 20 * time.Second // looking away for a moment is not leaving
)

var eyes = struct {
	sync.Mutex
	set      eyesSet
	last     map[string]time.Time // name -> last seen; "" = somebody unknown
	streak   map[string]int       // one lucky frame is not enough
	first    time.Time            // when the camera first gave a picture
	greetKey map[string]bool      // who was greeted in which part of which day
}{last: map[string]time.Time{}, streak: map[string]int{}, greetKey: map[string]bool{}}

func eyesFile() string { return filepath.Join(filepath.Dir(dataFile()), "eyes.dat") }
func loadEyes() {
	b, err := os.ReadFile(eyesFile())
	eyes.Lock()
	defer eyes.Unlock()
	if err == nil {
		var s eyesSet
		if json.Unmarshal([]byte(unlock(string(b))), &s) == nil {
			eyes.set = s
		}
	}
}
func saveEyes() error { // with eyes locked
	b, _ := json.Marshal(eyes.set)
	s := lock(string(b))
	if s == "" {
		return errors.New("Windows did not let me save the faces.")
	}
	return os.WriteFile(eyesFile(), []byte(s), 0o600)
}

func faceGap(a, b []float32) float64 {
	if len(a) != 128 || len(b) != 128 {
		return 9
	}
	s := 0.0
	for i := range a {
		d := float64(a[i] - b[i])
		s += d * d
	}
	return math.Sqrt(s)
}

// A blurred or turned face looks like somebody else to the model. So the picture most like all the others is the measure,
// and odd ones are dropped. two = the odd ones are not odd: they agree with each other, so they are another person.
func samePerson(fs [][]float32) (good [][]float32, two bool) {
	group := func(l [][]float32) (in, out [][]float32) {
		best, at := math.Inf(1), 0
		for i := range l {
			s := 0.0
			for j := range l {
				s += math.Min(faceGap(l[i], l[j]), 1)
			}
			if s < best {
				best, at = s, i
			}
		}
		for _, f := range l {
			if faceGap(f, l[at]) <= .52 {
				in = append(in, f)
			} else {
				out = append(out, f)
			}
		}
		return
	}
	good, odd := group(fs)
	if len(odd) >= 3 {
		other, _ := group(odd)
		near := 9.0 // the same head from the side is still nearer than a stranger
		for _, a := range other {
			for _, b := range good {
				near = math.Min(near, faceGap(a, b))
			}
		}
		two = len(other) >= 3 && near > .55
	}
	return
}

// Who is this? "" = nobody we know. Two people who look alike to the model are not guessed at.
func eyesWho(f []float32, people []eyesPerson) string {
	best, second, who := 9.0, 9.0, ""
	for _, p := range people {
		g := 9.0
		for _, x := range p.Faces {
			g = math.Min(g, faceGap(f, x))
		}
		if g < best {
			best, second, who = g, best, p.Name
		} else if g < second {
			second = g
		}
	}
	if best > eyesNear || second-best < .04 {
		return ""
	}
	return who
}

// One look: faces as numbers. Returns who has just arrived.
func eyesSee(faces [][]float32, now time.Time) (arrived []string) { // with eyes locked
	if eyes.first.IsZero() {
		eyes.first = now
	}
	seen := map[string]bool{}
	for _, f := range faces {
		seen[eyesWho(f, eyes.set.People)] = true
	}
	for n := range eyes.streak {
		if !seen[n] {
			delete(eyes.streak, n)
		}
	}
	for n := range seen {
		if eyes.streak[n]++; eyes.streak[n] < 2 {
			continue
		}
		if now.Sub(eyes.last[n]) > eyesGone {
			arrived = append(arrived, n)
		}
		eyes.last[n] = now
	}
	sort.Strings(arrived)
	return
}

// Who is there now? names in the order they were added; stranger = also someone unknown.
func eyesNow() (names []string, me, stranger bool) {
	eyes.Lock()
	defer eyes.Unlock()
	return eyesNowLocked(time.Now())
}
func eyesNowLocked(now time.Time) (names []string, me, stranger bool) {
	if !eyes.set.On {
		return
	}
	for _, p := range eyes.set.People {
		if t, ok := eyes.last[p.Name]; ok && now.Sub(t) <= eyesGone {
			names = append(names, p.Name)
			me = me || p.Me
		}
	}
	t, ok := eyes.last[""]
	return names, me, ok && now.Sub(t) <= eyesGone
}

// For the agents: who they are talking to.
func eyesPrompt() string {
	names, me, stranger := eyesNow()
	if len(names) == 0 && !stranger {
		return ""
	}
	who := strings.Join(names, " and ")
	switch {
	case who == "":
		who = "someone you don't know yet"
	case stranger:
		who += " and someone you don't know"
	}
	p := "\nThrough this computer's camera you recognise who is in front of it now: " + who + "."
	if !me {
		p += " The owner is not there: be friendly, but do not talk about the owner's private matters."
	}
	return p + " Don't mention the camera unless they ask."
}

// Someone else, clearly recognised, sits here without the owner: the owner's email is not for them.
func eyesNotOwner() bool {
	names, me, _ := eyesNow()
	return len(names) > 0 && !me
}

func hEyes(w http.ResponseWriter, r *http.Request) {
	eyes.Lock()
	defer eyes.Unlock()
	if r.Method == "POST" {
		var in struct {
			Do, Name, Cam string
			On, Me        bool
			Faces         [][]float32
		}
		if json.NewDecoder(r.Body).Decode(&in) != nil || len(in.Faces) > 20 {
			fail(w, errors.New("bad request"))
			return
		}
		for _, f := range in.Faces {
			if len(f) != 128 {
				fail(w, errors.New("bad request"))
				return
			}
		}
		name := clip(in.Name, 30)
		switch in.Do {
		case "see":
			if !eyes.set.On {
				reply(w, obj{"on": false})
				return
			}
			a := eyesSee(in.Faces, time.Now())
			n, _, s := eyesNowLocked(time.Now())
			reply(w, obj{"on": true, "names": append([]string{}, n...), "stranger": s, "arrived": append([]string{}, a...)})
			return
		case "on":
			eyes.set.On = in.On
			eyes.last, eyes.streak, eyes.first = map[string]time.Time{}, map[string]int{}, time.Time{}
		case "cam":
			eyes.set.Cam = clip(in.Cam, 200)
		case "learn":
			if name == "" || len(in.Faces) < 4 {
				fail(w, errors.New("Not enough clear pictures. Please try again with more light."))
				return
			}
			others := []eyesPerson{} // whoever pressed the button may still be in the picture
			for _, p := range eyes.set.People {
				if !strings.EqualFold(p.Name, name) {
					others = append(others, p)
				}
			}
			mine := [][]float32{}
			for _, f := range in.Faces {
				if eyesWho(f, others) == "" {
					mine = append(mine, f)
				}
			}
			if len(mine) < 4 {
				fail(w, errors.New("I mostly saw someone I already know. Let "+name+" sit alone in front of the camera, and try again."))
				return
			}
			good, two := samePerson(mine)
			if two {
				fail(w, errors.New("I saw two different people. Only one person should be in front of the camera."))
				return
			}
			if len(good) < 4 {
				fail(w, errors.New("The pictures were not clear enough. Look straight at the camera, with light on your face, and try again."))
				return
			}
			in.Faces = good
			ps := []eyesPerson{}
			for _, p := range eyes.set.People {
				if !strings.EqualFold(p.Name, name) {
					if in.Me {
						p.Me = false
					}
					ps = append(ps, p)
				}
			}
			if len(ps) >= 8 {
				fail(w, errors.New("There is room for eight people. Remove one first."))
				return
			}
			eyes.set.People, eyes.set.On = append(ps, eyesPerson{name, in.Me, in.Faces}), true
		case "forget":
			ps := []eyesPerson{}
			for _, p := range eyes.set.People {
				if p.Name != in.Name {
					ps = append(ps, p)
				}
			}
			eyes.set.People = ps
			delete(eyes.last, in.Name)
		default:
			fail(w, errors.New("bad request"))
			return
		}
		if err := saveEyes(); err != nil {
			fail(w, err)
			return
		}
	}
	ps := []obj{}
	for _, p := range eyes.set.People {
		ps = append(ps, obj{"name": p.Name, "me": p.Me})
	}
	reply(w, obj{"on": eyes.set.On, "cam": eyes.set.Cam, "people": ps})
}

// ---- when to greet ------------------------------------------------------------------------------------
func dayPart(t time.Time) string {
	d, p := t.Add(-4*time.Hour).Format("2006-01-02"), "evening" // the night still belongs to the day before
	if h := t.Hour(); h >= 4 && h < 13 {
		p = "morning"
	} else if h >= 13 && h < 18 {
		p = "afternoon"
	}
	return d + p
}

// Decides whether a greeting is due and for whom. why: open (Altheon was opened), morning (first touch of the day), seen (someone arrived).
// private = the owner's email and calendar may be part of it. wait = the camera is still looking.
func greetFor(why string, now time.Time) (due, wait bool, names []string, private bool) {
	eyes.Lock()
	defer eyes.Unlock()
	names, me, stranger := eyesNowLocked(now)
	owner := ""
	for _, p := range eyes.set.People {
		if p.Me {
			owner = p.Name
		}
	}
	private = !stranger && (len(names) == 0 || me && len(names) == 1) // everybody in the room counts, not only who is greeted
	part := dayPart(now)
	switch why {
	case "open":
		if greeted.done {
			return false, false, nil, false
		}
		if eyes.set.On && len(eyes.set.People) > 0 && len(names) == 0 && time.Since(greeted.began) < 25*time.Second {
			return false, true, nil, false
		}
		due = true
	case "morning":
		due = strings.HasSuffix(part, "morning") && !eyes.greetKey[part]
	case "seen":
		fresh := []string{}
		for _, n := range names {
			if !eyes.greetKey[part+n] {
				fresh = append(fresh, n)
			}
		}
		due, names = len(fresh) > 0, fresh
	}
	if due && len(names) == 0 && !stranger && owner != "" {
		names = []string{owner} // nobody in view: whoever touched it is most likely the owner
	}
	return
}
func greetDone(names []string, now time.Time) {
	eyes.Lock()
	defer eyes.Unlock()
	part := dayPart(now)
	eyes.greetKey[part] = true
	for _, n := range names {
		eyes.greetKey[part+n] = true
	}
}
