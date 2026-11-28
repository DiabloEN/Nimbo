package main

import (
	"bytes"
	"encoding/json"
	"io"
	"mime/multipart"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

const maxFileBytes = 20 * mib // Fixture boundary, independent of the production default.

func fileRequest(t *testing.T, h http.Handler, token, name, content, client string) *httptest.ResponseRecorder {
	t.Helper()
	var b bytes.Buffer
	m := multipart.NewWriter(&b)
	p, _ := m.CreateFormFile("file", name)
	_, _ = io.WriteString(p, content)
	_ = m.WriteField("clientId", client)
	_ = m.Close()
	r := httptest.NewRequest("POST", "/api/channels/general/files", &b)
	r.Header.Set("Content-Type", m.FormDataContentType())
	r.Header.Set("Authorization", "Bearer "+token)
	r.Header.Set("Origin", testConfig().Origin)
	w := httptest.NewRecorder()
	h.ServeHTTP(w, r)
	return w
}
func TestFileUploadAuthorizationQuotaAndDeletion(t *testing.T) {
	s, e := openWorkspace(filepath.Join(t.TempDir(), "workspace.json"), "")
	if e != nil {
		t.Fatal(e)
	}
	h := newWorkspaceHandler(testConfig(), s, nil)
	owner, ownerToken, _ := appLogin(t, h, "Owner", "")
	_, token, _ := appLogin(t, h, "Member", "")
	if e = s.assignOwner(owner.ID, false); e != nil {
		t.Fatal(e)
	}
	s.data.Files = map[string]filePolicy{"general": {Enabled: false}}
	endpoint := "/api/channels/general/files"
	mustStatus(t, fileRequest(t, h, token, "a.txt", "hello", randomKey()), 403)
	mustStatus(t, apiCall(h, "PATCH", endpoint, token, filePolicy{Enabled: true}), 403)
	mustStatus(t, apiCall(h, "PATCH", endpoint, ownerToken, filePolicy{Enabled: true}), 200)
	client := randomKey()
	w := fileRequest(t, h, token, "../../unsafe.html", "<script>alert(1)</script>", client)
	mustStatus(t, w, 200)
	var msg chatMessage
	_ = json.Unmarshal(w.Body.Bytes(), &msg)
	if msg.Attachment == nil || msg.Attachment.Name != "unsafe.html" {
		t.Fatalf("bad attachment: %s", w.Body.String())
	}
	w = fileRequest(t, h, token, "a.txt", "retry", client)
	mustStatus(t, w, 200)
	var retry chatMessage
	_ = json.Unmarshal(w.Body.Bytes(), &retry)
	if retry.ID != msg.ID {
		t.Fatal("upload retry duplicated message")
	}
	files, _ := os.ReadDir(filepath.Dir(s.filePath(msg.Attachment.ID)))
	if len(files) != 1 {
		t.Fatal("upload leaked temporary/duplicate files")
	}
	path := "/api/files/" + msg.Attachment.ID
	mustStatus(t, apiCall(h, "GET", path, "", nil), 401)
	w = apiCall(h, "GET", path, token, nil)
	mustStatus(t, w, 200)
	if w.Header().Get("Content-Type") != "application/octet-stream" || !strings.HasPrefix(w.Header().Get("Content-Disposition"), "attachment;") || w.Header().Get("X-Content-Type-Options") != "nosniff" {
		t.Fatal("unsafe download headers")
	}
	s.data.Storage.LimitBytes = 25 * mib
	mustStatus(t, fileRequest(t, h, token, "big.bin", strings.Repeat("a", int(maxFileBytes+1)), randomKey()), 413)
	// The exact advertised boundary is accepted and participates in storage accounting.
	w = fileRequest(t, h, token, "boundary.bin", strings.Repeat("b", int(maxFileBytes)), randomKey())
	mustStatus(t, w, 200)
	var boundary chatMessage
	_ = json.Unmarshal(w.Body.Bytes(), &boundary)
	if boundary.Attachment == nil || boundary.Attachment.Size != maxFileBytes || dataSize(&s.data) < maxFileBytes {
		t.Fatal("20 MiB boundary or storage accounting is incorrect")
	}
	// Simulate a quota just above current use: a rejected upload must not evict history.
	s.mu.Lock()
	s.data.Storage.LimitBytes = (dataSize(&s.data) + 70000) * 10 / 9
	before := len(s.data.Messages["general"])
	s.mu.Unlock()
	mustStatus(t, fileRequest(t, h, token, "quota.bin", strings.Repeat("c", 100000), randomKey()), 507)
	if len(s.data.Messages["general"]) != before {
		t.Fatal("rejected upload removed messages")
	}
	mustStatus(t, apiCall(h, "DELETE", "/api/messages/"+msg.ID+"?channel=general", token, nil), 200)
	mustStatus(t, apiCall(h, "GET", path, token, nil), 404)
	if _, e = os.Stat(s.filePath(msg.Attachment.ID)); !os.IsNotExist(e) {
		t.Fatal("deleted file remains")
	}
}
func TestStorageFileLimitAndLegacyClient(t *testing.T) {
	s, err := openWorkspace(filepath.Join(t.TempDir(), "workspace.json"), "")
	if err != nil {
		t.Fatal(err)
	}
	h := newWorkspaceHandler(testConfig(), s, nil)
	owner, token, _ := appLogin(t, h, "Owner", "")
	if err = s.assignOwner(owner.ID, false); err != nil {
		t.Fatal(err)
	}
	s.data.FilesByDefault = false // Workspace created before global attachment settings.
	if policyForFiles(&s.data, "general").Enabled {
		t.Fatal("legacy channel enabled before the owner saved")
	}
	const quota = 100 * mib
	for _, limit := range []int64{0, 80*mib + 1} {
		mustStatus(t, apiCall(h, "PATCH", "/api/storage", token, map[string]int64{"limitBytes": quota, "maxFileBytes": limit}), 400)
	}
	if s.data.Storage.MaxFileBytes != 0 {
		t.Fatal("invalid settings were persisted")
	}
	mustStatus(t, apiCall(h, "PATCH", "/api/storage", token, map[string]int64{"limitBytes": quota, "maxFileBytes": 80 * mib}), 200)
	if !policyForFiles(&s.data, "general").Enabled {
		t.Fatal("global settings did not enable the channel")
	}
	mustStatus(t, apiCall(h, "PATCH", "/api/storage", token, map[string]int64{"limitBytes": 2 * quota}), 200)
	if s.policyFor(&s.data).MaxFileBytes != 80*mib {
		t.Fatal("quota-only client lost the per-file limit")
	}
}

func TestUploadedFilesRemainPrivateData(t *testing.T) {
	s, e := openWorkspace(filepath.Join(t.TempDir(), "workspace.json"), "")
	if e != nil {
		t.Fatal(e)
	}
	h := newWorkspaceHandler(testConfig(), s, nil)
	owner, token, _ := appLogin(t, h, "Owner", "")
	if e = s.assignOwner(owner.ID, false); e != nil {
		t.Fatal(e)
	}
	mustStatus(t, apiCall(h, "PATCH", "/api/channels/general/files", token, filePolicy{Enabled: true}), 200)
	mustStatus(t, fileRequest(t, h, token, "payload.exe:photo.jpg", "data", randomKey()), 400)
	mustStatus(t, fileRequest(t, h, token, "photo\u202egpj.exe", "data", randomKey()), 400)
	w := fileRequest(t, h, token, "../../payload.html", "<script>fetch('/api/workspace')</script>", randomKey())
	mustStatus(t, w, 200)
	var msg chatMessage
	_ = json.Unmarshal(w.Body.Bytes(), &msg)
	if msg.Attachment == nil {
		t.Fatal("no file")
	}
	path := s.filePath(msg.Attachment.ID)
	if strings.Contains(filepath.Base(path), "payload") || filepath.Ext(path) != "" {
		t.Fatal("original name controls storage path")
	}
	info, e := os.Stat(path)
	if e != nil {
		t.Fatal(e)
	}
	// Windows does not model Unix mode bits; assert the deployment guarantee on Linux.
	if os.PathSeparator == '/' && info.Mode().Perm() != 0600 {
		t.Fatal("attachment permissions are not 0600")
	}
	w = apiCall(h, "GET", "/api/files/"+msg.Attachment.ID, token, nil)
	mustStatus(t, w, 200)
	if w.Header().Get("Content-Type") != "application/octet-stream" ||
		!strings.HasPrefix(w.Header().Get("Content-Disposition"), "attachment;") ||
		w.Header().Get("X-Content-Type-Options") != "nosniff" ||
		!strings.Contains(w.Header().Get("Content-Security-Policy"), "sandbox") {
		t.Fatal("active content can be served inline")
	}
	mustStatus(t, apiCall(h, "GET", "/api/files/"+msg.Attachment.ID, "", nil), 401)
	mustStatus(t, apiCall(h, "GET", "/files/"+msg.Attachment.ID, "", nil), 404)
	if _, e = os.Stat(filepath.Join(filepath.Dir(s.path), "payload.html")); !os.IsNotExist(e) {
		t.Fatal("path escaped file storage")
	}
}
