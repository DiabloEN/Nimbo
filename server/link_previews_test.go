package main

import (
	"bytes"
	"context"
	"encoding/base64"
	"encoding/json"
	"image"
	"image/color"
	"image/png"
	"io"
	"math/rand"
	"net/http"
	"net/http/httptest"
	"net/url"
	"os"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"
)

func previewTestURL(t *testing.T, raw string) *url.URL {
	t.Helper()
	u, err := url.Parse(raw)
	if err != nil {
		t.Fatal("test URL is invalid")
	}
	return u
}

// This explicit smoke runs ordinary public GETs from the dev host on request.
// It never runs in the normal unit suite and never uses user messages or credentials.
func TestPreviewPublicSmoke(t *testing.T) {
	if os.Getenv("NIMBO_PREVIEW_PUBLIC_SMOKE") != "1" {
		t.Skip("public availability smoke is opt-in")
	}
	for _, sample := range []struct{ name, address string }{
		{"avito", "https://www.avito.ru/ryazan/avtomobili/ford_focus_1.6_amt_2018_97_000_km_8627085967"},
		{"open-graph", "https://ogp.me/"},
		{"ordinary-http", "http://example.com/"},
		{"youtube", "https://www.youtube.com/watch?v=jNQXAC9IVRw"},
	} {
		ctx, cancel := context.WithTimeout(context.Background(), 8*time.Second)
		card := fetchCard(ctx, previewHTTP(), previewTarget(previewTestURL(t, sample.address)))
		cancel()
		card.Image = strings.TrimSpace(card.Image)
		t.Logf("PUBLIC_PREVIEW %s title=%t description=%t image=%t price=%t fallback=%t reason=%s", sample.name,
			card.Title != "", card.Description != "", card.Image != "", card.Price != "", card.Fallback, card.Reason)
		if card.Title == "" || card.SiteName == "" {
			t.Fatal("invalid public preview result")
		}
	}
}

// One ordinary request to the previously reported public listing. No original
// chat URL or parameters are used, and an HTTP refusal is not retried.
func TestPreviewAvitoReturnSmoke(t *testing.T) {
	if os.Getenv("NIMBO_PREVIEW_AVITO_SMOKE") != "1" {
		t.Skip("public availability smoke is opt-in")
	}
	ctx, cancel := context.WithTimeout(context.Background(), 8*time.Second)
	defer cancel()
	card := fetchCard(ctx, previewHTTP(), previewTarget(previewTestURL(t, "https://www.avito.ru/ryazan/avtomobili/ford_focus_1.6_amt_2018_97_000_km_8627085967")))
	t.Logf("AVITO_PREVIEW title=%t titleFromPath=%t photo=%t price=%t reason=%s imageReason=%s", card.Title != "", card.Fallback, card.Image != "", card.Price != "", card.Reason, card.ImageReason)
	if card.Title == "" || card.SiteName == "" || (card.Image == "" && card.ImageReason == "") {
		t.Fatal("invalid public preview result")
	}
}

func TestPreviewTargetAndFallbackPrivacy(t *testing.T) {
	key := previewTestURL(t, "https://shop.example/cars/ford_focus_2018_970000_1234567890?context=opaque-value&utm_source=chat")
	target := previewTarget(key)
	if target == nil || target.RawQuery != "" || target.Path != key.Path {
		t.Fatal("preview target must keep the public path and drop tracking")
	}
	card := fallbackPreview(key, "PREVIEW_HTTP_429")
	if !card.Fallback || card.SiteName != "shop.example" || card.Title != "Ford focus 2018 970000" || card.Image != "" || card.Price != "" || strings.Contains(card.Title, "opaque") {
		t.Fatal("fallback must derive from the path only")
	}
	for _, raw := range []string{
		"http://shop.example/item?id=42", "https://shop.example:443/item", "https://www.youtube.com/watch?v=AbCdEf01234&si=tracking",
	} {
		if previewTarget(previewTestURL(t, raw)) == nil {
			t.Fatal("ordinary public preview target rejected")
		}
	}
	for _, raw := range []string{
		"https://shop.example/item?access_token=fixture", "https://shop.example/item?unknown=opaque", "https://shop.example/#/invite/example-token", "https://shop.example/#/connect/example-token",
		"https://shop.example/AbCdEf0123456789", "https://shop.example/reset-password/example-token", "https://shop.example:8443/item", "http://localhost/item",
		"https://shop.example/0123456789abcdef0123456789abcdef",
	} {
		if previewTarget(previewTestURL(t, raw)) != nil {
			t.Fatal("restricted or unclassified URL must not be fetched")
		}
	}
}

