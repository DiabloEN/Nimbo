package main

import (
	"bytes"
	"context"
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"image"
	"image/color"
	"image/draw"
	_ "image/gif"
	"image/jpeg"
	_ "image/png"
	"io"
	"mime"
	"net"
	"net/http"
	"net/netip"
	"net/url"
	"regexp"
	"strings"
	"sync"
	"time"
	"unicode"
	"unicode/utf8"

	xdraw "golang.org/x/image/draw"
	_ "golang.org/x/image/webp"
	"golang.org/x/net/html"
	"golang.org/x/net/html/charset"
)

type linkCard struct {
	Title       string `json:"title,omitempty"`
	Description string `json:"description,omitempty"`
	Image       string `json:"image,omitempty"`
	Price       string `json:"price,omitempty"`
	SiteName    string `json:"siteName,omitempty"`
	Fallback    bool   `json:"fallback,omitempty"`
	Reason      string `json:"reason,omitempty"`
	ImageReason string `json:"imageReason,omitempty"`
}
type cachedCard struct {
	card  linkCard
	until time.Time
}
type previewFlight struct {
	done chan struct{}
	card linkCard
}

var reservedNetworks = []netip.Prefix{
	netip.MustParsePrefix("0.0.0.0/8"), netip.MustParsePrefix("100.64.0.0/10"),
	netip.MustParsePrefix("192.0.0.0/24"), netip.MustParsePrefix("192.0.2.0/24"),
	netip.MustParsePrefix("192.88.99.0/24"), netip.MustParsePrefix("198.18.0.0/15"),
	netip.MustParsePrefix("198.51.100.0/24"), netip.MustParsePrefix("203.0.113.0/24"), netip.MustParsePrefix("240.0.0.0/4"),
}

func publicPreviewIP(ip netip.Addr) bool {
	if !ip.Is4() || !ip.IsGlobalUnicast() || ip.IsPrivate() {
		return false
	}
	for _, p := range reservedNetworks {
		if p.Contains(ip) {
			return false
		}
	}
	return true
}
func previewHTTP() *http.Client {
	transport := &http.Transport{DisableKeepAlives: true, MaxResponseHeaderBytes: 32768, TLSHandshakeTimeout: 3 * time.Second}
	transport.DialContext = func(ctx context.Context, _, addr string) (net.Conn, error) {
		host, port, err := net.SplitHostPort(addr)
		if err != nil || (port != "443" && port != "80") {
			return nil, errors.New("invalid destination")
		}
		// Dial the validated numeric address directly, including after each redirect.
		ips, err := net.DefaultResolver.LookupNetIP(ctx, "ip4", host)
		if err != nil {
			return nil, err
		}
		for _, ip := range ips {
			if !publicPreviewIP(ip.Unmap()) {
				return nil, errors.New("non-public destination")
			}
		}
		for _, ip := range ips {
			c, e := (&net.Dialer{Timeout: 2 * time.Second}).DialContext(ctx, "tcp4", net.JoinHostPort(ip.String(), port))
			if e == nil {
				return c, nil
			}
			err = e
		}
		if err == nil {
			err = errors.New("no address")
		}
		return nil, err
	}
	return &http.Client{Transport: transport, Timeout: 6 * time.Second, CheckRedirect: func(req *http.Request, prior []*http.Request) error {
		if len(prior) > 3 || !safePreviewDestination(req.URL) || (prior[len(prior)-1].URL.Scheme == "https" && req.URL.Scheme == "http") {
			return errors.New("unsupported redirect")
		}
		req.Header.Del("Referer")
		return nil
	}}
}

type previewFailure string

func (e previewFailure) Error() string { return string(e) }

