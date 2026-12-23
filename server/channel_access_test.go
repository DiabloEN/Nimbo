package main

import (
	"context"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"slices"
	"strings"
	"testing"
	"time"
)

func TestChannelVisibilityPolicies(t *testing.T) {
	s, err := openWorkspace(filepath.Join(t.TempDir(), "workspace.json"), "")
	if err != nil {
		t.Fatal(err)
	}
	h := newWorkspaceHandler(testConfig(), s, nil)
	owner, ot, _ := appLogin(t, h, "Owner", "")
	guest, gt, _ := appLogin(t, h, "Guest", "")
	admin, at, _ := appLogin(t, h, "Admin", "")
	if err := s.assignOwner(owner.ID, false); err != nil {
		t.Fatal(err)
	}
	roles := func(target string, ids ...string) {
		t.Helper()
		mustStatus(t, apiCall(h, "PUT", "/api/members/"+target+"/roles", ot, map[string]any{"roleIds": ids}), 200)
	}
	roles(admin.ID, "admin")
	read := func(token string, want int) {
		t.Helper()
		mustStatus(t, apiCall(h, "GET", "/api/messages?channel=general", token, nil), want)
	}
	const path = "/api/channels/general"
	read(gt, 200)
	for _, invalid := range [][]string{{"admin", "admin"}, {"unknown"}} {
		mustStatus(t, apiCall(h, "PATCH", path, ot, map[string]any{"viewRoleIds": invalid}), 400)
	}
	policy := map[string]any{"viewRoleIds": []string{"moderator"}, "posting": channelPostingPolicy{Mode: "roles", RoleIDs: []string{"admin"}}}
	mustStatus(t, apiCall(h, "PATCH", path, gt, policy), 403)
	mustStatus(t, apiCall(h, "PATCH", path, at, policy), 200)
	read(ot, 200)
	read(gt, 404)
	read(at, 404)
	mustStatus(t, apiCall(h, "PATCH", path, at, map[string]any{"viewRoleIds": []string{}}), 404)
	mustStatus(t, apiCall(h, "DELETE", path, at, nil), 404)
	mustStatus(t, apiCall(h, "PATCH", path, ot, map[string]string{"name": "New name"}), 200)
	read(gt, 404)
	order := map[string]any{"sections": []string{"voice", "text"}, "channels": []string{"test", "lounge"}}
	mustStatus(t, apiCall(h, "PATCH", "/api/channel-order", at, order), 200)
	if s.data.Channels[2].ID != "general" {
		t.Fatal("hidden channel displaced")
	}
	roles(guest.ID, "moderator")
	read(gt, 200)
	post := map[string]any{"channel": "general", "clientId": randomKey(), "text": "news"}
	mustStatus(t, apiCall(h, "POST", "/api/messages", gt, post), 403)
	mustStatus(t, apiCall(h, "POST", "/api/messages", at, post), 404)
	roles(guest.ID, "moderator", "admin")
	mustStatus(t, apiCall(h, "POST", "/api/messages", gt, post), 200)
	mustStatus(t, apiCall(h, "DELETE", "/api/roles/moderator", ot, nil), 200)
	read(gt, 404)
	read(ot, 200)
	restored, err := openWorkspace(s.path, "")
	if err != nil {
		t.Fatal(err)
	}
	ch := findChannel(&restored.data, "general")
	if !slices.Equal(ch.ViewRoleIDs, []string{"owner"}) || ch.Posting == nil {
		t.Fatal("lost restrictions after deleting last role")
	}
	mustStatus(t, apiCall(h, "PATCH", path, ot, map[string]any{"viewRoleIds": []string{}}), 200)
	read(gt, 200)
	roles(guest.ID)
	mustStatus(t, apiCall(h, "POST", "/api/messages", gt, post), 403)
	created := apiCall(h, "POST", "/api/channels", ot, map[string]any{"name": "New voice", "kind": "voice", "viewRoleIds": []string{"member"}})
	mustStatus(t, created, 200)
	var room channel
	if err := json.Unmarshal(created.Body.Bytes(), &room); err != nil {
		t.Fatal(err)
	}
	mustStatus(t, apiCall(h, "GET", "/api/messages?channel="+room.ID, gt, nil), 200)
	mustStatus(t, apiCall(h, "GET", "/api/messages?channel="+room.ID, at, nil), 404)
}

