package main

import (
	"encoding/json"
	"io"
	"mime"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"
)

var fileSlots = make(chan struct{}, 2)

type filePolicy struct {
	Enabled bool `json:"enabled"`
}
type fileAttachment struct {
	ID   string `json:"id"`
	Name string `json:"name"`
	Size int64  `json:"size"`
}

func policyForFiles(d *workspaceData, ch string) filePolicy {
	p, ok := d.Files[ch]
	if !ok {
		p = filePolicy{Enabled: d.FilesByDefault}
	}
	if d.Storage.MaxFileBytes != 0 {
		p = filePolicy{Enabled: true}
	}
	return p
}
func (s *workspaceStore) filePath(id string) string {
	return filepath.Join(filepath.Dir(s.path), "files", id)
}
func messageAttachments(m chatMessage) []fileAttachment {
	if len(m.Attachments) > 0 {
		return m.Attachments
	}
	if m.Attachment != nil {
		return []fileAttachment{*m.Attachment}
	}
	return nil
}
func attachmentsOf(d *workspaceData) map[string]fileAttachment {
	result := map[string]fileAttachment{}
	for _, ms := range d.Messages {
		for _, m := range ms {
			for _, a := range messageAttachments(m) {
				if validKey(a.ID) {
					result[a.ID] = a
				}
			}
		}
	}
	return result
}
func (s *workspaceStore) removeUnusedFiles(before, after *workspaceData) {
	if s.path == "" {
		return
	}
	keep := attachmentsOf(after)
	for id := range attachmentsOf(before) {
		if _, ok := keep[id]; !ok {
			_ = os.Remove(s.filePath(id))
		}
	}
}
func fileAccess(d *workspaceData, actor, ch string, write bool) error {
	m := findMember(d, actor)
	if m == nil || isBlocked(m) {
		return fail(401, "Войдите в Nimbo заново")
	}
	c := findChannel(d, ch)
	if !hasChat(c) || !canViewChannel(d, c, m) {
		return fail(404, "Текстовый канал недоступен")
	}
	if write {
		if err := requireChannelWriter(d, c, actor); err != nil {
			return err
		}
		if m.ChatMutedUntil > time.Now().UnixMilli() {
			return fail(403, "Отправка сообщений временно ограничена")
		}
		if !policyForFiles(d, ch).Enabled {
			return fail(403, "Загрузка файлов отключена владельцем")
		}
	}
	return nil
}

// Check long-running downloads and range streams again on access changes.
// Reads take no workspace lock while the current revision is valid.
type channelStream struct {
	io.ReadSeeker
	store          *workspaceStore
	actor, channel string
	changed        <-chan struct{}
}

func (s *workspaceStore) mediaChangesLocked() <-chan struct{} {
	if s.mediaChanged == nil {
		s.mediaChanged = make(chan struct{})
	}
	return s.mediaChanged
}

func (f *channelStream) Read(b []byte) (int, error) {
	select {
	case <-f.changed:
		f.store.mu.Lock()
		err := fileAccess(&f.store.data, f.actor, f.channel, false)
		if err == nil {
			f.changed = f.store.mediaChangesLocked()
		}
		f.store.mu.Unlock()
		if err != nil {
			return 0, err
		}
	default:
	}
	return f.ReadSeeker.Read(b)
}

