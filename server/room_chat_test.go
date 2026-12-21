package main

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"sync/atomic"
	"testing"
)

func TestMixedSectionsAndRoomChat(t *testing.T) {
	store, err := openWorkspace(filepath.Join(t.TempDir(), "workspace.json"), "")
	if err != nil {
		t.Fatal(err)
	}
	h := newWorkspaceHandler(testConfig(), store, nil)
	owner, ot, _ := appLogin(t, h, "Owner", "")
	_, mt, _ := appLogin(t, h, "Member", "")
	if err := store.assignOwner(owner.ID, false); err != nil {
		t.Fatal(err)
	}

	workspace := func() struct {
		VoiceChat       bool
		Sections        []channelSection
		ChannelSections map[string]string
		ChatActivity    map[string]chatActivity
		Notifications   []mentionNotice
	} {
		var state struct {
			VoiceChat       bool
			Sections        []channelSection
			ChannelSections map[string]string
			ChatActivity    map[string]chatActivity
			Notifications   []mentionNotice
		}
		response := apiCall(h, "GET", "/api/workspace", mt, nil)
		mustStatus(t, response, 200)
		if err := json.Unmarshal(response.Body.Bytes(), &state); err != nil {
			t.Fatal(err)
		}
		return state
	}
	state := workspace()
	if !state.VoiceChat || state.ChannelSections["lounge"] != "voice" || state.ChannelSections["general"] != "text" {
		t.Fatal("legacy assignments or feature flag lost")
	}
	mustStatus(t, apiCall(h, "POST", "/api/sections", mt, map[string]string{"name": "Mixed"}), 403)
	mustStatus(t, apiCall(h, "POST", "/api/sections", ot, map[string]string{"name": "Mixed"}), 200)
	state = workspace()
	section := state.Sections[len(state.Sections)-1].ID
	mustStatus(t, apiCall(h, "PATCH", "/api/sections/"+section, ot, map[string]string{}), 400)
	mustStatus(t, apiCall(h, "PATCH", "/api/sections/"+section, ot, map[string]string{"name": "   "}), 200)
	state = workspace()
	if state.Sections[len(state.Sections)-1].Name != "" {
		t.Fatal("section heading was not cleared")
	}
	mustStatus(t, apiCall(h, "PATCH", "/api/sections/"+section, ot, map[string]string{"name": "Renamed"}), 200)
	mustStatus(t, apiCall(h, "PATCH", "/api/channels/lounge", ot, map[string]string{"name": "Lounge", "section": section}), 200)
	response := apiCall(h, "POST", "/api/channels", ot, map[string]string{"name": "Notes", "section": section})
	mustStatus(t, response, 200)
	var notes channel
	if err := json.Unmarshal(response.Body.Bytes(), &notes); err != nil || notes.Kind != "text" {
		t.Fatal("default channel kind", err)
	}
	state = workspace()
	if state.ChannelSections["lounge"] != section || state.ChannelSections[notes.ID] != section {
		t.Fatal("mixed assignment failed")
	}
	mustStatus(t, apiCall(h, "PATCH", "/api/channel-order", ot, map[string]any{"sections": []string{section, "text", "voice"}, "channels": []string{notes.ID, "lounge", "test", "general"}}), 200)
	mustStatus(t, apiCall(h, "DELETE", "/api/sections/"+section, ot, nil), 409)

	body := map[string]any{"channel": "lounge", "text": "@everyone", "clientId": randomKey(), "mentions": []chatMention{{Kind: "everyone", ID: "everyone", Start: 0, End: 9}}}
	response = apiCall(h, "POST", "/api/messages", ot, body)
	mustStatus(t, response, 200)
	var first chatMessage
	if err := json.Unmarshal(response.Body.Bytes(), &first); err != nil {
		t.Fatal(err)
	}
	state = workspace()
	if state.ChatActivity["lounge"].ID != first.ID || len(state.Notifications) != 1 || state.Notifications[0].Channel != "lounge" {
		t.Fatal("voice channel activity or mention omitted")
	}
	mustStatus(t, apiCall(h, "POST", "/api/mentions/read", mt, map[string]any{"ids": []string{first.ID}}), 200)
	mustStatus(t, apiCall(h, "PUT", "/api/messages/"+first.ID+"/reactions", mt, map[string]any{"channel": "lounge", "emoji": "👍", "active": true}), 200)
	mustStatus(t, apiCall(h, "PATCH", "/api/messages/"+first.ID, ot, map[string]any{"channel": "lounge", "text": "edited", "previousText": "@everyone"}), 200)
	mustStatus(t, apiCall(h, "POST", "/api/messages", mt, map[string]any{"channel": "lounge", "text": "reply", "clientId": randomKey(), "replyTo": first.ID}), 200)
	mustStatus(t, apiCall(h, "PATCH", "/api/channels/lounge/files", ot, filePolicy{Enabled: true}), 200)
	response = batchFileRequest(t, h, mt, randomKey(), []string{"voice file"}, "lounge")
	mustStatus(t, response, 200)
	var upload chatMessage
	if err := json.Unmarshal(response.Body.Bytes(), &upload); err != nil || len(messageAttachments(upload)) != 1 {
		t.Fatal("attachment missing", err)
	}
	file := messageAttachments(upload)[0].ID
	mustStatus(t, apiCall(h, "GET", "/api/files/"+file, mt, nil), 200)

	mustStatus(t, apiCall(h, "PATCH", "/api/channels/lounge", ot, map[string]any{"name": "Lounge", "posting": channelPostingPolicy{Mode: "roles", RoleIDs: []string{}}}), 200)
	mustStatus(t, apiCall(h, "POST", "/api/messages", mt, map[string]any{"channel": "lounge", "text": "blocked", "clientId": randomKey()}), 403)
	mustStatus(t, batchFileRequest(t, h, mt, randomKey(), []string{"blocked"}, "lounge"), 403)
	mustStatus(t, apiCall(h, "PATCH", "/api/channels/lounge", ot, map[string]string{"name": "Lounge", "kind": "text"}), 200)
	saved, err := openWorkspace(store.path, "")
	if err != nil {
		t.Fatal(err)
	}
	if ch := findChannel(&saved.data, "lounge"); ch.Kind != "text" || ch.Posting == nil || saved.data.ChannelSections[ch.ID] != section || saved.data.ChannelSections[notes.ID] != section {
		t.Fatal("conversion changed channel data")
	}
	if rows := saved.data.Messages["lounge"]; len(rows) != 3 || rows[0].Text != "edited" || len(rows[0].Reactions["👍"]) != 1 || rows[1].ReplyTo != first.ID || len(messageAttachments(rows[2])) != 1 || messageAttachments(rows[2])[0].ID != file {
		t.Fatal("conversion changed history")
	}
	if saved.data.SectionOrder[0] != section || saved.data.Channels[0].ID != notes.ID {
		t.Fatal("ordering lost")
	}
	h = newWorkspaceHandler(testConfig(), saved, nil)
	mustStatus(t, apiCall(h, "GET", "/api/messages?channel=lounge&paged=1", mt, nil), 200)
	mustStatus(t, apiCall(h, "PATCH", "/api/channels/lounge", ot, map[string]string{"name": "Lounge", "kind": "voice"}), 200)
	mustStatus(t, apiCall(h, "DELETE", "/api/channels/lounge", ot, nil), 200)
	mustStatus(t, apiCall(h, "GET", "/api/messages?channel=lounge", mt, nil), 404)
	mustStatus(t, apiCall(h, "GET", "/api/files/"+file, mt, nil), 404)
	if _, err := os.Stat(saved.filePath(file)); !os.IsNotExist(err) {
		t.Fatal("channel deletion retained attachment", err)
	}
}

