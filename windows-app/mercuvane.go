// mercuvane.go — the Mercuvane page: a practice trading desk (pretend money only) inside Altheon.
// The page may not reach the internet itself. This file fetches public prices and news for it from a
// short fixed list of addresses, and lets its agents use Altheon's own Gemini key and offline model.
// There is no exchange account, no order and no money anywhere in here.
package main

import (
	"bytes"
	"context"
	"encoding/csv"
	"encoding/json"
	"errors"
	"html"
	"io"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"sync"
	"time"
)

// Public market data, read only. Anything else is refused.
var mvHosts = map[string]string{ // host -> what the path must start with
	"data-api.binance.vision":   "/api/v3/",
	"api.binance.com":           "/api/v3/klines",
	"api.exchange.coinbase.com": "/products/",
	"api.alternative.me":        "/fng/",
}

func mvAllowed(s string) (*url.URL, error) {
	u, err := url.Parse(s)
	if err != nil || u.Scheme != "https" || u.User != nil || strings.Contains(u.Path, "..") {
		return nil, errors.New("not allowed")
	}
	if p, ok := mvHosts[u.Host]; !ok || !strings.HasPrefix(u.Path, p) {
		return nil, errors.New("not allowed")
	}
	return u, nil
}

var mvClient = &http.Client{Timeout: 20 * time.Second, CheckRedirect: func(r *http.Request, via []*http.Request) error {
	if len(via) > 4 {
		return errors.New("too many redirects")
	}
	if _, err := mvAllowed(r.URL.String()); err != nil {
		return err
	}
	return nil
}}

func hMercuvane(w http.ResponseWriter, r *http.Request) {
	b, err := web.ReadFile("web/mercuvane.html")
	if err != nil {
		http.Error(w, "the Mercuvane page is missing from this build", 500)
		return
	}
	b = bytes.Replace(b, []byte("/*ALTHEON*/null"), []byte(`{t:"`+token+`"}`), 1)
	w.Header().Set("Content-Type", "text/html; charset=utf-8")
	w.Header().Set("X-Frame-Options", "SAMEORIGIN")
	w.Header().Set("Referrer-Policy", "no-referrer")
	w.Header().Set("Content-Security-Policy", "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self' wss://data-stream.binance.vision https://finnhub.io; img-src 'self' data: blob:; form-action 'none'; base-uri 'none'; frame-ancestors 'self'")
	w.Write(b)
}

func hMvGet(w http.ResponseWriter, r *http.Request) {
	u, err := mvAllowed(r.URL.Query().Get("u"))
	if err != nil || r.Method != "GET" {
		http.Error(w, "not allowed", 403)
		return
	}
	rq, _ := http.NewRequestWithContext(r.Context(), "GET", u.String(), nil)
	rq.Header.Set("User-Agent", "Mercuvane practice desk")
	res, err := mvClient.Do(rq)
	if err != nil {
		http.Error(w, "no answer", 502)
		return
	}
	defer res.Body.Close()
	w.Header().Set("Content-Type", "application/json")
	w.Header().Set("X-Content-Type-Options", "nosniff")
	w.WriteHeader(res.StatusCode)
	io.Copy(w, io.LimitReader(res.Body, 8<<20))
}