func TestChannelVisibilityFilesAndChatRevocation(t *testing.T) {
	s, err := openWorkspace(filepath.Join(t.TempDir(), "workspace.json"), "")
	if err != nil {
		t.Fatal(err)
	}
	h := newWorkspaceHandler(testConfig(), s, nil)
	owner, ot, _ := appLogin(t, h, "Owner", "")
	if err := s.assignOwner(owner.ID, false); err != nil {
		t.Fatal(err)
	}
	login := apiCall(h, "POST", "/api/auth", "", map[string]string{"name": "Reader", "password": testConfig().Password})
	mustStatus(t, login, 200)
	var auth struct {
		Member  member
		Session string
	}
	if err := json.Unmarshal(login.Body.Bytes(), &auth); err != nil {
		t.Fatal(err)
	}
	gt := auth.Session
	up := fileRequest(t, h, gt, "file.txt", "123456789", randomKey())
	mustStatus(t, up, 200)
	var msg chatMessage
	if err := json.Unmarshal(up.Body.Bytes(), &msg); err != nil {
		t.Fatal(err)
	}
	fileID := msg.Attachment.ID
	downloadPath := "/api/files/" + fileID + "/download"
	issued := apiCall(h, "POST", downloadPath, gt, nil)
	mustStatus(t, issued, 200)
	var issuedToken struct{ Ticket string }
	if err := json.Unmarshal(issued.Body.Bytes(), &issuedToken); err != nil {
		t.Fatal(err)
	}
	media := func() *httptest.ResponseRecorder {
		r := httptest.NewRequest("GET", "/api/session/media/"+fileID+"?download=1", nil)
		r.AddCookie(login.Result().Cookies()[0])
		r.Header.Set("Range", "bytes=0-3")
		w := httptest.NewRecorder()
		h.ServeHTTP(w, r)
		return w
	}
	mustStatus(t, media(), 206)
	stream := &channelStream{strings.NewReader("abc"), s, auth.Member.ID, "general", s.mediaChangesLocked()}
	if _, err := stream.Read(make([]byte, 1)); err != nil {
		t.Fatal(err)
	}
	cache := func() string {
		r := apiCall(h, "POST", "/api/media-cache/sync", gt, map[string]any{"ids": []string{fileID}})
		mustStatus(t, r, 200)
		return r.Body.String()
	}
	if strings.Contains(cache(), fileID) {
		t.Fatal("allowed file missing")
	}
	before := s.mediaRevision
	mustStatus(t, apiCall(h, "PATCH", "/api/channels/general", ot, map[string]any{"viewRoleIds": []string{"owner"}}), 200)
	if _, err := stream.Read(make([]byte, 1)); err == nil {
		t.Fatal("active stream not stopped")
	}
	if !strings.Contains(cache(), fileID) || before == s.mediaRevision {
		t.Fatal("cache revocation missing")
	}
	mustStatus(t, media(), 404)
	mustStatus(t, fileRequest(t, h, gt, "other.txt", "123", randomKey()), 404)
	for _, test := range []struct {
		method, path string
		body         any
	}{
		{"GET", "/api/files/" + fileID, nil},
		{"POST", downloadPath, nil},
		{"GET", "/api/download/" + issuedToken.Ticket, nil},
		{"GET", "/api/channels/general/files", nil},
		{"GET", "/api/messages?channel=general&paged=1", nil},
		{"GET", "/api/link-preview?channel=general&message=" + msg.ID + "&url=https://example.org/", nil},
		{"PUT", "/api/messages/" + msg.ID + "/reactions", map[string]any{"channel": "general", "emoji": "👍", "active": true}},
		{"PATCH", "/api/messages/" + msg.ID, map[string]string{"channel": "general", "text": "changed"}},
		{"DELETE", "/api/messages/" + msg.ID + "?channel=general", nil},
	} {
		mustStatus(t, apiCall(h, test.method, test.path, gt, test.body), 404)
	}
	mustStatus(t, apiCall(h, "GET", "/api/files/"+fileID, ot, nil), 200)
}

