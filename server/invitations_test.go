package main

import (
	"encoding/base64"
	"encoding/json"
	"net/http/httptest"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func TestInvitationFallbackUntilProxyPrepared(t *testing.T) {
	c := testConfig()
	c.ShortInviteDirect = false
	s, err := openWorkspace(filepath.Join(t.TempDir(), "workspace.json"), "")
	if err != nil {
		t.Fatal(err)
	}
	h := newWorkspaceHandler(c, s, nil)
	owner, session, _ := appLogin(t, h, "Owner", "")
	if err := s.assignOwner(owner.ID, false); err != nil {
		t.Fatal(err)
	}
	request := func(method, path, body string, ready bool) *httptest.ResponseRecorder {
		r := httptest.NewRequest(method, path, strings.NewReader(body))
		r.Header.Set("Origin", c.Origin)
		r.Header.Set("Content-Type", "application/json")
		r.Header.Set("Authorization", "Bearer "+session)
		if ready {
			r.Header.Set("X-Nimbo-Short-Invites", "2")
		}
		w := httptest.NewRecorder()
		h.ServeHTTP(w, r)
		return w
	}
	for _, ready := range []bool{false, true} {
		var cfg map[string]string
		w := request("GET", "/api/config", "", ready)
		mustStatus(t, w, 200)
		want := "1"
		if ready {
			want = "2"
		}
		if json.Unmarshal(w.Body.Bytes(), &cfg) != nil || cfg["inviteLinkVersion"] != want {
			t.Fatal("proxy capability mismatch")
		}
	}
	w := request("POST", "/api/invitations", `{"singleUse":true}`, false)
	mustStatus(t, w, 201)
	var item invitation
	if json.Unmarshal(w.Body.Bytes(), &item) != nil || item.ShortLink || len(item.Code) != 16 {
		t.Fatal("legacy fallback must use the same valid code")
	}
	for _, ready := range []bool{false, true, false} {
		var items []invitation
		w := request("GET", "/api/invitations", "", ready)
		mustStatus(t, w, 200)
		if json.Unmarshal(w.Body.Bytes(), &items) != nil {
			t.Fatal("invalid invitation list")
		}
		var workspace struct{ Invitations []invitation }
		w = request("GET", "/api/workspace", "", ready)
		mustStatus(t, w, 200)
		if json.Unmarshal(w.Body.Bytes(), &workspace) != nil {
			t.Fatal("invalid workspace")
		}
		for _, list := range [][]invitation{items, workspace.Invitations} {
			found := false
			for _, entry := range list {
				if entry.ID == item.ID {
					found = entry.Code == item.Code && entry.ShortLink == ready
				}
			}
			if !found {
				t.Fatal("existing invitation did not follow proxy capability")
			}
		}
	}
	mustStatus(t, apiCall(h, "POST", "/api/auth", "", map[string]string{"name": "New", "password": item.Code}), 200)
	mustStatus(t, apiCall(h, "POST", "/api/auth", "", map[string]string{"name": "Other", "password": item.Code}), 401)
}

func TestInvitationLabels(t *testing.T) {
	path := filepath.Join(t.TempDir(), "workspace.json")
	store, err := openWorkspace(path, "")
	if err != nil {
		t.Fatal(err)
	}
	h := newWorkspaceHandler(testConfig(), store, nil)
	owner, session, _ := appLogin(t, h, "Owner", "")
	if err := store.assignOwner(owner.ID, false); err != nil {
		t.Fatal(err)
	}
	create := func(body map[string]any) invitation {
		t.Helper()
		reply := apiCall(h, "POST", "/api/invitations", session, body)
		mustStatus(t, reply, 201)
		var item invitation
		if err := json.Unmarshal(reply.Body.Bytes(), &item); err != nil {
			t.Fatal(err)
		}
		return item
	}
	personal := create(map[string]any{"singleUse": true, "label": "  Для команды  "})
	raw, err := base64.RawURLEncoding.DecodeString(personal.Code)
	if err != nil || len(raw) != 12 || len(personal.Code) != 16 || !personal.ShortLink {
		t.Fatal("expected a 96-bit URL-safe short invitation code")
	}
	general := create(map[string]any{"seconds": 3600})
	if personal.Label != "Для команды" || !personal.SingleUse || personal.CreatedAt == 0 ||
		general.Label != "" || general.SingleUse || general.ExpiresAt <= general.CreatedAt {
		t.Fatal("incorrect invitation metadata")
	}
	for _, invalid := range []string{strings.Repeat("я", 81), "две\nстроки"} {
		mustStatus(t, apiCall(h, "POST", "/api/invitations", session, map[string]string{"label": invalid}), 400)
	}
	reopened, err := openWorkspace(path, "")
	if err != nil {
		t.Fatal(err)
	}
	for _, item := range activeInvitations(&reopened.data) {
		if item == personal {
			return
		}
	}
	t.Fatal("saved invitation lost its metadata")
}

func TestShortInvitationLanding(t *testing.T) {
	s, err := openWorkspace(filepath.Join(t.TempDir(), "workspace.json"), "")
	if err != nil {
		t.Fatal(err)
	}
	h := newWorkspaceHandler(testConfig(), s, nil)
	legacy := activeInvitations(&s.data)
	if len(legacy) != 1 || legacy[0].Code != testConfig().Password || legacy[0].ShortLink {
		t.Fatal("existing invitation metadata changed")
	}
	owner, session, _ := appLogin(t, h, "Owner", "")
	if err := s.assignOwner(owner.ID, false); err != nil {
		t.Fatal(err)
	}
	var config map[string]string
	if err := json.Unmarshal(apiCall(h, "GET", "/api/config", "", nil).Body.Bytes(), &config); err != nil || config["inviteLinkVersion"] != "2" {
		t.Fatal("missing invitation capability")
	}
	var item invitation
	w := apiCall(h, "POST", "/api/invitations", session, map[string]any{"singleUse": true})
	mustStatus(t, w, 201)
	if err := json.Unmarshal(w.Body.Bytes(), &item); err != nil || !item.ShortLink {
		t.Fatal("missing short link metadata")
	}
	for _, code := range []string{item.Code, newInvitationCode()} {
		for _, method := range []string{"GET", "HEAD"} {
			w := apiCall(h, method, "/"+code, "", nil)
			if w.Code != 303 || w.Header().Get("Location") != "/#/invite/"+code || w.Header().Get("Cache-Control") != "no-store" || w.Header().Get("Referrer-Policy") != "no-referrer" || w.Body.Len() != 0 {
				t.Fatal("invalid short invitation landing response")
			}
		}
	}
	if invitationForCode(&s.data, item.Code) < 0 || len(s.data.Members) != 1 {
		t.Fatal("opening an invitation must not consume it")
	}
	for _, path := range []string{"/too-short", "/nested/" + item.Code, "/" + item.Code + "?x=1", "/" + item.Code + "/", "/api/" + item.Code} {
		mustStatus(t, apiCall(h, "GET", path, "", nil), 404)
	}
	if metricRoute("/"+item.Code) != "other" {
		t.Fatal("invitation code must not appear in metrics")
	}
	mustStatus(t, apiCall(h, "POST", "/api/auth", "", map[string]string{"name": "New", "password": item.Code}), 200)
	mustStatus(t, apiCall(h, "POST", "/api/auth", "", map[string]string{"name": "Other", "password": item.Code}), 401)
}

func TestPersonalInvitationConcurrentMembership(t *testing.T) {
	s, err := openWorkspace(filepath.Join(t.TempDir(), "workspace.json"), "")
	if err != nil {
		t.Fatal(err)
	}
	code := newInvitationCode()
	if err := s.ensureInvitations(code); err != nil {
		t.Fatal(err)
	}
	if err := s.update(func(d *workspaceData) error {
		d.Invitations[0].SingleUse = true
		return nil
	}); err != nil {
		t.Fatal(err)
	}
	start := make(chan struct{})
	joined := make(chan bool, 2)
	for i := 0; i < 2; i++ {
		go func() {
			<-start
			_, _, err := s.login("Test", randomKey(), code)
			joined <- err == nil
		}()
	}
	close(start)
	a, b := <-joined, <-joined
	if a == b || len(s.data.Invitations) != 0 || len(s.data.Members) != 1 {
		t.Fatal("personal invitation must create exactly one membership")
	}
}

func TestInvitationReturnRevokeExpiry(t *testing.T) {
	s, err := openWorkspace(filepath.Join(t.TempDir(), "workspace.json"), "")
	if err != nil {
		t.Fatal(err)
	}
	h := newWorkspaceHandler(testConfig(), s, nil)
	owner, session, _ := appLogin(t, h, "Owner", "")
	if err := s.assignOwner(owner.ID, false); err != nil {
		t.Fatal(err)
	}
	member, _, key := appLogin(t, h, "Existing", "")
	w := apiCall(h, "POST", "/api/invitations", session, map[string]any{"singleUse": true})
	mustStatus(t, w, 201)
	var item invitation
	if err := json.Unmarshal(w.Body.Bytes(), &item); err != nil {
		t.Fatal(err)
	}
	credential := map[string]string{"name": "Existing", "password": item.Code, "profileKey": key}
	mustStatus(t, apiCall(h, "POST", "/api/auth", "", credential), 200)
	if invitationForCode(&s.data, item.Code) < 0 {
		t.Fatal("existing member consumed a personal invitation")
	}
	mustStatus(t, apiCall(h, "POST", "/api/members/"+member.ID+"/moderate", session, map[string]string{"action": "block"}), 200)
	mustStatus(t, apiCall(h, "POST", "/api/profile-session", "", map[string]string{"profileKey": key}), 401)
	mustStatus(t, apiCall(h, "POST", "/api/auth", "", credential), 403)
	if invitationForCode(&s.data, item.Code) < 0 {
		t.Fatal("blocked member consumed a personal invitation")
	}
	mustStatus(t, apiCall(h, "DELETE", "/api/invitations/"+item.ID, session, nil), 200)
	other := map[string]string{"name": "New", "password": item.Code}
	mustStatus(t, apiCall(h, "POST", "/api/auth", "", other), 401)
	w = apiCall(h, "POST", "/api/invitations", session, map[string]any{"singleUse": true, "seconds": 60})
	mustStatus(t, w, 201)
	if err := json.Unmarshal(w.Body.Bytes(), &item); err != nil {
		t.Fatal(err)
	}
	if err := s.update(func(d *workspaceData) error {
		d.Invitations[invitationForCode(d, item.Code)].ExpiresAt = time.Now().Add(-time.Second).UnixMilli()
		return nil
	}); err != nil {
		t.Fatal(err)
	}
	other["password"] = item.Code
	mustStatus(t, apiCall(h, "POST", "/api/auth", "", other), 401)
	if len(s.data.Members) != 2 {
		t.Fatal("return or inactive invitation created unexpected membership")
	}
}
