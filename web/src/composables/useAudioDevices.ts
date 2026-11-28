import { t, type MessageKey } from '../i18n';
import { computed, ref } from 'vue';
import { Track, type LocalAudioTrack, type Room, type RoomEvent } from 'livekit-client';
import { isLocalNoiseEngine, useAudioLab } from './audioLab';

export interface AudioDeviceOption {
  deviceId: string;
  label: string;
}
type AudioKind = 'audioinput' | 'audiooutput';
const activeDeviceChanged = 'activeDeviceChanged' as RoomEvent.ActiveDeviceChanged;
function namedOption(
  deviceId: string,
  key: MessageKey,
  ...args: (string | number)[]
): AudioDeviceOption {
  return {
    deviceId,
    get label() {
      return t(key, ...args);
    },
  };
}

function defaultOption(devices: MediaDeviceInfo[], kind: AudioKind): AudioDeviceOption {
  const alias = devices.find((device) => device.kind === kind && device.deviceId === 'default');
  // Only the browser's default alias identifies the system choice; list order does not.
  const matches = alias?.groupId
    ? devices.filter(
        (device) =>
          device.kind === kind &&
          device.groupId === alias.groupId &&
          device.deviceId !== 'default' &&
          device.deviceId !== 'communications' &&
          device.label,
      )
    : [];
  const label = (matches.length === 1 ? matches[0]!.label : alias?.label || '')
    .replace(/^(?:default|по умолчанию|системный)\s*[-–—:]\s*/i, '')
    .trim();
  return label
    ? namedOption('default', 'WebSystemDefault1', label)
    : namedOption('default', 'WebSystemDefaultNameUnavailable');
}

function permissionMessage(error: unknown): string {
  const name = error instanceof Error ? error.name : '';
  if (name === 'NotAllowedError' || name === 'SecurityError') {
    return 'Доступ к микрофону запрещён. Разрешите его в настройках этого сайта и попробуйте снова.';
  }
  if (name === 'NotFoundError')
    return 'Микрофон не найден. Подключите устройство и обновите список.';
  if (name === 'NotReadableError')
    return 'Микрофон недоступен: проверьте, не занят ли он другой программой.';
  return 'Не удалось получить доступ к микрофону. Проверьте устройство и разрешения сайта.';
}