func getPreview(ctx context.Context, client *http.Client, u *url.URL, limit int64, prefixOnly bool, accept string) ([]byte, *url.URL, string, error) {
	if !safePreviewDestination(u) {
		return nil, nil, "", previewFailure("PREVIEW_RESTRICTED_URL")
	}
	req, err := http.NewRequestWithContext(ctx, "GET", u.String(), nil)
	if err != nil {
		return nil, nil, "", previewFailure("PREVIEW_RESTRICTED_URL")
	}
	req.Header.Set("User-Agent", "Nimbo-LinkPreview/1")
	req.Header.Set("Accept", accept)
	res, err := client.Do(req)
	if err != nil {
		return nil, nil, "", previewFailure("PREVIEW_NETWORK_ERROR")
	}
	defer res.Body.Close()
	if res.StatusCode != 200 {
		return nil, nil, "", previewFailure(fmt.Sprintf("PREVIEW_HTTP_%d", res.StatusCode))
	}
	body, err := io.ReadAll(io.LimitReader(res.Body, limit+1))
	if err != nil {
		return nil, nil, "", previewFailure("PREVIEW_NETWORK_ERROR")
	}
	contentType := res.Header.Get("Content-Type")
	if int64(len(body)) > limit {
		if prefixOnly {
			return body[:limit], res.Request.URL, contentType, nil
		}
		return nil, nil, "", previewFailure("PREVIEW_TOO_LARGE")
	}
	return body, res.Request.URL, contentType, nil
}
func shortText(value string, limit int) string {
	value = strings.Map(func(r rune) rune {
		if unicode.IsControl(r) && !unicode.IsSpace(r) || r >= '\u202a' && r <= '\u202e' || r >= '\u2066' && r <= '\u2069' {
			return -1
		}
		return r
	}, value)
	value = strings.Join(strings.Fields(value), " ")
	if utf8.RuneCountInString(value) > limit {
		return string([]rune(value)[:limit])
	}
	return value
}

var previewPriceAmount = regexp.MustCompile(`^[0-9]{1,16}(?:[.,][0-9]{1,4})?$`)
var previewCurrency = regexp.MustCompile(`^[A-Z]{3}$`)

func priceWithCurrency(amount, currency string) string {
	amount = strings.Join(strings.Fields(amount), "")
	currency = strings.ToUpper(strings.TrimSpace(currency))
	if !previewPriceAmount.MatchString(amount) || !previewCurrency.MatchString(currency) {
		return ""
	}
	return amount + " " + currency
}

func productType(value any) bool {
	name, _ := value.(string)
	name = strings.TrimPrefix(name, "https://schema.org/")
	name = strings.TrimPrefix(name, "http://schema.org/")
	switch name {
	case "Product", "IndividualProduct", "ProductModel", "Vehicle", "Car", "Motorcycle":
		return true
	}
	return false
}

func productImage(raw any, depth int) string {
	if depth > 8 {
		return ""
	}
	switch value := raw.(type) {
	case string:
		return value
	case []any:
		for _, item := range value {
			if img := productImage(item, depth+1); img != "" {
				return img
			}
		}
	case map[string]any:
		for _, key := range []string{"contentUrl", "url"} {
			if img, _ := value[key].(string); img != "" {
				return img
			}
		}
	}
	return ""
}

func productPrice(raw any, depth int) string {
	if depth > 8 {
		return ""
	}
	switch value := raw.(type) {
	case []any:
		for _, offer := range value {
			if price := productPrice(offer, depth+1); price != "" {
				return price
			}
		}
	case map[string]any:
		currency, _ := value["priceCurrency"].(string)
		var amount string
		switch p := value["price"].(type) {
		case string:
			amount = p
		case float64:
			amount = fmt.Sprint(p)
		case json.Number:
			amount = p.String()
		}
		if price := priceWithCurrency(amount, currency); price != "" {
			return price
		}
		if specification, ok := value["priceSpecification"].(map[string]any); ok {
			return productPrice(specification, depth+1)
		}
	}
	return ""
}
func product(node any, depth int) (linkCard, string) {
	if depth > 12 {
		return linkCard{}, ""
	}
	switch v := node.(type) {
	case []any:
		for _, child := range v {
			if c, img := product(child, depth+1); hasPreviewMetadata(c, img) {
				return c, img
			}
		}
	case map[string]any:
		types := v["@type"]
		isProduct := productType(types)
		if list, ok := types.([]any); ok {
			for _, t := range list {
				if productType(t) {
					isProduct = true
				}
			}
		}
		if !isProduct {
			for _, key := range []string{"mainEntity", "@graph"} {
				if c, img := product(v[key], depth+1); hasPreviewMetadata(c, img) {
					return c, img
				}
			}
			return linkCard{}, ""
		}
		name, _ := v["name"].(string)
		desc, _ := v["description"].(string)
		return linkCard{Title: name, Description: desc, Price: productPrice(v["offers"], 0)}, productImage(v["image"], 0)
	}
	return linkCard{}, ""
}
func hasPreviewMetadata(card linkCard, img string) bool {
	return card.Title != "" || card.Description != "" || card.Price != "" || img != ""
}

