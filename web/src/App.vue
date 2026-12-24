<script setup lang="ts">
import { uiMessage, t, locale } from './i18n';
import { resolveLanguage, parseLanguage } from './i18n/language';
import SoftButton from './components/SoftButton.vue';
import { createVoicePresenceWatch } from './composables/voicePresenceWatch';
import {
  computed,
  defineAsyncComponent,
  onMounted,
  onBeforeUnmount,
  reactive,
  ref,
  watch,
  nextTick,
} from 'vue';
import {
  activeServer,
  clientOrigin,
  apiFetch,
  serverFetch,
  prepareServer,
  selectServerOrigin,
  restoreServerOrigin,
} from './composables/serverConnection';
import EnrollmentPage from './components/EnrollmentPage.vue';
import MemberServerLink from './components/MemberServerLink.vue';
import { openedServerLink, readServerLink } from './composables/serverLinks';
import ServerSwitcher from './components/ServerSwitcher.vue';
import ServerUpdates from './components/ServerUpdates.vue';
import { useUpdateNotice } from './composables/useUpdateNotice';
import StorageSettings from './components/StorageSettings.vue';
import HotkeySettings from './components/HotkeySettings.vue';
import { useHotkeys, type Bindings } from './composables/useHotkeys';
import RoleEditor from './components/RoleEditor.vue';
import InvitationSettings from './components/InvitationSettings.vue';
import EffectPicker from './components/EffectPicker.vue';
import QuickEffects from './components/QuickEffects.vue';
import DockNotice from './components/DockNotice.vue';
import { roleLabel, editableMember, nicknameColor } from './composables/roles';
import MemberMenu from './components/MemberMenu.vue';
import ChannelVisibilityMark from './components/ChannelVisibilityMark.vue';
import PasswordInput from './components/PasswordInput.vue';
import AppIcon from './components/AppIcon.vue';
import { firstSidebarChannel } from './composables/firstChannel';
import type { ChatDraft } from './composables/chatFormat';
import ChatPanel from './components/ChatPanel.vue';
import CallChatDivider from './components/CallChatDivider.vue';
import ChatNotificationToggle from './components/ChatNotificationToggle.vue';
import { useMentionAlerts } from './composables/useMentionAlerts';
import { useUnreadChannels } from './composables/useUnreadChannels';
import type { Mention } from './composables/mentions';
import WorkspaceSettings from './components/WorkspaceSettings.vue';
import CallStage from './components/CallStage.vue';
import AppSelect from './components/AppSelect.vue';
const AudioLabPanel =
  import.meta.env.VITE_AUDIO_LAB !== '0'
    ? defineAsyncComponent(() => import('./components/AudioLabPanel.vue'))
    : null;
import AudioTests from './components/AudioTests.vue';
import ProfilePanel from './components/ProfilePanel.vue';
import SessionRecovery from './components/SessionRecovery.vue';
import {
  readProfile,
  blankProfile,
  parseProfile,
  type ProfileFile,
  type SavedServer,
} from './composables/profileFile';
import { useProfileLibrary } from './composables/profileLibrary';
import {
  downloadEncryptedProfile,
  decryptProfile,
  inspectEncryptedProfile,
} from './composables/encryptedProfile';
import { useAvatars } from './composables/useAvatars';
import { useAudioDevices } from './composables/useAudioDevices';
import { useCall } from './composables/useCall';
import { useAccess } from './composables/useAccess';
import { useWorkspace, type Channel } from './composables/useWorkspace';

// Call/media hosts are owned by the application, never by a routed page.
const videos = ref<HTMLElement | null>(null),
  audio = ref<HTMLElement | null>(null);
const devices = useAudioDevices();
const { inputs, outputs, inputId, outputId, cameras, cameraId, busy, note, supportsOutput } =
  devices;
const call = useCall(devices, () => ({ videos: videos.value, audio: audio.value }));
const {
  joining,
  connected,
  hasRoom,
  status,
  mic,
  camera,
  screen,
  needsAudio,
  pending,
  participants,
  connection,
  supportsScreen,
  screenUnavailable,
  sendQuality,
  sendQualityHeight,
  qualityNote,
  videoCount,
  videoTiles,
} = call;
const access = useAccess();
const {
  authenticated,
  authenticating,
  restoring,
  restoreFailed,
  error: accessError,
  profileKey,
  storageNote,
} = access;
const workspace = useWorkspace(access.session, async () => {
  const ok = await access.renew();
  if (access.restoreFailed.value)
    throw new Error('Сервер не отвечает. Пробуем восстановить соединение…');
  return ok;
});
const {
  name: spaceName,
  channels: rooms,
  members,
  self,
  ownerExists,
  presence,
  presenceAvailable,
  error: workspaceError,
  messages,
  sending,
} = workspace;
const chatAlerts = useMentionAlerts(
  workspace.notifications,
  workspace.selfId,
  workspace.ready,
  workspace.chatActivity,
);
const serverAvatars = useAvatars(access.session, members);
const avatars = computed(() => ({
  ...serverAvatars.value,
  ...(workspace.selfId.value && profileAvatar.value
    ? { [workspace.selfId.value]: profileAvatar.value }
    : {}),
}));
const networkIndicator = computed(() => {
  if (workspace.networkError.value) return { color: 'red', label: t('WebServerNotResponding') };
  if (call.linkQuality.value === 'lost') return { color: 'red', label: t('CallConnectionLost') };
  if (call.linkQuality.value === 'poor')
    return { color: 'yellow', label: t('UnstableCallConnection') };
  const ms = workspace.latency.value;
  if (ms !== undefined && ms > 700)
    return { color: ms > 2000 ? 'red' : 'yellow', label: ms + ' ' + t('Ms') };
  return workspace.ready.value
    ? { color: 'green', label: t('ConnectionIsHealthy') }
    : { color: 'yellow', label: t('CheckingConnection') };
});
const profileLibrary = useProfileLibrary();
const localProfileOpen = ref(false);
const personal = ref(profileLibrary.current() || readProfile()),
  importPreview = ref<ProfileFile>(),
  transferNote = ref('');
const initialNavigation = performance.getEntriesByType('navigation')[0] as
  | PerformanceNavigationTiming
  | undefined;
const initialServerLink = openedServerLink(location.href, initialNavigation?.type);
if (!location.hash.startsWith('#/connect/') && !initialServerLink)
  restoreServerOrigin(personal.value.servers);
const initialEntry = personal.value.servers.find((s) => s.url === activeServer.value);
if (initialEntry) profileKey.value = initialEntry.profileKey;
const browserLanguages = ref(navigator.languages);
function syncBrowserLanguage() {
  browserLanguages.value = [...navigator.languages];
}
watch(
  [() => personal.value.language, browserLanguages],
  ([preference, languages]) => {
    locale.value = resolveLanguage(parseLanguage(preference), languages);
    document.documentElement.lang = locale.value;
    document.title = t('WebRoomPageTitle');
  },
  { immediate: true, flush: 'sync' },
);
onMounted(() => window.addEventListener('languagechange', syncBrowserLanguage));
onBeforeUnmount(() => window.removeEventListener('languagechange', syncBrowserLanguage));
const languageError = ref(false);
function setLanguage(value: string) {
  const profile = { ...personal.value, language: parseLanguage(value) };
  try {
    profileLibrary.save(profile);
    personal.value = profile;
    languageError.value = false;
  } catch {
    languageError.value = true;
  }
}
const switchingServer = ref(''),
  switchError = ref('');
let serverSwitchAbort: AbortController | undefined;
const encryptedImport = ref(''),
  importPassword = ref(''),
  decrypting = ref(false);
let importGeneration = 0;
function cancelImport() {
  ++importGeneration;
  encryptedImport.value = '';
  importPassword.value = '';
  decrypting.value = false;
}
async function unlockImport() {
  if (decrypting.value) return;
  const run = importGeneration;
  decrypting.value = true;
  transferNote.value = '';
  try {
    const profile = await decryptProfile(encryptedImport.value, importPassword.value);
    if (run !== importGeneration) return;
    importPreview.value = profile;
    cancelImport();
    await acceptImport();
  } catch (e) {
    if (run === importGeneration) transferNote.value = (e as Error).message;
  } finally {
    if (run === importGeneration) decrypting.value = false;
  }
}
call.effects.enabled.value = personal.value.cameraEffects?.enabled ?? false;
call.effects.strength.value = personal.value.cameraEffects?.strength ?? 12;
watch([call.effects.enabled, call.effects.strength], ([enabled, strength]) => {
  personal.value = { ...personal.value, cameraEffects: { enabled, strength } };
  try {
    profileLibrary.save(personal.value);
  } catch {
    transferNote.value = 'Не удалось сохранить настройки камеры в профиле.';
  }
});
const membersExpanded = ref(false);
watch([activeServer, authenticated], () => {
  membersExpanded.value = false;
});
function toggleMembers() {
  if (window.matchMedia('(max-width:800px)').matches && !navigationOpen.value) {
    navigationOpen.value = true;
    membersExpanded.value = true;
  } else membersExpanded.value = !membersExpanded.value;
}
const profileAvatar = ref(personal.value.avatar);
const volumePerson = ref<{ identity: string; name: string; x: number; y: number } | null>(null);
const mediaModerationBusy = ref(false),
  mediaModerationError = ref('');
const menuMember = computed(() =>
  members.value.find((m) => m.id === volumePerson.value?.identity.split('.')[0]),
);
const menuVoice = computed(
  () =>
    !!volumePerson.value &&
    Object.values(workspace.presence.value).some((room) =>
      room.people.some(
        (p) => p.identity.split('.')[0] === volumePerson.value!.identity.split('.')[0],
      ),
    ),
);
async function moderatePerson(identity: string, action: string, seconds?: number) {
  await workspace.mutate('/api/members/' + identity.split('.')[0] + '/moderate', 'POST', {
    action,
    seconds,
  });
}
async function moderateMedia(person: { identity: string }, action: string) {
  if (mediaModerationBusy.value) return;
  mediaModerationBusy.value = true;
  mediaModerationError.value = '';
  try {
    await moderatePerson(person.identity, action);
  } catch (e) {
    mediaModerationError.value = (e as Error).message;
  } finally {
    mediaModerationBusy.value = false;
  }
}
const inputOptions = computed(() =>
  inputs.value.map((d) => ({ value: d.deviceId, label: d.label })),
);
const outputOptions = computed(() =>
  outputs.value.map((d) => ({ value: d.deviceId, label: d.label })),
);
const cameraOptions = computed(() =>
  cameras.value.map((d) => ({ value: d.deviceId, label: d.label })),
);
const form = reactive({ name: '', password: '', withMic: true });
const signInTarget = ref('');
const returnWithProfile = computed(
  () =>
    !!signInTarget.value &&
    !form.password &&
    personal.value.servers.some((s) => s.url === signInTarget.value),
);
const requestedServer = ref<ReturnType<typeof readServerLink>>();
function useLoginLink(raw: string, plainOrigin = false) {
  const link = readServerLink(raw, { plainOrigin });
  if (!link) return false;
  signInTarget.value = link.origin;
  form.password = link.code;
  return true;
}
function pasteLoginLink(event: ClipboardEvent) {
  if (useLoginLink(event.clipboardData?.getData('text') || '', true)) event.preventDefault();
}
const firstChannel = computed(() =>
  firstSidebarChannel(rooms.value, workspace.sectionOrder.value, workspace.sections.value),
);
const selectedId = ref('');
const homeScrollRequest = ref(0);
const { unread, markRead } = useUnreadChannels(
  activeServer,
  workspace.selfId,
  workspace.ready,
  workspace.chatActivity,
);
const selectedChannel = computed(() => rooms.value.find((r) => r.id === selectedId.value));
const isText = computed(() => selectedChannel.value?.kind === 'text');
type VoiceLocation = {
  origin: string;
  room: string;
  title: string;
  server: string;
  member: string;
  session: string;
};
const voice = ref<VoiceLocation>();
const localVoiceRoom = computed(() =>
  voice.value?.origin === activeServer.value ? voice.value.room : '',
);
const foreignVoice = computed(() => !!voice.value && voice.value.origin !== activeServer.value);
const viewingCall = computed(
  () => !!localVoiceRoom.value && selectedId.value === localVoiceRoom.value,
);
const voiceChat = computed(
  () => workspace.voiceChat.value && selectedChannel.value?.kind === 'voice',
);
const showConversation = computed(() => isText.value || voiceChat.value);
const splitCall = computed(() => voiceChat.value && viewingCall.value);
const chatTrack = ref<number | null>();
const chatOnly = computed(() => showConversation.value && !splitCall.value);
const compactDock = computed(
  () => page.value === '/room' && (chatOnly.value || foreignVoice.value),
);
const navigationOpen = ref(false);
function openChannelChat(id: string) {
  if (!rooms.value.some((r) => r.id === id)) return;
  selectedId.value = id;
  navigate('/room');
}
watch(
  [selectedId, showConversation],
  ([id, enabled]) => {
    void workspace.selectText(enabled ? id : '');
  },
  { flush: 'sync' },
);
const roomTitle = computed(() => selectedChannel.value?.name || t('WebWorkspace'));
const invite = ref<HTMLDialogElement | null>(null),
  copied = ref('');
