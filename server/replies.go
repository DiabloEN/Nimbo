package main

type messageQuote struct {
	ID       string `json:"id"`
	AuthorID string `json:"authorId,omitempty"`
	Name     string `json:"name"`
	Text     string `json:"text"`
	Deleted  bool   `json:"deleted,omitempty"`
}

// Quotes are resolved at read time so deleting an original never leaves copies of its text.
func withReply(m chatMessage, messages []chatMessage) chatMessage {
	m.MentionUnread = nil
	m.Reply = nil
	if m.ReplyTo == "" || m.Deleted {
		return m
	}
	m.Reply = &messageQuote{ID: m.ReplyTo, Deleted: true}
	for _, original := range messages {
		if original.ID == m.ReplyTo {
			m.Reply = quoteOf(original)
			break
		}
	}
	return m
}

func quoteOf(original chatMessage) *messageQuote {
	q := &messageQuote{ID: original.ID, AuthorID: original.AuthorID, Name: original.Name, Deleted: original.Deleted}
	if !original.Deleted {
		text := []rune(original.Text)
		q.Text = string(text[:min(len(text), 180)])
	}
	return q
}