func parsePreview(body []byte) (linkCard, []string) {
	z := html.NewTokenizer(bytes.NewReader(body))
	meta := map[string]string{}
	imageMeta := map[string][]string{}
	var schema linkCard
	var schemaImage, htmlTitle string
	for {
		event := z.Next()
		if event == html.ErrorToken {
			break
		}
		if event != html.StartTagToken && event != html.SelfClosingTagToken {
			continue
		}
		tok := z.Token()
		attrs := map[string]string{}
		for _, a := range tok.Attr {
			attrs[strings.ToLower(a.Key)] = a.Val
		}
		if tok.Data == "meta" {
			key := strings.ToLower(attrs["property"])
			if key == "" {
				key = strings.ToLower(attrs["name"])
			}
			if key == "" {
				key = strings.ToLower(attrs["itemprop"])
			}
			if meta[key] == "" {
				meta[key] = attrs["content"]
			}
			switch key {
			case "og:image:secure_url", "og:image", "og:image:url", "twitter:image", "twitter:image:src", "image_src", "image":
				if value := strings.TrimSpace(attrs["content"]); value != "" && len(imageMeta[key]) < 4 {
					imageMeta[key] = append(imageMeta[key], value)
				}
			}
		}
		if tok.Data == "title" && htmlTitle == "" && z.Next() == html.TextToken {
			htmlTitle = string(z.Text())
		}
		if tok.Data == "link" && strings.EqualFold(attrs["rel"], "image_src") && len(imageMeta["image_src"]) < 4 {
			if value := strings.TrimSpace(attrs["href"]); value != "" {
				imageMeta["image_src"] = append(imageMeta["image_src"], value)
			}
		}
		if tok.Data == "script" && strings.EqualFold(strings.TrimSpace(attrs["type"]), "application/ld+json") && !hasPreviewMetadata(schema, schemaImage) && z.Next() == html.TextToken {
			var node any
			decoder := json.NewDecoder(bytes.NewReader(z.Text()))
			decoder.UseNumber()
			if decoder.Decode(&node) == nil {
				schema, schemaImage = product(node, 0)
			}
		}
	}
	first := func(values ...string) string {
		for _, value := range values {
			if strings.TrimSpace(value) != "" {
				return value
			}
		}
		return ""
	}
	schema.Title = first(schema.Title, meta["og:title"], meta["twitter:title"], htmlTitle)
	schema.Description = first(schema.Description, meta["og:description"], meta["twitter:description"], meta["description"])
	schema.SiteName = first(meta["og:site_name"], meta["application-name"])
	if schema.Price == "" {
		for _, prefix := range []string{"product:price:", "og:price:"} {
			if schema.Price = priceWithCurrency(meta[prefix+"amount"], meta[prefix+"currency"]); schema.Price != "" {
				break
			}
		}
		if schema.Price == "" {
			schema.Price = priceWithCurrency(meta["price"], meta["pricecurrency"])
		}
	}
	var images []string
	if value := strings.TrimSpace(schemaImage); value != "" {
		images = append(images, value)
	}
	for _, key := range []string{"og:image:secure_url", "og:image", "og:image:url", "twitter:image", "twitter:image:src", "image_src", "image"} {
		images = append(images, imageMeta[key]...)
	}
	schema.Title = shortText(schema.Title, 140)
	schema.Description = shortText(schema.Description, 220)
	schema.Price = shortText(schema.Price, 40)
	schema.SiteName = shortText(schema.SiteName, 80)
	return schema, images
}
func previewImage(ctx context.Context, client *http.Client, u *url.URL) (string, string) {
	body, _, _, err := getPreview(ctx, client, u, 2*1024*1024, false, "image/jpeg,image/png,image/webp,image/gif")
	if err != nil {
		return "", "PREVIEW_IMAGE_" + strings.TrimPrefix(err.Error(), "PREVIEW_")
	}
	cfg, format, err := image.DecodeConfig(bytes.NewReader(body))
	if err != nil || (format != "png" && format != "jpeg" && format != "webp" && format != "gif") {
		return "", "PREVIEW_IMAGE_DECODE"
	}
	if cfg.Width < 16 || cfg.Height < 16 || cfg.Width > 4096 || cfg.Height > 4096 || int64(cfg.Width)*int64(cfg.Height) > 6*1024*1024 {
		return "", "PREVIEW_IMAGE_DIMENSIONS"
	}
	src, _, err := image.Decode(bytes.NewReader(body))
	if err != nil {
		return "", "PREVIEW_IMAGE_DECODE"
	}
	w, h := cfg.Width, cfg.Height
	if longest := max(w, h); longest > 480 {
		w, h = max(1, w*480/longest), max(1, h*480/longest)
	}
	thumb := image.NewRGBA(image.Rect(0, 0, w, h))
	draw.Draw(thumb, thumb.Bounds(), &image.Uniform{C: color.RGBA{R: 29, G: 29, B: 29, A: 255}}, image.Point{}, draw.Src)
	xdraw.ApproxBiLinear.Scale(thumb, thumb.Bounds(), src, src.Bounds(), draw.Over, nil)
	var encoded bytes.Buffer
	for _, quality := range []int{82, 60} {
		encoded.Reset()
		if jpeg.Encode(&encoded, thumb, &jpeg.Options{Quality: quality}) == nil && encoded.Len() <= 128*1024 {
			return "data:image/jpeg;base64," + base64.StdEncoding.EncodeToString(encoded.Bytes()), ""
		}
	}
	return "", "PREVIEW_IMAGE_ENCODE"
}

