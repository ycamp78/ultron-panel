package main

import (
	"fmt"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestWeatherOrder(t *testing.T) {
	geo := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		fmt.Fprint(w, `{"results":[{"name":"Milano","country":"Italy","latitude":45.46,"longitude":9.19}]}`)
	}))
	down := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { w.WriteHeader(503) }))
	met := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if !strings.Contains(r.Header.Get("User-Agent"), "Altheon") {
			w.WriteHeader(403)
			return
		}
		fmt.Fprint(w, `{"properties":{"timeseries":[{"time":"x","data":{"instant":{"details":{"air_temperature":7.4,"wind_speed":2.0}},"next_1_hours":{"summary":{"symbol_code":"partlycloudy_day"}}}}]}}`)
	}))
	wttr := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		fmt.Fprint(w, `{"current_condition":[{"temp_C":"6","windspeedKmph":"9","weatherDesc":[{"value":"Light rain"}]}],"weather":[{"date":"2026-12-16","maxtempC":"9","mintempC":"3"}]}`)
	}))
	owm := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Query().Get("appid") != "K1" {
			w.WriteHeader(401)
			return
		}
		fmt.Fprint(w, `{"name":"Milan","main":{"temp":5.5},"weather":[{"description":"mist"}],"wind":{"speed":1.5}}`)
	}))
	wapi := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		fmt.Fprint(w, `{"current":{"temp_c":4.0,"wind_kph":8,"condition":{"text":"Fog"}},"forecast":{"forecastday":[{"date":"2026-12-16","day":{"maxtemp_c":8,"mintemp_c":2,"condition":{"text":"Sunny"}}}]}}`)
	}))
	geoURL, meteoURL, metnoURL, wttrURL, owmURL, wapiURL = geo.URL, down.URL, met.URL, wttr.URL, owm.URL, wapi.URL
	st.WKeys = map[string]string{"owm": "K1"}
	run := func(order ...string) string { st.Set.WeatherOrder = order; return weather("Milano") }
	if s := run("openmeteo", "metno"); !strings.Contains(s, "7 °C") || !strings.Contains(s, "From MET Norway") || !strings.Contains(s, "partly") {
		t.Fatal("fallback to MET Norway:", s)
	}
	if s := run("openmeteo", "wttr"); !strings.Contains(s, "light rain") {
		t.Fatal(s)
	}
	if s := run("owm"); !strings.Contains(s, "mist") || !strings.Contains(s, "5 °C") && !strings.Contains(s, "6 °C") {
		t.Fatal(s)
	}
	if s := run("weatherapi"); strings.Contains(s, "None") { // no key saved: skipped
	} else {
		t.Fatal("no key must be skipped:", s)
	}
	st.WKeys["weatherapi"] = "x"
	if s := run("weatherapi"); !strings.Contains(s, "fog") || !strings.Contains(s, "2026-12-16") {
		t.Fatal(s)
	}
	if s := run("openmeteo"); !strings.Contains(s, "None of the weather sources") {
		t.Fatal("all down:", s)
	}
	// the user's own order is the order tried
	if s := run("wttr", "metno"); strings.Contains(s, "From") || !strings.Contains(s, "light rain") {
		t.Fatal("order:", s)
	}
}

func TestShop(t *testing.T) {
	for _, c := range []struct{ store, country, want string }{
		{"amazon", "it", "https://www.amazon.it/s?k=custodia+iphone"},
		{"ebay", "uk", "https://www.ebay.co.uk/sch/i.html?_nkw=custodia+iphone"},
		{"deliveroo", "it", "https://deliveroo.it/"},
		{"deliveroo", "de", "https://www.google.com/search?q=Deliveroo+custodia+iphone"},
		{"amazon", "zz", "https://www.amazon.com/s?k=custodia+iphone"},
	} {
		if u, _ := shopURL(c.store, "custodia iphone", c.country); u != c.want {
			t.Fatal(c, u)
		}
	}
	if u, _ := shopURL("paypal", "x", "it"); u != "" {
		t.Fatal("only three stores")
	}
	if cleanOrder([]string{"wttr", "bogus", "wttr", "owm"})[1] != "owm" {
		t.Fatal("cleanOrder")
	}
}
