import { ref } from 'vue';
import {
  blankProfile,
  parseProfile,
  storeProfile,
  mergeProfileServers,
  type ProfileFile,
} from './profileFile';
type CookieBinding = { origin: string; memberId: string };
export type LocalProfile = {
  id: string;
  profile: ProfileFile;
  cookie?: CookieBinding;
  legacyCookieName?: string;
};
const storageKey = 'nimbo-profile-library';
function readLocalEntry(entry: LocalProfile): LocalProfile {
  const origin = globalThis.location?.origin;
  const raw = entry.profile;
  // 0.5.23 wrote an ordinary SavedServer with a blank key on same-origin cookie
  // recovery. Repair local storage only. Portable files still require valid keys.
  const legacy = raw.servers.find((s) => s?.url === origin && s.profileKey === '');
  const profile = parseProfile(
    JSON.stringify(legacy ? { ...raw, servers: raw.servers.filter((s) => s !== legacy) } : raw),
  );
  const result: LocalProfile = { id: entry.id, profile };
  if (
    entry.cookie &&
    entry.cookie.origin === origin &&
    typeof entry.cookie.memberId === 'string' &&
    entry.cookie.memberId
  ) {
    result.cookie = { origin, memberId: entry.cookie.memberId };
  } else if (
    origin &&
    (legacy?.displayName === profile.name || entry.legacyCookieName === profile.name)
  ) {
    result.legacyCookieName = profile.name;
  }
  return result;
}
export function useProfileLibrary() {
  const entries = ref<LocalProfile[]>([]),
    activeId = ref('');
  try {
    const saved = JSON.parse(localStorage.getItem(storageKey) || 'null');
    if (saved && Array.isArray(saved.entries) && saved.entries.length <= 16) {
      for (const entry of saved.entries) {
        try {
          if (typeof entry.id === 'string' && !entries.value.some((p) => p.id === entry.id))
            entries.value.push(readLocalEntry(entry));
        } catch {
          /* Preserve other readable profiles. */
        }
      }
      if (entries.value.some((p) => p.id === saved.activeId)) activeId.value = saved.activeId;
    }
  } catch {
    /* Migrate the existing single profile below. */
  }
  if (!activeId.value) {
    try {
      const raw = JSON.parse(localStorage.getItem('nimbo-profile-file') || 'null');
      const entry = readLocalEntry({ id: crypto.randomUUID(), profile: raw });
      entries.value.push(entry);
      activeId.value = entry.id;
    } catch {
      /* No readable legacy profile. */
    }
  }
  function persist(next: LocalProfile[], id: string) {
    try {
      localStorage.setItem(storageKey, JSON.stringify({ entries: next, activeId: id }));
    } catch {
      throw new Error('Браузер не сохранил изменения. Освободите место или скачайте профиль.');
    }
    entries.value = next;
    activeId.value = id;
    // Compatibility mirror; the library is authoritative for this client.
    try {
      storeProfile(next.find((p) => p.id === id)?.profile || blankProfile());
    } catch {}
  }
  function save(profile: ProfileFile, cookie?: CookieBinding) {
    if (!activeId.value && entries.value.length >= 16)
      throw new Error('Можно хранить до 16 профилей. Сначала удалите ненужный.');
    const id = activeId.value || crypto.randomUUID();
    const current = entries.value.find((p) => p.id === id);
    const entry: LocalProfile = { ...current, id, profile };
    if (cookie) {
      entry.cookie = cookie;
      delete entry.legacyCookieName;
    }
    if (entry.cookie && profile.servers.some((s) => s.url === entry.cookie!.origin)) {
      delete entry.cookie;
    }
    persist(
      current ? entries.value.map((p) => (p.id === id ? entry : p)) : [...entries.value, entry],
      id,
    );
  }
  // A legacy nickname is not an identity proof. Keep any portable memberships
  // with their original profile when the cookie is first bound to a member ID.
  function separateLegacyCookie(profile: ProfileFile, cookie: CookieBinding) {
    if (entries.value.length >= 16)
      throw new Error('Можно хранить до 16 профилей. Сначала удалите ненужный.');
    const id = crypto.randomUUID();
    const next = entries.value.map((p) =>
      p.id === activeId.value ? { ...p, legacyCookieName: undefined } : p,
    );
    persist([...next, { id, profile, cookie }], id);
  }
  function add(profile: ProfileFile) {
    const clean = parseProfile(JSON.stringify(profile));
    const existing = entries.value.find(
      (p) =>
        (!p.cookie && !p.legacyCookieName && JSON.stringify(p.profile) === JSON.stringify(clean)) ||
        clean.servers.some((s) =>
          p.profile.servers.some((old) => old.url === s.url && old.profileKey === s.profileKey),
        ),
    );
    // Keep local preferences and existing credentials; recover newly added servers.
    if (existing) {
      const merged = mergeProfileServers(existing.profile, clean);
      persist(
        entries.value.map((p) => (p.id === existing.id ? { ...p, profile: merged } : p)),
        activeId.value,
      );
      return existing.id;
    }
    if (entries.value.length >= 16)
      throw new Error('Можно хранить до 16 профилей. Удалите ненужный перед загрузкой нового.');
    const id = crypto.randomUUID();
    persist([...entries.value, { id, profile: clean }], activeId.value);
    return id;
  }
  function select(id: string) {
    if (!entries.value.some((p) => p.id === id)) throw new Error('Профиль не найден.');
    persist(entries.value, id);
  }
  function remove(id: string) {
    persist(
      entries.value.filter((p) => p.id !== id),
      activeId.value === id ? '' : activeId.value,
    );
  }
  return {
    entries,
    activeId,
    save,
    separateLegacyCookie,
    currentEntry: () => entries.value.find((p) => p.id === activeId.value),
    add,
    select,
    remove,
    current: () => entries.value.find((p) => p.id === activeId.value)?.profile,
  };
}
