package main

import (
	"fmt"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestItalianModelAndMeteoIt(t *testing.T) {
	var queries []string
	italianOK := true
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path == "/v1/search" {
			fmt.Fprint(w, `{"results":[{"name":"Torino","country":"Italy","latitude":45.07,"longitude":7.69}]}`)
			return
		}
		queries = append(queries, r.URL.RawQuery)
		if strings.Contains(r.URL.RawQuery, "models=italia_meteo_arpae_icon_2i") {
			if !italianOK { // the model answers with empty values
				fmt.Fprint(w, `{"current":{"temperature_2m":null,"weather_code":null,"wind_speed_10m":null},"daily":{"time":["2026-12-19"],"weather_code":[null],"temperature_2m_max":[null],"temperature_2m_min":[null]}}`)
				return
			}
			fmt.Fprint(w, `{"current":{"temperature_2m":5.5,"weather_code":61,"wind_speed_10m":9},"daily":{"time":["2026-12-19","2026-12-20","2026-12-21"],"weather_code":[61,3,2],"temperature_2m_max":[8,9,10],"temperature_2m_min":[2,3,4],"precipitation_probability_max":[80,20,10]}}`)
			return
		}
		fmt.Fprint(w, `{"current":{"temperature_2m":6.5,"weather_code":3,"wind_speed_10m":7},"daily":{"time":["2026-12-19","2026-12-20","2026-12-21","2026-12-22"],"weather_code":[3,3,3,3],"temperature_2m_max":[8,9,10,11],"temperature_2m_min":[2,3,4,5],"precipitation_probability_max":[1,2,3,4]}}`)
	}))
	defer srv.Close()
	meteoURL, geoURL = srv.URL, srv.URL
	st.Set.Control, st.Set.Popups = true, true

	turin := place{"Torino", "Italy", 45.07, 7.69, true}
	s, err := srcOpenMeteo(turin, "")
	if err != nil || !strings.Contains(s, "5 °C") && !strings.Contains(s, "6 °C") || !strings.Contains(s, "Italian forecast model") || !strings.Contains(s, "rain 80%") {
		t.Fatal(s, err)
	}
	if n, err := wxNow(turin); err != nil || n.Temp != 5.5 || n.Hi != 8 {
		t.Fatal(n, err)
	}
	// the Italian model with no values: the ordinary forecast is used, never "0 °C"
	italianOK = false
	s, err = srcOpenMeteo(turin, "")
	if err != nil || !strings.Contains(s, "7 °C") && !strings.Contains(s, "6 °C") || strings.Contains(s, "Italian") || strings.Contains(s, " 0 °C") {
		t.Fatal(s, err)
	}
	// outside Italy: no Italian model asked for
	queries = nil
	if _, err := srcOpenMeteo(place{"Paris", "France", 48.85, 2.35, true}, ""); err != nil || strings.Contains(strings.Join(queries, " "), "italia_meteo") {
		t.Fatal(queries, err)
	}
	// a GPS place (no country) inside Italy uses it, one in Spain does not
	italianOK = true
	if !inItaly(place{Name: "x", Lat: 41.9, Lon: 12.5}) || inItaly(place{Name: "x", Lat: 40.4, Lon: -3.7}) {
		t.Fatal("bounding box")
	}
	// Meteo.it first: its page opens, the numbers still come from a real source, and it is not "tried"
	st.Set.WeatherOrder = []string{"meteoit", "openmeteo"}
	got := weather("Torino")
	if !strings.Contains(got, "Torino") || !strings.Contains(got, "Meteo.it for the user to read") || strings.Contains(got, "did not answer") {
		t.Fatal(got)
	}
	if meteoItURL("Torino") != "https://www.meteo.it/meteo/torino-1272" || meteoItURL("Roma, Italy") != "https://www.meteo.it/meteo/roma-58091" ||
		!strings.HasPrefix(meteoItURL("Asti"), "https://www.google.com/search?q=meteo.it") {
		t.Fatal(meteoItURL("Roma, Italy"), meteoItURL("Asti"))
	}
	// not first: the usual map window, no Meteo.it note
	st.Set.WeatherOrder = []string{"openmeteo", "meteoit"}
	if got := weather("Torino"); strings.Contains(got, "Meteo.it") {
		t.Fatal(got)
	}
	// every source shows in settings, Meteo.it first by default
	if defaultWeatherOrder[0] != "meteoit" || len(cleanOrder([]string{"meteoit", "x", "openmeteo"})) != 2 {
		t.Fatal(defaultWeatherOrder)
	}
}