const currentPath = ref(window.location.hash.slice(1) || '/profile');
const routes = [
  '/room',
  '/profile',
  '/settings/audio',
  '/settings/video',
  '/settings/general',
  '/settings/workspace',
  '/settings/channels',
  '/settings/roles',
  '/settings/hotkeys',
  '/settings/storage',
];
if (currentPath.value === '/settings/profile') currentPath.value = '/profile';
const page = computed(() =>
  !authenticated.value
    ? '/login'
    : routes.includes(currentPath.value)
      ? currentPath.value === '/settings/storage'
        ? '/settings/general'
        : currentPath.value
      : '/profile',
);
const settingsOpen = computed(() => page.value.startsWith('/settings/'));
const section = computed(() =>
  page.value === '/settings/roles' ? 'workspace' : page.value.split('/').at(-1),
);
const updateNoticeKey = computed(() =>
  authenticated.value &&
  workspace.ready.value &&
  !switchingServer.value &&
  self.value?.role === 'owner'
    ? 'nimbo-seen-update:' + JSON.stringify([activeServer.value, self.value.id])
    : '',
);
const updateNotice = useUpdateNotice(
  updateNoticeKey,
  computed(() => page.value === '/settings/general'),
  (signal) => workspace.request('/api/server-update', 'GET', undefined, signal),
);
const sections = [
  { id: 'general', name: 'Общие', icon: 'settings' },
  { id: 'audio', name: 'Звук', icon: 'headphones' },
  { id: 'video', name: 'Видео', icon: 'camera' },
  { id: 'channels', name: 'Каналы', icon: 'hash' },
  { id: 'workspace', name: 'Участники и роли', icon: 'users' },
  { id: 'hotkeys', name: 'Горячие клавиши', icon: 'keyboard' },
];
const hotkeys = useHotkeys(workspace.selfId, (id) => {
  if (!authenticated.value) return;
  if (id === 'members') {
    toggleMembers();
    return;
  }
  if (id === 'settings') {
    navigate('/settings/general');
    return;
  }
  if (!connected.value || pending.value || joining.value) return;
  if (id === 'effects') {
    if (camera.value && !call.effects.busy.value) void call.effects.toggle();
    return;
  }
  if (id === 'screen' && !supportsScreen) return;
  void call.toggle(id);
});
let importedHotkeys: Bindings | undefined;
try {
  if (sessionStorage.getItem('nimbo-import-hotkeys') === 'pending')
    importedHotkeys = personal.value.hotkeys;
} catch {}
watch(
  [workspace.selfId, workspace.ready],
  ([id, ready]) => {
    if (!id || !ready) return;
    let missing = false;
    try {
      missing = localStorage.getItem('nimbo-hotkeys:' + id) === null;
    } catch {}
    const portable = importedHotkeys ?? (missing ? personal.value.hotkeys : undefined);
    if (portable) hotkeys.replace(portable);
    importedHotkeys = undefined;
    try {
      sessionStorage.removeItem('nimbo-import-hotkeys');
    } catch {}
  },
  { flush: 'post' },
);
const locked = computed(() => hasRoom.value || joining.value);
const qualityBusy = computed(
  () => joining.value || !!pending.value || (hasRoom.value && !connected.value),
);
const invitationUrl = computed(
  () => activeServer.value + '/?room=' + encodeURIComponent(selectedId.value),
);
const configController = new AbortController();
const drafts = reactive<Record<string, ChatDraft>>({}),
  chatList = ref<HTMLElement | null>(null);