func TestOccupiedVoiceCannotLoseVoice(t *testing.T) {
	store, _ := openWorkspace("", "")
	var occupied atomic.Bool
	var unavailable atomic.Bool
	occupied.Store(true)
	media := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if unavailable.Load() {
			w.WriteHeader(500)
			return
		}
		switch r.URL.Path {
		case "/twirp/livekit.RoomService/ListRooms":
			jsonReply(w, 200, map[string]any{"rooms": []map[string]string{{"name": "lounge"}}})
		case "/twirp/livekit.RoomService/ListParticipants":
			people := []voicePerson{}
			if occupied.Load() {
				people = append(people, voicePerson{Identity: "participant"})
			}
			jsonReply(w, 200, map[string]any{"participants": people})
		default:
			t.Errorf("unexpected media call: %s", r.URL.Path)
			w.WriteHeader(500)
		}
	}))
	defer media.Close()
	p := newPresence(testConfig(), store, media.URL)
	h := newWorkspaceHandler(testConfig(), store, p)
	owner, ot, _ := appLogin(t, h, "Owner", "")
	if err := store.assignOwner(owner.ID, false); err != nil {
		t.Fatal(err)
	}
	patch := map[string]string{"name": "Lounge", "kind": "text"}
	mustStatus(t, apiCall(h, "PATCH", "/api/channels/lounge", ot, patch), 409)
	if !store.voiceAllowed("lounge") {
		t.Fatal("occupied voice disabled")
	}
	occupied.Store(false)
	unavailable.Store(true)
	mustStatus(t, apiCall(h, "PATCH", "/api/channels/lounge", ot, patch), 503)
	if !store.voiceAllowed("lounge") {
		t.Fatal("unverified voice disabled")
	}
	unavailable.Store(false)
	mustStatus(t, apiCall(h, "PATCH", "/api/channels/lounge", ot, patch), 200)
	if store.voiceAllowed("lounge") {
		t.Fatal("empty voice still allowed")
	}
}
