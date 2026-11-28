<script setup lang="ts">
import { t } from '../i18n';
import AppSelect from './AppSelect.vue';
defineProps<{ value: string; disabled?: boolean; id: string }>();
const emit = defineEmits<{ change: [value: string] }>();
</script>
<template>
  <div class="quality-control">
    <label :for="id"
      >{{ t('WebVideoQuality') }} <span>{{ t('WebSendAndReceive') }}</span></label
    >
    <AppSelect
      :id="id"
      :label="t('WebVideoQuality')"
      :model-value="value"
      :disabled="disabled"
      :options="[
        { value: 'auto', label: t('WebAutoBasedOnConnection') },
        { value: '360', label: t('WebUpTo360pDataSaver') },
        { value: '720', label: t('WebUpTo720pHD') },
        { value: '1080', label: t('WebUpTo1080pFullHD') },
      ]"
      @update:model-value="emit('change', $event)"
    />
  </div>
</template>