const serverFileDrafts = reactive<Record<string, Record<string, File[]>>>({});
const activeFileDrafts = computed(
  () => serverFileDrafts[activeServer.value] ?? (serverFileDrafts[activeServer.value] = {}),
);
const draftKey = computed(() => activeServer.value + '|' + selectedId.value);
const draft = computed(() => drafts[draftKey.value] || { text: '', format: '' });
function initials(name: string) {
  return name.trim().slice(0, 2).toUpperCase() || 'Н';
}
function navigate(path: string) {
  navigationOpen.value = false;
  currentPath.value = path;
  if (window.location.hash !== '#' + path) window.location.hash = path;
}
function openHome() {
  const first = firstChannel.value;
  navigate('/room');
  if (!first) return;
  selectedId.value = first.id;
  homeScrollRequest.value++;
}
const enrollmentPage = location.hash.startsWith('#/enroll/');
const resolvingEntry = ref(true);
let restoreRun = 0;
let connectingProfile = false;
function readPath(change?: HashChangeEvent) {
  const path = window.location.hash.slice(1) || '/room';
  if (path.startsWith('/connect/')) {
    selectServerOrigin(clientOrigin);
    const key = path.slice(9);
    history.replaceState(null, '', window.location.pathname + window.location.search + '#/profile');
    currentPath.value = '/profile';
    if (/^[A-Za-z0-9_-]{43}$/.test(key)) {
      const run = ++restoreRun;
      resolvingEntry.value = true;
      connectingProfile = true;
      void connectSavedServer(key).finally(() => {
        if (run === restoreRun) resolvingEntry.value = false;
      });
    }
    return;
  }
  const link = change ? openedServerLink(window.location.href) : initialServerLink;
  if (link) {
    history.replaceState(null, '', window.location.pathname + window.location.search + '#/room');
    currentPath.value = '/room';
    const entry = personal.value.servers.find((s) => s.url === link.origin);
    if (authenticated.value) {
      if (link.origin === activeServer.value) openHome();
      else if (entry) void switchServer(entry);
      else {
        requestedServer.value = link;
        navigate('/profile');
      }
      return;
    }
    selectServerOrigin(link.origin);
    signInTarget.value = link.origin;
    form.password = link.code;
    localProfileOpen.value = false;
    if (change) {
      access.reset();
      profileKey.value = entry?.profileKey || '';
      void restoreSignIn();
    }
    return;
  }
  currentPath.value = path;
}
let serverNamesBusy = false;
async function refreshServerNames() {
  if (serverNamesBusy) return;
  serverNamesBusy = true;
  const profileId = profileLibrary.activeId.value;
  try {
    const names = await Promise.all(
      personal.value.servers
        .filter((s) => !s.customName)
        .map(async (server) => {
          try {
            const response = await serverFetch(server.url, '/api/config', {
              signal: AbortSignal.timeout(5000),
            });
            if (!response.ok) return;
            const data = await response.json();
            if (
              typeof data.serverName === 'string' &&
              data.serverName.trim() &&
              [...data.serverName].length <= 60 &&
              !/[\u0000-\u001f\u007f]/.test(data.serverName)
            )
              return { url: server.url, name: data.serverName };
          } catch {}
        }),
    );
    if (profileId !== profileLibrary.activeId.value) return;
    const servers = personal.value.servers.map((server) => {
      const next = names.find((n) => n?.url === server.url);
      return !server.customName && next ? { ...server, name: next.name } : server;
    });
    if (servers.some((s, i) => s.name !== personal.value.servers[i]?.name)) saveServers(servers);
  } finally {
    serverNamesBusy = false;
  }
}
watch(
  () => page.value,
  (value) => {
    if (value === '/profile') void refreshServerNames();
  },
);
async function switchServer(server: SavedServer) {
  if (switchingServer.value) return;
  if (server.url === activeServer.value && authenticated.value) {
    openHome();
    return;
  }
  if (workspace.sending.value || workspace.pendingMessages.value.length) {
    switchError.value =
      'Есть неотправленные вложения. Дождитесь отправки или удалите их перед переключением сервера.';
    return;
  }
  switchingServer.value = server.name;
  switchError.value = '';
  serverSwitchAbort = new AbortController();
  try {
    const prepared = await prepareServer(
      server,
      AbortSignal.any([serverSwitchAbort.signal, AbortSignal.timeout(15000)]),
    );
    if (authenticated.value) {
      personal.value.hotkeys = { ...hotkeys.bindings.value };
      rememberProfile();
    }
    if (voice.value && localVoiceRoom.value && voice.value.member === workspace.selfId.value) {
      voice.value.session = access.session.value;
      voice.value.server = spaceName.value;
      voice.value.title =
        rooms.value.find((room) => room.id === localVoiceRoom.value)?.name || voice.value.title;
    }
    workspace.stop();
    configController.abort();
    selectServerOrigin(server.url);
    access.reset();
    try {
      localStorage.removeItem('nimbo-signed-out:' + server.url);
    } catch {}
    profileKey.value = server.profileKey;
    access.session.value = prepared.access.session;
    access.member.value = prepared.access.member;
    authenticated.value = true;
    form.name = prepared.access.member.name;
    form.password = '';
    selectedId.value = '';
    volumePerson.value = null;
    invite.value?.close();
    profileAvatar.value = prepared.access.member.avatar || personal.value.avatar;
    localProfileOpen.value = false;
    workspace.start(prepared.workspace);
    navigate('/room');
    await nextTick();
    rememberProfile();
    void syncProfileAvatar();
  } catch (e) {
    switchError.value =
      e instanceof Error && e.name !== 'TypeError'
        ? e.message
        : 'Не удалось подключиться. Проверьте доступность и версию сервера.';
  } finally {
    switchingServer.value = '';
    serverSwitchAbort = undefined;
  }
}
async function syncProfileAvatar() {
  if (!authenticated.value || access.member.value?.avatar || !profileAvatar.value) return;
  const avatar = profileAvatar.value,
    token = access.session.value;
  try {
    await workspace.mutate('/api/profile', 'PATCH', { name: form.name, avatar });
    if (access.session.value === token && access.member.value) access.member.value.avatar = avatar;
  } catch {
    if (access.session.value === token)
      transferNote.value =
        'Аватар пока не удалось сохранить на сервере. Нажмите «Сохранить профиль», чтобы повторить.';
  }
}
async function connectSavedServer(key: string) {
  if (authenticated.value && profileKey.value === key) {
    connectingProfile = false;
    navigate('/profile');
    return;
  }
  const previousKey = profileKey.value;
  try {
    const existing = profileLibrary.entries.value.find((p) =>
      p.profile.servers.some((s) => s.url === activeServer.value && s.profileKey === key),
    );
    if (!existing && profileLibrary.entries.value.length >= 16)
      throw new Error('Можно хранить до 16 профилей. Сначала удалите ненужный.');
    profileKey.value = key;
    if (!(await access.signIn('', '', true))) {
      profileKey.value = previousKey;
      throw new Error(access.error.value || 'Не удалось открыть сервер.');
    }
    clearResume();
    await call.leave();
    workspace.stop();
    const profile = existing?.profile || {
      ...blankProfile(),
      name: access.member.value!.name,
      avatar: access.member.value?.avatar || '',
      servers: [
        {
          url: activeServer.value,
          name: new URL(activeServer.value).host,
          displayName: access.member.value!.name,
          profileKey: key,
        },
      ],
    };
    const id = existing?.id || profileLibrary.add(profile);
    profileLibrary.select(id);
    applyPersonal(profile);
    finishSignIn(true);
    navigate('/profile');
  } catch (e) {
    transferNote.value = (e as Error).message;
  } finally {
    connectingProfile = false;
  }
}
async function signIn() {
  useLoginLink(form.password);
  if (signInTarget.value) {
    selectServerOrigin(signInTarget.value);
    profileKey.value =
      personal.value.servers.find((s) => s.url === signInTarget.value)?.profileKey || '';
  }
  if (!(await access.signIn(form.name, form.password, returnWithProfile.value))) return;
  finishSignIn(true);
}
function finishSignIn(addServer = false) {
  signInTarget.value = '';
  selectedId.value = '';
  localProfileOpen.value = false;
  transferNote.value = '';
  cancelImport();
  importPreview.value = undefined;
  form.password = '';
  form.name = access.member.value?.name || form.name.trim();
  status.value = 'Выберите комнату и подключитесь, когда будете готовы.';
  profileAvatar.value = access.member.value?.avatar || personal.value.avatar;
  rememberProfile(addServer || !personal.value.name);
  try {
    localStorage.setItem('nimbo-name', form.name);
  } catch {
    /* optional preference */
  }
  workspace.start();
  void syncProfileAvatar();
  navigate(routes.includes(currentPath.value) ? currentPath.value : '/room');
}
async function signOut() {
  clearResume();
  reportVoice('left');
  if (!(await access.signOut())) {
    transferNote.value = access.error.value;
    return false;
  }
  workspace.stop();
  form.password = '';
  invite.value?.close();
  navigate('/login');
  for (const key of Object.keys(serverFileDrafts)) delete serverFileDrafts[key];
  for (const key of Object.keys(drafts)) delete drafts[key];
  await call.leave();
  return true;
}
watch(workspace.expired, (value) => {
  if (value && authenticated.value) {
    // Only an explicit sign-out revokes the remembered session on the server.
    clearResume();
    workspace.stop();
    access.reset();
    void call.leave();
    navigate('/login');
    transferNote.value =
      'Сохранённый вход больше не действует. Войдите заново или обратитесь к владельцу.';
  }
});
function rememberProfile(addServer = false) {
  const previous = personal.value.servers.find((s) => s.url === activeServer.value);
  const entry = {
    ...previous,
    url: activeServer.value,
    name: previous?.customName ? previous.name : spaceName.value,
    displayName: form.name,
    profileKey: profileKey.value,
    ...(self.value?.role ? { role: self.value.role } : {}),
  };
  let servers = personal.value.servers;
  if (entry.profileKey) {
    if (previous) servers = servers.map((s) => (s.url === entry.url ? entry : s));
    else if (addServer) servers = [...servers, entry];
  }
  personal.value = {
    ...personal.value,
    format: 'nimbo-profile',
    version: 1,
    name: form.name,
    avatar: profileAvatar.value,
    servers,
  };
  try {
    const cookie =
      !profileKey.value && activeServer.value === clientOrigin && access.member.value?.id
        ? { origin: clientOrigin, memberId: access.member.value.id }
        : undefined;
    profileLibrary.save(personal.value, cookie);
    localStorage.setItem('nimbo-name', form.name);
  } catch {
    transferNote.value = 'Профиль не сохранился в браузере. Скачайте его файл.';
  }
}
watch([spaceName, () => self.value?.role], () => {
  if (authenticated.value && !switchingServer.value) rememberProfile();
});
async function leaveServer(url: string) {
  if (url !== activeServer.value) throw new Error('Откройте этот сервер, чтобы покинуть его.');
  if (!authenticated.value) throw new Error('Войдите на сервер, чтобы удалить своё участие.');
  if (self.value?.role === 'owner')
    throw new Error('Сначала передайте владение сервером другому участнику.');
  const response = await apiFetch('/api/membership', {
    method: 'DELETE',
    headers: { Authorization: 'Bearer ' + access.session.value },
    signal: AbortSignal.timeout(15000),
  });
  const result = await response.json();
  if (!response.ok) throw new Error(result.error || 'Не удалось покинуть сервер.');
  clearResume();
  access.reset();
  workspace.stop();
  await call.leave();
  for (const key of Object.keys(serverFileDrafts)) delete serverFileDrafts[key];
  for (const key of Object.keys(drafts)) delete drafts[key];
  profileKey.value = '';
  try {
    localStorage.removeItem('nimbo-profile-key');
  } catch {}
  saveServers(personal.value.servers.filter((s) => s.url !== url));
  localProfileOpen.value = true;
  navigate('/profile');
  transferNote.value = 'Вы покинули сервер. Ваш профиль удалён из списка участников.';
}
function saveServers(servers: ProfileFile['servers']) {
  const next = { ...personal.value, servers };
  profileLibrary.save(next);
  personal.value = next;
}
function addLocalProfile(profile: ProfileFile) {
  const id = profileLibrary.add(profile);
  if (id === profileLibrary.activeId.value) applyPersonal(profileLibrary.current()!);
  return id;
}
async function saveProfile(name: string, avatar: string) {
  await workspace.mutate('/api/profile', 'PATCH', { name, avatar });
  form.name = name;
  profileAvatar.value = avatar;
  rememberProfile();
}
async function exportProfile(password: string) {
  if (authenticated.value) {
    personal.value.hotkeys = { ...hotkeys.bindings.value };
    rememberProfile();
  }
  await downloadEncryptedProfile(personal.value, password);
}
function applyPersonal(profile: ProfileFile) {
  personal.value = profile;
  call.effects.enabled.value = profile.cameraEffects?.enabled ?? false;
  call.effects.strength.value = profile.cameraEffects?.strength ?? 12;
  const entry = profile.servers.find((s) => s.url === activeServer.value);
  form.name = entry?.displayName || profile.name;
  profileKey.value = entry?.profileKey || '';
  profileAvatar.value = profile.avatar;
  importedHotkeys = profile.hotkeys;
  try {
    if (profile.hotkeys) sessionStorage.setItem('nimbo-import-hotkeys', 'pending');
    else sessionStorage.removeItem('nimbo-import-hotkeys');
    localStorage.setItem('nimbo-profile-key', profileKey.value);
    localStorage.setItem('nimbo-name', form.name);
  } catch {
    transferNote.value = 'Браузер не сохранил выбранный профиль.';
  }
}
async function switchLocalProfile(id: string, code: string) {
  const target = profileLibrary.entries.value.find((p) => p.id === id);
  if (!target || id === profileLibrary.activeId.value) return;
  if (authenticated.value) {
    personal.value.hotkeys = { ...hotkeys.bindings.value };
    rememberProfile();
  }
  const previousKey = profileKey.value,
    entry = target.profile.servers.find((s) => s.url === activeServer.value);
  profileKey.value = entry?.profileKey || '';
  if (!(await access.signIn(entry?.displayName || target.profile.name, code, !code))) {
    profileKey.value = previousKey;
    throw new Error(access.error.value || 'Не удалось переключить профиль.');
  }
  const nextKey = profileKey.value;
  clearResume();
  reportVoice('left');
  await call.leave();
  workspace.stop();
  for (const key of Object.keys(serverFileDrafts)) delete serverFileDrafts[key];
  for (const key of Object.keys(drafts)) delete drafts[key];
  profileLibrary.select(id);
  applyPersonal(target.profile);
  profileKey.value = nextKey;
  try {
    localStorage.setItem('nimbo-profile-key', nextKey);
  } catch {}
  finishSignIn(true);
  navigate('/profile');
}
async function removeLocalProfile(id: string) {
  if (id === profileLibrary.activeId.value) {
    if (authenticated.value && !(await signOut()))
      throw new Error(access.error.value || 'Не удалось выйти из профиля.');
    localProfileOpen.value = false;
    profileLibrary.remove(id);
    applyPersonal(blankProfile());
  } else profileLibrary.remove(id);
}
async function loadProfile(e: Event) {
  const input = e.target as HTMLInputElement,
    file = input.files?.[0];
  input.value = '';
  if (!file) return;
  cancelImport();
  const run = importGeneration;
  importPreview.value = undefined;
  transferNote.value = '';
  try {
    if (file.size > 300000) throw new Error('Файл слишком большой.');
    const text = await file.text();
    if (run !== importGeneration) return;
    if (JSON.parse(text)?.format === 'nimbo-encrypted-profile') {
      inspectEncryptedProfile(text);
      encryptedImport.value = text;
    } else {
      importPreview.value = parseProfile(text);
      await acceptImport();
    }
  } catch (e) {
    if (run === importGeneration) transferNote.value = (e as Error).message;
  }
}
async function loginSavedProfile() {
  const entry = personal.value.servers.find((s) => s.url === activeServer.value);
  if (entry) {
    await connectSavedServer(entry.profileKey);
    return;
  }
  localProfileOpen.value = false;
  transferNote.value = 'Для первого подключения нужен код приглашения.';
}
async function saveLocalProfile(name: string, avatar: string) {
  const next = parseProfile(JSON.stringify({ ...personal.value, name, avatar }));
  profileLibrary.save(next);
  applyPersonal(next);
}
function selectLoginProfile(event: Event) {
  const id = (event.target as HTMLSelectElement).value;
  try {
    profileLibrary.select(id);
    applyPersonal(profileLibrary.current()!);
  } catch (e) {
    transferNote.value = (e as Error).message;
  }
}
async function acceptImport() {
  const imported = importPreview.value;
  if (!imported) return;
  try {
    const id = profileLibrary.add(imported);
    profileLibrary.select(id);
    if (signInTarget.value) selectServerOrigin(signInTarget.value);
    applyPersonal(profileLibrary.current()!);
    importPreview.value = undefined;
    if (profileKey.value && (await access.signIn(form.name, '', true))) {
      const openedServerLink = signInTarget.value === activeServer.value;
      finishSignIn(true);
      navigate(openedServerLink ? '/room' : '/profile');
    } else {
      const reason = access.error.value;
      access.error.value = '';
      localProfileOpen.value = true;
      navigate('/profile');
      transferNote.value =
        reason ||
        'Это локальный профиль. Для первого подключения к этому серверу потребуется код приглашения.';
    }
  } catch (e) {
    transferNote.value = (e as Error).message;
  }
}
const moveNote = ref('');
const optimisticMove = ref<{
  origin: string;
  identity: string;
  from: string;
  to: string;
  person: ReturnType<typeof rawPeopleIn>[number];
} | null>(null);
let moveVisualTimer: ReturnType<typeof setTimeout> | undefined;
function finishMoveVisual() {
  clearTimeout(moveVisualTimer);
  optimisticMove.value = null;
}
const moveBusy = ref(false);
const dragPerson = ref<{ identity: string; from: string; origin: string } | null>(null);
const dropRoom = ref('');
let moveNoteTimer: ReturnType<typeof setTimeout> | undefined;
function notifyMove(message: string) {
  moveNote.value = message;
  clearTimeout(moveNoteTimer);
  moveNoteTimer = setTimeout(() => (moveNote.value = ''), 7000);
}
function canMovePerson(identity: string) {
  const member = members.value.find((m) => m.id === identity.split('.')[0]);
  return (
    !!member &&
    !member.blocked &&
    workspace.can('move_members') &&
    !moveBusy.value &&
    !optimisticMove.value
  );
}
function startPersonDrag(event: DragEvent, identity: string, from: string) {
  if (!canMovePerson(identity) || !event.dataTransfer) {
    event.preventDefault();
    return;
  }
  dragPerson.value = { identity, from, origin: activeServer.value };
  event.dataTransfer.effectAllowed = 'move';
  event.dataTransfer.setData('application/x-nimbo-voice', identity);
}
function endPersonDrag() {
  dragPerson.value = null;
  dropRoom.value = '';
}
function leaveDropRoom(event: DragEvent) {
  if (!(event.currentTarget as HTMLElement).contains(event.relatedTarget as Node))
    dropRoom.value = '';
}
function dragOverRoom(event: DragEvent, id: string) {
  const person = dragPerson.value;
  if (
    !person ||
    person.origin !== activeServer.value ||
    person.from === id ||
    !canMovePerson(person.identity)
  )
    return;
  event.preventDefault();
  if (event.dataTransfer) event.dataTransfer.dropEffect = 'move';
  dropRoom.value = id;
}
async function movePerson(identity: string, to: string, from: string) {
  if (!from || !canMovePerson(identity)) return;
  const person = rawPeopleIn(from).find((p) => p.identity === identity);
  if (!person) return;
  moveBusy.value = true;
  const origin = activeServer.value;
  optimisticMove.value = { origin, identity, from, to, person };
  moveVisualTimer = setTimeout(() => {
    const moved = optimisticMove.value;
    if (!moved) return;
    finishMoveVisual();
    if (!rawPeopleIn(moved.to).some((p) => p.identity === moved.identity))
      notifyMove('Перенос не завершён. Попробуйте ещё раз.');
  }, 15000);
  try {
    const response = await serverFetch(origin, '/api/voice-move', {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        Authorization: 'Bearer ' + access.session.value,
      },
      signal: AbortSignal.timeout(8000),
      body: JSON.stringify({ identity, from, to }),
    });
    const result = await response.json();
    if (!response.ok) throw new Error(result.error || 'Не удалось перенести участника.');
  } catch (error) {
    finishMoveVisual();
    const message =
      error instanceof Error && error.name !== 'TimeoutError'
        ? error.message
        : 'Сервер не ответил. Повторите перенос.';
    if (activeServer.value === origin) notifyMove(message);
    throw error;
  } finally {
    moveBusy.value = false;
  }
}
function dropPerson(event: DragEvent, to: string) {
  const person = dragPerson.value;
  event.preventDefault();
  endPersonDrag();
  if (person?.origin === activeServer.value && person.from !== to)
    void movePerson(person.identity, to, person.from).catch(() => {});
}
let controlTimer: ReturnType<typeof setInterval> | undefined;
let controlRequest: AbortController | undefined;
let lastMove = '';
let controlWakePending = false;
watch(call.moveRequested, () => {
  controlWakePending = true;
  if (!controlRequest) {
    controlWakePending = false;
    void pollVoiceControl();
  }
});
async function pollVoiceControl() {
  const location = voice.value;
  const identity = participants.value.find((p) => p.local)?.identity;
  if (!connected.value || !location || !identity || changingRoom || controlRequest || pending.value)
    return;
  const controller = new AbortController();
  controlRequest = controller;
  const timeout = setTimeout(() => controller.abort(), 6000);
  try {
    const session =
      location.origin === activeServer.value && location.member === workspace.selfId.value
        ? access.session.value
        : location.session;
    const response = await serverFetch(location.origin, '/api/voice-control', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json', Authorization: 'Bearer ' + session },
      signal: controller.signal,
      body: JSON.stringify({ identity, room: location.room }),
    });
    if (!response.ok) return;
    const command = (await response.json()).move;
    if (
      !command ||
      typeof command.id !== 'string' ||
      typeof command.room !== 'string' ||
      command.id === lastMove ||
      voice.value !== location ||
      !connected.value ||
      changingRoom ||
      pending.value ||
      participants.value.find((p) => p.local)?.identity !== identity
    )
      return;
    lastMove = command.id;
    changingRoom = true;
    try {
      const moved = await call.moveTo(command.room, location.origin, session, {
        identity,
        moveId: command.id,
      });
      if (voice.value !== location) return;
      if (moved) {
        voice.value = { ...location, room: command.room, title: command.name };
        if (activeServer.value === location.origin && selectedId.value === location.room)
          selectedId.value = command.room;
      } else if (!hasRoom.value) voice.value = undefined;
    } finally {
      changingRoom = false;
      rememberRoom();
    }
  } catch {
    /* A temporary poll failure must not interrupt the call. */
  } finally {
    clearTimeout(timeout);
    if (controlRequest === controller) controlRequest = undefined;
    if (controlWakePending) {
      controlWakePending = false;
      void pollVoiceControl();
    }
  }
}
watch(
  [connected, () => participants.value.find((p) => p.local)?.identity],
  () => void pollVoiceControl(),
);
watch(activeServer, () => {
  endPersonDrag();
  finishMoveVisual();
  moveNote.value = '';
});
onMounted(() => {
  controlTimer = setInterval(() => void pollVoiceControl(), 2000);
});
onBeforeUnmount(() => {
  clearInterval(controlTimer);
  clearTimeout(moveNoteTimer);
  clearTimeout(moveVisualTimer);
  controlRequest?.abort();
});
function openVolume(
  person: { identity: string; name: string; local?: boolean },
  event?: MouseEvent | KeyboardEvent,
  fromRoster = false,
) {
  if (!fromRoster && (person.local || person.identity.split('.')[0] === self.value?.id)) return;
  const rect = (event?.currentTarget as HTMLElement)?.getBoundingClientRect?.();
  const pointer = event && 'clientX' in event ? event : undefined;
  volumePerson.value = {
    ...person,
    x: pointer?.clientX || rect?.left || innerWidth / 2 - 126,
    y: pointer?.clientY || rect?.bottom || 100,
  };
}
watch(
  [page, activeServer],
  () => (volumePerson.value = null),
);
function isOwnProfile(person: { identity: string; local?: boolean }) {
  return !!person.local || person.identity.split('.')[0] === workspace.selfId.value;
}
function avatarFor(person: { identity: string; local?: boolean }) {
  const id = person.identity.split('.')[0]!;
  return isOwnProfile(person) ? profileAvatar.value || avatars.value[id] : avatars.value[id];
}
function displayPerson(person: {
  identity: string;
  name: string;
  local: boolean;
  speaking: boolean;
  mic: boolean;
  reconnecting?: boolean;
}) {
  const member = members.value.find((m) => m.id === person.identity.split('.')[0]);
  return {
    ...person,
    ownProfile: isOwnProfile(person),
    name: member?.name || person.name,
    avatar: avatarFor(person),
    canModerateMedia:
      !!member && editableMember(self.value, member) && workspace.can('kick_members'),
  };
}
const stagePeople = computed(() =>
  localVoiceRoom.value ? peopleIn(localVoiceRoom.value).map(displayPerson) : [],
);
const waitingPeople = computed(() =>
  peopleIn(selectedId.value)
    .filter((p) => !p.local)
    .map(displayPerson),
);
type ResumeRoom = {
  origin?: string;
  room: string;
  identity: string;
  member: string;
  mic: boolean;
  at: number;
};
let resumeRoom: ResumeRoom | undefined,
  pageLeaving = false;
