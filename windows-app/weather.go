// weather.go — several weather sources, tried in the order the user chose. A source
// that is down or has no answer is skipped; the first that answers is used.
package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"strings"
	"time"
)

type place struct {
	Name, Country string
	Lat, Lon      float64
	HasLL         bool
}

type wsource struct {
	ID, Name string
	NeedsKey bool
}

var wCatalog = []wsource{
	{"openmeteo", "Open-Meteo", false}, {"metno", "MET Norway", false}, {"wttr", "wttr.in", false},
	{"owm", "OpenWeatherMap", true}, {"weatherapi", "WeatherAPI", true},
}
var defaultWeatherOrder = []string{"openmeteo", "metno", "wttr"}

var wttrURL, metnoURL, owmURL, wapiURL = "https://wttr.in", "https://api.met.no", "https://api.openweathermap.org", "https://api.weatherapi.com"

func geocode(city string) (place, error) {
	var g struct {
		Results []struct {
			Name, Country       string
			Latitude, Longitude float64
		}
	}
	if getJSON(geoURL+"/v1/search?count=1&name="+url.QueryEscape(city), &g) != nil {
		return place{Name: city}, errors.New("the place search can't be reached")
	}
	if len(g.Results) == 0 {
		return place{Name: city}, errors.New("no place called " + city + " was found")
	}
	r := g.Results[0]
	return place{r.Name, r.Country, r.Latitude, r.Longitude, true}, nil
}

func getJSONua(u string, v any) error {
	rq, _ := http.NewRequest("GET", u, nil)
	rq.Header.Set("User-Agent", "Altheon/"+version+" (voice assistant for Windows)") // MET Norway asks for this
	r, err := (&http.Client{Timeout: 12 * time.Second}).Do(rq)
	if err != nil {
		return err
	}
	defer r.Body.Close()
	if r.StatusCode != 200 {
		return fmt.Errorf("status %d", r.StatusCode)
	}
	return json.NewDecoder(io.LimitReader(r.Body, 2<<20)).Decode(v)
}

func where(p place) string {
	if p.Country != "" {
		return p.Name + ", " + p.Country
	}
	return p.Name
}

func srcOpenMeteo(p place, _ string) (string, error) {
	if !p.HasLL {
		return "", errors.New("needs the place's position")
	}
	var f struct {
		Current struct {
			T float64 `json:"temperature_2m"`
			C int     `json:"weather_code"`
			W float64 `json:"wind_speed_10m"`
		}
		Daily struct {
			Time []string
			C    []int     `json:"weather_code"`
			Max  []float64 `json:"temperature_2m_max"`
			Min  []float64 `json:"temperature_2m_min"`
			R    []float64 `json:"precipitation_probability_max"`
		}
	}
	if getJSON(fmt.Sprintf("%s/v1/forecast?latitude=%f&longitude=%f&timezone=auto&forecast_days=4&current=temperature_2m,weather_code,wind_speed_10m&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max", meteoURL, p.Lat, p.Lon), &f) != nil {
		return "", errors.New("not reachable")
	}
	s := fmt.Sprintf("%s now: %.0f °C, %s, wind %.0f km/h.", where(p), f.Current.T, sky(f.Current.C), f.Current.W)
	for i, d := range f.Daily.Time {
		if i < len(f.Daily.C) && i < len(f.Daily.Max) && i < len(f.Daily.Min) {
			s += fmt.Sprintf(" %s: %.0f to %.0f °C, %s", d, f.Daily.Min[i], f.Daily.Max[i], sky(f.Daily.C[i]))
			if i < len(f.Daily.R) {
				s += fmt.Sprintf(", rain %.0f%%", f.Daily.R[i])
			}
			s += "."
		}
	}
	return s, nil
}

func srcMetNo(p place, _ string) (string, error) {
	if !p.HasLL {
		return "", errors.New("needs the place's position")
	}
	var f struct {
		Properties struct {
			Timeseries []struct {
				Time string
				Data struct {
					Instant struct {
						Details struct {
							T float64 `json:"air_temperature"`
							W float64 `json:"wind_speed"`
						}
					}
					Next struct {
						Summary struct {
							Symbol string `json:"symbol_code"`
						}
					} `json:"next_1_hours"`
				}
			}
		}
	}
	if getJSONua(fmt.Sprintf("%s/weatherapi/locationforecast/2.0/compact?lat=%.4f&lon=%.4f", metnoURL, p.Lat, p.Lon), &f) != nil || len(f.Properties.Timeseries) == 0 {
		return "", errors.New("not reachable")
	}
	t := f.Properties.Timeseries[0].Data
	sym := strings.NewReplacer("_", " ", "day", "", "night", "", "polartwilight", "").Replace(t.Next.Summary.Symbol)
	return fmt.Sprintf("%s now: %.0f °C, %s, wind %.0f km/h.", where(p), t.Instant.Details.T, strings.TrimSpace(sym), t.Instant.Details.W*3.6), nil
}

func srcWttr(p place, city string) (string, error) {
	q := city
	if p.HasLL {
		q = fmt.Sprintf("%.3f,%.3f", p.Lat, p.Lon)
	}
	var f struct {
		Cur []struct {
			T    string                   `json:"temp_C"`
			W    string                   `json:"windspeedKmph"`
			Desc []struct{ Value string } `json:"weatherDesc"`
		} `json:"current_condition"`
		Days []struct {
			Date, Max, Min string
			MaxC           string `json:"maxtempC"`
			MinC           string `json:"mintempC"`
		} `json:"weather"`
	}
	if getJSONua(wttrURL+"/"+url.PathEscape(q)+"?format=j1", &f) != nil || len(f.Cur) == 0 {
		return "", errors.New("not reachable")
	}
	c := f.Cur[0]
	d := ""
	if len(c.Desc) > 0 {
		d = c.Desc[0].Value
	}
	s := fmt.Sprintf("%s now: %s °C, %s, wind %s km/h.", where(p), c.T, strings.ToLower(d), c.W)
	for i, x := range f.Days {
		if i < 4 {
			s += fmt.Sprintf(" %s: %s to %s °C.", x.Date, x.MinC, x.MaxC)
		}
	}
	return s, nil
}

