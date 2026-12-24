package main

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"image"
	"image/png"
	"net/http/httptest"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func TestMediaStreamingSessionRangeAndRevocation(t *testing.T) {
	s, err := openWorkspace(filepath.Join(t.TempDir(), "workspace.json"), "")
	if err != nil {
		t.Fatal(err)
	}
	c := testConfig()
	h := newWorkspaceHandler(c, s, nil)
	login := apiCall(h, "POST", "/api/auth", "", map[string]string{"name": "Media owner", "password": c.Password})
	mustStatus(t, login, 200)
	cookie := login.Result().Cookies()[0]
	var auth struct {
		Member  member
		Session string
	}
	_ = json.Unmarshal(login.Body.Bytes(), &auth)
	if err = s.assignOwner(auth.Member.ID, false); err != nil {
		t.Fatal(err)
	}
	mustStatus(t, apiCall(h, "PATCH", "/api/channels/general/files", auth.Session, filePolicy{Enabled: true}), 200)
	var imageData bytes.Buffer
	_ = png.Encode(&imageData, image.NewRGBA(image.Rect(0, 0, 2, 2)))
	upload := fileRequest(t, h, auth.Session, "test.png", imageData.String(), randomKey())
	mustStatus(t, upload, 200)
	var msg chatMessage
	_ = json.Unmarshal(upload.Body.Bytes(), &msg)
	path := "/api/session/media/" + msg.Attachment.ID
	get := func(method, path string, authenticated bool, origin, site, byteRange string) *httptest.ResponseRecorder {
		r := httptest.NewRequest(method, path, nil)
		if authenticated {
			r.AddCookie(cookie)
		}
		r.Header.Set("Origin", origin)
		r.Header.Set("Sec-Fetch-Site", site)
		r.Header.Set("Range", byteRange)
		w := httptest.NewRecorder()
		h.ServeHTTP(w, r)
		return w
	}
	mustStatus(t, get("GET", path, false, "", "", ""), 401)
	mustStatus(t, get("GET", path, true, "https://other.example", "", ""), 403)
	mustStatus(t, get("GET", path, true, "", "cross-site", ""), 403)
	w := get("GET", path, true, c.Origin, "same-origin", "bytes=0-7")
	mustStatus(t, w, 206)
	if w.Body.Len() != 8 ||
		!bytes.Equal(w.Body.Bytes(), imageData.Bytes()[:8]) ||
		w.Header().Get("Content-Type") != "image/png" ||
		w.Header().Get("X-Content-Type-Options") != "nosniff" ||
		!strings.HasPrefix(w.Header().Get("Content-Disposition"), "inline;") {
		t.Fatal("unsafe or non-streaming response")
	}
	mustStatus(t, get("HEAD", path, true, "", "same-origin", ""), 200)
	mustStatus(t, get("GET", path, true, "", "same-origin", "bytes=999999-"), 416)
	download := path + "?download=1"
	mustStatus(t, get("GET", download, false, "", "same-origin", ""), 401)
	mustStatus(t, get("GET", download, true, "https://other.example", "cross-site", ""), 403)
	downloaded := get("GET", download, true, "", "same-origin", "bytes=0-7")
	mustStatus(t, downloaded, 206)
	if !bytes.Equal(downloaded.Body.Bytes(), imageData.Bytes()[:8]) || downloaded.Header().Get("Content-Type") != "application/octet-stream" || !strings.HasPrefix(downloaded.Header().Get("Content-Disposition"), "attachment;") {
		t.Fatal("download must stream bytes as attachment")
	}
	forged := fileRequest(t, h, auth.Session, "fake.png", "<script>alert(1)</script>", randomKey())
	mustStatus(t, forged, 200)
	var fake chatMessage
	_ = json.Unmarshal(forged.Body.Bytes(), &fake)
	mustStatus(t, get("GET", "/api/session/media/"+fake.Attachment.ID, true, "", "same-origin", ""), 415)
	// Arbitrary files may be downloaded, but never become inline active content.
	downloaded = get("GET", "/api/session/media/"+fake.Attachment.ID+"?download=1", true, "", "same-origin", "")
	mustStatus(t, downloaded, 200)
	if downloaded.Header().Get("Content-Type") != "application/octet-stream" || !strings.HasPrefix(downloaded.Header().Get("Content-Disposition"), "attachment;") || downloaded.Header().Get("Content-Security-Policy") != "sandbox; default-src 'none'" {
		t.Fatal("unsafe arbitrary download")
	}
	s.mu.Lock()
	findMember(&s.data, auth.Member.ID).Blocked = true
	s.mu.Unlock()
	mustStatus(t, get("GET", path, true, "", "same-origin", "bytes=8-15"), 401)
	mustStatus(t, get("GET", download, true, "", "same-origin", "bytes=8-15"), 401)
	s.mu.Lock()
	findMember(&s.data, auth.Member.ID).Blocked = false
	entry := s.data.Sessions[keyHash(cookie.Value)]
	entry.Expires = time.Now().Add(-time.Second).Unix()
	s.data.Sessions[keyHash(cookie.Value)] = entry
	s.mu.Unlock()
	mustStatus(t, get("GET", path, true, "", "same-origin", ""), 401)
	mustStatus(t, get("GET", download, true, "", "same-origin", ""), 401)
}

