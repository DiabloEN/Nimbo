package main

import (
	"net/netip"
	"net/url"
	"regexp"
	"strings"
	"unicode"
)

const maxPreviewURL = 8192

var previewOpaqueTail = regexp.MustCompile(`(?:[-_][0-9]{6,}|\.[a-zA-Z]{2,5})$`)
var previewOpaqueSegment = regexp.MustCompile(`^[A-Za-z0-9_-]{24,}$`)
var previewOpaqueHex = regexp.MustCompile(`^[a-fA-F0-9-]{24,}$`)
var previewPublicID = regexp.MustCompile(`^[0-9]{1,20}$`)

func validPreviewURL(u *url.URL) bool {
	if u == nil || u.Opaque != "" || u.User != nil || u.Hostname() == "" || len(u.String()) > maxPreviewURL {
		return false
	}
	port := u.Port()
	return u.Scheme == "https" && (port == "" || port == "443") || u.Scheme == "http" && (port == "" || port == "80")
}

func publicPreviewHost(u *url.URL) bool {
	host := strings.TrimSuffix(strings.ToLower(u.Hostname()), ".")
	if ip, err := netip.ParseAddr(host); err == nil {
		return publicPreviewIP(ip.Unmap())
	}
	return strings.Contains(host, ".") && !strings.HasSuffix(host, ".local") &&
		!strings.HasSuffix(host, ".localhost") && !strings.HasSuffix(host, ".internal")
}

func sensitivePreviewKey(key string) bool {
	key = strings.ToLower(strings.NewReplacer("-", "", "_", "", ".", "").Replace(key))
	for _, part := range []string{"token", "password", "secret", "session", "credential", "signature", "apikey", "authorization", "passwd", "jwt"} {
		if strings.Contains(key, part) {
			return true
		}
	}
	switch key {
	case "auth", "key", "code", "sig", "ticket", "sso", "state", "nonce":
		return true
	}
	return false
}

// Links to application credentials and server enrollment must never be sent to a preview fetcher.
func protectedPreviewURL(u *url.URL) bool {
	if u == nil || u.User != nil || shortInvitationPath(u.Path) {
		return true
	}
	path := strings.ToLower(u.Path)
	fragment := strings.ToLower(u.Fragment)
	if strings.HasPrefix(fragment, "/i/") {
		return true
	}
	for _, text := range []string{path, fragment} {
		for _, part := range strings.Split(text, "/") {
			switch part {
			case "api", "invite", "invitation", "invitations", "connect", "enroll", "auth", "login", "signin", "oauth", "authorize", "callback", "session", "sessions", "reset", "reset-password", "magic-link", "token", "tokens", "password", "verify", "verification", "recovery":
				return true
			}
		}
	}
	query, err := url.ParseQuery(u.RawQuery)
	if err != nil {
		return true
	}
	for key := range query {
		if sensitivePreviewKey(key) {
			return true
		}
	}
	if strings.Contains(fragment, "=") {
		return true
	}
	return false
}

func opaquePreviewSegment(part string) bool {
	return previewOpaqueHex.MatchString(part) || (previewOpaqueSegment.MatchString(part) && strings.Count(part, "-")+strings.Count(part, "_") <= 1)
}

func safePreviewDestination(u *url.URL) bool {
	return validPreviewURL(u) && publicPreviewHost(u) && !protectedPreviewURL(u)
}

func trackingPreviewKey(key string) bool {
	key = strings.ToLower(key)
	if strings.HasPrefix(key, "utm_") {
		return true
	}
	switch key {
	case "context", "gclid", "fbclid", "yclid", "from", "ref", "referrer", "source", "campaign", "mc_cid", "mc_eid", "igsh", "si", "spm":
		return true
	}
	return false
}

func publicPreviewQueryKey(key string) bool {
	switch strings.ToLower(key) {
	case "id", "item", "itemid", "item_id", "product", "productid", "product_id", "p", "page", "sku":
		return true
	}
	return false
}

// Do not forward opaque query data supplied by a chat message. Recognized campaign
// parameters are removed, and unsupported query-dependent pages use a local card.
func previewTarget(u *url.URL) *url.URL {
	if !safePreviewDestination(u) {
		return nil
	}
	if id := videoID(u); id != "" {
		return &url.URL{Scheme: "https", Host: "www.youtube.com", Path: "/watch", RawQuery: url.Values{"v": {id}}.Encode()}
	}
	for _, part := range strings.Split(u.Path, "/") {
		if opaquePreviewSegment(part) {
			return nil
		}
	}
	query, err := url.ParseQuery(u.RawQuery)
	if err != nil {
		return nil
	}
	for key, values := range query {
		if trackingPreviewKey(key) {
			query.Del(key)
			continue
		}
		if !publicPreviewQueryKey(key) || len(values) != 1 || !previewPublicID.MatchString(values[0]) {
			return nil
		}
	}
	clean := *u
	clean.Fragment, clean.RawFragment, clean.RawQuery, clean.ForceQuery = "", "", query.Encode(), false
	return &clean
}

func previewSite(u *url.URL) string {
	return shortText(strings.TrimPrefix(strings.ToLower(u.Hostname()), "www."), 80)
}

func fallbackPreview(u *url.URL, reason string) linkCard {
	site := previewSite(u)
	title := site
	parts := strings.Split(strings.Trim(u.Path, "/"), "/")
	for i := len(parts) - 1; i >= 0; i-- {
		part := parts[i]
		part = previewOpaqueTail.ReplaceAllString(part, "")
		if part == "" || previewPublicID.MatchString(part) || opaquePreviewSegment(part) {
			continue
		}
		part = strings.NewReplacer("_", " ", "-", " ").Replace(part)
		part = shortText(part, 140)
		if part == "" {
			continue
		}
		runes := []rune(part)
		runes[0] = unicode.ToUpper(runes[0])
		title = string(runes)
		break
	}
	return linkCard{Title: title, SiteName: site, Fallback: true, Reason: reason}
}
