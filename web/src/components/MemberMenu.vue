<script setup lang="ts">
import { t, uiMessage } from '../i18n';
import AppIcon from './AppIcon.vue';
import { ref, computed, onMounted, onBeforeUnmount, nextTick } from 'vue';
import type { Member, Role } from '../composables/useWorkspace';
import { editableMember, permitted, nicknameColor } from '../composables/roles';
const props = defineProps<{
  person: { identity: string; name: string };
  member?: Member;
  self?: Member;
  avatar?: string;
  initials: string;
  online: boolean;
  roles: Role[];
  mutate: (path: string, method: string, body?: unknown) => Promise<unknown>;
  x: number;
  y: number;
  voice: boolean;
  showVolume?: boolean;
  volume: number;
  setVolume: (value: number) => void;
  moderate: (action: string, seconds?: number) => Promise<void>;
}>();
const emit = defineEmits<{ close: [] }>();
const root = ref<HTMLElement>(),
  left = ref(props.x),
  top = ref(props.y),
  busy = ref(false),
  error = ref(''),
  chooseMute = ref(false),
  chooseRole = ref(false);
const allowed = computed(() => !!props.member && editableMember(props.self, props.member));
const canChat = computed(() => allowed.value && permitted(props.self, 'manage_chat'));
const canVoice = computed(
  () => allowed.value && permitted(props.self, 'kick_members') && props.voice,
);
const selectedRoles = computed(
  () => props.member?.roleIds ?? (props.member?.role === 'admin' ? ['admin'] : []),
);
const displayedRoles = computed(() => {
  const ids =
    props.member?.role === 'owner'
      ? ['owner']
      : selectedRoles.value.length
        ? selectedRoles.value
        : ['member'];
  return props.roles.filter((role) => ids.includes(role.id));
});
const canAssign = computed(
  () =>
    !!props.member &&
    !props.member.blocked &&
    allowed.value &&
    props.self?.role === 'owner' &&
    permitted(props.self, 'manage_roles'),
);
const availableRoles = computed(() =>
  props.roles.filter(
    (role) => role.id !== 'owner' && role.id !== 'member' && !selectedRoles.value.includes(role.id),
  ),
);
function roleColor(role: Role) {
  return role.color && /^#[0-9a-f]{6}$/i.test(role.color) ? role.color : undefined;
}
async function setRole(roleId: string, checked: boolean) {
  if (busy.value || !canAssign.value || !props.member || roleId === 'member' || roleId === 'owner')
    return;
  busy.value = true;
  error.value = '';
  try {
    const ids = checked
      ? [...selectedRoles.value, roleId]
      : selectedRoles.value.filter((id) => id !== roleId);
    await props.mutate('/api/members/' + props.member.id + '/roles', 'PUT', { roleIds: ids });
    chooseRole.value = false;
    await nextTick();
    root.value?.focus();
  } catch (e) {
    error.value = (e as Error).message;
  } finally {
    busy.value = false;
  }
}
async function run(action: string, seconds?: number) {
  if (busy.value) return;
  busy.value = true;
  error.value = '';
  try {
    await props.moderate(action, seconds);
    emit('close');
  } catch (e) {
    error.value = (e as Error).message;
  } finally {
    busy.value = false;
  }
}
function outside(e: PointerEvent) {
  if (!root.value?.contains(e.target as Node)) emit('close');
}
function key(e: KeyboardEvent) {
  if (e.key === 'Escape') {
    e.stopPropagation();
    emit('close');
  }
}
function scroll(e: Event) {
  if (!root.value?.contains(e.target as Node)) emit('close');
}
function resize() {
  emit('close');
}
onMounted(async () => {
  await nextTick();
  if (root.value) {
    left.value = Math.max(8, Math.min(props.x, innerWidth - root.value.offsetWidth - 8));
    top.value = Math.max(8, Math.min(props.y, innerHeight - root.value.offsetHeight - 8));
    root.value.style.maxHeight = `calc(100dvh - ${top.value + 8}px)`;
    root.value.focus();
  }
  document.addEventListener('pointerdown', outside);
  window.addEventListener('resize', resize);
  window.addEventListener('scroll', scroll, true);
});
onBeforeUnmount(() => {
  document.removeEventListener('pointerdown', outside);
  window.removeEventListener('resize', resize);
  window.removeEventListener('scroll', scroll, true);
});
</script>
<template>
  <Teleport to="body"
    ><section
      ref="root"
      class="member-menu"
      tabindex="-1"
      role="dialog"
      :aria-label="t('Member') + ' ' + person.name"
      :style="{ left: left + 'px', top: top + 'px' }"
      @keydown="key"
    >
      <div class="member-info">
        <span class="avatar member-card-avatar"
          ><img v-if="avatar" :src="avatar" alt="" /><template v-else>{{
            initials
          }}</template></span
        >
        <div class="member-card-name">
          <strong :style="{ color: nicknameColor(member) }">{{
            member?.name || person.name
          }}</strong>
          <span v-if="member" class="member-card-presence"
            ><i :class="{ online }"></i>{{ online ? t('MemberOnline') : t('MemberOffline') }}</span
          >
        </div>
      </div>
      <div v-if="member" class="member-card-roles">
        <span
          v-for="role in displayedRoles"
          :key="role.id"
          class="member-role-tag"
          :style="{ color: roleColor(role) }"
        >
          {{ role.name }}
          <button
            v-if="canAssign && role.id !== 'member' && role.id !== 'owner'"
            type="button"
            :disabled="busy"
            :aria-label="t('RemoveMemberRole', role.name)"
            :title="t('RemoveMemberRole', role.name)"
            @click="setRole(role.id, false)"
          >
            <AppIcon name="close" :size="13" />
          </button>
        </span>
        <button
          v-if="canAssign && availableRoles.length"
          type="button"
          class="role-add"
          :disabled="busy"
          :aria-label="t('AddMemberRole')"
          :aria-expanded="chooseRole"
          :title="t('AddMemberRole')"
          @click="chooseRole = !chooseRole"
        >
          <AppIcon name="plus" :size="15" />
        </button>
      </div>
      <div v-if="chooseRole && canAssign && availableRoles.length" class="member-role-choices">
        <button
          v-for="role in availableRoles"
          :key="role.id"
          :disabled="busy"
          :style="{ color: roleColor(role) }"
          @click="setRole(role.id, true)"
        >
          <AppIcon name="plus" :size="14" />{{ role.name }}
        </button>
      </div>
      <span class="sr-only" role="status">{{ busy ? t('WebSavingRoles') : '' }}</span>
      <label v-if="voice && showVolume !== false"
        >{{ t('WebVoiceVolume') }} {{ volume }}%<input
          type="range"
          min="0"
          max="200"
          step="5"
          :value="volume"
          :style="{ '--range-fill': Math.max(0, Math.min(100, volume / 2)) + '%' }"
          :aria-label="t('VoiceVolume')"
          @input="setVolume(Number(($event.target as HTMLInputElement).value))" /></label
      ><template v-if="canChat"
        ><button
          v-if="(member?.chatMutedUntil || 0) > Date.now()"
          :disabled="busy"
          @click="run('unmute')"
        >
          <AppIcon name="chat" :size="16" /><span>{{ t('AllowPosting') }}</span></button
        ><template v-else
          ><button :disabled="busy" :aria-expanded="chooseMute" @click="chooseMute = !chooseMute">
            <AppIcon name="chat" :size="16" /><span>{{ t('RestrictPosting') }}</span>
          </button>
          <div v-if="chooseMute" class="mute-durations">
            <button
              v-for="option in [
                { s: 900, n: t('Value15Minutes') },
                { s: 3600, n: t('Value1Hour') },
                { s: 86400, n: t('Value24Hours') },
                { s: 604800, n: t('Value1Week') },
              ]"
              :key="option.s"
              :disabled="busy"
              @click="run('mute', option.s)"
            >
              {{ option.n }}
            </button>
          </div></template
        ></template
      >
      <template v-if="canVoice">
        <button :disabled="busy" @click="run('mute_mic')">
          <AppIcon name="mic-off" :size="16" /><span>{{ t('MuteMicrophone') }}</span>
        </button>
        <button :disabled="busy" @click="run('mute_camera')">
          <AppIcon name="camera-off" :size="16" /><span>{{ t('TurnOffCamera') }}</span>
        </button>
        <button :disabled="busy" @click="run('mute_screen')">
          <AppIcon name="screen" :size="16" /><span>{{ t('StopScreenSharing2') }}</span>
        </button>
        <button class="member-menu-danger" :disabled="busy" @click="run('kick')">
          <AppIcon name="exit" :size="16" /><span>{{ t('DisconnectFromVoice') }}</span>
        </button>
      </template>
      <p v-if="!member && !voice && !canChat" class="field-help">{{ t('NoActionsAvailable') }}</p>
      <p v-if="error" role="alert">{{ uiMessage(error) }}</p>
    </section></Teleport
  >