try {
  const saved = JSON.parse(sessionStorage.getItem('nimbo-resume-room') || 'null');
  if (
    saved &&
    typeof saved.room === 'string' &&
    typeof saved.identity === 'string' &&
    typeof saved.member === 'string' &&
    typeof saved.mic === 'boolean' &&
    Date.now() - saved.at < 12 * 60 * 60 * 1000 &&
    Date.now() >= saved.at
  )
    resumeRoom = saved;
} catch {
  /* optional recovery */
}
function clearResume() {
  resumeRoom = undefined;
  try {
    sessionStorage.removeItem('nimbo-resume-room');
  } catch {}
}
function rememberRoom() {
  const location = voice.value;
  const person = participants.value.find((p) => p.local);
  if (!connected.value || !person || !location || changingRoom) return;
  const saved: ResumeRoom = {
    origin: location.origin,
    room: location.room,
    identity: person.identity,
    member: location.member,
    mic: mic.value,
    at: Date.now(),
  };
  try {
    sessionStorage.setItem('nimbo-resume-room', JSON.stringify(saved));
  } catch {}
}
watch([connected, mic, () => participants.value.find((p) => p.local)?.identity], () => {
  if (!pageLeaving) rememberRoom();
});
watch(hasRoom, (present, previous) => {
  if (previous && !present && !pageLeaving && !changingRoom) {
    clearResume();
    voice.value = undefined;
  }
});
function reportVoice(
  state: 'reconnecting' | 'left',
  identity = participants.value.find((p) => p.local)?.identity,
  location = voice.value,
) {
  if (!identity || !location) return;
  const session =
    location.origin === activeServer.value && location.member === workspace.selfId.value
      ? access.session.value
      : location.session;
  void serverFetch(location.origin, '/api/voice-state', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json', Authorization: 'Bearer ' + session },
    body: JSON.stringify({ identity, room: location.room, state }),
    keepalive: true,
  }).catch(() => {});
}
watch(workspace.ready, async (ready) => {
  if (!ready || !resumeRoom) return;
  const saved = resumeRoom;
  resumeRoom = undefined;
  if (
    (saved.origin && saved.origin !== activeServer.value) ||
    saved.member !== workspace.selfId.value ||
    !rooms.value.some((r) => r.id === saved.room && r.kind === 'voice')
  ) {
    clearResume();
    return;
  }
  form.withMic = saved.mic;
  await chooseRoom(saved.room);
  form.withMic = true;
  if (!hasRoom.value) clearResume();
  if (voice.value?.room === saved.room) reportVoice('left', saved.identity, voice.value);
});
let changingRoom = false;
const voicePresenceWatch = createVoicePresenceWatch();
watch([connected, hasRoom, voice, participants, access.session], () => {
  if (!hasRoom.value || !voice.value) {
    voicePresenceWatch.stop();
    return;
  }
  const identity = participants.value.find((p) => p.local)?.identity;
  if (!connected.value || !identity) return;
  const location = voice.value;
  const session =
    location.origin === activeServer.value && location.member === workspace.selfId.value
      ? access.session.value
      : location.session;
  voicePresenceWatch.update({ origin: location.origin, room: location.room, identity, session });
});
onBeforeUnmount(() => voicePresenceWatch.stop());
const pendingRoom = ref('');
const showJoinProgress = ref(false);
watch(
  () => joining.value && !connected.value,
  (waiting, _, onCleanup) => {
    showJoinProgress.value = false;
    if (!waiting) return;
    const timer = setTimeout(() => (showJoinProgress.value = true), 500);
    onCleanup(() => clearTimeout(timer));
  },
);
function leaveRoom() {
  clearResume();
  reportVoice('left');
  pendingRoom.value = '';
  voice.value = undefined;
  void call.leave();
}
async function returnToCall() {
  const original = voice.value;
  if (original && localVoiceRoom.value) {
    openChannelChat(original.room);
    return;
  }
  const server = personal.value.servers.find((s) => s.url === original?.origin);
  if (!original || !server) return;
  await switchServer(server);
  if (voice.value === original && locked.value && localVoiceRoom.value === original.room) {
    selectedId.value = original.room;
    navigate('/room');
  }
}
async function chooseRoom(id: string) {
  const ch = rooms.value.find((r) => r.id === id);
  if (!ch) return;
  selectedId.value = id;
  navigate('/room');
  if (ch.kind === 'text') return;
  if (joining.value || changingRoom || (id === localVoiceRoom.value && hasRoom.value)) return;
  clearResume();
  changingRoom = true;
  pendingRoom.value = id;
  const target = {
    origin: activeServer.value,
    room: id,
    title: ch.name,
    server: spaceName.value,
    member: workspace.selfId.value,
    session: access.session.value,
  };
  try {
    if (hasRoom.value) {
      reportVoice('left');
      await call.leave();
    }
    if (!authenticated.value || activeServer.value !== target.origin) return;
    voice.value = target;
    await call.join({ ...form, room: id, session: target.session });
  } finally {
    changingRoom = false;
    pendingRoom.value = '';
    if (!hasRoom.value) voice.value = undefined;
  }
}
function rawPeopleIn(id: string) {
  if (connected.value && id === localVoiceRoom.value)
    return participants.value.map((p) => ({ ...p, pending: false, reconnecting: false }));
  const others = (presenceAvailable.value ? presence.value[id]?.people || [] : [])
    .filter(
      (p) =>
        !call.isOwnConnection(activeServer.value, p.identity) &&
        !(
          connected.value &&
          localVoiceRoom.value &&
          id !== localVoiceRoom.value &&
          participants.value.some((peer) => peer.identity === p.identity)
        ),
    )
    .map((p) => ({
      ...p,
      local: false,
      speaking: false,
      mic: false,
      micKnown: false,
      camera: false,
      screen: false,
      pending: false,
    }));
  if (localVoiceRoom.value === id && pendingRoom.value === id)
    others.push({
      identity: (self.value?.id || 'local') + '.pending',
      name: form.name,
      joinedAt: Date.now(),
      local: true,
      speaking: false,
      mic: false,
      micKnown: false,
      camera: false,
      screen: false,
      pending: true,
    });
  return others;
}
function peopleIn(id: string) {
  const move = optimisticMove.value;
  const people = rawPeopleIn(id);
  if (!move || move.origin !== activeServer.value) return people;
  const filtered = people.filter((p) => p.identity !== move.identity);
  if (id === move.to)
    filtered.push(people.find((p) => p.identity === move.identity) || move.person);
  return filtered;
}
watch([presence, participants, connected, localVoiceRoom], () => {
  const move = optimisticMove.value;
  if (
    move &&
    rawPeopleIn(move.to).some((p) => p.identity === move.identity) &&
    !rawPeopleIn(move.from).some((p) => p.identity === move.identity)
  )
    finishMoveVisual();
});
watch(rooms, () => {
  if (!workspace.ready.value) return;
  if (
    hasRoom.value &&
    localVoiceRoom.value &&
    !rooms.value.some((r) => r.id === localVoiceRoom.value)
  ) {
    clearResume();
    void call.leave(workspace.channelVisibility.value ? 'Комната недоступна' : 'Комната удалена администратором.');
  }
  if (!rooms.value.some((r) => r.id === selectedId.value)) {
    const requested = new URLSearchParams(window.location.search).get('room');
    selectedId.value =
      rooms.value.find((r) => r.id === requested)?.id || firstChannel.value?.id || '';
  }
  void workspace.selectText(showConversation.value ? selectedId.value : '');
});
watch(
  () => messages.value.at(-1)?.id,
  async () => {
    const el = chatList.value;
    if (!el) return;
    const nearBottom = el.scrollHeight - el.scrollTop - el.clientHeight < 110;
    await nextTick();
    if (nearBottom) el.scrollTop = el.scrollHeight;
  },
);
watch(selectedId, async () => {
  await nextTick();
  if (chatList.value) chatList.value.scrollTop = chatList.value.scrollHeight;
});

