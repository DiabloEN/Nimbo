package main

import (
	"net/http"
	"strings"
)

type channelSection struct {
	ID   string `json:"id"`
	Name string `json:"name"`
	Kind string `json:"kind"`
}

func sectionsFor(d *workspaceData) []channelSection {
	if len(d.Sections) > 0 {
		return d.Sections
	}
	return []channelSection{{"voice", "Голосовые", "voice"}, {"text", "Текстовые", "text"}}
}

// Keep the historical fallback for pre-section data and a stable explicit assignment thereafter.
func defaultSection(d *workspaceData, kind string) string {
	sections := sectionsFor(d)
	for _, s := range sections {
		if s.ID == kind {
			return s.ID
		}
	}
	for _, s := range sections {
		if s.Kind == kind {
			return s.ID
		}
	}
	return sectionOrder(d)[0]
}
func channelAssignments(d *workspaceData) map[string]string {
	assignments := make(map[string]string, len(d.Channels))
	for _, c := range d.Channels {
		id := d.ChannelSections[c.ID]
		valid := false
		for _, s := range sectionsFor(d) {
			if s.ID == id {
				valid = true
				break
			}
		}
		if !valid {
			id = defaultSection(d, c.Kind)
		}
		assignments[c.ID] = id
	}
	return assignments
}
func ensureSections(d *workspaceData) {
	d.Sections = sectionsFor(d)
	d.ChannelSections = channelAssignments(d)
}
func findSection(d *workspaceData, id string) *channelSection {
	for i := range d.Sections {
		if d.Sections[i].ID == id {
			return &d.Sections[i]
		}
	}
	return nil
}
func assignSection(d *workspaceData, c channel, id string) error {
	ensureSections(d)
	if id == "" {
		id = defaultSection(d, c.Kind)
	}
	if findSection(d, id) == nil {
		return fail(400, "Секция не найдена")
	}
	d.ChannelSections[c.ID] = id
	return nil
}
func (s *workspaceStore) registerSections(handle func(string, func(http.ResponseWriter, *http.Request, string))) {
	mutate := func(w http.ResponseWriter, r *http.Request, actor string) {
		var req struct {
			Name *string `json:"name"`
			Kind string `json:"kind"`
		}
		if r.Method != "DELETE" && !decodeRequest(w, r, &req) {
			return
		}
		err := s.update(func(d *workspaceData) error {
			if e := requireManager(d, actor, false); e != nil {
				return e
			}
			ensureSections(d)
			id := r.PathValue("id")
			if r.Method == "DELETE" {
				if findSection(d, id) == nil {
					return fail(404, "Секция не найдена")
				}
				if len(d.Sections) == 1 {
					return fail(409, "Оставьте хотя бы одну секцию")
				}
				for _, c := range d.Channels {
					if !c.Archived && d.ChannelSections[c.ID] == id {
						return fail(409, "Сначала перенесите или удалите каналы секции")
					}
				}
				for i, v := range d.Sections {
					if v.ID == id {
						d.Sections = append(d.Sections[:i], d.Sections[i+1:]...)
						break
					}
				}
				order := []string{}
				for _, v := range d.SectionOrder {
					if v != id {
						order = append(order, v)
					}
				}
				d.SectionOrder = order
				return nil
			}
			if req.Name == nil && r.Method == "PATCH" {
				return fail(400, "Не передано поле названия секции")
			}
			name := ""
			if req.Name != nil {
				name = strings.TrimSpace(*req.Name)
			}
			if name != "" && !validLabel(name, 60) {
				return fail(400, "Название секции: до 60 символов")
			}
			if r.Method == "POST" {
				if len(d.Sections) >= 32 {
					return fail(409, "Можно создать до 32 секций")
				}
				if req.Kind == "" {
					req.Kind = "text"
				}
				if req.Kind != "voice" && req.Kind != "text" {
					return fail(400, "Выберите тип секции")
				}
				order := sectionOrder(d)
				v := channelSection{randomKey(), name, req.Kind}
				d.Sections = append(d.Sections, v)
				d.SectionOrder = append(order, v.ID)
				return nil
			}
			v := findSection(d, id)
			if v == nil {
				return fail(404, "Секция не найдена")
			}
			v.Name = name
			return nil
		})
		if err != nil {
			report(w, err)
			return
		}
		jsonReply(w, 200, map[string]bool{"ok": true})
	}
	handle("POST /api/sections", mutate)
	handle("PATCH /api/sections/{id}", mutate)
	handle("DELETE /api/sections/{id}", mutate)
}
