<script setup lang="ts">
import { uiMessage, t } from '../i18n';
import { computed, ref, watch } from 'vue';
import { enrollServer } from '../composables/enrollServer';
import { activeServer } from '../composables/serverConnection';
import { readServerLink } from '../composables/serverLinks';
import AppIcon from './AppIcon.vue';
import { serverAddress, newServerKey, type SavedServer } from '../composables/profileFile';
const props = defineProps<{
  servers: SavedServer[];
  requestedServer?: { origin: string; code: string };
  name: string;
  currentRole?: SavedServer['role'];
  save: (servers: SavedServer[]) => void;
  leave: (url: string) => Promise<void>;
}>();
const currentServer = activeServer,
  editing = ref<string | null>(null),
  draftName = ref(''),
  draftUrl = ref(''),
  note = ref(''),
  removing = ref(''),
  leaving = ref(false),
  saving = ref(false),
  inviteCode = ref('');
const emit = defineEmits<{ open: [server: SavedServer]; receivedServer: [] }>();
const savedDestination = computed(() => {
  if (editing.value !== '' || !draftUrl.value.trim()) return;
  try {
    const url = serverAddress(draftUrl.value);
    return props.servers.find((server) => server.url === url);
  } catch {
    return;
  }
});
watch(activeServer, () => {
  editing.value = null;
  removing.value = '';
  note.value = '';
});
let enrollmentUrl = '',
  enrollmentKey = '';
