// shop.go — Amazon, eBay and Deliveroo: opens the store's own search page in a small
// window, in the user's own browser where they are already signed in. Nothing is
// ever bought, paid or ordered by this program: the user presses the buttons.
package main

import (
	"net/url"
	"strings"
	"time"
)

func guessCountry() string {
	_, off := time.Now().Zone()
	switch h := off / 3600; {
	case h == 0:
		return "uk"
	case h == 1 || h == 2:
		return "it"
	}
	return "com"
}

func shopURL(store, q, country string) (string, bool) {
	country = strings.ToLower(strings.TrimSpace(country))
	tld := map[string]string{"it": "it", "uk": "co.uk", "de": "de", "fr": "fr", "es": "es", "com": "com"}[country]
	if tld == "" {
		tld, country = "com", "com"
	}
	esc := url.QueryEscape(q)
	switch store {
	case "amazon":
		return "https://www.amazon." + tld + "/s?k=" + esc, true
	case "ebay":
		return "https://www.ebay." + tld + "/sch/i.html?_nkw=" + esc, true
	case "deliveroo":
		if d := map[string]string{"it": "it", "uk": "co.uk", "fr": "fr"}[country]; d != "" {
			return "https://deliveroo." + d + "/", false // its own search needs your address: the user types it there
		}
		return "https://www.google.com/search?q=" + url.QueryEscape("Deliveroo "+q), false
	}
	return "", false
}

func shop(store, q string) string {
	store = strings.ToLower(strings.TrimSpace(store))
	if q = strings.TrimSpace(q); len(q) > 120 {
		q = q[:120]
	}
	u, searched := shopURL(store, q, current().Country)
	if u == "" {
		return "Only Amazon, eBay and Deliveroo are possible."
	}
	popup(u, 1000, 720)
	if searched {
		return "The " + store + " search for \"" + q + "\" is open in a small window. Nothing is bought: the user has to choose and press Buy themselves, and I cannot do it for them."
	}
	return "The Deliveroo page is open in a small window. Its search needs the user's address, so they must type \"" + q + "\" there and order themselves. I cannot order for them."
}