// ---- the two brains -----------------------------------------------------------------------------
func hMvAI(w http.ResponseWriter, r *http.Request) {
	var in struct{ Op, Body, Text string }
	if r.Method != "POST" || json.NewDecoder(io.LimitReader(r.Body, 300<<10)).Decode(&in) != nil {
		fail(w, errors.New("bad request"))
		return
	}
	switch in.Op {
	case "status":
		s := current()
		reply(w, obj{"gemini": s.Key != "", "model": localModel(), "grok": grokChosen(), "grokSaved": s.GrokKey != "", "grokUsed": grokUsed(), "grokCap": grokCap(s)})
	case "grok":
		t, err := mvGrok(r.Context(), in.Text)
		if err != nil {
			reply(w, obj{"error": err.Error(), "used": grokUsed()})
			return
		}
		reply(w, obj{"text": t, "used": grokUsed()})
	case "gemini":
		t, err := mvGemini(in.Text)
		if err != nil {
			fail(w, err)
			return
		}
		reply(w, obj{"text": t})
	case "tags", "chat":
		var rq *http.Request
		if in.Op == "tags" {
			rq, _ = http.NewRequestWithContext(r.Context(), "GET", ollamaURL+"/api/tags", nil)
		} else {
			if !json.Valid([]byte(in.Body)) {
				fail(w, errors.New("bad request"))
				return
			}
			rq, _ = http.NewRequestWithContext(r.Context(), "POST", ollamaURL+"/api/chat", strings.NewReader(in.Body))
			rq.Header.Set("Content-Type", "application/json")
		}
		res, err := localClient.Do(rq)
		if err != nil {
			fail(w, errors.New("Ollama is not running"))
			return
		}
		defer res.Body.Close()
		b, _ := io.ReadAll(io.LimitReader(res.Body, 4<<20))
		if res.StatusCode != 200 {
			var e struct{ Error string }
			json.Unmarshal(b, &e)
			if e.Error == "" {
				e.Error = "the model did not answer"
			}
			fail(w, errors.New(e.Error))
			return
		}
		w.Header().Set("Content-Type", "application/json")
		w.Write(b)
	default:
		fail(w, errors.New("bad request"))
	}
}

func mvGemini(t string) (string, error) {
	if current().Key == "" {
		return "", errors.New("add your Gemini key in Altheon's Settings")
	}
	if t == "" || len(t) > 60000 {
		return "", errors.New("bad request")
	}
	code := -1
	for n, m := range append(append([]string{}, chatModels...), chatModels...) {
		if n == len(chatModels) { // all busy: one more round after a short wait
			if code < 500 {
				break
			}
			time.Sleep(4 * time.Second)
		}
		r, err := post(base+"/models/"+m+":generateContent", obj{"contents": []obj{{"parts": []obj{{"text": t}}}}, "generationConfig": obj{"responseMimeType": "application/json"}}, false)
		if err != nil {
			return "", errors.New("no connection to Google")
		}
		b, _ := io.ReadAll(io.LimitReader(r.Body, 4<<20))
		r.Body.Close()
		code = r.StatusCode
		if code == 200 {
			var o struct {
				Candidates []struct {
					Content struct {
						Parts []struct {
							Text    string
							Thought bool
						}
					}
				}
			}
			out := ""
			if json.Unmarshal(b, &o) == nil && len(o.Candidates) > 0 {
				for _, p := range o.Candidates[0].Content.Parts {
					if !p.Thought {
						out += p.Text
					}
				}
			}
			if out != "" {
				return out, nil
			}
			continue
		}
		if code != 404 && code != 429 && code < 500 {
			return "", errors.New("Google did not accept the key")
		}
	}
	if code == 429 {
		return "", errors.New("free limit reached, try later")
	}
	return "", errors.New("Google is too busy right now. Your key is not the problem. Try again in a few minutes")
}

// ---- news: the public feeds, once a minute while the desk is open -----------------------------------
type mvFeed struct{ Name, URL string }

var mvFeeds = []mvFeed{
	{"US central bank", "https://www.federalreserve.gov/feeds/press_all.xml"},
	{"European central bank", "https://www.ecb.europa.eu/rss/press.html"},
	{"White House", "https://www.whitehouse.gov/presidential-actions/feed/"},
	{"US markets regulator", "https://www.sec.gov/news/pressreleases.rss"},
	{"investingLive", "https://investinglive.com/feed/"},
	{"Al Jazeera", "https://www.aljazeera.com/xml/rss/all.xml"},
	{"Cointelegraph", "https://cointelegraph.com/rss"},
}

type mvItem struct {
	S string `json:"s"`
	H string `json:"h"`
	U string `json:"u"`
	T string `json:"t"`
}
type mvState struct {
	S string `json:"s"`
	N int    `json:"n"`
}