const sorted = computed(() =>
  props.servers
    .map((s, i) => ({ s, i }))
    .sort((a, b) => Number(!!b.s.pinned) - Number(!!a.s.pinned) || a.i - b.i)
    .map((v) => v.s),
);
function edit(server?: SavedServer) {
  if (saving.value) return;
  inviteCode.value = '';
  editing.value = server?.url || '';
  draftName.value = server?.name || '';
  draftUrl.value = server?.url || '';
  note.value = '';
  removing.value = '';
}
function fillLink(raw: string, plainOrigin = false, addressField = false) {
  const link = readServerLink(raw, { plainOrigin });
  if (!link || editing.value !== '') return false;
  const keepSeparateCode =
    addressField && !link.code && !raw.includes('#') && (!draftUrl.value || draftUrl.value === link.origin);
  draftUrl.value = link.origin;
  if (!keepSeparateCode) inviteCode.value = link.code;
  return true;
}
function pasteLink(event: ClipboardEvent) {
  const text = event.clipboardData?.getData('text') || '';
  const inAddress =
    event.target instanceof HTMLInputElement && event.target.getAttribute('autocomplete') === 'url';
  if (fillLink(text, true, inAddress)) event.preventDefault();
}
watch(
  () => props.requestedServer,
  (link) => {
    if (!link) return;
    edit();
    draftUrl.value = link.origin;
    inviteCode.value = link.code;
    emit('receivedServer');
  },
  { immediate: true },
);
function commit(servers: SavedServer[]) {
  try {
    props.save(servers);
    note.value = '';
    return true;
  } catch (e) {
    note.value = (e as Error).message;
    return false;
  }
}
async function save() {
  if (saving.value) return;
  saving.value = true;
  note.value = '';
  try {
    const url = serverAddress(draftUrl.value),
      before = props.servers.find((s) => s.url === editing.value);
    if (before) {
      const name = draftName.value.trim();
      if (!name || [...name].length > 60 || /[\u0000-\u001f\u007f]/.test(name))
        throw new Error('Название должно содержать от 1 до 60 символов.');
      if (
        commit(
          props.servers.map((s) =>
            s.url === before.url
              ? { ...s, name, customName: before.customName || name !== before.name }
              : s,
          ),
        )
      )
        editing.value = null;
      return;
    }
    if (savedDestination.value) {
      emit('open', savedDestination.value);
      editing.value = null;
      return;
    }
    if (props.servers.length >= 64) throw new Error('Можно сохранить до 64 серверов.');
    if (!props.name.trim()) throw new Error('Сначала укажите своё имя в профиле.');
    if (!inviteCode.value.trim()) throw new Error('Введите код приглашения.');
    if (enrollmentUrl !== url) {
      enrollmentUrl = url;
      enrollmentKey = newServerKey();
    }
    const result = await enrollServer(url, props.name, inviteCode.value.trim(), enrollmentKey);
    if (
      typeof result?.serverName !== 'string' ||
      !result.serverName.trim() ||
      [...result.serverName].length > 60 ||
      result.profileKey !== enrollmentKey ||
      typeof result.member?.name !== 'string'
    )
      throw new Error('Сервер вернул некорректный ответ.');
    const entry: SavedServer = {
      url,
      name: result.serverName,
      displayName: result.member.name,
      profileKey: enrollmentKey,
      ...(result.member.role && ['owner', 'admin', 'member'].includes(result.member.role)
        ? { role: result.member.role }
        : {}),
    };
    if (commit([...props.servers, entry])) {
      editing.value = null;
      inviteCode.value = '';
      enrollmentUrl = '';
      enrollmentKey = '';
    }
  } catch (e) {
    note.value = (e as Error).message;
  } finally {
    saving.value = false;
  }
}
function pin(server: SavedServer) {
  commit(props.servers.map((s) => (s.url === server.url ? { ...s, pinned: !s.pinned } : s)));
}
async function remove(url: string) {
  if (leaving.value) return;
  leaving.value = true;
  note.value = '';
  try {
    await props.leave(url);
    removing.value = '';
  } catch (e) {
    note.value = (e as Error).message;
  } finally {
    leaving.value = false;
  }
}
function role(server: SavedServer) {
  return server.url === currentServer.value ? (props.currentRole ?? server.role) : server.role;
}
</script>
<template>
  <nav class="profile-servers" aria-labelledby="profile-servers-title">
    <h3 id="profile-servers-title">
      {{ t('MyServers2') }} <span>{{ servers.length }}</span>
    </h3>
    <ul class="server-list">
      <li
        v-for="server in sorted"
        :key="server.url"
        class="saved-server"
        :class="{ current: server.url === currentServer }"
      >
        <a
          :href="'#/profile'"
          @click.prevent="emit('open', server)"
          :aria-current="server.url === currentServer ? 'page' : undefined"
          ><strong
            >{{ server.name
            }}<AppIcon
              v-if="role(server) === 'owner'"
              name="crown"
              :size="14"
              class="server-crown"
              :title="server.url === currentServer ? t('YouOwnThisServer') : t('OwnerAtLastSignIn')"
              :aria-label="t('Owner')" /></strong
          ><small>{{ server.url.replace(/^https?:\/\//, '') }}</small
          ><small v-if="role(server) === 'admin'" class="server-role"
            >{{ t('WebAdministrator')
            }}{{ server.url === currentServer ? '' : ' ' + t('WebLastSignIn') }}</small
          ></a
        >
        <button
          type="button"
          class="server-pin"
          :class="{ pinned: server.pinned }"
          :aria-pressed="!!server.pinned"
          :aria-label="(server.pinned ? t('Unpin') + ' ' : t('Pin') + ' ') + server.name"
          :title="server.pinned ? t('Unpin') : t('Pin')"
          @click="pin(server)"
        >
          <AppIcon name="pin" :size="17" />
        </button>
        <div class="saved-server-actions">
          <button type="button" :aria-label="t('Edit2') + ' ' + server.name" @click="edit(server)">
            {{ t('Edit2') }}</button
          ><button
            type="button"
            :aria-label="t('LeaveServer') + ' ' + server.name"
            @click="
              removing = server.url;
              editing = null;
              note = '';
            "
            class="server-remove"
            :disabled="leaving"
          >
            {{ t('Leave') }}
          </button>
        </div>
        <div v-if="removing === server.url" class="server-remove-confirm">
          <p v-if="role(server) === 'owner'">
            {{ t('TransferOwnershipToAnotherMemberFirst') }}
          </p>
          <template v-else-if="server.url !== currentServer"
            ><p>{{ t('OpenThisServerToLeaveItAnd') }}</p>
            <a :href="'#/profile'" @click.prevent="emit('open', server)">{{
              t('OpenServer2')
            }}</a></template
          >
          <p v-else>
            {{ t('LeaveThisServerYourProfileAndAvatar') }}
          </p>
          <div>
            <button
              v-if="role(server) !== 'owner' && server.url === currentServer"
              type="button"
              :disabled="leaving"
              @click="remove(server.url)"
            >
              {{ leaving ? t('WebSigningOut') : t('LeaveServer') }}</button
            ><button type="button" :disabled="leaving" @click="removing = ''">
              {{ t('Cancel') }}
            </button>
          </div>
        </div>
        <form
          v-if="editing === server.url"
          class="server-editor inline-server-editor"
          @submit.prevent="save"
        >
          <h4>{{ editing ? t('WebEditServer') : t('NewServer') }}</h4>
          <label v-if="editing"
            >{{ t('NameInYourList')
            }}<input
              v-model="draftName"
              required
              maxlength="60"
              autocomplete="off"
              :disabled="saving" /></label
          ><label
            >{{ t('Address')
            }}<input
              v-model="draftUrl"
              required
              inputmode="url"
              autocomplete="url"
              placeholder="https://nimbo.example.com"
              :readonly="!!editing"
              :disabled="saving" /></label
          ><label v-if="!editing"
            >{{ t('InvitationCode')
            }}<input
              v-model="inviteCode"
              required
              maxlength="256"
              autocomplete="off"
              spellcheck="false"
              :disabled="saving"
          /></label>
          <div class="server-editor-actions">
            <button type="submit" class="soft-button" :disabled="saving">
              {{ saving ? t('WebConnectingAlt') : editing ? t('Save') : t('Add') }}</button
            ><button
              type="button"
              class="text-button"
              :disabled="saving"
              @click="
                editing = null;
                inviteCode = '';
                note = '';
              "
            >
              {{ t('Cancel') }}
            </button>
          </div>
        </form>
        <p v-if="note && editing === server.url" class="field-help server-error" role="alert">
          {{ uiMessage(note) }}
        </p>
      </li>
    </ul>
    <button v-if="editing === null" class="add-server" type="button" @click="edit()">
      <AppIcon name="plus" :size="17" />{{ t('AddServer') }}
    </button>
    <form
      v-if="editing === ''"
      class="server-editor"
      @submit.prevent="save"
      @paste="pasteLink"
      @input="fillLink(($event.target as HTMLInputElement).value)"
    >
      <h4>{{ editing ? t('WebEditServer') : t('NewServer') }}</h4>
      <label v-if="editing"
        >{{ t('NameInYourList')
        }}<input
          v-model="draftName"
          required
          maxlength="60"
          autocomplete="off"
          :disabled="saving" /></label
      ><label
        >{{ t('WebAddressOrInvite')
        }}<input
          v-model="draftUrl"
          required
          inputmode="url"
          autocomplete="url"
          placeholder="https://nimbo.example.com"
          :readonly="!!editing"
          :disabled="saving" /></label
      ><label v-if="!savedDestination"
        >{{ t('InvitationCode')
        }}<input
          v-model="inviteCode"
          required
          maxlength="256"
          autocomplete="off"
          spellcheck="false"
          :disabled="saving"
      /></label>
      <div class="server-editor-actions">
        <button type="submit" class="soft-button" :disabled="saving">
          {{
            saving ? t('WebConnectingAlt') : savedDestination ? t('OpenServer2') : t('Add')
          }}</button
        ><button
          type="button"
          class="text-button"
          :disabled="saving"
          @click="
            editing = null;
            inviteCode = '';
            note = '';
          "
        >
          {{ t('Cancel') }}
        </button>
      </div>
    </form>
    <p v-if="note && !editing" class="field-help server-error" role="alert">
      {{ uiMessage(note) }}
    </p>
  </nav>
</template>
<style scoped>
.inline-server-editor {
  margin: 6px 4px 4px;
  padding: 10px;
  background: #1b1b1b;
}
.profile-servers {
  min-width: 0;
}
.profile-servers h3 {
  font-size: 12px;
  color: var(--muted);
  margin: 0 12px 16px;
  display: flex;
  justify-content: space-between;
}
.profile-servers h3 span {
  color: var(--quiet);
}
.server-list {
  list-style: none;
  margin: 0;
  padding: 0;
  display: grid;
  gap: 6px;
  max-height: 58dvh;
  overflow: auto;
  scrollbar-width: thin;
}
.saved-server {
  position: relative;
  border-radius: 12px;
  background: #131313;
  padding: 4px;
  min-width: 0;
}
.saved-server.current {
  background: #232323;
}
.saved-server a {
  display: block;
  padding: 10px 8px 6px;
  border-radius: 8px;
  overflow-wrap: anywhere;
}
.saved-server a:hover {
  background: #2b2b2b;
}
.saved-server strong {
  padding-right: 30px;
  min-height: 20px;
  display: flex;
  align-items: center;
  gap: 6px;
  font-size: 12px;
  line-height: 18px;
}
.saved-server small {
  display: block;
  font-size: 10px;
  color: var(--quiet);
  margin-top: 4px;
  line-height: 15px;
}
.server-crown {
  flex: none;
  color: #d7bc7d;
}
.saved-server .server-role {
  color: #a9beb7;
}
.server-pin {
  position: absolute;
  top: 8px;
  right: 8px;
  display: grid;
  place-items: center;
  width: 28px;
  height: 28px;
  min-height: 28px;
  padding: 0;
  border-radius: 8px;
  background: transparent;
  color: #888;
  transition:
    background 0.14s,
    color 0.14s;
}
.server-pin:hover,
.server-pin:focus-visible {
  background: #363636;
  color: #eee;
}
.server-pin.pinned {
  background: #30413b;
  color: #cbe2db;
}
.server-pin.pinned:hover {
  background: #3c514a;
}
.server-pin svg {
  display: block;
}
.saved-server-actions {
  display: flex;
  gap: 6px;
  padding: 6px 8px 8px;
}
.saved-server-actions button {
  flex: 1;
  min-width: 0;
  height: 30px;
  min-height: 30px;
  padding: 0 8px;
  border-radius: 8px;
  background: #252525;
  color: #aaa;
  font-size: 11px;
  line-height: 16px;
  transition:
    background 0.14s,
    color 0.14s;
}
.saved-server.current .saved-server-actions button {
  background: #303030;
}
.saved-server-actions button:hover,
.saved-server-actions button:focus-visible {
  background: #3b3b3b;
  color: #eee;
}
.saved-server-actions .server-remove:hover,
.saved-server-actions .server-remove:focus-visible {
  background: #3b2a2a;
  color: #efaaaa;
}
.add-server {
  display: flex;
  align-items: center;
  justify-content: center;
  gap: 6px;
  width: 100%;
  min-height: 44px;
  margin-top: 12px;
  padding: 10px 6px;
  background: transparent !important;
  border: 1px dashed #454545 !important;
  border-radius: 12px;
  color: #aaa;
  font-size: 11px;
}
.add-server:hover,
.add-server:focus-visible {
  background: #202020 !important;
  color: #eee;
  border-color: #777 !important;
}
.server-editor {
  margin-top: 12px;
  padding: 12px;
  background: #1c1c1c;
  border-radius: 12px;
}
.server-editor h4 {
  margin: 0 0 12px;
  font-size: 12px;
}
.server-editor label {
  display: block;
  font-size: 11px;
  margin-bottom: 10px;
}
.server-editor input {
  width: 100%;
  margin-top: 6px;
  min-width: 0;
  padding: 10px;
  font-size: 11px;
}
.server-editor-actions,
.server-remove-confirm > div {
  display: flex;
  gap: 6px;
  flex-wrap: wrap;
}
.server-editor-actions button,
.server-remove-confirm button {
  padding: 8px 10px;
  font-size: 11px;
}
.server-editor-actions .text-button {
  padding: 8px 4px;
}
.server-remove-confirm {
  padding: 0 8px 8px;
}
.server-remove-confirm p,
.server-error {
  font-size: 11px;
  line-height: 1.5;
}
.server-remove-confirm button:first-child,
.server-error {
  color: #ef9292;
}
@media (max-width: 650px) {
  .server-list {
    max-height: 240px;
  }
}
</style>
