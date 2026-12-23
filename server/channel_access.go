package main

import "slices"

// A missing field preserves the existing policy on PATCH. Only an explicit
// empty list reopens a restricted channel. The owner always has access.
func setChannelView(d *workspaceData, ch *channel, ids []string) error {
	if ids == nil {
		return nil
	}
	if len(ids) > len(rolesFor(d)) {
		return fail(400, "CHANNEL_VIEW_ROLES_INVALID: Проверьте список ролей канала")
	}
	for i, id := range ids {
		if roleFor(d, id) == nil || slices.Contains(ids[:i], id) {
			return fail(400, "CHANNEL_VIEW_ROLES_INVALID: Неизвестная или повторная роль")
		}
	}
	ch.ViewRoleIDs = slices.Clone(ids)
	return nil
}

// Use the same role matching for visibility and posting, including the
// implicit member role and legacy administrators without explicit role IDs.
func matchesChannelRole(d *workspaceData, m *member, ids []string) bool {
	assigned := memberRoles(m)
	for _, id := range ids {
		if id != "owner" && ((id == "member" && m.Role == "member") || slices.Contains(assigned, id)) && roleFor(d, id) != nil {
			return true
		}
	}
	return false
}

func canViewChannel(d *workspaceData, ch *channel, m *member) bool {
	return ch != nil && !ch.Archived && m != nil && !isBlocked(m) &&
		(len(ch.ViewRoleIDs) == 0 || m.Role == "owner" || matchesChannelRole(d, m, ch.ViewRoleIDs))
}

func visibleChannel(d *workspaceData, id, actor string) *channel {
	ch := findChannel(d, id)
	if !canViewChannel(d, ch, findMember(d, actor)) {
		return nil
	}
	return ch
}

func (s *workspaceStore) canJoinVoice(room, actor string) bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	ch := visibleChannel(&s.data, room, actor)
	return ch != nil && ch.Kind == "voice"
}

// Changes to a member's roles can invalidate a cached attachment or an
// active voice connection even when no chat content was removed.
func channelAccessChanged(before, after *workspaceData) bool {
	if len(before.Channels) != len(after.Channels) || len(before.Members) != len(after.Members) {
		return true
	}
	for i, ch := range before.Channels {
		next := after.Channels[i]
		if ch.ID != next.ID || ch.Archived != next.Archived || ch.Kind != next.Kind || !slices.Equal(ch.ViewRoleIDs, next.ViewRoleIDs) {
			return true
		}
	}
	for i, m := range before.Members {
		next := after.Members[i]
		if m.ID != next.ID || m.Role != next.Role || m.Blocked != next.Blocked || !slices.Equal(m.RoleIDs, next.RoleIDs) {
			return true
		}
	}
	return false
}