func (s *workspaceStore) registerFiles(handle func(string, func(http.ResponseWriter, *http.Request, string))) {
	handle("POST /api/media-cache/sync", s.syncMediaCache)
	handle("GET /api/channels/{id}/files", func(w http.ResponseWriter, r *http.Request, actor string) {
		s.mu.Lock()
		defer s.mu.Unlock()
		if err := fileAccess(&s.data, actor, r.PathValue("id"), false); err != nil {
			report(w, err)
			return
		}
		storage := s.policyFor(&s.data)
		jsonReply(w, 200, map[string]any{"policy": policyForFiles(&s.data, r.PathValue("id")), "maxBytes": storage.MaxFileBytes, "maxBatchBytes": maxUploadBytes(storage.LimitBytes)})
	})
	handle("PATCH /api/channels/{id}/files", func(w http.ResponseWriter, r *http.Request, actor string) {
		var request struct {
			filePolicy
			LegacyScan *bool `json:"scan"`
		}
		if !decodeRequest(w, r, &request) {
			return
		}
		p := request.filePolicy
		err := s.update(func(d *workspaceData) error {
			if err := requireManager(d, actor, true); err != nil {
				return err
			}
			if err := fileAccess(d, actor, r.PathValue("id"), false); err != nil {
				return err
			}
			if !p.Enabled && d.Storage.MaxFileBytes != 0 {
				return fail(409, "Вложениями управляют в общих настройках сервера")
			}
			if p.Enabled && s.path == "" {
				return fail(503, "Файловое хранилище не настроено")
			}
			if d.Files == nil {
				d.Files = map[string]filePolicy{}
			}
			d.Files[r.PathValue("id")] = p
			return nil
		})
		if err != nil {
			report(w, err)
			return
		}
		jsonReply(w, 200, p)
	})
	handle("POST /api/channels/{id}/files", s.uploadFile)
	handle("GET /api/files/{id}", s.downloadFile)
}
func (s *workspaceStore) uploadFile(w http.ResponseWriter, r *http.Request, actor string) {
	select {
	case fileSlots <- struct{}{}:
		defer func() { <-fileSlots }()
	default:
		reject(w, 429, "Сервер уже принимает файлы. Повторите чуть позже.")
		return
	}
	if s.path == "" {
		reject(w, 503, "Файловое хранилище не настроено")
		return
	}
	ch := r.PathValue("id")
	s.mu.Lock()
	err := fileAccess(&s.data, actor, ch, true)
	storage := s.policyFor(&s.data)
	batchLimit := maxUploadBytes(storage.LimitBytes)
	s.mu.Unlock()
	if err != nil {
		report(w, err)
		return
	}
	// Uploads need longer deadlines than ordinary small API requests.
	rc := http.NewResponseController(w)
	_ = rc.SetReadDeadline(time.Now().Add(time.Hour))
	_ = rc.SetWriteDeadline(time.Now().Add(time.Hour + 5*time.Minute))
	r.Body = http.MaxBytesReader(w, r.Body, batchLimit+256*1024)
	reader, e := r.MultipartReader()
	if e != nil {
		reject(w, 400, "Нужна загрузка файла")
		return
	}
	if e = os.MkdirAll(filepath.Dir(s.filePath("placeholder")), 0700); e != nil {
		report(w, e)
		return
	}
	// Temporary files are private and unpublished until every file passes validation.
	type pendingFile struct {
		path       string
		attachment fileAttachment
	}
	var pending []pendingFile
	committed := false
	defer func() {
		if !committed {
			for _, f := range pending {
				_ = os.Remove(f.path)
			}
		}
	}()
	var text, clientID, replyTo string
	var mentions []chatMention
	var format string
	var size int64
	seen := map[string]bool{}
	for {
		part, e := reader.NextPart()
		if e == io.EOF {
			break
		}
		if e != nil {
			reject(w, 413, "Не удалось прочитать файл. Проверьте размер вложений.")
			return
		}
		name := part.FormName()
		if seen[name] && name != "file" {
			reject(w, 400, "Повторное поле загрузки")
			return
		}
		seen[name] = true
		switch name {
		case "file":
			if len(pending) >= 10 {
				reject(w, 400, "Можно прикрепить до 10 файлов к сообщению")
				return
			}
			filename := filepath.Base(strings.ReplaceAll(part.FileName(), "\\", "/"))
			if !validLabel(filename, 180) || filename == "." || filename == ".." || strings.IndexFunc(filename, func(r rune) bool { return r == ':' || unicode.Is(unicode.Cf, r) }) >= 0 {
				reject(w, 400, "Некорректное имя файла")
				return
			}
			temp, err := os.CreateTemp(filepath.Dir(s.filePath("placeholder")), ".upload-*")
			if err != nil {
				report(w, err)
				return
			}
			pending = append(pending, pendingFile{path: temp.Name(), attachment: fileAttachment{ID: randomKey(), Name: filename}})
			limit := min(storage.MaxFileBytes, batchLimit-size)
			n, copyErr := copyUpload(temp, io.LimitReader(part, limit+1))
			syncErr := temp.Sync()
			closeErr := temp.Close()
			if copyErr != nil {
				report(w, copyErr)
				return
			}
			if n == 0 || n > limit {
				reject(w, 413, "Пустой файл или превышен лимит вложений сервера")
				return
			}
			if syncErr != nil {
				report(w, syncErr)
				return
			}
			if closeErr != nil {
				report(w, closeErr)
				return
			}
			pending[len(pending)-1].attachment.Size = n
			size += n
		case "text", "clientId", "replyTo", "mentions", "format":
			limit := int64(32000)
			if name == "format" {
				limit = 16000
			} else if name != "text" && name != "mentions" {
				limit = 256
			}
			b, e := io.ReadAll(io.LimitReader(part, limit+1))
			if e != nil || int64(len(b)) > limit {
				reject(w, 400, "Слишком длинное поле")
				return
			}
			switch name {
			case "mentions":
				if json.Unmarshal(b, &mentions) != nil {
					reject(w, 400, "Некорректные упоминания")
					return
				}
			case "text":
				text = string(b)
			case "format":
				format = string(b)
			case "clientId":
				clientID = string(b)
			case "replyTo":
				replyTo = string(b)
			}
		default:
			reject(w, 400, "Неизвестное поле загрузки")
			return
		}
		part.Close()
	}
	if len(pending) == 0 || !validKey(clientID) || !utf8.ValidString(text) || utf8.RuneCountInString(text) > 8000 || strings.IndexFunc(text, func(r rune) bool { return unicode.IsControl(r) && r != '\n' && r != '\t' }) >= 0 {
		reject(w, 400, "Некорректное сообщение с файлом")
		return
	}
	format, formatErr := messageFormat(text, format, 0)
	if formatErr != nil {
		report(w, formatErr)
		return
	}
	attachments := make([]fileAttachment, 0, len(pending))
	for i := range pending {
		f := &pending[i]
		destination := s.filePath(f.attachment.ID)
		if e = os.Rename(f.path, destination); e != nil {
			report(w, e)
			return
		}
		f.path = destination
		attachments = append(attachments, f.attachment)
	}
	var result chatMessage
	e = s.update(func(d *workspaceData) error {
		if err := fileAccess(d, actor, ch, true); err != nil {
			return err
		}
		for _, m := range d.Messages[ch] {
			if m.AuthorID == actor && m.ClientID == clientID {
				result = withReply(m, d.Messages[ch])
				return nil
			}
		}
		if replyTo != "" {
			found := false
			for _, m := range d.Messages[ch] {
				if m.ID == replyTo {
					found = true
					break
				}
			}
			if !found {
				return fail(400, "Сообщение для ответа недоступно")
			}
		}
		current := s.policyFor(d)
		for _, a := range attachments {
			if a.Size > current.MaxFileBytes || size > maxUploadBytes(current.LimitBytes) {
				return fail(413, "Лимит вложений изменился")
			}
		}
		// Do not silently evict history to make room for an upload.
		if dataSize(d)+size+65536 > s.policyFor(d).LimitBytes*9/10 {
			return fail(507, "Недостаточно места для файла. Владелец может освободить хранилище.")
		}
		if free, _, err := diskSpace(filepath.Dir(s.path)); err == nil && free < uint64(64*mib+metadataSize(d)+65536) {
			return fail(507, "На диске мало свободного места")
		}
		result = chatMessage{ID: randomKey(), AuthorID: actor, Name: findMember(d, actor).Name, Text: text, ClientID: clientID, CreatedAt: time.Now().UnixMilli(), ReplyTo: replyTo}
		if len(attachments) == 1 {
			result.Attachment = &attachments[0]
		} else {
			result.Attachments = attachments
		}
		resolved, recipients, err := resolveMentions(d, actor, text, mentions)
		if err != nil {
			return err
		}
		result.Format = format
		result.Mentions = resolved
		result.MentionUnread = replyRecipients(d, d.Messages[ch], actor, replyTo, recipients)
		d.Messages[ch] = append(d.Messages[ch], result)
		result = withReply(result, d.Messages[ch])
		return nil
	})
	if e != nil {
		report(w, e)
		return
	}
	stored := messageAttachments(result)
	committed = len(stored) > 0 && stored[0].ID == attachments[0].ID
	jsonReply(w, 200, result)
}
func (s *workspaceStore) downloadFile(w http.ResponseWriter, r *http.Request, actor string) {
	id := r.PathValue("id")
	if !validKey(id) {
		reject(w, 404, "Файл недоступен")
		return
	}
	s.mu.Lock()
	var found *fileAttachment
	var room string
	for ch, ms := range s.data.Messages {
		if fileAccess(&s.data, actor, ch, false) != nil {
			continue
		}
		for _, m := range ms {
			for _, a := range messageAttachments(m) {
				if a.ID == id {
					value := a
					found = &value
					room = ch
					break
				}
			}
		}
	}
	if found == nil {
		s.mu.Unlock()
		reject(w, 404, "Файл недоступен")
		return
	}
	f, err := os.Open(s.filePath(id))
	stream := &channelStream{f, s, actor, room, s.mediaChangesLocked()}
	s.mu.Unlock()
	if err != nil {
		reject(w, 404, "Файл недоступен")
		return
	}
	defer f.Close()
	w.Header().Set("Content-Type", "application/octet-stream")
	w.Header().Set("Content-Disposition", mime.FormatMediaType("attachment", map[string]string{"filename": found.Name}))
	w.Header().Set("X-Content-Type-Options", "nosniff")
	w.Header().Set("Content-Security-Policy", "sandbox; default-src 'none'")
	w.Header().Set("Cache-Control", "private, no-store")
	_ = http.NewResponseController(w).SetWriteDeadline(time.Now().Add(time.Hour))
	http.ServeContent(w, r, found.Name, time.Time{}, stream)
}

// Keep disk space for metadata while the two upload slots write temporary files.
func copyUpload(dst *os.File, src io.Reader) (int64, error) {
	const chunk = 8 * mib
	var total int64
	for {
		free, _, err := diskSpace(filepath.Dir(dst.Name()))
		if err != nil {
			return total, err
		}
		if free < uint64(64*mib+2*chunk) {
			return total, fail(507, "На диске мало свободного места")
		}
		n, err := io.CopyN(dst, src, chunk)
		total += n
		if err == io.EOF {
			return total, nil
		}
		if err != nil {
			return total, err
		}
	}
}
