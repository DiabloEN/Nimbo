<script setup lang="ts">
import { t } from '../i18n';
import { computed, onBeforeUnmount, onMounted, ref } from 'vue';
import type { Role, PostingPolicy } from '../composables/useWorkspace';
const props = withDefaults(
  defineProps<{
    modelValue: PostingPolicy;
    roles: Role[];
    disabled?: boolean;
    visibilityEnabled?: boolean;
    postingEnabled?: boolean;
    viewRoleIds?: string[];
  }>(),
  { postingEnabled: true, viewRoleIds: () => [] },
);
const emit = defineEmits<{
  'update:modelValue': [PostingPolicy];
  'update:viewRoleIds': [string[]];
}>();
const open = ref(false),
  root = ref<HTMLElement>(),
  trigger = ref<HTMLButtonElement>();
const viewRoles = computed(() => props.viewRoleIds.filter((id) => id !== 'owner'));
const viewOwnerOnly = computed(() => !!props.viewRoleIds.length && !viewRoles.value.length);
const label = computed(() => (props.visibilityEnabled ? t('WhoCanView') : t('WhoCanPost')));
const summary = computed(() => {
  if (props.visibilityEnabled) {
    if (!props.viewRoleIds.length) return t('EveryoneCanView');
    return viewRoles.value.length ? t('RolesThatCanView', viewRoles.value.length) : t('OwnerOnly');
  }
  if (props.modelValue.mode === 'everyone') return t('EveryoneCanPost');
  return props.modelValue.roleIds.length
    ? t('RolesThatCanPost1', props.modelValue.roleIds.length)
    : t('OwnerOnly');
});
function toggle(id: string, checked: boolean) {
  emit('update:modelValue', {
    mode: 'roles',
    roleIds: checked
      ? [...new Set([...props.modelValue.roleIds, id])]
      : props.modelValue.roleIds.filter((r) => r !== id),
  });
}
function toggleViewRole(id: string, checked: boolean) {
  const ids = viewRoles.value.filter((role) => role !== id);
  if (checked) ids.push(id);
  emit('update:viewRoleIds', ids.length ? ids : ['owner']);
}
function outside(e: PointerEvent) {
  if (!root.value?.contains(e.target as Node)) open.value = false;
}
function close() {
  open.value = false;
  trigger.value?.focus();
}
onMounted(() => document.addEventListener('pointerdown', outside));
onBeforeUnmount(() => document.removeEventListener('pointerdown', outside));
</script>
<template>
  <div ref="root" class="channel-posting" @keydown.esc.stop.prevent="close">
    <button
      ref="trigger"
      type="button"
      class="posting-trigger"
      :disabled="disabled"
      :aria-label="label"
      aria-haspopup="dialog"
      :aria-expanded="open"
      @click="open = !open"
    >
      {{ summary }}
      <svg width="12" height="12" viewBox="0 0 16 16" fill="none" aria-hidden="true">
        <path d="m4 6 4 4 4-4" stroke="currentColor" stroke-linecap="round" />
      </svg>
    </button>
    <div
      v-if="open"
      class="posting-menu"
      :class="{ 'combined-policy-menu': visibilityEnabled }"
      role="dialog"
      :aria-label="label"
    >
      <template v-if="visibilityEnabled">
        <small>{{ t('WhoCanView') }}</small>
        <label
          ><input
            type="checkbox"
            :checked="!viewRoleIds.length"
            :disabled="disabled"
            @change="
              emit(
                'update:viewRoleIds',
                ($event.target as HTMLInputElement).checked ? [] : ['owner'],
              )
            "
          />{{ t('AllMembers') }}</label
        >
        <label
          ><input
            type="checkbox"
            :checked="viewOwnerOnly"
            :disabled="disabled"
            @change="
              emit(
                'update:viewRoleIds',
                ($event.target as HTMLInputElement).checked ? ['owner'] : [],
              )
            "
          />{{ t('OwnerOnly') }}</label
        >
        <label v-for="role in roles.filter((r) => r.id !== 'owner')" :key="'view-' + role.id">
          <input
            type="checkbox"
            :checked="viewRoleIds.includes(role.id)"
            :disabled="disabled"
            @change="toggleViewRole(role.id, ($event.target as HTMLInputElement).checked)"
          />{{ role.name }}
        </label>
        <small>{{ t('TheOwnerCanAlwaysView') }}</small>
      </template>
      <div v-if="postingEnabled" :class="{ 'posting-policy-section': visibilityEnabled }">
        <small>{{ t('WhoCanPost') }}</small>
        <label
          ><input
            type="checkbox"
            :checked="modelValue.mode === 'everyone'"
            :disabled="disabled"
            @change="
              emit('update:modelValue', {
                mode: ($event.target as HTMLInputElement).checked ? 'everyone' : 'roles',
                roleIds: [],
              })
            "
          />{{ t('AllMembers') }}</label
        >
        <label
          ><input
            type="checkbox"
            :checked="modelValue.mode === 'roles' && !modelValue.roleIds.length"
            :disabled="disabled"
            @change="
              emit('update:modelValue', {
                mode: ($event.target as HTMLInputElement).checked ? 'roles' : 'everyone',
                roleIds: [],
              })
            "
          />{{ t('OwnerOnly') }}</label
        >
        <label v-for="role in roles.filter((r) => r.id !== 'owner')" :key="role.id">
          <input
            type="checkbox"
            :checked="modelValue.mode === 'roles' && modelValue.roleIds.includes(role.id)"
            :disabled="disabled"
            @change="toggle(role.id, ($event.target as HTMLInputElement).checked)"
          />{{ role.name }}
        </label>
        <small>{{ t('TheOwnerCanAlwaysPost') }}</small>
      </div>
    </div>
  </div>
</template>
<style scoped>
.channel-posting {
  position: relative;
  flex: 0 0 auto;
  min-width: 0;
}
.posting-trigger {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  font-size: 11px;
  min-height: 36px;
  background: #222;
  white-space: nowrap;
}
.posting-menu {
  position: absolute;
  z-index: 30;
  right: 0;
  top: calc(100% + 6px);
  width: 240px;
  max-height: 300px;
  overflow: auto;
  padding: 12px;
  background: #272727;
  border-radius: 12px;
  box-shadow: 0 12px 32px #0008;
  user-select: none;
}
.posting-menu.combined-policy-menu {
  max-height: min(440px, calc(100dvh - 32px));
}
.posting-policy-section {
  margin-top: 8px;
  padding-top: 8px;
  background: #232323;
  border-radius: 8px;
}
.posting-menu label {
  display: flex;
  align-items: center;
  gap: 8px;
  margin: 0;
  padding: 9px 4px;
  color: #ddd;
  font-size: 12px;
  cursor: pointer;
}
.posting-menu input {
  flex: none;
  width: 14px;
  min-width: 14px;
  height: 14px;
  margin: 0;
}
.posting-menu small {
  display: block;
  color: #999;
  font-size: 11px;
  padding: 4px;
  line-height: 1.5;
}
</style>