var (
	mvMu    sync.Mutex // the news below
	mvAt    time.Time
	mvItems = []mvItem{}
	mvStats = []mvState{}
	mvBusy  bool
	mvSeen  map[string]bool

	mvItemRe = regexp.MustCompile(`(?s)<item[\s>].*?</item>`)
	mvCdata  = regexp.MustCompile(`(?s)<!\[CDATA\[(.*?)\]\]>`)
	mvTagRe  = regexp.MustCompile(`<[^>]+>`)
	mvTags   = map[string]*regexp.Regexp{"title": mvTag("title"), "link": mvTag("link"), "pubDate": mvTag("pubDate")}
)

func mvTag(n string) *regexp.Regexp {
	return regexp.MustCompile(`(?s)<` + n + `(?:\s[^>]*)?>(.*?)</` + n + `>`)
}
func mvClean(s string) string {
	s = mvTagRe.ReplaceAllString(mvCdata.ReplaceAllString(s, "$1"), " ")
	return strings.Join(strings.Fields(html.UnescapeString(html.UnescapeString(s))), " ")
}
func mvParse(src, x string) (out []mvItem) {
	tag := func(b, n string) string {
		if m := mvTags[n].FindStringSubmatch(b); m != nil {
			return mvClean(m[1])
		}
		return ""
	}
	for _, b := range mvItemRe.FindAllString(x, 25) {
		it := mvItem{S: src, H: tag(b, "title"), U: tag(b, "link")}
		if it.H == "" {
			continue
		}
		if u, err := url.Parse(it.U); err != nil || (u.Scheme != "http" && u.Scheme != "https") {
			it.U = ""
		}
		d := tag(b, "pubDate")
		for _, z := range [][2]string{{" EDT", " -0400"}, {" EST", " -0500"}, {" UTC", " +0000"}, {" GMT", " +0000"}, {" Z", " +0000"}} {
			if strings.HasSuffix(d, z[0]) {
				d = strings.TrimSuffix(d, z[0]) + z[1]
			}
		}
		for _, f := range []string{"Mon, 2 Jan 2006 15:04:05 -0700", "Mon, 2 Jan 2006 15:04 -0700", "2 Jan 2006 15:04:05 -0700", time.RFC3339, "2006-01-02 15:04:05", "Mon, 2 Jan 2006"} {
			if t, err := time.Parse(f, d); err == nil {
				it.T = t.UTC().Format("2006-01-02T15:04:05Z")
				break
			}
		}
		out = append(out, it)
	}
	return
}

func mvDir() string {
	d := filepath.Join(filepath.Dir(dataFile()), "Mercuvane")
	os.MkdirAll(d, 0o700)
	return d
}

func mvReadNews() {
	type res struct {
		i  int
		it []mvItem
	}
	c := make(chan res, len(mvFeeds))
	for i, f := range mvFeeds {
		go func(i int, f mvFeed) {
			ctx, stop := context.WithTimeout(context.Background(), 15*time.Second)
			defer stop()
			rq, _ := http.NewRequestWithContext(ctx, "GET", f.URL, nil)
			rq.Header.Set("User-Agent", "Mercuvane personal news reader")
			r, err := client.Do(rq)
			if err != nil {
				c <- res{i, nil}
				return
			}
			defer r.Body.Close()
			b, _ := io.ReadAll(io.LimitReader(r.Body, 4<<20))
			if r.StatusCode != 200 {
				b = nil
			}
			c <- res{i, mvParse(f.Name, string(b))}
		}(i, f)
	}
	got := make([][]mvItem, len(mvFeeds))
	for range mvFeeds {
		x := <-c
		got[x.i] = x.it
	}
	items, stats := []mvItem{}, []mvState{}
	for i, f := range mvFeeds {
		items = append(items, got[i]...)
		stats = append(stats, mvState{f.Name, len(got[i])})
	}
	mvSave(items)
	mvMu.Lock()
	mvAt, mvItems, mvStats, mvBusy = time.Now(), items, stats, false
	mvMu.Unlock()
}

