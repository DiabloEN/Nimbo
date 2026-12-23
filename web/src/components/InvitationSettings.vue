<script setup lang="ts">
import { uiMessage, t, locale } from '../i18n';
import { activeServer } from '../composables/serverConnection';
import { invitationLink } from '../composables/serverLinks';
import { computed, onBeforeUnmount, onMounted, ref, watch } from 'vue';
import AppSelect from './AppSelect.vue';
import type { Invitation } from '../composables/useWorkspace';
const props = defineProps<{
  invitations: Invitation[];
  request: (path: string, method: string, body?: unknown) => Promise<unknown>;
}>();
const creating = ref(false),
  duration = ref('personal'),
  label = ref(''),
  createdId = ref(''),
  list = ref<HTMLUListElement>(),
  busy = ref(false),
  error = ref(''),
  copied = ref(''),
  now = ref(Date.now());
const active = computed(() =>
  props.invitations
    .filter((i) => !i.expiresAt || i.expiresAt > now.value)
    .reverse()
    .sort((a, b) => b.createdAt - a.createdAt),
);
watch(
  () => active.value.find((item) => item.id === createdId.value)?.id,
  (id) => {
    if (!id) return;
    list.value
      ?.querySelector<HTMLElement>('[data-new-invitation]')
      ?.scrollIntoView({ block: 'nearest' });
  },
  { flush: 'post' },
);
const dateFormat = computed(
  () =>
    new Intl.DateTimeFormat(locale.value, {
      day: 'numeric',
      month: 'short',
      year: 'numeric',
      hour: '2-digit',
      minute: '2-digit',
    }),
);
let timer: ReturnType<typeof setInterval> | undefined;
let clearMarker: ReturnType<typeof setTimeout> | undefined;
onMounted(() => {
  timer = setInterval(() => (now.value = Date.now()), 1000);
});
onBeforeUnmount(() => {
  clearInterval(timer);
  clearTimeout(clearMarker);
});
function link(item: Invitation) {
  return invitationLink(activeServer.value, item.code, item.shortLink);
}
async function createInvitation() {
  const item = (await props.request('/api/invitations', 'POST', {
    singleUse: duration.value === 'personal',
    seconds: duration.value === 'personal' ? 0 : Number(duration.value),
    ...(label.value.trim() && { label: label.value.trim() }),
  })) as Invitation;
  createdId.value = item.id;
  clearTimeout(clearMarker);
  clearMarker = setTimeout(() => {
    createdId.value = '';
  }, 15000);
  label.value = '';
}
async function run(action: () => Promise<unknown>) {
  if (busy.value) return;
  busy.value = true;
  error.value = '';
  try {
    await action();
    creating.value = false;
  } catch (e) {
    error.value = (e as Error).message;
  } finally {
    busy.value = false;
  }
}
async function copy(item: Invitation) {
  try {
    await navigator.clipboard.writeText(link(item));
    copied.value = item.id;
  } catch {
    error.value = 'Не удалось скопировать. Выделите приглашение вручную.';
  }
}
</script>
<template>
  <section class="invitation-settings">
    <p v-if="error" class="form-error" role="alert">{{ uiMessage(error) }}</p>
    <ul v-if="active.length" ref="list" class="invitation-list">
      <li
        v-for="item in active"
        :key="item.id"
        :data-new-invitation="item.id === createdId ? '' : undefined"
      >
        <div class="invitation-meta">
          <strong>{{ item.singleUse ? t('Personal') : t('Reusable') }}</strong>
          <small v-if="item.id === createdId" role="status">{{ t('JustCreated') }}</small>
          <button
            type="button"
            class="text-button"
            :disabled="busy"
            :aria-label="t('RevokeInvitation') + ' ' + item.id"
            @click="run(() => request('/api/invitations/' + item.id, 'DELETE'))"
          >
            {{ t('Revoke') }}
          </button>
        </div>
        <p v-if="item.label" class="invitation-label">{{ item.label }}</p>
        <p class="invitation-dates">
          <span v-if="item.createdAt"
            >{{ t('Created') }} {{ dateFormat.format(item.createdAt) }}</span
          >
          <span v-if="item.expiresAt"
            >{{ t('Until') }} {{ dateFormat.format(item.expiresAt) }}</span
          >
          <span v-else>{{ item.singleUse ? t('UntilFirstSignIn') : t('NoExpiry2') }}</span>
        </p>
        <input
          readonly
          :value="link(item)"
          :aria-label="t('WebInviteLink')"
          @focus="($event.target as HTMLInputElement).select()"
        />
        <div class="invitation-actions">
          <button type="button" class="soft-button" @click="copy(item)">
            {{ copied === item.id ? t('Copied') : t('CopyInvitation') }}
          </button>
        </div>
      </li>
    </ul>
    <p v-else class="field-help">{{ t('NoActiveInvitations') }}</p>
    <form v-if="creating" class="invitation-create" @submit.prevent="run(createInvitation)">
      <div class="invitation-options">
        <label
          >{{ t('Invitation')
          }}<AppSelect
            id="invite-duration"
            :label="t('InvitationType')"
            v-model="duration"
            :disabled="busy"
            :options="[
              { value: 'personal', label: t('Personal') },
              { value: '3600', label: t('Value1Hour') },
              { value: '86400', label: t('Value1Day') },
              { value: '604800', label: t('Value1Week') },
              { value: '2592000', label: t('Value30Days') },
              { value: '0', label: t('NoExpiry') },
            ]"
        /></label>
        <label
          >{{ t('LabelOptional') }}
          <input
            v-model="label"
            maxlength="80"
            :disabled="busy"
            :placeholder="t('ForExampleForTheTeam')"
          />
        </label>
      </div>
      <div class="invitation-actions">
        <button class="primary" :disabled="busy">{{ t('CreateInvitation') }}</button
        ><button type="button" class="text-button" :disabled="busy" @click="creating = false">
          {{ t('Cancel') }}
        </button>
      </div>
    </form>
    <button
      v-else
      type="button"
      class="soft-button create-invitation"
      :disabled="busy"
      @click="
        creating = true;
        label = '';
        error = '';
      "
    >
      {{ t('CreateInvitation') }}
    </button>
  </section>