func srcOWM(p place, city string) (string, error) {
	k := wkey("owm")
	if k == "" {
		return "", errors.New("no key")
	}
	q := "q=" + url.QueryEscape(city)
	if p.HasLL {
		q = fmt.Sprintf("lat=%f&lon=%f", p.Lat, p.Lon)
	}
	var f struct {
		Main struct {
			T float64 `json:"temp"`
		}
		Weather []struct{ Description string }
		Wind    struct {
			S float64 `json:"speed"`
		}
		Name string
	}
	if getJSON(owmURL+"/data/2.5/weather?units=metric&"+q+"&appid="+url.QueryEscape(k), &f) != nil {
		return "", errors.New("not reachable or the key was refused")
	}
	d := ""
	if len(f.Weather) > 0 {
		d = f.Weather[0].Description
	}
	if p.Name == "" {
		p.Name = f.Name
	}
	return fmt.Sprintf("%s now: %.0f °C, %s, wind %.0f km/h.", where(p), f.Main.T, d, f.Wind.S*3.6), nil
}

func srcWeatherAPI(p place, city string) (string, error) {
	k := wkey("weatherapi")
	if k == "" {
		return "", errors.New("no key")
	}
	q := city
	if p.HasLL {
		q = fmt.Sprintf("%f,%f", p.Lat, p.Lon)
	}
	var f struct {
		Current struct {
			T    float64               `json:"temp_c"`
			W    float64               `json:"wind_kph"`
			Cond struct{ Text string } `json:"condition"`
		}
		Forecast struct {
			Days []struct {
				Date string
				Day  struct {
					Max  float64               `json:"maxtemp_c"`
					Min  float64               `json:"mintemp_c"`
					Cond struct{ Text string } `json:"condition"`
				}
			} `json:"forecastday"`
		}
	}
	if getJSON(wapiURL+"/v1/forecast.json?days=3&key="+url.QueryEscape(k)+"&q="+url.QueryEscape(q), &f) != nil {
		return "", errors.New("not reachable or the key was refused")
	}
	s := fmt.Sprintf("%s now: %.0f °C, %s, wind %.0f km/h.", where(p), f.Current.T, strings.ToLower(f.Current.Cond.Text), f.Current.W)
	for _, d := range f.Forecast.Days {
		s += fmt.Sprintf(" %s: %.0f to %.0f °C, %s.", d.Date, d.Day.Min, d.Day.Max, strings.ToLower(d.Day.Cond.Text))
	}
	return s, nil
}

var wFuncs = map[string]func(place, string) (string, error){
	"openmeteo": srcOpenMeteo, "metno": srcMetNo, "wttr": srcWttr, "owm": srcOWM, "weatherapi": srcWeatherAPI,
}

func wkey(id string) string {
	stMu.Lock()
	defer stMu.Unlock()
	return st.WKeys[id]
}

// The window always opens (the user asked for a task window); then the sources are tried in order.
func weather(city string) string {
	p, gerr := geocode(city)
	if popupsOn() {
		if p.HasLL {
			popup(fmt.Sprintf("https://www.windy.com/?%.3f,%.3f,9", p.Lat, p.Lon), 900, 640)
		} else {
			popup("https://www.google.com/search?q="+url.QueryEscape("weather "+city), 900, 640)
		}
	}
	order := current().WeatherOrder
	if len(order) == 0 {
		order = defaultWeatherOrder
	}
	tried := []string{}
	for _, id := range order {
		f, ok := wFuncs[id]
		if !ok {
			continue
		}
		name := id
		for _, c := range wCatalog {
			if c.ID == id {
				name = c.Name
			}
		}
		if s, err := f(p, city); err == nil {
			if len(tried) > 0 {
				s += " (From " + name + "; the sources before it did not answer.)"
			}
			return s
		}
		tried = append(tried, name)
	}
	if gerr != nil && len(tried) == 0 {
		return "No weather: " + gerr.Error() + "."
	}
	return "None of the weather sources answered (" + strings.Join(tried, ", ") + "). The window shows a weather page instead."
}

func cleanOrder(o []string) []string {
	seen, out := map[string]bool{}, []string{}
	for _, id := range o {
		if _, ok := wFuncs[id]; ok && !seen[id] {
			seen[id] = true
			out = append(out, id)
		}
	}
	return out
}

// For the settings page: every source, in the user's order first, and whether it is on.
func weatherInfo(s settings) []map[string]any {
	on := map[string]bool{}
	out := []map[string]any{}
	add := func(c wsource) {
		stMu.Lock()
		has := st.WKeys[c.ID] != ""
		stMu.Unlock()
		out = append(out, map[string]any{"id": c.ID, "name": c.Name, "on": on[c.ID], "needsKey": c.NeedsKey, "hasKey": has})
	}
	for _, id := range s.WeatherOrder {
		on[id] = true
		for _, c := range wCatalog {
			if c.ID == id {
				add(c)
			}
		}
	}
	for _, c := range wCatalog {
		if !on[c.ID] {
			add(c)
		}
	}
	return out
}