func TestChannelVisibilityVoiceRevocation(t *testing.T) {
	s, err := openWorkspace("", "")
	if err != nil {
		t.Fatal(err)
	}
	const room = "lounge"
	var guestIdentity, ownerIdentity string
	removed := make(chan string, 8)
	media := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/twirp/livekit.RoomService/ListRooms":
			jsonReply(w, 200, map[string]any{"rooms": []map[string]string{{"name": room, "sid": "private-sid"}, {"name": musicRoomPrefix + room}, {"name": "other-service"}}})
		case "/twirp/livekit.RoomService/ListParticipants":
			jsonReply(w, 200, map[string]any{"participants": []voicePerson{{Identity: guestIdentity}, {Identity: ownerIdentity}}})
		case "/twirp/livekit.RoomService/RemoveParticipant":
			var req struct{ Room, Identity string }
			if err := json.NewDecoder(r.Body).Decode(&req); err != nil || req.Identity != guestIdentity {
				t.Error("wrong removal target")
			}
			removed <- req.Room
			jsonReply(w, 200, map[string]any{})
		default:
			t.Errorf("unexpected method %s", r.URL.Path)
			http.NotFound(w, r)
		}
	}))
	defer media.Close()
	p := newPresence(testConfig(), s, media.URL)
	h := newWorkspaceHandler(testConfig(), s, p)
	owner, ot, _ := appLogin(t, h, "Owner", "")
	guest, gt, _ := appLogin(t, h, "Guest", "")
	if err := s.assignOwner(owner.ID, false); err != nil {
		t.Fatal(err)
	}
	guestIdentity, ownerIdentity = guest.ID+".one", owner.ID+".one"
	set := func(ids []string) {
		t.Helper()
		mustStatus(t, apiCall(h, "PUT", "/api/members/"+guest.ID+"/roles", ot, map[string]any{"roleIds": ids}), 200)
	}
	set([]string{"moderator"})
	mustStatus(t, apiCall(h, "PATCH", "/api/channels/"+room, ot, map[string]any{"viewRoleIds": []string{"moderator"}}), 200)
	message := map[string]any{"channel": room, "clientId": randomKey(), "text": "@everyone secret", "mentions": []chatMention{{Kind: "everyone", ID: "everyone", End: 9}}}
	mustStatus(t, apiCall(h, "POST", "/api/messages", ot, message), 200)
	join := map[string]string{"room": room, "name": "Guest"}
	music := map[string]string{"room": room, "name": "Guest", "identity": guestIdentity}
	mustStatus(t, apiCall(h, "POST", "/api/join", gt, join), 200)
	mustStatus(t, apiCall(h, "POST", "/api/voice-music", gt, music), 200)
	if err := p.poll(context.Background()); err != nil {
		t.Fatal(err)
	}
	workspace := func(visible bool) {
		t.Helper()
		r := apiCall(h, "GET", "/api/workspace", gt, nil)
		mustStatus(t, r, 200)
		if !strings.Contains(r.Body.String(), `"channelVisibility":true`) {
			t.Fatal("missing capability")
		}
		for _, key := range []string{`"lounge"`, "private-sid", "secret", "Гостиная"} {
			if strings.Contains(r.Body.String(), key) != visible {
				t.Fatalf("workspace visibility mismatch for %s", key)
			}
		}
	}
	workspace(true)
	if !voiceMoveAllowed(&s.data, owner.ID, guest.ID, "test", room) {
		t.Fatal("permitted move rejected")
	}
	p.controls = map[string]*voiceControl{guestIdentity: {Room: "test", Until: time.Now().Add(time.Minute), Move: &voiceMove{ID: "pending", Room: room, Actor: owner.ID, Until: time.Now().Add(time.Minute)}}}
	select {
	case <-s.accessChanged:
	default:
	}
	set([]string{})
	select {
	case <-s.accessChanged:
	default:
		t.Fatal("no immediate presence refresh requested")
	}
	workspace(false)
	mustStatus(t, apiCall(h, "GET", "/api/messages?channel=lounge", gt, nil), 404)
	mustStatus(t, apiCall(h, "POST", "/api/join", gt, join), 403)
	mustStatus(t, apiCall(h, "POST", "/api/voice-music", gt, music), 403)
	for _, path := range []string{"voice-control", "voice-state", "voice-watch"} {
		mustStatus(t, apiCall(h, "POST", "/api/"+path, gt, map[string]string{"identity": guestIdentity, "room": room, "state": "active"}), 400)
	}
	mustStatus(t, apiCall(h, "POST", "/api/voice-move", ot, map[string]string{"identity": guestIdentity, "from": "test", "to": room}), 403)
	mustStatus(t, apiCall(h, "POST", "/api/voice-move/join", gt, map[string]string{"identity": guestIdentity, "moveId": "pending"}), 409)
	for range 2 {
		if err := p.poll(context.Background()); err != nil {
			t.Fatal(err)
		}
		if len(removed) != 2 || <-removed != room || <-removed != musicRoomPrefix+room {
			t.Fatal("missing voice or music removal")
		}
		if people := p.rooms[room].People; len(people) != 1 || people[0].Identity != ownerIdentity {
			t.Fatal("stale roster")
		}
	}
	set([]string{"moderator"})
	workspace(true)
	mustStatus(t, apiCall(h, "POST", "/api/join", gt, join), 200)
}