// Every headline ever seen, in a file that opens in Excel.
func mvSave(items []mvItem) {
	p := filepath.Join(mvDir(), "news-database.csv")
	if mvSeen == nil {
		seen := map[string]bool{}
		if f, err := os.Open(p); err == nil {
			c := csv.NewReader(f)
			c.FieldsPerRecord, c.LazyQuotes = -1, true
			for {
				r, err := c.Read()
				if err != nil {
					break
				}
				if len(r) > 4 {
					seen[r[2]+r[4]+r[3]] = true
				}
			}
			f.Close()
		} else if os.WriteFile(p, []byte("\ufeffSeenUTC,PublishedUTC,Source,Headline,Link\r\n"), 0o600) != nil {
			return
		}
		mvSeen = seen
	}
	cell := func(s string) string { // no formulas when Excel opens it
		if s != "" && strings.ContainsRune("=+-@", rune(s[0])) {
			return "'" + s
		}
		return s
	}
	var b bytes.Buffer
	c := csv.NewWriter(&b)
	c.UseCRLF = true
	keys := []string{}
	for _, i := range items {
		row := []string{time.Now().UTC().Format("2006-01-02 15:04"), i.T, i.S, cell(i.H), cell(i.U)}
		k := row[2] + row[4] + row[3]
		if !mvSeen[k] {
			mvSeen[k] = true
			keys = append(keys, k)
			c.Write(row)
		}
	}
	c.Flush()
	if len(keys) == 0 {
		return
	}
	f, err := os.OpenFile(p, os.O_APPEND|os.O_WRONLY, 0o600)
	if err == nil {
		_, err = f.Write(b.Bytes())
		f.Close()
	}
	if err != nil { // open in Excel: try these again next minute
		for _, k := range keys {
			delete(mvSeen, k)
		}
	}
}

func hMvNews(w http.ResponseWriter, r *http.Request) {
	mvMu.Lock()
	defer mvMu.Unlock()
	if mvAt.IsZero() && !mvBusy { // the very first time, wait for the headlines
		mvBusy = true
		mvMu.Unlock()
		mvReadNews()
		mvMu.Lock()
	}
	if !mvBusy && time.Since(mvAt) > 55*time.Second {
		mvBusy = true
		go mvReadNews()
	}
	reply(w, obj{"at": mvAt.UTC().Format("2006-01-02T15:04:05Z"), "feeds": mvStats, "items": mvItems})
}

// ---- "how is the desk doing?" ------------------------------------------------------------------------
var mvLast struct {
	sync.Mutex
	at   time.Time
	text string
}

func hMvState(w http.ResponseWriter, r *http.Request) {
	var in struct {
		Text string
		Now  *mvNow
	}
	if json.NewDecoder(io.LimitReader(r.Body, 8<<10)).Decode(&in) == nil && len(in.Text) < 3000 {
		if in.Now != nil {
			mvKeep(*in.Now)
		}
		mvLast.Lock()
		mvLast.at, mvLast.text = time.Now(), in.Text
		mvLast.Unlock()
	}
	reply(w, "ok")
}
func mvStatus() string {
	mvLast.Lock()
	defer mvLast.Unlock()
	if mvLast.text == "" {
		return "The Mercuvane page has not been opened since Altheon started. Ask to open it first."
	}
	return "Practice money only, never real money. Seen at " + mvLast.at.Format("15:04") + ": " + mvLast.text
}

// The complete guide, as a PDF: English, or Italian with ?l=it.
func hMvGuide(w http.ResponseWriter, r *http.Request) {
	n := "en"
	if r.URL.Query().Get("l") == "it" {
		n = "it"
	}
	b, err := web.ReadFile("web/guide/" + n + ".pdf")
	if err != nil {
		http.Error(w, "the guide is missing from this build", 500)
		return
	}
	w.Header().Set("Content-Type", "application/pdf")
	w.Header().Set("Content-Disposition", `inline; filename="Mercuvane-guide-`+n+`.pdf"`)
	w.Write(b)
}