</template>
<style scoped>
.member-menu {
  position: fixed;
  z-index: 180;
  width: 252px;
  max-height: calc(100dvh - 16px);
  overflow: auto;
  background: #252525;
  padding: 12px;
  border-radius: 14px;
  box-shadow: 0 12px 35px #0008;
  font-size: 12px;
}
.member-info {
  display: flex;
  align-items: center;
  gap: 8px;
  padding-bottom: 10px;
}
.member-card-avatar {
  width: 42px;
  height: 42px;
  flex: none;
  font-size: 14px;
}
.member-card-name {
  display: grid;
  min-width: 0;
  gap: 2px;
}
.member-card-name strong {
  overflow-wrap: anywhere;
  font-size: 14px;
}
.member-card-presence {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  color: #aaa;
  font-size: 11px;
}
.member-card-presence i {
  height: 6px;
  width: 6px;
  border-radius: 50%;
  background: #777;
}
.member-card-presence i.online {
  background: #81bc96;
}
.member-card-roles {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: 4px;
  padding-bottom: 14px;
}
.member-role-tag,
.role-add {
  display: inline-flex;
  align-items: center;
  gap: 2px;
  padding: 2px 7px;
  min-height: 22px;
  max-width: 100%;
  border-radius: 6px;
  background: #303030;
  color: #ddd;
  overflow-wrap: anywhere;
}
.member-role-tag button,
.role-add {
  padding: 0;
  justify-content: center;
  width: 22px;
  height: 22px;
  color: #aaa;
  border-radius: 5px;
}
.member-role-tag:has(button) {
  padding-right: 3px;
}
.member-role-tag button {
  display: inline-flex;
  align-items: center;
  width: 16px;
  height: 18px;
  flex: none;
  background: transparent;
}
.member-role-tag button:hover,
.member-role-tag button:focus-visible,
.role-add:focus-visible,
.role-add:hover {
  color: #eee;
  background: #454545;
}
.member-role-choices {
  display: grid;
  gap: 2px;
  padding: 4px;
  max-height: 156px;
  overflow: auto;
  background: #202020;
  border-radius: 8px;
  margin-bottom: 4px;
}
.member-role-choices button {
  display: flex;
  align-items: center;
  justify-content: flex-start;
  gap: 6px;
  padding: 5px;
  min-height: 28px;
  background: transparent;
  font-size: 12px;
  text-align: left;
  overflow-wrap: anywhere;
}
.member-role-choices button:hover {
  background: #363636;
}
.member-menu > button {
  display: flex;
  align-items: center;
  justify-content: flex-start;
  gap: 10px;
  min-height: 36px;
  font: inherit;
  font-size: 12px;
  width: 100%;
  text-align: left;
  background: transparent;
  padding: 8px;
  border-radius: 8px;
}
.member-menu > button:hover,
.member-menu > button:focus-visible {
  outline: none;
  background: #353535;
}
.member-menu-danger {
  color: #e3a5a5;
}
.member-menu button .app-icon {
  flex-shrink: 0;
  opacity: 0.8;
}
.member-menu label {
  padding: 8px;
  margin: 0;
  font-size: 11px;
}
.member-menu input[type='range'] {
  appearance: none;
  -webkit-appearance: none;
  margin: 10px 0 0;
  padding: 0;
  width: 100%;
  height: 24px;
  background: transparent;
  border-radius: 0;
  cursor: pointer;
  accent-color: #66aaf0;
}
.member-menu input[type='range']::-webkit-slider-runnable-track {
  height: 4px;
  border-radius: 2px;
  background: linear-gradient(to right, #66aaf0 0 var(--range-fill), #444 var(--range-fill) 100%);
}
.member-menu input[type='range']::-webkit-slider-thumb {
  appearance: none;
  -webkit-appearance: none;
  width: 16px;
  height: 16px;
  margin-top: -6px;
  border-radius: 50%;
  border: 2px solid #252525;
  background: #66aaf0;
}
.member-menu input[type='range']::-moz-range-track {
  height: 4px;
  border-radius: 2px;
  background: #444;
}
.member-menu input[type='range']::-moz-range-progress {
  height: 4px;
  background: #66aaf0;
}
.member-menu input[type='range']::-moz-range-thumb {
  width: 12px;
  height: 12px;
  border: 2px solid #252525;
  border-radius: 50%;
  background: #66aaf0;
}
.mute-durations {
  display: grid;
  grid-template-columns: 1fr 1fr;
  gap: 5px;
  padding: 5px 8px;
}
.mute-durations button {
  font-size: 11px;
  padding: 9px;
}
.member-menu p {
  font-size: 11px;
  margin: 8px;
  color: #d6aaaa;
}
</style>