/** Device discovery is independent of room/config loading and never captures audio implicitly. */
export function useAudioDevices() {
  const lab = useAudioLab();
  const configured = new WeakMap<LocalAudioTrack, string>();
  const media = typeof navigator === 'undefined' ? undefined : navigator.mediaDevices;
  const supportsOutput =
    typeof HTMLMediaElement !== 'undefined' &&
    typeof (HTMLMediaElement.prototype as HTMLMediaElement & { setSinkId?: unknown }).setSinkId ===
      'function';
  const inputs = ref<AudioDeviceOption[]>([
    namedOption('default', 'WebSystemDefaultNameUnavailable'),
  ]);
  const outputs = ref<AudioDeviceOption[]>([
    namedOption('default', 'WebSystemDefaultNameUnavailable'),
  ]);
  const inputId = ref('default');
  const outputId = ref('default');
  const capturedInput = ref<{ deviceId?: string; label: string }>();
  const actualInput = computed(() => {
    const captured = capturedInput.value;
    if (!captured) return t('WebMicrophoneNotCapturing');
    return (
      inputs.value.find((device) => device.deviceId === captured.deviceId)?.label ||
      captured.label ||
      t('WebMicrophoneActive')
    );
  });
  try {
    inputId.value = localStorage.getItem('nimbo-input-device') || 'default';
    outputId.value = localStorage.getItem('nimbo-output-device') || 'default';
  } catch {}
  const cameraId = ref('default'),
    cameras = ref<AudioDeviceOption[]>([namedOption('default', 'DefaultCamera')]);
  const busy = ref(false);
  const note = ref('');
  let room: Room | null = null;
  let disposed = false;
  let refreshVersion = 0;
  let bindingVersion = 0;
  let pendingSwitches = 0;
  const switching: Record<AudioKind, number> = { audioinput: 0, audiooutput: 0 };
  const queues: Record<AudioKind, Promise<unknown>> = {
    audioinput: Promise.resolve(),
    audiooutput: Promise.resolve(),
  };

  function currentId(kind: AudioKind) {
    return kind === 'audioinput' ? inputId : outputId;
  }
  let activeListener: ((kind: MediaDeviceKind, id: string) => void) | undefined;
  function remember() {
    try {
      localStorage.setItem('nimbo-input-device', inputId.value);
      localStorage.setItem('nimbo-output-device', outputId.value);
    } catch {}
  }
  function refreshActualInput() {
    const current = room,
      track = current?.localParticipant?.getTrackPublication(Track.Source.Microphone)?.track;
    const raw = track?.mediaStreamTrack;
    const settings =
      (track as LocalAudioTrack | undefined)?.getSourceTrackSettings?.() || raw?.getSettings?.();
    if (current !== room) return;
    capturedInput.value =
      raw?.readyState === 'live' ? { deviceId: settings?.deviceId, label: raw.label } : undefined;
  }
  function bindRoom(next: Room | null) {
    if (disposed) return;
    if (activeListener) room?.off(activeDeviceChanged, activeListener);
    bindingVersion++;
    room = next;
    // SDK events describe hardware state, not a new user preference. In particular,
    // a delayed event from an earlier capture must not overwrite the selected input.
    const version = bindingVersion;
    activeListener = () => {
      if (version === bindingVersion && !disposed) refreshActualInput();
    };
    room?.on(activeDeviceChanged, activeListener);
    refreshActualInput();
  }
  function runInput<T>(operation: () => Promise<T>): Promise<T | undefined> {
    const version = bindingVersion;
    pendingSwitches++;
    busy.value = true;
    const result = queues.audioinput.then(async () => {
      if (disposed || version !== bindingVersion) return;
      return operation();
    });
    queues.audioinput = result.catch(() => {});
    return result.finally(() => {
      pendingSwitches--;
      if (!disposed) busy.value = pendingSwitches > 0 || refreshing;
    });
  }

  async function applyCaptureOptions() {
    const current = room,
      track = current?.localParticipant?.getTrackPublication(Track.Source.Microphone)?.track as
        | LocalAudioTrack
        | undefined;
    if (!track || track.isMuted) return;
    const options = lab.captureOptions(),
      key = JSON.stringify(options);
    const constraints = track.constraints;
    if (
      configured.get(track) !== key &&
      (constraints.noiseSuppression !== options.noiseSuppression ||
        constraints.autoGainControl !== options.autoGainControl)
    ) {
      await track.restartTrack({
        ...options,
        channelCount: { ideal: 1 },
        deviceId: inputId.value === 'default' ? 'default' : { exact: inputId.value },
      });
      if (current !== room) {
        track.stop();
        return;
      }
    }
    if (import.meta.env.VITE_AUDIO_LAB !== '0') {
      const engine = lab.engine.value;
      const wants = lab.suppression.value && engine !== 'browser';
      if (wants && track.getProcessor()?.name !== 'nimbo-' + engine) {
        const { NimboNoiseProcessor } = await import('./rnnoiseProcessor');
        if (current !== room) return;
        const processor = new NimboNoiseProcessor(engine);
        try {
          await track.setProcessor(processor);
        } catch (error) {
          await processor.destroy();
          configured.delete(track);
          if (current === room) {
            await track.restartTrack({
              ...options,
              channelCount: { ideal: 1 },
              noiseSuppression: true,
              deviceId: inputId.value === 'default' ? 'default' : { exact: inputId.value },
            });
          }
          throw error;
        }
        if (current !== room) {
          await track.stopProcessor();
          return;
        }
      } else if (!wants) {
        const name = track.getProcessor()?.name;
        if (name?.startsWith('nimbo-') && isLocalNoiseEngine(name.slice(6)))
          await track.stopProcessor();
      }
    }
    configured.set(track, key);
    refreshActualInput();
  }
  async function updateProcessing() {
    lab.save();
    try {
      await runInput(applyCaptureOptions);
      note.value = '';
    } catch {
      note.value = 'Не удалось применить обработку микрофона. Попробуйте ещё раз.';
    }
  }
  function select(kind: AudioKind, deviceId: string): Promise<boolean> {
    if (disposed) return Promise.resolve(false);
    if (kind === 'audiooutput' && !supportsOutput && deviceId !== 'default') {
      note.value =
        'Этот браузер использует системный выход. Выберите наушники в настройках системы.';
      return Promise.resolve(false);
    }
    const targetRoom = room;
    const version = bindingVersion;
    // Serialize switches of the same kind: a slower earlier operation must not win on the hardware.
    pendingSwitches++;
    busy.value = true;
    const operation = queues[kind].then(async () => {
      if (disposed || version !== bindingVersion) return false;
      if (!targetRoom) {
        currentId(kind).value = deviceId;
        remember();
        return true;
      }
      switching[kind]++;
      const before = currentId(kind).value;
      try {
        const changed = await targetRoom.switchActiveDevice(kind, deviceId);
        if (disposed || version !== bindingVersion) return false;
        const track =
          kind === 'audioinput'
            ? targetRoom.localParticipant?.getTrackPublication(Track.Source.Microphone)?.track
            : undefined;
        const actual = await track?.getDeviceId(false);
        if (disposed || version !== bindingVersion) return false;
        if (
          (!changed && !(kind === 'audioinput' && deviceId === 'default' && actual)) ||
          (track && !track.isMuted && deviceId !== 'default' && actual !== deviceId)
        )
          throw new Error('Device switch mismatch');
        currentId(kind).value = deviceId;
        remember();
        if (kind === 'audioinput') {
          await applyCaptureOptions();
          refreshActualInput();
        }
        note.value = '';
        return true;
      } catch {
        if (!disposed && version === bindingVersion) {
          try {
            await targetRoom.switchActiveDevice(kind, before);
          } catch {}
          if (kind === 'audioinput') refreshActualInput();
        }
        if (!disposed && version === bindingVersion) {
          note.value =
            kind === 'audioinput'
              ? 'Не удалось переключить микрофон. Проверьте активный микрофон ниже и выберите устройство ещё раз.'
              : 'Не удалось переключить выход. Звонок продолжается; проверьте разрешения браузера или системный выход.';
        }
        return false;
      } finally {
        switching[kind]--;
      }
    });
    queues[kind] = operation.catch(() => false);
    return operation.finally(() => {
      pendingSwitches--;
      if (!disposed) busy.value = pendingSwitches > 0 || refreshing;
    });
  }

  let refreshing = false;
  async function refresh(requestPermission = false): Promise<void> {
    if (disposed) return;
    const version = ++refreshVersion;
    refreshing = true;
    busy.value = true;
    let stream: MediaStream | undefined;
    let permissionError = '';
    let permissionGranted = false;
    try {
      if (!media?.enumerateDevices) {
        note.value = 'Устройства недоступны. Откройте Nimbo через HTTPS или на localhost.';
        return;
      }
      if (requestPermission && !room?.localParticipant?.isMicrophoneEnabled) {
        try {
          stream = await media.getUserMedia({ audio: { autoGainControl: false }, video: false });
          permissionGranted = true;
        } catch (error) {
          permissionError = permissionMessage(error);
        } finally {
          // This is only a permission probe. Never leave its microphone track running.
          stream?.getTracks().forEach((track) => track.stop());
        }
      }
      if (disposed || version !== refreshVersion) return;
      const devices = await media.enumerateDevices();
      if (disposed || version !== refreshVersion) return;
      cameras.value = [
        namedOption('default', 'DefaultCamera'),
        ...devices
          .filter((d) => d.kind === 'videoinput' && d.deviceId && d.deviceId !== 'default')
          .map((d, i) =>
            d.label
              ? { deviceId: d.deviceId, label: d.label }
              : namedOption(d.deviceId, 'WebCamera1Alt', i + 1),
          ),
      ];
      for (const kind of ['audioinput', 'audiooutput'] as const) {
        const seen = new Set(['default']);
        const options = [defaultOption(devices, kind)];
        for (const device of devices) {
          if (device.kind !== kind || !device.deviceId || seen.has(device.deviceId)) continue;
          seen.add(device.deviceId);
          options.push(
            device.label
              ? { deviceId: device.deviceId, label: device.label }
              : namedOption(
                  device.deviceId,
                  kind === 'audioinput' ? 'WebMicrophoneNumber' : 'WebOutputNumber',
                  options.length,
                ),
          );
        }
        const selected = currentId(kind).value;
        const hasVisibleLabels = devices.some((device) => device.label);
        if (selected !== 'default' && !seen.has(selected)) {
          if (!permissionError && (permissionGranted || hasVisibleLabels)) {
            // Reconcile both the real room device and UI; a failed switch keeps the previous choice visible.
            await select(kind, 'default');
            if (disposed || version !== refreshVersion) return;
          }
          if (currentId(kind).value !== 'default') {
            options.push(namedOption(currentId(kind).value, 'WebSelectedDeviceUnavailable'));
          }
        }
        (kind === 'audioinput' ? inputs : outputs).value = options;
      }
      if (permissionError) note.value = permissionError;
      else if (!devices.some((device) => device.kind === 'audioinput')) {
        note.value = permissionGranted
          ? 'Микрофон не найден. Подключите устройство и обновите список.'
          : 'Микрофоны пока не видны. Нажмите «Обновить список устройств» для доступа к списку.';
      } else if (!devices.some((device) => device.kind === 'audioinput' && device.label)) {
        note.value = 'Браузер скрывает названия устройств. Нажмите «Обновить список устройств».';
      } else if (!supportsOutput) {
        note.value = 'В этом браузере выход выбирается в настройках системы.';
      } else if (!note.value.includes('Не удалось переключить')) note.value = '';
    } catch {
      if (!disposed && version === refreshVersion) {
        note.value =
          permissionError ||
          'Не удалось прочитать список устройств. Попробуйте обновить его ещё раз.';
      }
    } finally {
      if (!disposed && version === refreshVersion) {
        refreshing = false;
        busy.value = pendingSwitches > 0;
      }
    }
  }

  const onDeviceChange = () => {
    void refresh();
  };
  media?.addEventListener?.('devicechange', onDeviceChange);
  function dispose() {
    if (disposed) return;
    if (activeListener) room?.off(activeDeviceChanged, activeListener);
    room = null;
    disposed = true;
    refreshVersion++;
    bindingVersion++;
    busy.value = false;
    media?.removeEventListener?.('devicechange', onDeviceChange);
  }

  return {
    lab,
    captureOptions: lab.captureOptions,
    applyCaptureOptions,
    updateProcessing,
    cameraId,
    cameras,
    actualInput,
    runInput,
    refreshActualInput,
    inputs,
    outputs,
    inputId,
    outputId,
    busy,
    note,
    supportsOutput,
    refresh,
    selectInput: (id: string) => select('audioinput', id),
    selectOutput: (id: string) => select('audiooutput', id),
    bindRoom,
    dispose,
  };
}