var youtubeID = regexp.MustCompile(`^[A-Za-z0-9_-]{11}$`)

func videoID(u *url.URL) string {
	var id string
	switch strings.ToLower(u.Hostname()) {
	case "youtu.be":
		id = strings.Trim(u.Path, "/")
	case "youtube.com", "www.youtube.com", "m.youtube.com":
		if u.Path == "/watch" {
			id = u.Query().Get("v")
		} else {
			p := strings.Split(strings.Trim(u.Path, "/"), "/")
			if len(p) == 2 && (p[0] == "shorts" || p[0] == "embed" || p[0] == "live") {
				id = p[1]
			}
		}
	}
	if youtubeID.MatchString(id) {
		return id
	}
	return ""
}
func fetchCard(ctx context.Context, client *http.Client, u *url.URL) linkCard {
	fallback := fallbackPreview(u, "PREVIEW_METADATA_MISSING")
	if id := videoID(u); id != "" {
		q := url.Values{"url": {"https://www.youtube.com/watch?v=" + id}, "format": {"json"}}
		api, _ := url.Parse("https://www.youtube.com/oembed?" + q.Encode())
		b, _, _, err := getPreview(ctx, client, api, 32768, false, "application/json")
		var data struct{ Title string }
		_ = json.Unmarshal(b, &data)
		c := linkCard{Title: shortText(data.Title, 140), SiteName: "YouTube"}
		if c.Title == "" {
			c = fallback
			c.SiteName, c.Title = "YouTube", "YouTube"
			if err != nil {
				c.Reason = err.Error()
			}
		}
		img, _ := url.Parse("https://i.ytimg.com/vi/" + id + "/mqdefault.jpg")
		c.Image, c.ImageReason = previewImage(ctx, client, img)
		return c
	}
	b, final, contentType, err := getPreview(ctx, client, u, 1024*1024, true, "text/html,application/xhtml+xml")
	if err != nil {
		fallback.Reason = err.Error()
		fallback.ImageReason = "PREVIEW_IMAGE_PAGE_UNAVAILABLE"
		return fallback
	}
	mediaType, _, _ := mime.ParseMediaType(contentType)
	if mediaType == "" {
		mediaType, _, _ = mime.ParseMediaType(http.DetectContentType(b))
	}
	if mediaType != "text/html" && mediaType != "application/xhtml+xml" {
		fallback.Reason = "PREVIEW_CONTENT_TYPE"
		fallback.ImageReason = "PREVIEW_IMAGE_PAGE_UNAVAILABLE"
		return fallback
	}
	if !utf8.Valid(b) || strings.Contains(strings.ToLower(contentType), "charset=") {
		if decoded, e := charset.NewReader(bytes.NewReader(b), contentType); e == nil {
			if utf8Body, e := io.ReadAll(io.LimitReader(decoded, 2*1024*1024)); e == nil {
				b = utf8Body
			}
		}
	}
	c, images := parsePreview(b)
	if c.Title == "" {
		c.Title, c.Fallback, c.Reason = fallback.Title, true, fallback.Reason
		if len(images) > 0 || c.Description != "" || c.Price != "" {
			c.Reason = "PREVIEW_TITLE_MISSING"
		}
	}
	if c.SiteName == "" {
		c.SiteName = previewSite(final)
	}
	c.ImageReason = "PREVIEW_IMAGE_METADATA_MISSING"
	for _, img := range images {
		c.ImageReason = "PREVIEW_IMAGE_RESTRICTED_URL"
		if u, e := final.Parse(img); e == nil && safePreviewDestination(u) {
			// Only one approved metadata URL is fetched. Refusals are not retried.
			c.Image, c.ImageReason = previewImage(ctx, client, u)
			break
		}
	}
	return c
}
func (s *workspaceStore) registerLinkPreviews(handle func(string, func(http.ResponseWriter, *http.Request, string)), client *http.Client) {
	slots := make(chan struct{}, 4)
	cache := map[string]cachedCard{}
	pending := map[string]*previewFlight{}
	var mu sync.Mutex
	rate := &limiter{clients: map[string]attempt{}}
	handle("GET /api/link-preview", func(w http.ResponseWriter, r *http.Request, actor string) {
		q := r.URL.Query()
		link := q.Get("url")
		address := link
		if strings.HasPrefix(strings.ToLower(address), "www.") {
			address = "https://" + address
		}
		u, err := url.Parse(address)
		if err != nil || !validPreviewURL(u) || !publicPreviewHost(u) || protectedPreviewURL(u) {
			jsonReply(w, 200, linkCard{})
			return
		}
		s.mu.Lock()
		ch := visibleChannel(&s.data, q.Get("channel"), actor)
		found := false
		if hasChat(ch) {
			for _, m := range s.data.Messages[ch.ID] {
				if m.ID == q.Get("message") && !m.Deleted {
					found = strings.Contains(m.Text, link)
					break
				}
			}
		}
		s.mu.Unlock()
		if !found {
			reject(w, 404, "Ссылка недоступна")
			return
		}
		target := previewTarget(u)
		if target == nil {
			jsonReply(w, 200, fallbackPreview(u, "PREVIEW_URL_UNSUPPORTED"))
			return
		}
		key := target.String()
		mu.Lock()
		if item, ok := cache[key]; ok && time.Now().Before(item.until) {
			mu.Unlock()
			jsonReply(w, 200, item.card)
			return
		}
		if flight := pending[key]; flight != nil {
			mu.Unlock()
			select {
			case <-flight.done:
				jsonReply(w, 200, flight.card)
			case <-r.Context().Done():
			case <-time.After(10 * time.Second):
				jsonReply(w, 200, fallbackPreview(u, "PREVIEW_BUSY"))
			}
			return
		}
		if len(pending) >= 8 {
			mu.Unlock()
			jsonReply(w, 200, fallbackPreview(u, "PREVIEW_BUSY"))
			return
		}
		flight := &previewFlight{done: make(chan struct{})}
		pending[key] = flight
		mu.Unlock()
		card := fallbackPreview(u, "PREVIEW_BUSY")
		cacheable := false
		defer func() {
			mu.Lock()
			defer mu.Unlock()
			flight.card = card
			if cacheable {
				if len(cache) >= 96 {
					var first string
					var earliest time.Time
					for k, item := range cache {
						if first == "" || item.until.Before(earliest) {
							first, earliest = k, item.until
						}
					}
					delete(cache, first)
				}
				ttl := time.Hour
				if card.Fallback {
					ttl = 5 * time.Minute
				}
				cache[key] = cachedCard{card, time.Now().Add(ttl)}
			}
			delete(pending, key)
			close(flight.done)
		}()
		if !rate.allowLimit(actor, time.Now(), 60) {
			reject(w, 429, "Слишком много запросов")
			return
		}
		select {
		case slots <- struct{}{}:
			defer func() { <-slots }()
		case <-r.Context().Done():
			return
		case <-time.After(time.Second):
			jsonReply(w, 200, card)
			return
		}
		ctx, cancel := context.WithTimeout(r.Context(), 8*time.Second)
		defer cancel()
		card = fetchCard(ctx, client, target)
		cacheable = r.Context().Err() == nil
		jsonReply(w, 200, card)
	})
}