async function sendMessage(replyTo = '', mentions: Mention[] = [], files?: File[]) {
  const id = activeServer.value + '|' + selectedId.value,
    snapshot = draft.value;
  const accepted = await workspace.send(
    snapshot.text,
    replyTo,
    mentions,
    files,
    undefined,
    snapshot.format,
  );
  if (accepted && drafts[id] === snapshot) delete drafts[id];
  return accepted;
}
function timeLabel(value: number) {
  return new Intl.DateTimeFormat(locale.value, {
    hour: '2-digit',
    minute: '2-digit',
    day: 'numeric',
    month: 'short',
  }).format(value);
}
async function copyInvite() {
  try {
    await navigator.clipboard.writeText(invitationUrl.value);
    copied.value = 'Ссылка скопирована';
  } catch {
    copied.value = 'Не удалось скопировать. Ссылку можно выделить вручную.';
  }
}
function openInvite() {
  copied.value = '';
  invite.value?.showModal();
}
function beforeUnload() {
  rememberRoom();
  // LiveKit also handles beforeunload and clears the local identity. Send the
  // authenticated keepalive before that happens; pagehide remains a fallback.
  pageLeaving = true;
  reportVoice('left');
}
function pageHide() {
  rememberRoom();
  pageLeaving = true;
  reportVoice('left');
  void call.leave();
}
function pageShow(event: PageTransitionEvent) {
  if (event.persisted) window.location.reload();
}
let restoreTimer: ReturnType<typeof setTimeout> | undefined,
  restoreAttempts = 0;
async function restoreSignIn() {
  clearTimeout(restoreTimer);
  if (restoring.value || authenticated.value) return;
  const run = ++restoreRun;
  const origin = activeServer.value;
  const linked = signInTarget.value === origin;
  const ownEntry = personal.value.servers.find((s) => s.url === origin);
  const local = origin === clientOrigin ? profileLibrary.currentEntry() : undefined;
  const cookieMemberId = !ownEntry && local?.cookie?.origin === origin ? local.cookie.memberId : '';
  const legacyCookieName = !ownEntry && !cookieMemberId ? local?.legacyCookieName : '';
  const ok = await access.restore({
    savedKey: ownEntry?.profileKey,
    cookieMemberId,
    legacyCookieName,
    // A return link proves the selected profile's membership. A cookie alone
    // may belong to another profile used in this browser.
    profileOnly: !!personal.value.name && (linked || !ownEntry),
  });
  if (run !== restoreRun || origin !== activeServer.value) return;
  resolvingEntry.value = false;
  if (ok) {
    if (legacyCookieName && personal.value.servers.length) {
      // 0.5.23 recorded only a nickname for this cookie. Its holder cannot
      // inherit another server's transferable credentials, even with the same name.
      const member = access.member.value;
      if (!member?.id) {
        access.reset();
        return;
      }
      const cookieProfile = {
        ...blankProfile(),
        name: member.name,
        avatar: member.avatar || '',
        language: personal.value.language,
      };
      try {
        profileLibrary.separateLegacyCookie(cookieProfile, { origin, memberId: member.id });
        applyPersonal(cookieProfile);
      } catch (e) {
        access.reset();
        transferNote.value =
          e instanceof Error ? e.message : 'Профиль не сохранился в браузере. Скачайте его файл.';
        return;
      }
    }
    restoreAttempts = 0;
    finishSignIn();
  } else if (restoreFailed.value) {
    restoreTimer = setTimeout(
      () => void restoreSignIn(),
      Math.min(15000, 3000 * ++restoreAttempts),
    );
  } else if (
    !linked &&
    !ownEntry &&
    personal.value.name &&
    !form.password &&
    currentPath.value !== '/login'
  ) {
    localProfileOpen.value = true;
  }
}
function connectionOnline() {
  if (restoreFailed.value && !authenticated.value) void restoreSignIn();
}
onMounted(() => {
  if (enrollmentPage) return;
  readPath();
  try {
    form.name = localStorage.getItem('nimbo-name') || '';
  } catch {
    /* optional preference */
  }
  if (!connectingProfile) {
    if (profileLibrary.current()) applyPersonal(profileLibrary.current()!);
    void restoreSignIn();
  }
  window.addEventListener('online', connectionOnline);
  void devices.refresh();
  window.addEventListener('beforeunload', beforeUnload);
  window.addEventListener('pagehide', pageHide);
  window.addEventListener('pageshow', pageShow);
  window.addEventListener('hashchange', readPath);
  const timeout = setTimeout(() => configController.abort(), 10000);
  void apiFetch('/api/config', { signal: configController.signal })
    .then(async (response) => {
      if (!response.ok) throw new Error();
      const requested = new URLSearchParams(window.location.search).get('room');
      if (!selectedId.value && workspace.ready.value)
        selectedId.value =
          rooms.value.find((room) => room.id === requested)?.id || firstChannel.value?.id || '';
    })
    .catch(() => {
      status.value = 'Сервис пока недоступен. Попробуйте обновить страницу.';
    })
    .finally(() => clearTimeout(timeout));
});
onBeforeUnmount(() => {
  ++restoreRun;
  serverSwitchAbort?.abort();
  clearTimeout(restoreTimer);
  window.removeEventListener('online', connectionOnline);
  configController.abort();
  workspace.stop();
  access.reset();
  window.removeEventListener('beforeunload', beforeUnload);
  window.removeEventListener('pagehide', pageHide);
  window.removeEventListener('pageshow', pageShow);
  window.removeEventListener('hashchange', readPath);
  void call.leave();
  devices.dispose();
});
</script>