func TestMediaSignaturesNeverRenderActiveContent(t *testing.T) {
	for _, name := range []string{"a.html", "a.svg", "a.pdf", "a.png", "a.mp4", "a.mp3", "a.webp", "a.avif"} {
		if safeMediaType(name, []byte("<html><script>alert(1)</script>")) != "" {
			t.Fatal(name)
		}
	}
	b := make([]byte, 30)
	copy(b, "RIFF")
	copy(b[8:], "WEBPVP8X")
	b[24] = 255
	b[25] = 255
	b[26] = 255
	if safeMediaType("huge.webp", b) != "" {
		t.Fatal("oversize image accepted")
	}
	b[24] = 1
	b[25] = 0
	b[26] = 0
	if safeMediaType("small.webp", b) != "image/webp" {
		t.Fatal("small webp rejected")
	}
}

func TestAVIFMediaHeader(t *testing.T) {
	box := func(kind string, payload []byte) []byte {
		result := make([]byte, 8+len(payload))
		binary.BigEndian.PutUint32(result[:4], uint32(len(result)))
		copy(result[4:8], kind)
		copy(result[8:], payload)
		return result
	}
	header := func(brands string, width, height uint32) []byte {
		extent := make([]byte, 12)
		binary.BigEndian.PutUint32(extent[4:8], width)
		binary.BigEndian.PutUint32(extent[8:12], height)
		properties := box("iprp", box("ipco", box("ispe", extent)))
		return append(box("ftyp", []byte(brands)), box("meta", append(make([]byte, 4), properties...))...)
	}
	valid := header("mif1\x00\x00\x00\x00avif", 320, 180)
	if safeMediaType("still.AVIF", valid) != "image/avif" {
		t.Fatal("AVIF compatible brand and bounded image should be recognized")
	}
	for name, data := range map[string][]byte{
		"missing AVIF brand": header("mif1\x00\x00\x00\x00miaf", 320, 180),
		"sequence":           header("avif\x00\x00\x00\x00avis", 320, 180),
		"oversized side":     header("avif\x00\x00\x00\x00", 8193, 180),
		"oversized area":     header("avif\x00\x00\x00\x00", 8000, 8000),
		"truncated box":      valid[:len(valid)-1],
		"brand only":         valid[:20],
	} {
		t.Run(name, func(t *testing.T) {
			if safeMediaType("still.avif", data) != "" {
				t.Fatal("unsafe AVIF header accepted")
			}
		})
	}
}