func TestPreviewMetadataSources(t *testing.T) {
	card, img := parsePreview([]byte(`<html><head><title>Title &amp; description</title><meta name="description" content="A useful description"><meta property="og:site_name" content="Fixture Shop"><meta itemprop="price" content="965000"><meta itemprop="priceCurrency" content="RUB"><link rel="image_src" href="/image.png"></head></html>`))
	if card.Title != "Title & description" || card.Description != "A useful description" || card.SiteName != "Fixture Shop" || card.Price != "965000 RUB" || len(img) != 1 || img[0] != "/image.png" {
		t.Fatal("HTML and product metadata were not combined")
	}
	card, img = parsePreview([]byte(`<meta name="twitter:title" content="Twitter title"><meta name="twitter:description" content="Twitter description"><meta name="twitter:image:src" content="/title.jpg">`))
	if card.Title != "Twitter title" || card.Description != "Twitter description" || len(img) != 1 || img[0] != "/title.jpg" {
		t.Fatal("Twitter metadata missing")
	}
	card, img = parsePreview([]byte(`<meta property="og:title" content="Generic"><script type="application/ld+json">{"@type":"ItemPage","mainEntity":{"@type":"https://schema.org/Car","name":"Fixture Car","description":"A synthetic car","image":[{"contentUrl":"/image.webp"}],"offers":[{"price":965000,"priceCurrency":"RUB"}]}}</script>`))
	if card.Title != "Fixture Car" || card.Price != "965000 RUB" || len(img) != 1 || img[0] != "/image.webp" {
		t.Fatal("nested structured vehicle metadata missing")
	}
	card, _ = parsePreview([]byte(`<meta property="og:title" content="No currency"><meta property="product:price:amount" content="999">`))
	if card.Price != "" {
		t.Fatal("price without verified currency must not be shown")
	}
	card, img = parsePreview([]byte(`<meta property="og:title" content="Page title"><script type="application/ld+json">{"@graph":[{"@type":"Product","image":"/product.jpg"}]}</script><meta property="og:image" content="/first.jpg"><meta property="og:image" content="/second.jpg">`))
	if card.Title != "Page title" || len(img) != 3 || img[0] != "/product.jpg" || img[1] != "/first.jpg" || img[2] != "/second.jpg" {
		t.Fatal("title-independent structured and Open Graph image candidates missing")
	}
}

type previewFixtureTransport func(*http.Request) (*http.Response, error)

func (f previewFixtureTransport) RoundTrip(req *http.Request) (*http.Response, error) { return f(req) }

func TestPreviewFetchControlledProductAndUnavailablePage(t *testing.T) {
	img := image.NewRGBA(image.Rect(0, 0, 600, 400))
	random := rand.New(rand.NewSource(49))
	for y := 0; y < img.Bounds().Dy(); y++ {
		for x := 0; x < img.Bounds().Dx(); x++ {
			img.SetRGBA(x, y, color.RGBA{R: uint8(random.Intn(256)), G: uint8(random.Intn(256)), B: uint8(random.Intn(256)), A: 255})
		}
	}
	var pngData bytes.Buffer
	if err := png.Encode(&pngData, img); err != nil || pngData.Len() <= 160*1024 {
		t.Fatal("test image must exceed the former compressed-size limit")
	}
	var requests int
	client := &http.Client{Transport: previewFixtureTransport(func(req *http.Request) (*http.Response, error) {
		requests++
		if req.URL.Hostname() != "shop.example" || req.URL.RawQuery != "" {
			t.Fatal("fixture only expects a cleaned public URL")
		}
		status, contentType, data := 200, "text/html; charset=utf-8", []byte(`<meta property="og:title" content="Fixture car"><meta property="og:site_name" content="Fixture Shop"><meta property="og:description" content="Controlled product metadata"><meta property="og:image" content="/images/car.png"><meta property="product:price:amount" content="965000"><meta property="product:price:currency" content="RUB">`)
		switch req.URL.Path {
		case "/cars/fixture-car":
		case "/cars/image-only":
			data = []byte(`<meta property="og:image:secure_url" content="data:image/png;base64,not-a-url"><meta property="og:image" content="/images/car.png">`)
		case "/cars/image-refused":
			data = []byte(`<meta property="og:title" content="Actual title"><meta property="og:image" content="/images/refused.png">`)
		case "/images/refused.png":
			status, data = 429, nil
		case "/images/car.png":
			contentType, data = "image/png", pngData.Bytes()
		case "/cars/unavailable-car":
			status, data = 429, nil
		default:
			t.Fatal("unexpected fixture URL")
		}
		return &http.Response{StatusCode: status, Request: req, Header: http.Header{"Content-Type": {contentType}}, Body: io.NopCloser(bytes.NewReader(data))}, nil
	})}
	card := fetchCard(context.Background(), client, previewTarget(previewTestURL(t, "https://shop.example/cars/fixture-car?context=tracking")))
	if card.Fallback || card.Title != "Fixture car" || card.SiteName != "Fixture Shop" || card.Price != "965000 RUB" || !strings.HasPrefix(card.Image, "data:image/jpeg;base64,") || requests != 2 {
		t.Fatal("rich preview not built from the controlled public response")
	}
	data, err := base64.StdEncoding.DecodeString(strings.TrimPrefix(card.Image, "data:image/jpeg;base64,"))
	if err != nil || len(data) > 128*1024 {
		t.Fatal("thumbnail size invalid")
	}
	cfg, format, err := image.DecodeConfig(bytes.NewReader(data))
	if err != nil || format != "jpeg" || cfg.Width != 480 || cfg.Height != 320 {
		t.Fatal("thumbnail must be resized and re-encoded")
	}
	card = fetchCard(context.Background(), client, previewTarget(previewTestURL(t, "https://shop.example/cars/unavailable-car")))
	if !card.Fallback || card.Title != "Unavailable car" || card.Reason != "PREVIEW_HTTP_429" || card.ImageReason != "PREVIEW_IMAGE_PAGE_UNAVAILABLE" || card.Image != "" || card.Price != "" || requests != 3 {
		t.Fatal("HTTP refusal must produce an honest card without image or price")
	}
	card = fetchCard(context.Background(), client, previewTarget(previewTestURL(t, "https://shop.example/cars/image-only")))
	if !card.Fallback || card.Title != "Image only" || card.Reason != "PREVIEW_TITLE_MISSING" || card.ImageReason != "" || !strings.HasPrefix(card.Image, "data:image/jpeg;base64,") || requests != 5 {
		t.Fatal("image-only metadata must retain the real photo with a URL-derived title")
	}
	card = fetchCard(context.Background(), client, previewTarget(previewTestURL(t, "https://shop.example/cars/image-refused")))
	if card.Title != "Actual title" || card.Fallback || card.Image != "" || card.ImageReason != "PREVIEW_IMAGE_HTTP_429" || requests != 7 {
		t.Fatal("image refusal must be distinguishable from missing page metadata")
	}
}