<template>
  <div
    v-if="switchingServer || switchError"
    class="server-switch-status"
    role="status"
    :aria-busy="!!switchingServer"
  >
    <span>{{
      switchingServer ? t('ConnectingTo') + ' ' + switchingServer : uiMessage(switchError)
    }}</span
    ><button v-if="switchingServer" class="text-button" @click="serverSwitchAbort?.abort()">
      {{ t('Cancel') }}</button
    ><button v-else class="text-button" @click="switchError = ''">{{ t('Close') }}</button>
  </div>
  <EnrollmentPage v-if="enrollmentPage" />
  <SessionRecovery
    v-else-if="!authenticated && restoreFailed"
    :failed="restoreFailed"
    :busy="restoring"
    @retry="restoreSignIn"
  />
  <main
    v-else-if="!authenticated && (resolvingEntry || restoring)"
    class="auth-page"
    aria-busy="true"
  >
    <span class="brand" role="status" :aria-label="t('LoadingNimbo')">nimbo<span>.</span></span>
  </main>
  <main v-else-if="!authenticated && localProfileOpen" class="local-profile-home">
    <header>
      <a class="brand" href="#/profile">nimbo.</a
      ><button class="text-button" @click="loginSavedProfile" :disabled="authenticating">
        {{ t('WebSignInToThisServer') }}
      </button>
    </header>
    <h1>{{ t('Profile') }}</h1>
    <ProfilePanel
      @open-server="switchServer"
      :name-label="t('ProfileName')"
      :name="personal.name"
      :avatar="personal.avatar"
      :servers="personal.servers"
      :save-servers="saveServers"
      :leave-server="leaveServer"
      :profiles="profileLibrary.entries.value"
      :active-profile-id="profileLibrary.activeId.value"
      :add-profile="addLocalProfile"
      :switch-profile="switchLocalProfile"
      :remove-profile="removeLocalProfile"
      :save="saveLocalProfile"
      :export-file="exportProfile"
      @logout="localProfileOpen = false"
    />
    <p v-if="transferNote" class="field-help" role="status">{{ uiMessage(transferNote) }}</p>
  </main>
  <main v-else-if="!authenticated" class="auth-page">
    <div class="auth-brand">
      <span class="brand">nimbo<span>.</span></span>
    </div>
    <section class="auth-form" aria-labelledby="login-title">
      <div class="modal-symbol"><AppIcon name="sound" :size="26" /></div>
      <h1 id="login-title">{{ t('SignInToNimbo') }}</h1>
      <p class="modal-intro">
        {{ t('SignInWithYourNimboFileTo') }}
      </p>
      <form @submit.prevent="signIn">
        <label class="file-button restore-profile"
          >{{ t('SignInWithANimboFile')
          }}<input
            type="file"
            accept=".nimbo,.json,application/json,application/octet-stream"
            :disabled="authenticating || decrypting"
            @change="loadProfile"
        /></label>
        <div v-if="encryptedImport" class="editor-fill">
          <strong>{{ t('ProtectedProfile') }}</strong
          ><label
            >{{ t('FilePassword')
            }}<PasswordInput
              v-model="importPassword"
              autocomplete="off"
              maxlength="256"
              :disabled="decrypting"
              @keydown.enter.prevent="unlockImport" /></label
          ><button
            type="button"
            class="soft-button"
            :disabled="decrypting || !importPassword"
            @click="unlockImport"
          >
            {{ decrypting ? t('Decrypting') : t('OpenProfile') }}</button
          ><button type="button" class="text-button" :disabled="decrypting" @click="cancelImport">
            {{ t('Cancel') }}
          </button>
        </div>
        <div v-if="importPreview" class="editor-fill">
          <strong>{{ importPreview.name }}</strong>
          <p class="field-help">
            {{ t('WebServersInTheFile') }} {{ importPreview.servers.length
            }}{{ t('WebThisProfileWillBeSavedInThisBrowserYour') }}
          </p>
          <button type="button" class="soft-button" @click="acceptImport">
            {{ t('WebSignInWithThisProfile') }}</button
          ><button type="button" class="text-button" @click="importPreview = undefined">
            {{ t('Cancel') }}
          </button>
        </div>
        <p v-if="transferNote" class="field-help" role="status">{{ uiMessage(transferNote) }}</p>
        <p v-if="accessError" class="form-error" role="alert">{{ uiMessage(accessError) }}</p>
        <p class="auth-code-divider">{{ t('OrSignInWithAnInvitationCode') }}</p>
        <label v-if="profileLibrary.entries.value.length"
          >{{ t('SavedProfile')
          }}<select
            :value="profileLibrary.activeId.value"
            :disabled="authenticating"
            @change="selectLoginProfile"
          >
            <option v-if="!profileLibrary.activeId.value" value="" disabled>
              {{ t('WebChooseAProfile') }}
            </option>
            <option v-for="entry in profileLibrary.entries.value" :key="entry.id" :value="entry.id">
              {{ entry.profile.name }}
            </option>
          </select></label
        >
        <label
          >{{ t('YourName')
          }}<input
            v-model="form.name"
            :disabled="authenticating"
            required
            maxlength="40"
            autocomplete="nickname"
            :placeholder="t('WhatShouldWeCallYou')"
        /></label>
        <label
          >{{ t('CodeOrInvitationLink')
          }}<input
            v-model="form.password"
            @paste="pasteLoginLink"
            @input="useLoginLink(($event.target as HTMLInputElement).value)"
            :disabled="authenticating"
            type="password"
            :required="!returnWithProfile"
            minlength="16"
            maxlength="2048"
            autocomplete="current-password"
            :placeholder="t('CodeFromTheOrganizer')"
        /></label>
        <p v-if="signInTarget" class="field-help">{{ t('WebTargetServer', signInTarget) }}</p>
        <button type="submit" class="primary wide" :disabled="authenticating">
          {{ authenticating ? t('WebCheckingCode') : t('SignInToNimbo')
          }}<AppIcon name="arrow" :size="18" />
        </button>
      </form>
      <p class="field-help">
        {{ t('YourMicrophoneTurnsOnWhenYouJoin') }}
      </p>
    </section>
  </main>

  <div
    v-show="authenticated"
    :inert="switchingServer ? true : undefined"
    class="app-shell has-member-panel"
    :class="{
      'with-members': membersExpanded,
      'channels-open': navigationOpen,
    }"
  >
    <button
      v-if="navigationOpen"
      class="nav-scrim"
      :aria-label="t('Close')"
      @click="navigationOpen = false"
    ></button>
    <aside class="sidebar" id="channel-rail" @keydown.esc="navigationOpen = false">
      <div class="sidebar-brand-row">
        <a class="brand" href="#/room" @click.prevent="openHome">nimbo<span>.</span></a
        ><ServerSwitcher
          :servers="personal.servers"
          @open="switchServer"
          @refresh="refreshServerNames"
        />
      </div>
      <div class="server-summary">
        <a
          class="workspace"
          href="#/room"
          @click.prevent="openHome"
          :aria-label="spaceName + t('WebOpenTheFirstChat')"
        >
          <div class="workspace-badge">
            <div class="workspace-icon">
              <img
                v-if="workspace.avatar.value"
                :src="workspace.avatar.value"
                :alt="t('WebServerAvatar')"
              />
              <template v-else
                >{{ Array.from(spaceName.trim())[0]?.toUpperCase() || 'N'
                }}<b aria-hidden="true">.</b></template
              >
            </div>
            <span
              class="network-dot"
              :class="networkIndicator.color"
              :title="
                workspace.latency.value && networkIndicator.color === 'green'
                  ? workspace.latency.value + ' ' + t('Ms')
                  : networkIndicator.label
              "
              :aria-label="networkIndicator.label"
              role="status"
            ></span>
          </div>
          <div>
            <div class="server-heading">
              <strong>{{ spaceName }}</strong>
            </div>
            <span>{{ workspace.description.value || t('APlaceForFriends') }}</span>
          </div>
        </a>
        <button
          class="icon-button people-toggle"
          type="button"
          aria-controls="server-members"
          :aria-expanded="membersExpanded"
          :aria-label="t('WebServerMembers')"
          :title="t('WebServerMembers')"
          @click="toggleMembers"
        >
          <AppIcon name="users" :size="18" />
        </button>
        <span
          class="network-warning"
          role="status"
          :class="networkIndicator.color"
          :title="networkIndicator.label"
          >{{
            networkIndicator.color === 'red' || networkIndicator.color === 'yellow'
              ? networkIndicator.label
              : ''
          }}</span
        >
      </div>
      <div class="channel-scroll">
        <div
          class="channel-section"
          v-for="group in workspace.sectionOrder.value
            .map((id) => workspace.sections.value.find((s) => s.id === id)!)
            .filter(Boolean)"
          :key="group.id"
        >
          <div v-if="group.name" class="channel-label">
            <span>{{ group.name }}</span>
          </div>
          <nav class="channels" :aria-label="group.name || t('Channels')">
            <template
              v-for="room in rooms.filter((c) => (c.section || c.kind) === group.id)"
              :key="room.id"
            >
              <div
                v-if="room.kind === 'voice'"
                class="channel-item"
                :class="{ 'voice-drop-target': dropRoom === room.id }"
                @dragover="dragOverRoom($event, room.id)"
                @dragleave="leaveDropRoom"
                @drop="dropPerson($event, room.id)"
              >
                <div
                  class="voice-channel-row"
                  :class="{
                    selected: selectedId === room.id,
                    'can-read': workspace.voiceChat.value,
                  }"
                >
                  <button
                    class="voice-channel-open"
                    :disabled="joining"
                    :aria-label="
                      (connected && localVoiceRoom === room.id
                        ? t('Open') + ' '
                        : t('WebConnect') + ' ') + room.name
                    "
                    @click="chooseRoom(room.id)"
                  >
                    <span v-if="workspace.channelVisibility.value && room.viewRoleIds?.length" class="channel-visibility-icon">
                      <AppIcon :name="room.icon || 'sound'" :size="18" />
                      <ChannelVisibilityMark />
                    </span>
                    <AppIcon v-else :name="room.icon || 'sound'" :size="18" />
                    <span
                      v-if="unread.has(room.id)"
                      class="voice-unread"
                      role="img"
                      :aria-label="t('UnreadMessages')"
                    ></span
                    ><span>{{ room.name }}</span></button
                  ><button
                    v-if="workspace.voiceChat.value"
                    type="button"
                    class="voice-read"
                    :class="{
                      'has-notification': workspace.notifications.value.some(
                        (n) => n.channel === room.id,
                      ),
                    }"
                    :aria-label="t('OpenRoomChat') + ' · ' + room.name"
                    :title="t('OpenRoomChat')"
                    @click="openChannelChat(room.id)"
                  >
                    <AppIcon name="chat" :size="16" /></button
                  ><span
                    v-if="peopleIn(room.id).length && workspace.duration(room.id)"
                    class="activity-time"
                    :title="t('RoomActivityTime')"
                    >{{ workspace.duration(room.id) }}</span
                  ><button
                    v-if="locked && localVoiceRoom === room.id"
                    class="voice-channel-exit"
                    :aria-label="t('LeaveRoom') + ' ' + room.name"
                    :title="t('LeaveRoom2')"
                    @click="leaveRoom"
                  >
                    <AppIcon name="exit" :size="18" />
                  </button>
                </div>
                <ul v-if="peopleIn(room.id).length" class="channel-people">
                  <li
                    v-for="person in peopleIn(room.id)"
                    :key="person.identity"
                    :class="{
                      'voice-dragging': dragPerson?.identity === person.identity,
                      speaking: person.speaking,
                      pending: person.pending && showJoinProgress,
                      reconnecting: person.reconnecting,
                    }"
                    :draggable="
                      canMovePerson(person.identity) && !person.pending && !person.reconnecting
                    "
                    :tabindex="canMovePerson(person.identity) ? 0 : undefined"
                    @dragstart="startPersonDrag($event, person.identity, room.id)"
                    @dragend="endPersonDrag"
                    @keydown.shift.f10.prevent="openVolume(person)"
                    @contextmenu.prevent="openVolume(person, $event)"
                  >
                    <span class="avatar tiny"
                      ><img v-if="avatarFor(person)" :src="avatarFor(person)" alt="" /><template
                        v-else
                        >{{ initials(person.name) }}</template
                      ></span
                    ><span
                      >{{ person.name }}{{ isOwnProfile(person) ? ' ' + t('You') : ''
                      }}<small v-if="person.pending && showJoinProgress">{{
                        t('WebConnecting')
                      }}</small
                      ><small v-else-if="person.reconnecting">{{
                        t('WebReconnecting')
                      }}</small></span
                    ><span class="person-media-hints"
                      ><AppIcon
                        v-if="person.micKnown && !person.mic"
                        name="mic-off"
                        :size="12" /><AppIcon
                        v-if="person.camera"
                        name="camera"
                        :size="12" /><AppIcon v-if="person.screen" name="screen" :size="12"
                    /></span>
                  </li>
                </ul>
              </div>

              <button
                v-else
                :class="{ selected: selectedId === room.id }"
                @click="chooseRoom(room.id)"
              >
                <span class="text-channel-icon" :class="{ 'restricted-channel': workspace.channelVisibility.value && room.viewRoleIds?.length }" :title="t('TextChannel')">
                  <AppIcon :name="room.icon || 'hash'" :size="18" />
                  <span class="text-only-mark" role="img" :aria-label="t('TextChannel')">
                    <svg width="11" height="11" viewBox="0 0 12 12" fill="none" aria-hidden="true">
                      <path
                        d="M5 1.5 3.5 10.5M8.5 1.5 7 10.5M1.8 4.5h9M1.2 7.5h9"
                        stroke="currentColor"
                        stroke-width="1.35"
                        stroke-linecap="round"
                      />
                    </svg>
                  </span>
                  <ChannelVisibilityMark v-if="workspace.channelVisibility.value && room.viewRoleIds?.length" />
                  <span
                    v-if="unread.has(room.id)"
                    class="channel-unread-dot"
                    role="img"
                    :aria-label="t('UnreadMessages')"
                  ></span> </span
                ><span>{{ room.name }}</span
                ><small
                  v-if="workspace.notifications.value.some((n) => n.channel === room.id)"
                  class="channel-mention"
                  :aria-label="t('UnreadMentionsOrReplies')"
                ></small>
              </button>
            </template>
          </nav>
        </div>
        <p v-if="!rooms.length" class="field-help">{{ t('WebNoRoomsYet') }}</p>
      </div>
      <div class="sidebar-space"></div>
      <div class="profile-area">
        <div class="profile-row">
          <button class="profile" :aria-label="t('MyProfile')" @click="navigate('/profile')">
            <span class="avatar small"
              ><img v-if="profileAvatar" :src="profileAvatar" alt="" /><template v-else>{{
                initials(form.name)
              }}</template></span
            ><span class="profile-text"
              ><strong>{{ form.name }}</strong></span
            ></button
          ><button
            class="icon-button"
            :aria-label="t('Settings')"
            :aria-description="updateNotice.unread.value ? t('WebUpdateAvailable') : undefined"
            :title="updateNotice.unread.value ? t('WebSettingsUpdateAvailable') : t('Settings')"
            @click="navigate('/settings/general')"
          >
            <span class="settings-icon">
              <AppIcon name="settings" :size="19" />
              <i v-if="updateNotice.unread.value" class="update-dot" aria-hidden="true"></i>
            </span>
          </button>
        </div>
      </div>
    </aside>

    <div
      class="main-column"
      :class="{
        'room-view': page === '/room',
        'chat-view': page === '/room' && chatOnly,
        'voice-layout': page === '/room' && splitCall,
        'call-stacked': splitCall && chatTrack === null,
      }"
      :style="splitCall && chatTrack ? { '--call-chat-track': chatTrack + 'px' } : undefined"
    >
      <header class="topbar">
        <div class="topbar-leading">
          <button
            class="open-navigation icon-button"
            aria-controls="channel-rail"
            :aria-expanded="navigationOpen"
            :aria-label="t('Channels')"
            @click="navigationOpen = true"
          >
            <svg
              viewBox="0 0 24 24"
              width="20"
              height="20"
              fill="none"
              stroke="currentColor"
              stroke-width="1.6"
              stroke-linecap="round"
            >
              <path d="M4 6h16M4 12h16M4 18h16" />
            </svg>
          </button>
          <div v-if="page === '/room'" class="compact-room-title">
            <AppIcon :name="selectedChannel?.icon || (isText ? 'hash' : 'sound')" :size="21" />
            <h1 class="chat-title-label">
              {{ roomTitle
              }}<span
                v-if="
                  showConversation &&
                  workspace.notifications.value.some((n) => n.channel === selectedId)
                "
                class="chat-title-dot"
                role="status"
                :aria-label="t('UnreadMentionsOrReplies')"
              ></span>
            </h1>
            <ChatNotificationToggle
              v-if="chatOnly"
              :enabled="chatAlerts.subscriptions.value.includes(selectedId)"
              @toggle="chatAlerts.toggle(selectedId)"
            /><span v-if="!isText" class="room-member-count">{{
              peopleIn(selectedId).length
            }}</span>
          </div>
          <h1 v-else-if="settingsOpen" id="settings-title" class="settings-heading">
            {{ t('Settings') }} <span>·</span>
            {{ uiMessage(sections.find((s) => s.id === section)?.name)
            }}<template v-if="section === 'workspace'"
              ><span>·</span><small>{{ members.length }}</small></template
            >
          </h1>
          <h1 v-else id="profile-title" class="settings-heading">{{ t('Profile') }}</h1>
        </div>
        <div id="chat-call-controls" v-show="compactDock" class="chat-call-controls"></div>
        <div class="topbar-actions">
          <button
            v-if="settingsOpen || page === '/profile'"
            class="text-button"
            @click="navigate('/room')"
          >
            <AppIcon name="back" :size="17" />{{ t('BackToRoom') }}
          </button>
        </div>
      </header>
      <main v-show="page === '/room'" class="room-stage">
        <div class="room-page">
          <p v-if="workspaceError" class="form-error" role="alert">
            {{ uiMessage(workspaceError) }}
          </p>
          <p v-if="storageNote" class="form-error" role="alert">{{ uiMessage(storageNote) }}</p>
          <div v-show="!chatOnly" class="room-body">
            <section class="stage-content" :aria-label="t('WebVoiceRoomParticipants')">
              <div v-if="(!connected || !viewingCall) && waitingPeople.length" class="waiting-grid">
                <article v-for="person in waitingPeople" :key="person.identity" class="person-card">
                  <div class="avatar">
                    <img v-if="person.avatar" :src="person.avatar" alt="" /><template v-else>{{
                      initials(person.name)
                    }}</template>
                  </div>
                  <strong>{{ person.name }}{{ person.ownProfile ? ' ' + t('You') : '' }}</strong
                  ><small v-if="person.reconnecting">{{ t('WebParticipantReconnecting') }}</small>
                </article>
                <button class="join-person" :disabled="joining" @click="chooseRoom(selectedId)">
                  <span class="avatar"><AppIcon name="plus" :size="24" /></span
                  ><span>{{
                    showJoinProgress && viewingCall ? t('WebConnecting') : t('Join')
                  }}</span>
                </button>
              </div>
              <button
                v-else-if="!connected || !viewingCall"
                type="button"
                class="empty-room join-room-area"
                :disabled="joining || !selectedChannel || isText"
                :aria-label="t('WebJoinRoom') + ' ' + roomTitle"
                @click="chooseRoom(selectedId)"
              >
                <strong>{{
                  showJoinProgress && viewingCall
                    ? t('ConnectingToTheConversation')
                    : t('JoinTheConversation')
                }}</strong>
              </button>
              <div class="live-gallery" v-show="connected && viewingCall">
                <CallStage
                  :follow-remote-screen="foreignVoice"
                  :muted-screens="call.mutedScreens.value"
                  :audible-screens="call.audibleScreens.value"
                  @toggle-screen-playback="call.toggleScreenPlayback"
                  :screen-audio="call.screenAudio.value"
                  :screen-audio-available="call.screenAudioAvailable.value"
                  :screen-audio-busy="!!call.pending.value"
                  :screen-viewers="call.screenViewers.value"
                  @toggle-screen-audio="call.toggleScreenAudio"
                  :people="stagePeople"
                  @person-menu="openVolume"
                  @moderate-media="moderateMedia"
                  :moderation-busy="mediaModerationBusy"
                  :tiles="videoTiles"
                  :visible="connected && page === '/room' && !isText && viewingCall"
                  :bind-video-host="call.bindVideoHost"
                  :refresh-video-layout="call.refreshVideoLayout"
                />
              </div>
              <div v-if="call.screenAudioNote.value" class="field-help media-hint" role="status">
                {{ uiMessage(call.screenAudioNote.value) }}
                <button
                  class="icon-button"
                  type="button"
                  :aria-label="t('Close')"
                  @click="call.screenAudioNote.value = ''"
                >
                  <AppIcon name="close" :size="16" />
                </button>
              </div>
              <p v-if="mediaModerationError" class="field-help" role="alert">
                {{ uiMessage(mediaModerationError) }}
              </p>
              <p
                v-if="!locked && status && !/^(Выберите комнату|Вы вышли из комнаты)/.test(status)"
                class="room-status"
                role="alert"
              >
                {{ uiMessage(status) }}
              </p>
            </section>
          </div>
          <section v-show="showConversation" id="room-conversation" class="conversation">
            <h2 v-if="splitCall" class="conversation-title">
              <AppIcon name="chat" :size="17" />{{ t('ChannelChatTitle') }}
              <ChatNotificationToggle
                :enabled="chatAlerts.subscriptions.value.includes(selectedId)"
                @toggle="chatAlerts.toggle(selectedId)"
              />
            </h2>
            <ChatPanel
              :scroll-request="homeScrollRequest"
              :file-drafts="activeFileDrafts"
              :key="activeServer"
              :pending-messages="
                workspace.pendingMessages.value.filter((p) => p.channel === selectedId)
              "
              :retry-pending="workspace.retryPending"
              :dismiss-pending="workspace.dismissPending"
              :edit-message="workspace.editMessage"
              :can-write="workspace.canWrite.value"
              :request="workspace.request"
              :download-file="workspace.downloadFile"
              :load-file="workspace.loadFile"
              :avatars="avatars"
              :members="members"
              :roles="workspace.roles.value"
              :active="page === '/room' && showConversation"
              :unread-message="
                unread.has(selectedId) ? workspace.chatActivity.value[selectedId]?.id : undefined
              "
              @read-messages="markRead(selectedId, $event)"
              :unread-mentions="
                workspace.notifications.value
                  .filter((n) => n.channel === selectedId)
                  .map((n) => n.id)
              "
              @read-mentions="workspace.readMentions"
              :model-value="draft.text"
              :format="draft.format"
              @draft-change="drafts[draftKey] = $event"
              :messages="messages"
              :can-moderate="workspace.can('manage_chat')"
              :muted-until="workspace.chatMutedUntil.value"
              :remove-message="workspace.removeMessage"
              :channel="selectedId"
              :self-id="workspace.selfId.value"
              :has-more="workspace.hasMore.value"
              :loading-older="workspace.loadingOlder.value"
              :load-older="workspace.loadOlder"
              :sending="sending"
              :reaction-busy="workspace.reactionBusy.value"
              :send-message="sendMessage"
              @react="workspace.react"
              @member-menu="
                (message, event) =>
                  openVolume({ identity: message.authorId, name: message.name }, event)
              "
            />
          </section>
          <p
            v-if="
              voiceChat &&
              !locked &&
              status &&
              !/^(Выберите комнату|Вы вышли из комнаты)/.test(status)
            "
            class="room-status voice-status"
            role="alert"
          >
            {{ uiMessage(status) }}
          </p>
        </div>
      </main>
      <main v-show="settingsOpen" class="settings-page" aria-labelledby="settings-title">
        <div class="settings-layout">
          <nav class="settings-nav" :aria-label="t('WebSettingsSections')">
            <a
              v-for="item in sections"
              :key="item.id"
              :href="`#/settings/${item.id}`"
              :aria-current="section === item.id ? 'page' : undefined"
              :class="{ selected: section === item.id }"
              @click.prevent="navigate(`/settings/${item.id}`)"
              ><AppIcon :name="item.icon" :size="19" />{{ uiMessage(item.name) }}</a
            >
          </nav>
          <div class="settings-content">
            <section v-show="section === 'general'" class="general-settings">
              <label for="language">{{ t('Language') }}</label
              ><AppSelect
                id="language"
                :label="t('Language')"
                :model-value="personal.language || 'system'"
                :options="[
                  { value: 'system', label: t('SystemLanguage') },
                  { value: 'ru', label: t('Russian') },
                  { value: 'en', label: t('English') },
                ]"
                @update:model-value="setLanguage"
              />
              <p v-if="languageError" class="form-error" role="alert">
                {{ t('WebSettingsSaveLanguage') }}
              </p>
              <StorageSettings
                :key="activeServer"
                v-if="section === 'general' && self?.role === 'owner'"
                :request="workspace.mutate"
              /><ServerUpdates
                :key="updateNoticeKey"
                v-if="section === 'general' && updateNoticeKey"
                :notice="updateNotice"
                :request="workspace.request"
              />
            </section>
            <section v-show="section === 'audio'" :aria-label="t('Sound')">
              <label for="microphone">{{ t('Microphone') }}</label
              ><AppSelect
                id="microphone"
                :label="t('Microphone')"
                :model-value="inputId"
                :options="inputOptions"
                :disabled="busy || joining"
                @update:model-value="devices.selectInput"
              /><label for="output">{{ t('HeadphonesSpeakers') }}</label
              ><AppSelect
                id="output"
                :label="t('HeadphonesSpeakers')"
                :model-value="outputId"
                :options="outputOptions"
                :disabled="!supportsOutput || busy || joining"
                @update:model-value="devices.selectOutput"
              /><SoftButton
                class="refresh-devices"
                :disabled="busy || joining"
                @click="devices.refresh(true)"
              >
                {{ busy ? t('CheckingDevices') : t('RefreshDeviceList') }}
              </SoftButton>
              <p v-if="note" class="field-help" role="status">{{ uiMessage(note) }}</p>
              <p v-if="locked" class="field-help">
                {{ t('WebActiveSource') }} {{ devices.actualInput.value }}
              </p>
              <AudioLabPanel
                v-if="AudioLabPanel"
                :devices="devices"
                :disabled="busy || joining || !!pending"
              /><AudioTests
                :noise-engine="
                  devices.lab.suppression.value && devices.lab.engine.value !== 'browser'
                    ? devices.lab.engine.value
                    : undefined
                "
                :capture-options="devices.captureOptions()"
                :input-id="inputId"
                :output-id="outputId"
                :active="page === '/settings/audio'"
                :in-call="locked"
              />
            </section>
            <section v-show="section === 'video'" :aria-label="t('Video')">
              <label for="camera-device">{{ t('Camera') }}</label
              ><AppSelect
                id="camera-device"
                :label="t('Camera')"
                :model-value="cameraId"
                :options="cameraOptions"
                :disabled="busy || joining || !!pending || call.effects.busy.value"
                @update:model-value="call.selectCamera"
              />
              <h3 class="effects-title">{{ t('Effects') }}</h3>
              <EffectPicker
                :strength="call.effects.strength.value"
                @strength="call.effects.setStrength"
                :enabled="call.effects.enabled.value"
                :busy="call.effects.busy.value || !!pending || joining"
                @select="
                  (value) => {
                    if (value !== call.effects.enabled.value) call.effects.toggle();
                  }
                "
              />
              <p v-if="call.effects.note.value" class="field-help" role="status">
                {{ uiMessage(call.effects.note.value) }}
              </p>
              <p v-if="!supportsScreen" class="field-help">{{ uiMessage(screenUnavailable) }}</p>
            </section>
            <HotkeySettings
              v-if="section === 'hotkeys'"
              :bindings="hotkeys.bindings.value"
              :note="hotkeys.note.value"
              :set="hotkeys.set"
              :reset="hotkeys.reset"
            />
            <div v-if="section === 'workspace'" class="people-settings">
              <div class="people-settings-primary">
                <div class="people-settings-block">
                  <h2>{{ t('ManageRoles') }}</h2>
                  <RoleEditor
                    :roles="workspace.roles.value"
                    :self="self"
                    :members="members"
                    :mutate="workspace.mutate"
                  />
                </div>
                <div
                  v-if="workspace.can('manage_server')"
                  id="invitations-settings"
                  class="people-settings-block"
                >
                  <h2>{{ t('Invitations') }}</h2>
                  <InvitationSettings
                    :key="activeServer"
                    :invitations="workspace.invitations.value"
                    :request="workspace.mutate"
                  />
                </div>
              </div>
              <div class="people-settings-block people-settings-members">
                <h2>{{ t('ManageMembers') }}</h2>
                <WorkspaceSettings
                  :key="activeServer + section"
                  view="workspace"
                  :roles="workspace.roles.value"
                  :avatar="workspace.avatar.value"
                  :sections="workspace.sections.value"
                  :section-order="workspace.sectionOrder.value"
                  :name="spaceName"
                  :description="workspace.description.value"
                  :channels="rooms"
                  :members="members"
                  :avatars="avatars"
                  :self="self"
                  :owner-exists="ownerExists"
                  :mutate="workspace.mutate"
                />
              </div>
            </div>
            <WorkspaceSettings
              :key="activeServer + section"
              v-if="section === 'channels'"
              view="channels"
              :voice-chat="workspace.voiceChat.value"
              :channel-visibility="workspace.channelVisibility.value"
              :roles="workspace.roles.value"
              :avatar="workspace.avatar.value"
              :sections="workspace.sections.value"
              :section-order="workspace.sectionOrder.value"
              :name="spaceName"
              :description="workspace.description.value"
              :channels="rooms"
              :members="members"
              :avatars="avatars"
              :self="self"
              :owner-exists="ownerExists"
              :mutate="workspace.mutate"
            />
          </div>
        </div>
      </main>

      <main
        v-if="page === '/profile'"
        class="settings-page profile-page"
        aria-labelledby="profile-title"
      >
        <div class="profile-content">
          <ProfilePanel
            @open-server="switchServer"
            :requested-server="requestedServer"
            @received-server="requestedServer = undefined"
            :name="form.name"
            :avatar="profileAvatar"
            :servers="personal.servers"
            :current-role="self?.role"
            :save-servers="saveServers"
            :leave-server="leaveServer"
            :profiles="profileLibrary.entries.value"
            :active-profile-id="profileLibrary.activeId.value"
            :add-profile="addLocalProfile"
            :switch-profile="switchLocalProfile"
            :remove-profile="removeLocalProfile"
            :save="saveProfile"
            :export-file="exportProfile"
            @logout="signOut"
          />
          <p v-if="transferNote" class="field-help" role="status">{{ uiMessage(transferNote) }}</p>
        </div>
      </main>
      <!-- Audio is deliberately outside all page visibility containers. -->
      <div ref="audio" class="call-audio-host"></div>
      <div ref="videos" class="media-parking" hidden aria-hidden="true"></div>
      <CallChatDivider v-if="page === '/room' && splitCall" @layout="chatTrack = $event" />
      <Teleport defer to="#chat-call-controls" :disabled="!compactDock"
        ><footer v-show="locked" class="call-dock" :class="{ 'call-dock-compact': compactDock }">
          <div class="controls-row">
            <button
              v-if="voice && (foreignVoice || compactDock)"
              class="call-origin"
              :title="t('ReturnToCall') + ' ' + voice.server + ' · ' + voice.title"
              @click="returnToCall"
            >
              <small>{{ voice.server }}</small
              ><strong>{{ voice.title }}</strong>
            </button>
            <div class="control-group icon-controls">
              <button
                :disabled="!connected || !!pending"
                :aria-label="mic ? t('MuteMicrophone') : t('UnmuteMicrophone')"
                :title="mic ? t('MuteMicrophone') : t('UnmuteMicrophone')"
                :aria-pressed="mic"
                :class="{ active: mic }"
                @click="call.toggle('mic')"
              >
                <AppIcon :name="mic ? 'mic' : 'mic-off'" :size="22" />
              </button>
              <button
                :disabled="!connected || !!pending"
                :aria-label="camera ? t('TurnOffCamera') : t('TurnOnCamera')"
                :title="camera ? t('TurnOffCamera') : t('TurnOnCamera')"
                :aria-pressed="camera"
                :class="{ active: camera }"
                @click="call.toggle('camera')"
              >
                <AppIcon :name="camera ? 'camera' : 'camera-off'" :size="22" />
              </button>
              <button
                :disabled="!connected || !!pending || !supportsScreen"
                :aria-label="screen ? t('StopScreenSharing2') : t('ShareScreen')"
                :title="
                  screen
                    ? t('StopScreenSharing2')
                    : supportsScreen
                      ? t('ShareScreen')
                      : t('WebScreenSharingIsUnavailableInThisBrowser')
                "
                :aria-pressed="screen"
                :class="{ active: screen }"
                @click="call.toggle('screen')"
              >
                <AppIcon name="screen" :size="22" />
              </button>
              <div v-if="camera || screen" class="dock-quality">
                <AppSelect
                  id="call-quality"
                  hide-arrow
                  :label="t('CameraAndScreenSharingQuality')"
                  :model-value="sendQuality"
                  :selected-detail="sendQuality === 'auto' && sendQualityHeight ? `(${sendQualityHeight}p)` : undefined"
                  :detail-label="camera ? t('Camera') : t('ScreenSharing')"
                  :disabled="qualityBusy"
                  :options="[
                    { value: 'auto', label: t('Auto') },
                    { value: '360', label: '360p' },
                    { value: '720', label: '720p' },
                    { value: '1080', label: '1080p' },
                  ]"
                  @update:model-value="call.selectQuality"
                />
              </div>
              <QuickEffects
                :strength="call.effects.strength.value"
                @strength="call.effects.setStrength"
                v-if="camera"
                :enabled="call.effects.enabled.value"
                :busy="call.effects.busy.value || !!pending || joining"
                :note="call.effects.note.value"
                @select="
                  (value) => {
                    if (value !== call.effects.enabled.value) call.effects.toggle();
                  }
                "
              />
              <button
                v-if="needsAudio"
                :aria-label="t('Unmute')"
                :title="t('Unmute')"
                @click="call.playAudio"
              >
                <AppIcon name="headphones" :size="22" />
              </button>
            </div>
            <DockNotice
              :active="locked"
              :activity="pending"
              :message="
                status &&
                (!joining || showJoinProgress) &&
                !/^(Вы в комнате|Связь восстановлена)/.test(status)
                  ? status
                  : qualityNote && (camera || screen)
                    ? qualityNote
                    : !supportsScreen
                      ? screenUnavailable
                      : ''
              "
            /><button
              class="dock-leave"
              :aria-label="t('LeaveVoiceChannel')"
              :title="t('LeaveRoom2')"
              @click="leaveRoom"
            >
              <AppIcon name="exit" :size="22" /><span>{{ t('Leave2') }}</span>
            </button>
          </div>
        </footer></Teleport
      >
    </div>
    <aside
      v-if="authenticated"
      id="server-members"
      class="members-sidebar"
      :inert="!membersExpanded"
      :aria-hidden="!membersExpanded"
      :aria-label="t('WebServerMembers')"
    >
      <div class="members-panel" :class="{ expanded: membersExpanded }">
        <h2 class="roster-title">
          {{ t('Members') }} <span class="members-count">{{ members.length }}</span>
        </h2>
        <div class="members-content" :inert="!membersExpanded" :aria-hidden="!membersExpanded">
          <ul id="server-members-list">
            <li
              v-for="person in members"
              :key="person.id"
            >
              <button type="button" class="roster-person" aria-haspopup="dialog"
              @click="openVolume({ identity: person.id, name: person.name }, $event, true)"
              @contextmenu.prevent="openVolume({ identity: person.id, name: person.name }, $event, true)"
              @keydown.shift.f10.prevent="openVolume({ identity: person.id, name: person.name }, $event, true)"
            >
              <span class="member-presence-avatar">
                <span class="avatar small"
                  ><img v-if="avatars[person.id]" :src="avatars[person.id]" alt="" /><template
                    v-else
                    >{{ initials(person.name) }}</template
                  ></span
                >
                <span
                  v-if="workspace.onlineMembers.value.has(person.id)"
                  class="member-online-dot"
                  role="img"
                  :aria-label="t('MemberOnline')"
                  :title="t('MemberOnline')"
                ></span>
              </span>
              <div>
                <strong :style="{ color: nicknameColor(person) }"
                  >{{ person.name }}{{ person.id === self?.id ? ' ' + t('You') : '' }}</strong
                ><span>{{
                  person.blocked ? t('AccessBlocked') : roleLabel(person, workspace.roles.value)
                }}</span>
              </div>
              </button>
            </li>
          </ul>
        </div>
        <MemberServerLink v-if="membersExpanded" :key="activeServer" :origin="activeServer" />
      </div>
    </aside>
  </div>

  <div v-if="moveNote" class="voice-move-notice" role="status">{{ uiMessage(moveNote) }}</div>
  <MemberMenu
    v-if="volumePerson"
    :key="volumePerson.identity + volumePerson.x + volumePerson.y"
    :person="volumePerson"
    :member="menuMember"
    :self="self"
    :avatar="avatarFor(volumePerson)"
    :initials="initials(menuMember?.name || volumePerson.name)"
    :online="!!menuMember && workspace.onlineMembers.value.has(menuMember.id)"
    :roles="workspace.roles.value"
    :mutate="workspace.mutate"
    :x="volumePerson.x"
    :y="volumePerson.y"
    :voice="menuVoice"
    :show-volume="!foreignVoice && menuMember?.id !== self?.id"
    :volume="call.volumeFor(volumePerson.identity)"
    :set-volume="(value) => call.setParticipantVolume(volumePerson!.identity, value)"
    :moderate="(action, seconds) => moderatePerson(volumePerson!.identity, action, seconds)"
    @close="volumePerson = null"
  />
  <dialog ref="invite" class="modal invite-modal" aria-labelledby="invite-title">
    <button
      class="modal-close icon-button"
      :aria-label="t('WebCloseInvitation')"
      @click="invite?.close()"
    >
      <AppIcon name="close" />
    </button>
    <div class="modal-symbol"><AppIcon name="users" :size="25" /></div>
    <span class="eyebrow">{{ roomTitle }}</span>
    <h2 id="invite-title">{{ t('WebInviteYourFriends') }}</h2>
    <p class="modal-intro">{{ t('WebCreateInvitationsInMembersAndRoles') }}</p>
    <label
      >{{ t('WebRoomLink')
      }}<input
        readonly
        :value="invitationUrl"
        @focus="($event.target as HTMLInputElement).select()" /></label
    ><button class="primary wide" @click="copyInvite">
      <AppIcon name="copy" :size="18" />{{ t('WebCopyLink') }}
    </button>
    <p class="field-help" role="status">
      {{ uiMessage(copied) || t('WebToInviteANewMemberUseAnActiveInvitation') }}
    </p>
  </dialog>