</template>
<style scoped>
.invitation-list {
  list-style: none;
  padding: 0;
  margin: 0;
  display: flex;
  flex-direction: column;
  gap: 8px;
  max-height: 400px;
  overflow: auto;
  scrollbar-width: thin;
}
.invitation-list li,
.invitation-create {
  padding: 14px 16px;
  background: var(--surface);
  border-radius: 12px;
}
.invitation-meta {
  display: flex;
  align-items: center;
  gap: 12px;
  font-size: 12px;
}
.invitation-label {
  margin: 4px 0;
  font-size: 13px;
  overflow-wrap: anywhere;
}
.invitation-dates {
  display: flex;
  flex-wrap: wrap;
  column-gap: 12px;
  margin: 4px 0 0;
  color: var(--muted);
  font-size: 11px;
}
.invitation-meta small {
  font-size: 11px;
  color: var(--muted);
}
.invitation-meta button {
  margin-left: auto;
  font-size: 11px;
  padding: 6px 8px;
}
.invitation-list input {
  width: 100%;
  line-height: 1.6;
  font-size: 11px;
  margin: 10px 0;
  padding: 10px 12px;
}
.invitation-actions {
  display: flex;
  gap: 8px;
  flex-wrap: wrap;
}
.invitation-actions button {
  font-size: 11px;
  padding: 9px 12px;
}
.invitation-options {
  display: flex;
  gap: 12px;
  margin-bottom: 14px;
}
.invitation-options label {
  flex: 1;
  min-width: 0;
  margin: 0;
  font-size: 11px;
}
.invitation-options :deep(.app-select),
.invitation-options input {
  margin-top: 8px;
}
.invitation-create,
.create-invitation {
  margin-top: 16px;
}
@media (max-width: 500px) {
  .invitation-options {
    flex-direction: column;
  }
  .invitation-meta {
    flex-wrap: wrap;
  }
}
</style>