func TestPreviewEndpointCoalescesAndAuthorizesBeforeCache(t *testing.T) {
	s, err := openWorkspace("", "")
	if err != nil {
		t.Fatal(err)
	}
	h := newWorkspaceHandler(testConfig(), s, nil)
	owner, session, _ := appLogin(t, h, "Preview QA", "")
	links := []string{"https://shop.example/cars/fixture?context=first", "https://shop.example/cars/fixture?context=second"}
	ids := make([]string, 0, len(links))
	for _, link := range links {
		w := apiCall(h, "POST", "/api/messages", session, map[string]string{"channel": "general", "text": link, "clientId": randomKey()})
		mustStatus(t, w, 200)
		var msg chatMessage
		if err := json.Unmarshal(w.Body.Bytes(), &msg); err != nil || msg.ID == "" {
			t.Fatal("fixture message unavailable")
		}
		ids = append(ids, msg.ID)
	}
	var requests atomic.Int32
	var photo bytes.Buffer
	if err := png.Encode(&photo, image.NewRGBA(image.Rect(0, 0, 32, 32))); err != nil {
		t.Fatal(err)
	}
	client := &http.Client{Transport: previewFixtureTransport(func(req *http.Request) (*http.Response, error) {
		requests.Add(1)
		if req.URL.RawQuery != "" {
			t.Error("tracking query reached the fetcher")
		}
		time.Sleep(50 * time.Millisecond)
		if req.URL.Path == "/image.png" {
			return &http.Response{StatusCode: 200, Request: req, Header: http.Header{"Content-Type": {"image/png"}}, Body: io.NopCloser(bytes.NewReader(photo.Bytes()))}, nil
		}
		return &http.Response{StatusCode: 200, Request: req, Header: http.Header{"Content-Type": {"text/html; charset=utf-8"}}, Body: io.NopCloser(strings.NewReader(`<meta property="og:image" content="/image.png">`))}, nil
	})}
	mux := http.NewServeMux()
	s.registerLinkPreviews(func(pattern string, fn func(http.ResponseWriter, *http.Request, string)) {
		mux.HandleFunc(pattern, func(w http.ResponseWriter, r *http.Request) { fn(w, r, owner.ID) })
	}, client)
	preview := func(link, id string) *httptest.ResponseRecorder {
		query := url.Values{"url": {link}, "channel": {"general"}, "message": {id}}
		w := httptest.NewRecorder()
		mux.ServeHTTP(w, httptest.NewRequest("GET", "/api/link-preview?"+query.Encode(), nil))
		return w
	}
	var wg sync.WaitGroup
	for i := range links {
		wg.Add(1)
		go func() {
			defer wg.Done()
			w := preview(links[i], ids[i])
			var card linkCard
			if w.Code != 200 || json.Unmarshal(w.Body.Bytes(), &card) != nil || !card.Fallback || card.Title != "Fixture" || !strings.HasPrefix(card.Image, "data:image/jpeg;base64,") {
				t.Error("controlled preview failed")
			}
		}()
	}
	wg.Wait()
	if requests.Load() != 2 {
		t.Fatal("equivalent simultaneous public URLs did not share a single fetch")
	}
	cached := preview(links[0], ids[0])
	var cachedCard linkCard
	if cached.Code != 200 || json.Unmarshal(cached.Body.Bytes(), &cachedCard) != nil || cachedCard.Image == "" || requests.Load() != 2 {
		t.Fatal("cached preview fetched again")
	}
	if preview(links[0], "missing-message").Code != 404 || requests.Load() != 2 {
		t.Fatal("message access must be verified before the cache")
	}
	if preview("https://shop.example/#/invite/fixture-token", ids[0]).Code != 200 || requests.Load() != 2 {
		t.Fatal("invitation must never reach the fetcher")
	}
}
