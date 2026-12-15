// home.go — what the main page shows: where the user is, the weather there, and what is coming up.
package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"net/url"
	"strconv"
	"sync"
	"time"
)

var ipURLs = []string{"https://ipwho.is/", "https://ipapi.co/json/"}

var (
	ipMu   sync.Mutex
	ipAt   time.Time
	ipLast place
)

// ipPlace: the town the internet connection belongs to (the connection's address is shown to the lookup site).
func ipPlace() (place, error) {
	ipMu.Lock()
	defer ipMu.Unlock()
	if ipLast.HasLL && time.Since(ipAt) < 30*time.Minute {
		return ipLast, nil
	}
	for _, u := range ipURLs {
		var g struct {
			Success             *bool
			City, Country       string
			CountryName         string  `json:"country_name"`
			Latitude, Longitude float64 // ipwho.is and ipapi.co both use these names
		}
		if getJSON(u, &g) != nil || (g.Success != nil && !*g.Success) || (g.Latitude == 0 && g.Longitude == 0) {
			continue
		}
		c := g.Country
		if g.CountryName != "" {
			c = g.CountryName
		}
		if g.City == "" {
			g.City = "Your area"
		}
		ipLast, ipAt = place{g.City, c, g.Latitude, g.Longitude, true}, time.Now()
		return ipLast, nil
	}
	return place{}, errors.New("your place could not be found from the internet connection")
}

func okLL(lat, lon float64) bool {
	return lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180 && (lat != 0 || lon != 0)
}

// homePlace picks the place by the user's choice: gps (sent by the page), city, ip, or auto.
func homePlace(lat, lon float64, haveGPS bool) (place, string, error) {
	s := current()
	mode := s.Loc
	if mode == "" {
		mode = "ip"
		if s.City != "" {
			mode = "city"
		}
	}
	note := ""
	if mode == "gps" {
		if haveGPS && okLL(lat, lon) {
			return place{"Your location", "", lat, lon, true}, "gps", nil
		}
		note, mode = "gps-denied", "ip"
	}
	if mode == "city" && s.City != "" {
		p, err := geocode(s.City)
		return p, "city", err
	}
	p, err := ipPlace()
	if note == "" {
		note = "ip"
	}
	return p, note, err
}

type nowWx struct {
	Place, Sky   string
	Temp, Hi, Lo float64
	Wind         float64
	Code         int
}

func wxNow(p place) (nowWx, error) {
	var f struct {
		Current struct {
			T float64 `json:"temperature_2m"`
			C int     `json:"weather_code"`
			W float64 `json:"wind_speed_10m"`
		}
		Daily struct {
			Max []float64 `json:"temperature_2m_max"`
			Min []float64 `json:"temperature_2m_min"`
		}
	}
	if getJSON(fmt.Sprintf("%s/v1/forecast?latitude=%.4f&longitude=%.4f&timezone=auto&forecast_days=1&current=temperature_2m,weather_code,wind_speed_10m&daily=temperature_2m_max,temperature_2m_min", meteoURL, p.Lat, p.Lon), &f) != nil {
		return nowWx{}, errors.New("not reachable")
	}
	w := nowWx{Place: where(p), Sky: sky(f.Current.C), Temp: f.Current.T, Wind: f.Current.W, Code: f.Current.C}
	if len(f.Daily.Max) > 0 && len(f.Daily.Min) > 0 {
		w.Hi, w.Lo = f.Daily.Max[0], f.Daily.Min[0]
	}
	return w, nil
}

// GET /api/home?lat=..&lon=..  (lat/lon only when the user chose GPS and the browser agreed)
func hHome(w http.ResponseWriter, r *http.Request) {
	q := r.URL.Query()
	lat, e1 := strconv.ParseFloat(q.Get("lat"), 64)
	lon, e2 := strconv.ParseFloat(q.Get("lon"), 64)
	out := map[string]any{}
	var p place
	var wg sync.WaitGroup
	wg.Add(1)
	go func() {
		defer wg.Done()
		pl, src, err := homePlace(lat, lon, e1 == nil && e2 == nil)
		out["src"] = src
		if err != nil {
			out["wxError"] = "I can't find where you are. Choose a city in Settings."
			return
		}
		p = pl
		if n, err := wxNow(pl); err == nil {
			out["wx"] = n
			return
		}
		for _, id := range current().WeatherOrder {
			if f, ok := wFuncs[id]; ok {
				if s, err := f(pl, pl.Name); err == nil {
					out["wxText"] = s
					return
				}
			}
		}
		out["wxError"] = "The weather sources did not answer."
	}()
	now := time.Now()
	from := time.Date(now.Year(), now.Month(), now.Day(), 0, 0, 0, 0, time.Local)
	evs, errs := calEvents(from, from.AddDate(0, 0, 8))
	wg.Wait()
	_ = p
	type ev struct {
		Title, Where, Cal string
		Start, End        int64
		AllDay            bool
	}
	list := []ev{}
	for _, e := range evs {
		if e.End.Before(now) && !e.AllDay {
			continue
		}
		list = append(list, ev{e.Title, e.Where, e.Cal, e.Start.UnixMilli(), e.End.UnixMilli(), e.AllDay})
		if len(list) >= 30 {
			break
		}
	}
	stMu.Lock()
	out["cals"] = len(st.Cals)
	stMu.Unlock()
	out["events"] = list
	out["calErrors"] = errs
	reply(w, out)
}

// the agent opens Google Calendar's "new event" page filled in; the user presses Save
func addEvent(title, start string, minutes int) string {
	t, err := time.ParseInLocation("2006-01-02 15:04", start, time.Local)
	if err != nil {
		return "I need the start as year-month-day hour:minute, for example 2026-12-17 15:00."
	}
	if minutes < 5 || minutes > 1440 {
		minutes = 60
	}
	f := "20060102T150405"
	u := "https://calendar.google.com/calendar/render?action=TEMPLATE&text=" + url.QueryEscape(title) + "&dates=" + t.Format(f) + "/" + t.Add(time.Duration(minutes)*time.Minute).Format(f)
	popup(u, 1000, 720)
	return "Google Calendar is open with \"" + title + "\" filled in. The user presses Save there. (Altheon can only read calendars, not change them.)"
}

func calTools() []obj {
	return []obj{
		fn("calendar", "What is in the user's calendar (Google or iPhone, as connected in Settings) today or in the next days.", nil, obj{"days": obj{"type": "number", "description": "1 = today (default), up to 14"}}),
		fn("add_event", "Open Google Calendar with a new event filled in; the user presses Save.", []string{"title", "start"}, obj{"title": str("event name"), "start": str("local time as YYYY-MM-DD HH:MM"), "minutes": obj{"type": "number", "description": "length, default 60"}}),
	}
}

func runCalTool(name string, a map[string]any) (string, bool) {
	switch name {
	case "calendar":
		return calText(int(num(a, "days"))), true
	case "add_event":
		if !current().Control {
			return "Not allowed in Settings.", true
		}
		return addEvent(text(a, "title"), text(a, "start"), int(num(a, "minutes"))), true
	}
	return "", false
}

var _ = json.Marshal
