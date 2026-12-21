package main

import (
	"encoding/json"
	"path/filepath"
	"testing"
)

func TestRoleNicknameColors(t *testing.T) {
	s, err := openWorkspace(filepath.Join(t.TempDir(), "workspace.json"), "")
	if err != nil {
		t.Fatal(err)
	}
	h := newWorkspaceHandler(testConfig(), s, nil)
	owner, ot, _ := appLogin(t, h, "Owner", "")
	admin, at, _ := appLogin(t, h, "Admin", "")
	person, pt, _ := appLogin(t, h, "Person", "")
	if err := s.update(func(d *workspaceData) error {
		findMember(d, owner.ID).Role = "owner"
		findMember(d, admin.ID).Role = "admin"
		return nil
	}); err != nil {
		t.Fatal(err)
	}
	check := func(token string, expected map[string]string) {
		t.Helper()
		r := apiCall(h, "GET", "/api/workspace", token, nil)
		mustStatus(t, r, 200)
		var data struct{ Members []member }
		if err := json.Unmarshal(r.Body.Bytes(), &data); err != nil {
			t.Fatal(err)
		}
		for id, color := range expected {
			m := findMember(&workspaceData{Members: data.Members}, id)
			if m == nil || m.NicknameColor != color {
				t.Fatalf("expected nickname color %q for member %s, got %v", color, id, m)
			}
		}
	}
	patch := func(token, id string, payload map[string]any, status int) {
		t.Helper()
		mustStatus(t, apiCall(h, "PATCH", "/api/roles/"+id, token, payload), status)
	}
	create := func(name, color string) string {
		t.Helper()
		r := apiCall(h, "POST", "/api/roles", ot, map[string]any{"name": name, "color": color})
		mustStatus(t, r, 200)
		var role workspaceRole
		if err := json.Unmarshal(r.Body.Bytes(), &role); err != nil {
			t.Fatal(err)
		}
		return role.ID
	}
	assign := func(target string, ids ...string) {
		t.Helper()
		mustStatus(t, apiCall(h, "PUT", "/api/members/"+target+"/roles", ot, map[string]any{"roleIds": ids}), 200)
	}
	check(pt, map[string]string{owner.ID: "", admin.ID: "", person.ID: ""})
	patch(ot, "owner", map[string]any{"name": "Owner", "color": "#FFD070"}, 200)
	patch(ot, "member", map[string]any{"name": "Member", "color": "#e0e0e0"}, 200)
	patch(ot, "admin", map[string]any{"name": "Admin", "permissions": allPermissions, "color": "#87CEEB"}, 200)
	first := create("First", "#aaffaa")
	second := create("Second", "#ffaadd")
	assign(person.ID, second, first)
	assign(admin.ID, first, "admin")
	expected := map[string]string{owner.ID: "#ffd070", admin.ID: "#87ceeb", person.ID: "#aaffaa"}
	check(pt, expected)
	check(ot, expected)
	patch(ot, "owner", map[string]any{"name": "Renamed owner"}, 200)
	patch(ot, first, map[string]any{"name": "Renamed first"}, 200)
	patch(at, "owner", map[string]any{"name": "Owner", "color": "#ffffff"}, 403)
	patch(pt, "member", map[string]any{"name": "Member", "color": "#ffffff"}, 403)
	for _, invalid := range []string{"#000000", "#303030", "#ff0000", "#abcd", "#ffffff;", "ffffff", "#-fffff"} {
		patch(ot, first, map[string]any{"name": "First", "color": invalid}, 400)
	}
	check(pt, expected)
	patch(ot, first, map[string]any{"name": "First", "color": ""}, 200)
	patch(ot, "admin", map[string]any{"name": "Admin", "permissions": allPermissions, "color": ""}, 200)
	check(pt, map[string]string{owner.ID: "#ffd070", admin.ID: "#e0e0e0", person.ID: "#ffaadd"})
	mustStatus(t, apiCall(h, "DELETE", "/api/roles/"+second, ot, nil), 200)
	check(pt, map[string]string{person.ID: "#e0e0e0"})
	assign(person.ID)
	patch(ot, "member", map[string]any{"name": "Member", "color": ""}, 200)
	check(pt, map[string]string{person.ID: "", admin.ID: "", owner.ID: "#ffd070"})
	loaded, err := openWorkspace(s.path, "")
	if err != nil {
		t.Fatal(err)
	}
	if got := nicknameColor(rolesFor(&loaded.data), findMember(&loaded.data, owner.ID)); got != "#ffd070" {
		t.Fatalf("persisted owner color = %q", got)
	}
}