</template>

<style scoped>
.local-profile-home {
  max-width: 960px;
  margin: 0 auto;
  padding: 28px 32px;
}
.local-profile-home > header {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 20px;
}
.local-profile-home > h1 {
  margin: 36px 0 56px;
  font-size: 23px;
}
.local-profile-home > .field-help {
  margin-top: 24px;
}
@media (max-width: 650px) {
  .local-profile-home {
    padding: 20px;
  }
  .local-profile-home > h1 {
    margin: 28px 0 40px;
  }
}
</style>

<style scoped>
.auth-form .restore-profile {
  display: flex;
  align-items: center;
  justify-content: center;
  width: 100%;
  padding: 13px 16px;
  margin: 0 0 16px;
  background: #e6e6e6;
  color: #111;
  border: 0;
  border-radius: 11px;
  font-size: 13px;
  cursor: pointer;
}
.auth-form .restore-profile:hover {
  background: #fff;
}
.auth-code-divider {
  font-size: 11px;
  text-align: center;
  color: #777;
  margin: 22px 0;
}
</style>

<style scoped>
@media (min-width: 801px) {
  .settings-layout:has(.people-settings) {
    grid-template-columns: 170px minmax(0, 1fr);
  }
}
.settings-content:has(.people-settings) {
  container: people-settings / inline-size;
}
.people-settings {
  max-width: 680px;
}
@container people-settings (min-width: 1200px) {
  .people-settings {
    display: grid;
    grid-template-columns: minmax(0, 1fr) minmax(0, 1fr);
    align-items: start;
    gap: 36px;
    max-width: none;
  }
  .people-settings-primary, .people-settings-members {
    min-width: 0;
  }
}
.people-settings-block {
  margin-bottom: 36px;
}
.people-settings-block > h2 {
  font-size: 14px;
  font-weight: 500;
  letter-spacing: 0;
  margin: 0 0 16px;
}
.people-settings :deep(section) {
  min-height: 0;
}
.people-settings :deep(.role-editor > .field-help) {
  margin-top: 0;
}
</style>

<style scoped>
.server-switch-status {
  position: fixed;
  z-index: 1000;
  top: 18px;
  left: 50%;
  transform: translateX(-50%);
  display: flex;
  align-items: center;
  gap: 14px;
  max-width: calc(100vw - 32px);
  padding: 10px 16px;
  border-radius: 12px;
  background: #252525;
  color: #ddd;
  box-shadow: 0 8px 28px #0005;
  font-size: 12px;
}
.server-switch-status button {
  font-size: 12px;
  padding: 4px;
}
</style>

<style scoped>
.call-origin {
  display: grid;
  align-content: center;
  max-width: clamp(72px, 12vw, 160px);
  text-align: left;
  padding: 4px 8px;
  background: transparent;
  color: inherit;
}
.call-origin small,
.call-origin strong {
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}
.call-origin small {
  color: var(--muted);
  font-size: 10px;
}
.call-origin strong {
  font-size: 12px;
}
</style>
