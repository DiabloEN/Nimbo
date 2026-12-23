import { activeServer, serverFetch } from './serverConnection';
import { computed, ref } from 'vue';
import {
  ConnectionError,
  ConnectionErrorReason,
  Room,
  RoomEvent,
  Track,
  VideoPresets,
  setLogLevel,
} from 'livekit-client';
import type {
  Participant,
  LocalParticipant,
  LocalTrackPublication,
  LocalTrack,
  LocalVideoTrack,
  RemoteAudioTrack,
  RemoteTrackPublication,
  TrackPublication,
  VideoCaptureOptions,
} from 'livekit-client';
import {
  createVideoLimiter,
  applyReceiveLimit,
  videoModes,
  type SendQuality,
  type ReceiveQuality,
} from './videoQuality';
import { startScreenShare } from './shareScreen';
import { screenSurface } from './screenSource';
import { useCameraEffects } from './useCameraEffects';

import { createSpeakingMeter } from './speakingMeter';
import joinSound from '../assets/sounds/voice-join.wav';
import leaveSound from '../assets/sounds/voice-leave.wav';

import muteSound from '../assets/sounds/voice-mute.wav';
import unmuteSound from '../assets/sounds/voice-unmute.wav';
import videoOnSound from '../assets/sounds/voice-video-on.wav';
import videoOffSound from '../assets/sounds/voice-video-off.wav';

type MediaKind = 'mic' | 'camera' | 'screen';
const screenViewerTopic = 'nimbo.screen.viewer.v1';
const viewerHeartbeat = 3000;
const viewerTTL = 10000;
type ScreenViewer = { identity: string; name: string };
type ScreenTarget = { identity: string; sid: string };
function screenPublication(peer: Participant) {
  const publication = peer.getTrackPublication?.(Track.Source.ScreenShare);
  return publication && !publication.isMuted ? publication : undefined;
}
function hasScreen(peer: Participant) {
  const publication = peer.getTrackPublication?.(Track.Source.ScreenShare);
  return !!publication && (!publication.isMuted || !retainedWindowsScreen(publication));
}
function mediaState(peer: Participant) {
  return {
    mic: !!peer.isMicrophoneEnabled,
    camera: !!peer.isCameraEnabled,
    screen: hasScreen(peer),
  };
}

export type VideoTile = {
  id: string;
  participantId: string;
  name: string;
  source: 'camera' | 'screen';
  local: boolean;
  aspectRatio?: number;
  streamId?: string;
  displaySurface?: string;
  paused?: boolean;
};
type MediaTrack = Track;
// Windows keeps its "screen" publication between captures. Muting it ends
// the current share; other screen publications can pause and resume in place.
function retainedWindowsScreen(publication?: { source: Track.Source; trackName: string }) {
  return publication?.source === Track.Source.ScreenShare && publication.trackName === 'screen';
}
const screenUnavailable =
  'Этот браузер не поддерживает показ своего экрана. Вы можете смотреть экран собеседника, а для своей демонстрации подключиться с компьютера.';
type Devices = {
  runInput?: <T>(op: () => Promise<T>) => Promise<T | undefined>;
  applyCaptureOptions?: () => Promise<void>;
  refreshActualInput?: () => void;
  captureOptions?: () => {
    echoCancellation: boolean;
    noiseSuppression: boolean;
    autoGainControl: boolean;
  };
  cameraId?: { value: string };
  inputId: { value: string };
  outputId: { value: string };
  supportsOutput: boolean;
  bindRoom: (room: Room | null) => void;
  selectOutput: (id: string) => Promise<boolean>;
  refresh: (permission?: boolean) => Promise<void>;
};

// SDK rooms/tracks stay outside Vue's reactive graph. Only UI snapshots are reactive.
export function useCall(
  devices: Devices,
  media: () => { videos: HTMLElement | null; audio: HTMLElement | null },
) {
  setLogLevel('warn');
  const serialInput = <T>(op: () => Promise<T>) => (devices.runInput ? devices.runInput(op) : op());
  const micOptions = () => ({
    channelCount: { ideal: 1 },
    deviceId: devices.inputId.value === 'default' ? 'default' : { exact: devices.inputId.value },
    ...(devices.captureOptions?.() || {
      echoCancellation: true,
      noiseSuppression: true,
      autoGainControl: false,
    }),
  });
  let room: Room | null = null;
  let playbackContext: AudioContext | undefined;
  const voiceOutputs = new Map<MediaTrack, GainNode>();
  const voiceMeters = new Map<
    MediaTrack,
    { owner: string; analyser: AnalyserNode; lastVoice: number }
  >();
  const voiceSamples = new Float32Array(512);
  let meterTimer: ReturnType<typeof setInterval> | undefined;
  function updateVoiceMeters() {
    const now = performance.now();
    for (const meter of voiceMeters.values()) {
      const { owner, analyser } = meter;
      analyser.getFloatTimeDomainData(voiceSamples);
      let power = 0;
      for (const sample of voiceSamples) power += sample * sample;
      if (power / voiceSamples.length > 0.003 ** 2) meter.lastVoice = now;
      const peer = room?.remoteParticipants.get(owner);
      const person = participants.value.find((p) => p.identity === owner);
      if (person && peer)
        person.speaking =
          peer.isMicrophoneEnabled && (peer.isSpeaking || now - meter.lastVoice < 220);
    }
  }
  // The server roster can lag behind a leave. Match sessions issued to this tab, not the member ID.
  const ownConnections = ref<{ origin: string; identity: string }[]>([]);
  function isOwnConnection(origin: string, identity: string) {
    return ownConnections.value.some(
      (entry) => entry.origin === origin && entry.identity === identity,
    );
  }
  const cueCleanups = new Set<() => void>();
  async function playCue(active: Room, url: string) {
    let cleanup: (() => void) | undefined;
    try {
      if (room !== active || active.state !== 'connected') return;
      const cue = new Audio(url);
      const timer = setTimeout(() => cleanup?.(), 8000);
      cleanup = () => {
        clearTimeout(timer);
        cue.onended = cue.onerror = null;
        cue.pause?.();
        cue.removeAttribute?.('src');
        cue.load?.();
        cueCleanups.delete(cleanup!);
      };
      cueCleanups.add(cleanup);
      cue.onended = cue.onerror = cleanup;
      const output = devices.outputId.value;
      if (output && output !== 'default' && cue.setSinkId) await cue.setSinkId(output);
      if (room === active && active.state === 'connected') await cue.play();
      else cleanup();
    } catch {
      cleanup?.();
      /* Optional feedback must not interrupt the call. */
    }
  }
  function mediaCue(active: Room, kind: MediaKind, enabled: boolean) {
    const sound =
      kind === 'mic' ? (enabled ? unmuteSound : muteSound) : enabled ? videoOnSound : videoOffSound;
    void playCue(active, sound);
  }
  const effects = useCameraEffects(
    () =>
      room?.localParticipant.getTrackPublication(Track.Source.Camera)?.track as
        | LocalVideoTrack
        | undefined,
  );
  const moveRequested = ref(0);
  const volumes = ref<Record<string, number>>({});
  try {
    const saved = JSON.parse(localStorage.getItem('nimbo-participant-volumes') || '{}');
    for (const [key, value] of Object.entries(saved)) {
      if (typeof value === 'number' && Number.isFinite(value))
        volumes.value[key] = Math.max(0, Math.min(200, value));
    }
  } catch {
    /* optional local preferences */
  }
  const audioOwners = new Map<MediaTrack, string>();
  const volumeKey = (id: string) => (id || '').split('.')[0]!;
  const defaultVoiceVolume = 100;
  function voiceGain(percent: number) {
    return percent <= 100 ? percent / 50 : 2 * 4 ** ((percent - 100) / 100);
  }
  const volumeFor = (id: string) => volumes.value[volumeKey(id)] ?? defaultVoiceVolume;
  const mutedScreens = ref(new Set<string>());
  const audibleScreens = ref(new Set<string>());
  function applyVolume(track: MediaTrack, owner: string) {
    const isScreen = track.source === Track.Source.ScreenShareAudio;
    const percent = isScreen ? (volumes.value[volumeKey(owner)] ?? 100) : volumeFor(owner);
    const gain = isScreen
      ? mutedScreens.value.has(owner)
        ? 0
        : percent / 100
      : voiceGain(percent);
    const output = voiceOutputs.get(track);
    if (output) {
      output.gain.setTargetAtTime(gain, output.context.currentTime, 0.015);
      return;
    }
    const audioTrack = track as MediaTrack & { setVolume?: (n: number) => void };
    try {
      audioTrack.setVolume?.(gain);
    } catch (error) {
      // Without a Web Audio context, the SDK uses HTMLMediaElement.volume (maximum 1).
      if (gain <= 1 || !(error instanceof DOMException) || error.name !== 'IndexSizeError')
        throw error;
      audioTrack.setVolume?.(1);
    }
  }
  function toggleScreenPlayback(owner: string) {
    if (mutedScreens.value.has(owner)) mutedScreens.value.delete(owner);
    else mutedScreens.value.add(owner);
    for (const [track, id] of audioOwners)
      if (id === owner && track.source === Track.Source.ScreenShareAudio) applyVolume(track, owner);
  }
  function setParticipantVolume(id: string, value: number) {
    if (!Number.isFinite(value)) return;
    const amount = Math.max(0, Math.min(200, value));
    volumes.value[volumeKey(id)] = amount;
    for (const [track, owner] of audioOwners)
      if (volumeKey(owner) === volumeKey(id)) applyVolume(track, owner);
    try {
      localStorage.setItem('nimbo-participant-volumes', JSON.stringify(volumes.value));
    } catch {
      /* optional local preferences */
    }
  }
  async function selectCamera(id: string) {
    if (!devices.cameraId || pending.value || effects.busy.value) return;
    const before = devices.cameraId.value;
    pending.value = 'camera-device';
    try {
      if (room && !(await room.switchActiveDevice('videoinput', id))) throw new Error();
      devices.cameraId.value = id;
      await devices.refresh();
    } catch {
      devices.cameraId.value = before;
      status.value = 'Не удалось переключить камеру. Сохранён предыдущий выбор.';
    } finally {
      pending.value = '';
    }
  }
  let generation = 0;
  let abortJoin: AbortController | null = null;
  const attachments = new Map<
    MediaTrack,
    {
      element: HTMLMediaElement;
      container: HTMLElement;
      publication?: RemoteTrackPublication;
      tile?: VideoTile;
      cleanup?: () => void;
    }
  >();
  const videoHosts = new Map<string, HTMLElement>();
  const videoTiles = ref<VideoTile[]>([]);
  const screenViewers = ref<ScreenViewer[]>([]);
  const viewerLeases = new Map<string, ScreenViewer & { seen: number }>();
  const reportedScreens = new Map<string, ScreenTarget & { sent: number }>();
  let viewedLocalSid = '';
  let viewerTimer: ReturnType<typeof setInterval> | undefined;
  function syncScreenViewers() {
    const next = [...viewerLeases.values()].map(({ identity, name }) => ({ identity, name }));
    if (
      next.length !== screenViewers.value.length ||
      next.some((viewer, index) => viewer.identity !== screenViewers.value[index]?.identity ||
        viewer.name !== screenViewers.value[index]?.name)
    ) {
      screenViewers.value = next;
    }
  }
  function refreshViewerLeases(current: Room | null) {
    const sid = current?.state === 'connected'
      ? screenPublication(current.localParticipant)?.trackSid || ''
      : '';
    if (viewedLocalSid !== sid) {
      viewedLocalSid = sid;
      viewerLeases.clear();
    }
    for (const [identity, lease] of viewerLeases) {
      if (!current?.remoteParticipants.has(identity) || Date.now() - lease.seen >= viewerTTL)
        viewerLeases.delete(identity);
    }
    syncScreenViewers();
  }
  function reportScreen(current: Room, target: ScreenTarget, watching: boolean) {
    const payload = new TextEncoder().encode(JSON.stringify({ sid: target.sid, watching }));
    void current.localParticipant
      .publishData(payload, {
        reliable: true,
        destinationIdentities: [target.identity],
        topic: screenViewerTopic,
      })
      .catch(() => { /* A later heartbeat retries after a transient interruption. */ });
  }
  function screenVisible(video: HTMLVideoElement, container: HTMLElement) {
    const rect = video.getBoundingClientRect();
    const left = Math.max(0, rect.left), right = Math.min(window.innerWidth, rect.right);
    const top = Math.max(0, rect.top), bottom = Math.min(window.innerHeight, rect.bottom);
    if (!(right > left && bottom > top)) return false;
    if (!document.elementFromPoint) return true;
    // An enlarged player can occlude the inline previews beneath it.
    return [0.5, 0.25, 0.75].some((fraction) => {
      const hit = document.elementFromPoint(left + (right - left) * fraction, top + (bottom - top) * fraction);
      return !!hit && container.contains(hit);
    });
  }
  function updateScreenReports() {
    const current = room;
    if (!current || current.state !== 'connected') return;
    const visible = new Map<string, ScreenTarget>();
    if (receiveQuality.value !== 'audio' && globalThis.document?.visibilityState !== 'hidden') {
      for (const [track, item] of attachments) {
        const tile = item.tile;
        const video = item.element as HTMLVideoElement;
        if (!tile || tile.local || tile.source !== 'screen' || tile.paused || !tile.streamId ||
            !item.publication?.isSubscribed || item.publication.isMuted || track.isMuted ||
            video.paused || video.readyState < 2 || !video.videoWidth || !video.videoHeight ||
            !current.remoteParticipants.has(tile.participantId)) continue;
        if (screenVisible(video, item.container)) {
          visible.set(tile.streamId, { identity: tile.participantId, sid: tile.streamId });
        }
      }
    }
    for (const [sid, target] of reportedScreens) {
      if (visible.has(sid)) continue;
      reportScreen(current, target, false);
      reportedScreens.delete(sid);
    }
    const now = Date.now();
    for (const [sid, target] of visible) {
      const last = reportedScreens.get(sid);
      if (last && now - last.sent < viewerHeartbeat) continue;
      reportScreen(current, target, true);
      reportedScreens.set(sid, { ...target, sent: now });
    }
  }
  function stopScreenReports(current: Room | null) {
    if (current?.state === 'connected') {
      for (const target of reportedScreens.values()) reportScreen(current, target, false);
    }
    reportedScreens.clear();
    viewerLeases.clear();
    viewedLocalSid = '';
    syncScreenViewers();
  }
  function receiveScreenReport(
    current: Room,
    bytes: Uint8Array,
    peer: Participant | undefined,
    topic: string | undefined,
  ) {
    if (topic !== screenViewerTopic || !peer || current.remoteParticipants.get(peer.identity) !== peer || bytes.length > 512) return;
    refreshViewerLeases(current);
    if (!viewedLocalSid) return;
    try {
      const data = JSON.parse(new TextDecoder().decode(bytes));
      if (data.sid !== viewedLocalSid || typeof data.watching !== 'boolean') return;
      if (data.watching) {
        viewerLeases.set(peer.identity, { identity: peer.identity, name: peer.name || '', seen: Date.now() });
      }
      else viewerLeases.delete(peer.identity);
      syncScreenViewers();
    } catch {
      /* Ignore malformed data packets. */
    }
  }
  let tileCounter = 0;
  const limiter = createVideoLimiter();
  let qualityTimer: ReturnType<typeof setInterval> | undefined;
  const linkQuality = ref('unknown');
  const joining = ref(false);
  const connected = ref(false);
  const hasRoom = ref(false);
  const status = ref('Введите имя и код доступа, чтобы присоединиться.');
  const mic = ref(false),
    camera = ref(false),
    screen = ref(false),
    needsAudio = ref(false);
  const screenAudio = ref(false),
    screenAudioAvailable = ref(false),
    screenAudioNote = ref('');
  const pending = ref('');
  const supportsScreen =
    typeof navigator !== 'undefined' &&
    typeof navigator.mediaDevices?.getDisplayMedia === 'function';
  const sendQuality = ref<SendQuality>('auto');
  const sendQualityHeight = ref<number>();
  let readoutTrack: LocalVideoTrack | undefined;
  let readoutSender: RTCRtpSender | undefined;
  let readoutMediaTrack: MediaStreamTrack | undefined;
  let readoutFrames = new Map<string, { frames: number; height?: number }>();
  let readoutGeneration = 0;
  let readoutBusy = false;
  function selectedVideo(): LocalVideoTrack | undefined {
    if (room?.state !== 'connected' || sendQuality.value !== 'auto') return;
    const peer = room.localParticipant;
    if (!peer.isCameraEnabled && !peer.isScreenShareEnabled) return;
    const publication = peer.getTrackPublication(
      peer.isCameraEnabled ? Track.Source.Camera : Track.Source.ScreenShare,
    );
    if (!publication?.isMuted && publication?.track?.mediaStreamTrack?.readyState === 'live')
      return publication.track as LocalVideoTrack;
  }
  function syncSendReadout() {
    const track = selectedVideo();
    if (track === readoutTrack && track?.sender === readoutSender &&
        track?.mediaStreamTrack === readoutMediaTrack) return;
    readoutTrack = track;
    readoutSender = track?.sender;
    readoutMediaTrack = track?.mediaStreamTrack;
    readoutFrames.clear();
    sendQualityHeight.value = undefined;
    ++readoutGeneration;
  }
  async function refreshSendReadout() {
    syncSendReadout();
    const sender = readoutSender;
    if (!sender || readoutBusy) return;
    const revision = readoutGeneration;
    readoutBusy = true;
    try {
      const stats = await sender.getStats();
      syncSendReadout();
      if (revision !== readoutGeneration) return;
      const next = new Map<string, { frames: number; height?: number }>();
      let height: number | undefined;
      let lastHeight: number | undefined;
      stats.forEach((entry) => {
        if (entry.type !== 'outbound-rtp' || (entry.kind ?? entry.mediaType) !== 'video' ||
            entry.active === false || !Number.isFinite(entry.framesSent)) return;
        const previous = readoutFrames.get(entry.id);
        const validHeight = Number.isFinite(entry.frameHeight) && entry.frameHeight > 0;
        const sample: { frames: number; height?: number } = { frames: entry.framesSent };
        if (previous && validHeight) {
          if (entry.framesSent > previous.frames) {
            sample.height = entry.frameHeight;
            height = Math.max(height ?? 0, entry.frameHeight);
          } else if (entry.framesSent === previous.frames && entry.frameHeight === previous.height) {
            sample.height = previous.height;
            lastHeight = Math.max(lastHeight ?? 0, sample.height!);
          }
        }
        next.set(entry.id, sample);
      });
      readoutFrames = next;
      sendQualityHeight.value = height ?? lastHeight;
    } catch {
      if (revision === readoutGeneration) sendQualityHeight.value = undefined;
    } finally {
      readoutBusy = false;
    }
  }
  const receiveQuality = ref<ReceiveQuality>('auto');
  const qualityNote = ref('');
  const videoCount = ref(0);
  function syncVideoTiles() {
    videoTiles.value = [...attachments.values()].flatMap((item) =>
      item.tile ? [{ ...item.tile }] : [],
    );
    videoCount.value = videoTiles.value.length;
  }
  function bindVideoHost(id: string, host: HTMLElement | null) {
    if (host) videoHosts.set(id, host);
    else videoHosts.delete(id);
    const item = [...attachments.values()].find((item) => item.tile?.id === id);
    const target = host || media().videos;
    if (item && target && item.container.parentElement !== target) target.append(item.container);
    applyReceive();
  }
  function cameraCapture(): VideoCaptureOptions {
    // Capture stays alive at the same resolution; limits apply to transmitted RTP.
    return {
      deviceId: devices.cameraId?.value || 'default',
      resolution: { width: 1920, height: 1080 },
      frameRate: { ideal: 30, max: 30 },
    };
  }
  async function applySend(current: Room) {
    for (const publication of current.localParticipant.videoTrackPublications?.values() ?? []) {
      if (publication.track)
        await limiter.apply(
          publication.track as LocalVideoTrack,
          sendQuality.value,
          () => room === current,
        );
    }
  }
  function applyReceive() {
    const hidden = typeof document !== 'undefined' && document.visibilityState === 'hidden';
    for (const item of attachments.values()) {
      if (!item.publication) continue;
      item.container.hidden = receiveQuality.value === 'audio';
      const rect = item.element.getBoundingClientRect();
      const density = Math.min(window.devicePixelRatio || 1, 2);
      applyReceiveLimit(
        item.publication,
        receiveQuality.value,
        {
          width: rect.width * density,
          height: rect.height * density,
          visible:
            rect.width > 0 && rect.height > 0 && rect.bottom > 0 && rect.top < window.innerHeight,
        },
        hidden,
      );
    }
    updateScreenReports();
  }
  const participants = ref<
    {
      identity: string;
      name: string;
      local: boolean;
      speaking: boolean;
      mic: boolean;
      micKnown: boolean;
      camera: boolean;
      screen: boolean;
    }[]
  >([]);
  let localSpeaking: boolean | undefined;
  const speakingMeter = createSpeakingMeter(
    () =>
      room?.localParticipant.isMicrophoneEnabled
        ? room.localParticipant.getTrackPublication(Track.Source.Microphone)?.track
            ?.mediaStreamTrack
        : undefined,
    (value) => {
      localSpeaking = value;
      participants.value = participants.value.map((p) =>
        p.local
          ? { ...p, speaking: mic.value && (!!value || !!room?.localParticipant.isSpeaking) }
          : p,
      );
    },
  );
  const connection = computed(() =>
    connected.value
      ? 'Вы в комнате'
      : joining.value
        ? 'Подключение…'
        : hasRoom.value
          ? 'Восстанавливаем связь…'
          : 'Не подключено',
  );
  function sync() {
    syncSendReadout();
    connected.value = room?.state === 'connected';
    hasRoom.value = !!room;
    mic.value = !!room?.localParticipant.isMicrophoneEnabled;
    camera.value = !!room?.localParticipant.isCameraEnabled;
    screen.value = !!room?.localParticipant.isScreenShareEnabled;
    const sharedAudio = room?.localParticipant.getTrackPublication(Track.Source.ScreenShareAudio);
    screenAudioAvailable.value =
      !!sharedAudio?.track && sharedAudio.track.mediaStreamTrack.readyState === 'live';
    screenAudio.value = screen.value && screenAudioAvailable.value && !sharedAudio?.isMuted;
    if (!screen.value) screenAudioNote.value = '';
    participants.value = room
      ? [room.localParticipant, ...room.remoteParticipants.values()].map((p) => ({
          identity: p.identity,
          name: p.name || 'Гость',
          local: p === room!.localParticipant,
          speaking:
            p.isMicrophoneEnabled &&
            (p.isSpeaking ||
              (p === room!.localParticipant
                ? !!localSpeaking
                : [...voiceMeters.values()].some(
                    (meter) =>
                      meter.owner === p.identity && performance.now() - meter.lastVoice < 220,
                  ))),
          mic: p.isMicrophoneEnabled,
          micKnown: true,
          camera: p.isCameraEnabled,
          screen: hasScreen(p),
        }))
      : [];
    refreshViewerLeases(room);
  }
  function removeTrack(track: MediaTrack) {
    const owner = audioOwners.get(track);
    audioOwners.delete(track);
    if (
      owner &&
      track.source === Track.Source.ScreenShareAudio &&
      ![...audioOwners].some(
        ([other, id]) => id === owner && other.source === Track.Source.ScreenShareAudio,
      )
    )
      audibleScreens.value.delete(owner);
    const item = attachments.get(track);
    if (item) {
      item.cleanup?.();
      track.detach(item.element);
      item.element.pause?.();
      item.element.srcObject = null;
      item.element.removeAttribute?.('src');
      item.element.load?.();
      voiceOutputs.delete(track);
      voiceMeters.delete(track);
      if (!voiceMeters.size) {
        clearInterval(meterTimer);
        meterTimer = undefined;
      }
      item.container.remove();
      attachments.delete(track);
      if (item.tile) videoHosts.delete(item.tile.id);
      syncVideoTiles();
      if (item.tile?.source === 'screen') updateScreenReports();
    }
  }
  function removeVideoPublication(publication: TrackPublication, peer: Participant | undefined) {
    if (publication.track?.kind === 'video') removeTrack(publication.track);
    for (const [track, item] of attachments) {
      if (item.publication === publication || (peer && item.tile?.participantId === peer.identity &&
          publication.trackSid && item.tile.streamId === publication.trackSid)) removeTrack(track);
    }
  }
  function attachTrack(
    track: MediaTrack,
    participant: Participant,
    local = false,
    publication?: RemoteTrackPublication,
  ) {
    if (
      attachments.has(track) ||
      (local && track.kind === 'audio') ||
      (track.kind === 'video' &&
        (track.isMuted || publication?.isMuted) &&
        (track.source !== Track.Source.ScreenShare || retainedWindowsScreen(publication)))
    )
      return;
    if (
      !local &&
      track.kind === 'audio' &&
      track.source !== Track.Source.ScreenShareAudio &&
      playbackContext
    ) {
      // Install before attach so the first samples and every SDK graph rebuild use the saved gain.
      const output = playbackContext.createGain();
      output.channelCount = 1;
      output.channelCountMode = 'explicit';
      output.channelInterpretation = 'speakers';
      output.gain.value = voiceGain(volumeFor(participant.identity));
      const analyser = playbackContext.createAnalyser();
      analyser.fftSize = voiceSamples.length;
      analyser.channelCount = 1;
      analyser.channelCountMode = 'explicit';
      const limiter = playbackContext.createDynamicsCompressor();
      limiter.threshold.value = -3;
      limiter.knee.value = 0;
      limiter.ratio.value = 20;
      limiter.attack.value = 0.003;
      limiter.release.value = 0.12;
      (track as RemoteAudioTrack).setWebAudioPlugins([analyser, output, limiter]);
      voiceOutputs.set(track, output);
      voiceMeters.set(track, { owner: participant.identity, analyser, lastVoice: -Infinity });
      meterTimer ??= setInterval(updateVoiceMeters, 60);
    }
    const element = track.attach();
    element.autoplay = true;
    let container: HTMLElement = element;
    let tile: VideoTile | undefined;
    if (track.kind === 'video') {
      tile = {
        id: 'media-' + ++tileCounter,
        participantId: participant.identity,
        name: participant.name || 'Гость',
        source: track.source === Track.Source.ScreenShare ? 'screen' : 'camera',
        local,
        streamId: publication?.trackSid || track.sid,
        displaySurface: local
          ? track.mediaStreamTrack?.getSettings?.().displaySurface
          : screenSurface(publication?.trackName),
        paused: !!(publication?.isMuted || track.isMuted),
      };
      (element as HTMLVideoElement).playsInline = true;
      element.muted = local;
      container = document.createElement('figure');
      container.className = 'video-tile';
      if (tile.source === 'camera')
        element.className = (element.className || '') + ' mirrored-call-camera';
      const caption = document.createElement('figcaption');
      caption.textContent = participant.name || 'Гость';
      container.append(element, caption);
      media().videos?.append(container);
    } else {
      media().audio?.append(element);
      audioOwners.set(track, participant.identity);
      if (track.source === Track.Source.ScreenShareAudio)
        audibleScreens.value.add(participant.identity);
      applyVolume(track, participant.identity);
    }
    attachments.set(track, {
      element,
      container,
      publication: track.kind === 'video' ? publication : undefined,
      tile,
    });
    if (tile) {
      const video = element as HTMLVideoElement;
      const updateSize = () => {
        if (!attachments.has(track) || !video.videoWidth || !video.videoHeight) return;
        const ratio = video.videoWidth / video.videoHeight;
        if (tile.aspectRatio !== ratio) {
          tile.aspectRatio = ratio;
          syncVideoTiles();
        }
      };
      video.addEventListener('loadedmetadata', updateSize);
      video.addEventListener('resize', updateSize);
      if (tile.source === 'screen' && !local) {
        video.addEventListener('playing', updateScreenReports);
        video.addEventListener('pause', updateScreenReports);
      }
      attachments.get(track)!.cleanup = () => {
        video.removeEventListener('loadedmetadata', updateSize);
        video.removeEventListener('resize', updateSize);
        if (tile.source === 'screen' && !local) {
          video.removeEventListener('playing', updateScreenReports);
          video.removeEventListener('pause', updateScreenReports);
        }
      };
      updateSize();
    }
    syncVideoTiles();
    // LiveKit applies the selected output to its remote audio tracks.
    element.play().catch(() => {
      if (track.kind === 'audio' && attachments.has(track)) needsAudio.value = true;
    });
  }
  let movingTracks: LocalTrack[] = [];
  async function leave(message = 'Вы вышли из комнаты.', retainTracks = false) {
    if (!retainTracks) {
      for (const track of movingTracks) track.stop();
      movingTracks = [];
    }
    mutedScreens.value.clear();
    for (const cleanup of cueCleanups) cleanup();
    speakingMeter.stop();
    linkQuality.value = 'unknown';
    ++generation;
    abortJoin?.abort();
    abortJoin = null;
    joining.value = false;
    clearInterval(qualityTimer);
    qualityTimer = undefined;
    clearInterval(viewerTimer);
    viewerTimer = undefined;
    globalThis.document?.removeEventListener?.('visibilitychange', applyReceive);
    const previous = room;
    stopScreenReports(previous);
    const previousContext = playbackContext;
    playbackContext = undefined;
    room = null;
    devices.bindRoom(null);
    for (const track of [...attachments.keys()]) removeTrack(track);
    pending.value = '';
    needsAudio.value = false;
    sync();
    status.value = message;
    try {
      if (previous) await previous.disconnect(!retainTracks);
    } finally {
      if (previousContext && previousContext.state !== 'closed') await previousContext.close();
    }
  }
  async function moveTo(
    destination: string,
    origin: string,
    session: string,
    command?: { identity: string; moveId: string },
  ) {
    const previous = room;
    if (!previous || previous.state !== 'connected' || pending.value || joining.value) return false;
    pending.value = 'move';
    const guard = generation;
    try {
      // Obtain admission before leaving the old channel. No new device is opened.
      const response = await serverFetch(origin, command ? '/api/voice-move/join?annotations=1' : '/api/join?annotations=1', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json', Authorization: 'Bearer ' + session },
        signal: AbortSignal.timeout(8000),
        body: JSON.stringify(
          command || {
            room: destination,
            name: previous.localParticipant.name || '',
            password: '',
          },
        ),
      });
      const invitation = await response.json();
      if (room !== previous || generation !== guard) return false;
      if (!response.ok) {
        status.value = invitation.error || 'Не удалось перейти в другой канал.';
        return false;
      }
      const tracks = [...previous.localParticipant.trackPublications.values()].flatMap((p) =>
        p.track ? [p.track] : [],
      );
      movingTracks = tracks;
      await leave('Переходим в другой канал…', true);
      if (generation !== guard + 1) return false;
      await join(
        {
          name: previous.localParticipant.name || '',
          password: '',
          room: destination,
          withMic: false,
          origin,
          session,
        },
        invitation,
        tracks,
      );
      return !!room && connected.value;
    } catch {
      status.value = 'Не удалось перенести звонок. Попробуйте ещё раз.';
      return false;
    } finally {
      for (const track of movingTracks) {
        if (
          ![...(room?.localParticipant.trackPublications.values() || [])].some(
            (p) => p.track === track,
          )
        )
          track.stop();
      }
      movingTracks = [];
      if (pending.value === 'move') pending.value = '';
    }
  }
  function playAudio() {
    const current = room;
    if (!current) return;
    // resume() can wait for a user gesture indefinitely; never block join on it.
    void current
      .startAudio()
      .then(() => {
        if (room === current) needsAudio.value = !current.canPlaybackAudio;
      })
      .catch(() => {
        if (room === current) needsAudio.value = true;
      });
  }
  async function join(
    form: {
      name: string;
      password: string;
      room: string;
      withMic: boolean;
      session?: string;
      origin?: string;
    },
    prepared?: { url: string; token: string; identity: string },
    retained: LocalTrack[] = [],
  ) {
    if (room || joining.value) return;
    if (!window.isSecureContext) {
      status.value = 'Для подключения нужен HTTPS или localhost.';
      return;
    }
    const current = ++generation;
    joining.value = true;
    status.value = 'Подключаемся к комнате…';
    const controller = new AbortController();
    abortJoin = controller;
    const timeout = setTimeout(() => controller.abort(), 15000);
    let candidate: Room | undefined;
    let connectingMedia = false;
    try {
      const origin = form.origin || activeServer.value;
      let invitation = prepared;
      if (!invitation) {
        const response = await serverFetch(origin, '/api/join?annotations=1', {
          method: 'POST',
          headers: {
            'Content-Type': 'application/json',
            ...(form.session ? { Authorization: `Bearer ${form.session}` } : {}),
          },
          signal: controller.signal,
          body: JSON.stringify({
            name: form.name.trim(),
            password: form.password,
            room: form.room,
          }),
        });
        const result = await response.json();
        if (!response.ok) {
          status.value = result.error || 'Вход недоступен.';
          return;
        }
        invitation = result;
      }
      clearTimeout(timeout);
      if (current !== generation || !invitation) return;
      if (invitation.identity) {
        ownConnections.value = [
          ...ownConnections.value.slice(-15),
          { origin, identity: invitation.identity },
        ];
      }
      status.value = 'Вход подтверждён. Устанавливаем медиасоединение…';
      // Subscription limits below handle visibility and size as well as manual caps.
      playbackContext = window.AudioContext
        ? new AudioContext({ latencyHint: 'interactive' })
        : undefined;
      candidate = new Room({
        disconnectOnPageLeave: false,
        adaptiveStream: false,
        dynacast: true,
        webAudioMix: playbackContext ? { audioContext: playbackContext } : true,
        publishDefaults: {
          videoSimulcastLayers: [VideoPresets.h360, VideoPresets.h720],
          screenShareSimulcastLayers: [VideoPresets.h360, VideoPresets.h720],
        },
        audioCaptureDefaults: micOptions(),
      });
      const active = candidate;
      active.on(RoomEvent.DataReceived, (data, participant, _kind, topic) => {
        if (room !== active) return;
        if (!participant && topic === 'nimbo.voice-move') moveRequested.value++;
        receiveScreenReport(active, data, participant, topic);
      });
      room = active;
      sync();
      active.on(RoomEvent.TrackSubscribed, (track, publication, participant) => {
        if (room === active) {
          attachTrack(track, participant, false, publication);
          applyReceive();
          sync();
        }
      });
      active.on(RoomEvent.TrackUnsubscribed, (track) => {
        if (room !== active) return;
        removeTrack(track);
        sync();
      });
      active.on(RoomEvent.LocalTrackPublished, (publication, participant) => {
        if (room !== active) return;
        trackMedia(participant, publication.source, !publication.isMuted);
        if (publication.track) attachTrack(publication.track, participant, true);
        sync();
        void applySend(active).catch(() => {
          if (room === active)
            qualityNote.value =
              'Не удалось применить ограничение отправки. Выберите режим ещё раз.';
        });
      });
      active.on(RoomEvent.LocalTrackUnpublished, (publication) => {
        if (room !== active) return;
        trackMedia(active.localParticipant, publication.source, false);
        removeVideoPublication(publication, active.localParticipant);
        sync();
        if (publication.source === Track.Source.ScreenShare) {
          const audio = active.localParticipant.getTrackPublication(
            Track.Source.ScreenShareAudio,
          )?.track;
          if (audio) void active.localParticipant.unpublishTrack(audio).catch(() => audio.stop());
        }
      });
      const peerMedia = new Map<string, ReturnType<typeof mediaState>>();
      function trackMedia(peer: Participant, source: Track.Source, enabled: boolean) {
        if (room !== active || active.state !== 'connected' || !peers) return;
        if (peer === active.localParticipant) {
          // Local microphone feedback follows the user's toggle, including hotkeys.
          if (source === Track.Source.Microphone) return;
        } else if (active.remoteParticipants.get(peer.identity) !== peer) return;
        const state = peerMedia.get(peer.identity);
        const kind =
          source === Track.Source.Microphone
            ? 'mic'
            : source === Track.Source.Camera
              ? 'camera'
              : source === Track.Source.ScreenShare
                ? 'screen'
                : undefined;
        if (!state || !kind || state[kind] === enabled) return;
        state[kind] = enabled;
        mediaCue(active, kind, enabled);
      }
      active.on(RoomEvent.TrackPublished, (pub, peer) => {
        if (room !== active) return;
        trackMedia(peer, pub.source, !pub.isMuted);
        sync();
      });
      active.on(RoomEvent.TrackUnpublished, (pub, peer) => {
        if (room !== active) return;
        trackMedia(peer, pub.source, false);
        removeVideoPublication(pub, peer);
        sync();
      });
      // Camera disable mutes a publication; it need not unpublish/unsubscribe it.
      active.on(RoomEvent.TrackMuted, (publication, participant) => {
        if (room !== active) return;
        if (participant) trackMedia(participant, publication.source, false);
        if (retainedWindowsScreen(publication)) {
          removeVideoPublication(publication, participant);
        } else if (publication.track?.kind === 'video') {
          const tile = attachments.get(publication.track)?.tile;
          if (tile?.source === 'screen') {
            // A browser capture pause is not the end of the publication. Keep its
            // host and viewer selection so resuming does not lose the open player.
            tile.paused = true;
            syncVideoTiles();
          } else removeVideoPublication(publication, participant);
        }
        if (publication === active.localParticipant.getTrackPublication(Track.Source.ScreenShare)) {
          const audio = active.localParticipant.getTrackPublication(Track.Source.ScreenShareAudio);
          if (audio) void audio.mute().catch(() => audio.track?.stop());
        }
        sync();
        updateScreenReports();
      });
      active.on(RoomEvent.TrackUnmuted, (publication, participant) => {
        if (room !== active) return;
        trackMedia(participant, publication.source, true);
        const tile = publication.track && attachments.get(publication.track)?.tile;
        if (tile) {
          tile.paused = false;
          syncVideoTiles();
        }
        if (publication.track?.kind === 'video')
          attachTrack(
            publication.track,
            participant,
            participant === active.localParticipant,
            participant === active.localParticipant
              ? undefined
              : (publication as RemoteTrackPublication),
          );
        sync();
        updateScreenReports();
      });
      let peers: Set<string> | undefined;
      const seedPeers = () => {
        peers = new Set(active.remoteParticipants.keys());
        peerMedia.clear();
        peerMedia.set(active.localParticipant.identity, mediaState(active.localParticipant));
        for (const [id, peer] of active.remoteParticipants) peerMedia.set(id, mediaState(peer));
      };
      async function peerChanged(peer: Participant, arrived: boolean) {
        if (room !== active) return;
        sync();
        if (!peers || active.state !== 'connected' || peers.has(peer.identity) === arrived) return;
        if (arrived) {
          peers.add(peer.identity);
          peerMedia.set(peer.identity, mediaState(peer));
        } else {
          peers.delete(peer.identity);
          peerMedia.delete(peer.identity);
        }
        await playCue(active, arrived ? joinSound : leaveSound);
      }
      active.on(RoomEvent.ParticipantConnected, (peer) => {
        void peerChanged(peer, true);
      });
      active.on(RoomEvent.ParticipantDisconnected, (peer) => {
        if (room !== active) return;
        for (const [track, item] of attachments) {
          if (item.tile?.participantId === peer.identity && !item.tile.local) removeTrack(track);
        }
        viewerLeases.delete(peer.identity);
        syncScreenViewers();
        void peerChanged(peer, false);
      });
      active.on(RoomEvent.ActiveSpeakersChanged, () => {
        if (room === active) sync();
      });
      active.on(RoomEvent.ConnectionQualityChanged, (quality, participant) => {
        if (room === active && participant === active.localParticipant) linkQuality.value = quality;
      });
      active.on(RoomEvent.Reconnecting, () => {
        if (room === active) {
          peers = undefined;
          stopScreenReports(active);
          sync();
          status.value = 'Соединение потеряно. Пробуем восстановить…';
        }
      });
      active.on(RoomEvent.Reconnected, () => {
        if (room === active) {
          for (const [track, item] of attachments) {
            if (item.tile?.source !== 'screen') continue;
            const peer = item.tile.local ? active.localParticipant : active.remoteParticipants.get(item.tile.participantId);
            const publication = peer?.getTrackPublication?.(Track.Source.ScreenShare);
            if (!publication || publication.track !== track || (publication.isMuted && retainedWindowsScreen(publication))) {
              removeTrack(track);
            } else {
              item.tile.paused = publication.isMuted;
            }
          }
          for (const peer of active.remoteParticipants.values()) {
            const publication = peer.getTrackPublication?.(Track.Source.ScreenShare);
            if (publication?.track && publication.isSubscribed)
              attachTrack(publication.track, peer, false, publication);
          }
          syncVideoTiles();
          seedPeers();
          sync();
          applyReceive();
          status.value = 'Связь восстановлена.';
        }
      });
      active.on(RoomEvent.Disconnected, () => {
        // connect() rejects with the transport reason after emitting this event.
        if (connectingMedia) return;
        if (room === active)
          void leave(
            joining.value
              ? 'Вход подтверждён, но медиасоединение не установлено. Проверьте доступность медиасервера.'
              : 'Связь завершена. Можно войти снова.',
          );
      });
      active.on(RoomEvent.AudioPlaybackStatusChanged, () => {
        if (room === active) needsAudio.value = !active.canPlaybackAudio;
      });
      connectingMedia = true;
      await active.connect(invitation.url, invitation.token, {
        autoSubscribe: true,
        peerConnectionTimeout: 15000,
        websocketTimeout: 10000,
      });
      connectingMedia = false;
      if (current !== generation) {
        await active.disconnect(true);
        return;
      }
      sync();
      seedPeers();
      speakingMeter.start();
      globalThis.document?.addEventListener?.('visibilitychange', applyReceive);
      viewerTimer = setInterval(() => {
        if (room !== active) return;
        refreshViewerLeases(active);
        updateScreenReports();
      }, viewerHeartbeat);
      qualityTimer = setInterval(() => {
        if (room !== active) return;
        void refreshSendReadout();
        applyReceive();
        void applySend(active).catch(() => {
          if (room === active)
            qualityNote.value = 'Браузер не применил ограничение отправки. Повторите выбор режима.';
        });
      }, 2000);
      const input = devices.inputId.value,
        output = devices.outputId.value;
      devices.bindRoom(active);
      // With no published microphone this is still the user's pending device choice.
      devices.inputId.value = input;
      // Output failures are recoverable and must not tear down the call.
      const outputOK = !devices.supportsOutput || (await devices.selectOutput(output));
      if (current !== generation) {
        await active.disconnect(true);
        return;
      }
      needsAudio.value = !active.canPlaybackAudio;
      playAudio();
      let micOK = true;
      if (retained.length) {
        for (const track of retained) {
          if (current !== generation) return;
          if (track.mediaStreamTrack.readyState === 'live') {
            await active.localParticipant.publishTrack(track, { source: track.source });
          }
        }
        await devices.applyCaptureOptions?.();
      } else if (form.withMic) {
        try {
          const publication = await serialInput(async () => {
            if (current !== generation) return;
            const result = await active.localParticipant.setMicrophoneEnabled(true, micOptions());
            if (current === generation) {
              await devices.applyCaptureOptions?.();
              devices.refreshActualInput?.();
            }
            return result;
          });
          if (current !== generation) publication?.track?.stop();
        } catch {
          micOK = false;
        }
      }
      if (current !== generation) {
        await active.disconnect(true);
        return;
      }
      sync();
      status.value = !micOK
        ? 'Вы подключены без микрофона: проверьте разрешение и выбранное устройство.'
        : !outputOK
          ? 'Вы подключены. Выход звука не переключился — проверьте устройства в настройках.'
          : 'Вы в комнате.';
      void devices.refresh();
    } catch (error) {
      // SDK errors can contain token-bearing URLs; do not log them.
      if (current === generation) {
        let message = 'Не удалось подключиться. Попробуйте войти в комнату ещё раз.';
        if (connectingMedia && error instanceof ConnectionError) {
          switch (error.reason) {
            case ConnectionErrorReason.NotAllowed:
              message =
                'Медиасервер отклонил вход. Войдите в комнату ещё раз, чтобы получить новый допуск.';
              break;
            case ConnectionErrorReason.Timeout:
              message = 'Истекло время ожидания медиасоединения. Попробуйте войти ещё раз.';
              break;
            case ConnectionErrorReason.WebSocket:
            case ConnectionErrorReason.ServiceNotFound:
            case ConnectionErrorReason.ServerUnreachable:
              message =
                'Не удалось связаться с медиасервером. Проверьте подключение и повторите вход.';
              break;
          }
        }
        await leave(message);
      } else if (candidate) await candidate.disconnect(true);
    } finally {
      clearTimeout(timeout);
      if (current === generation) {
        joining.value = false;
        abortJoin = null;
        sync();
      }
    }
  }
  async function toggle(kind: 'mic' | 'camera' | 'screen') {
    const current = room;
    if (!current || current.state !== 'connected' || pending.value || effects.busy.value) return;
    if (kind === 'screen' && !supportsScreen && !current.localParticipant.isScreenShareEnabled) {
      status.value = screenUnavailable;
      return;
    }
    pending.value = kind;
    const participant: LocalParticipant = current.localParticipant;
    const wasEnabled = mediaState(participant)[kind];
    try {
      let publication: LocalTrackPublication | undefined;
      if (kind === 'mic')
        publication = await serialInput(async () => {
          if (room !== current) return;
          const result = await participant.setMicrophoneEnabled(
            !participant.isMicrophoneEnabled,
            micOptions(),
          );
          if (room === current) {
            await devices.applyCaptureOptions?.();
            devices.refreshActualInput?.();
          }
          return result;
        });
      else if (kind === 'camera') {
        publication = await participant.setCameraEnabled(
          !participant.isCameraEnabled,
          cameraCapture(),
        );
      } else {
        screenAudioNote.value = '';
        publication = participant.isScreenShareEnabled
          ? await participant.setScreenShareEnabled(false)
          : await startScreenShare(participant, () => room === current);
      }
      // A permission dialog can finish after leave(). Release that late capture too.
      if (room !== current) {
        publication?.track?.stop();
        if (kind === 'screen') await participant.setScreenShareEnabled(false);
      }
      const enabled = mediaState(participant)[kind];
      if (room === current && kind === 'mic' && enabled !== wasEnabled)
        mediaCue(current, kind, enabled);
      if (room === current && kind === 'camera' && participant.isCameraEnabled)
        await effects.apply();
      if (room === current && kind !== 'mic')
        await applySend(current).catch(() => {
          if (room === current)
            qualityNote.value =
              'Камера работает, но браузер не применил ограничение отправки. Повторите выбор режима.';
        });
      if (room === current && (kind === 'mic' || kind === 'camera')) void devices.refresh();
      if (room === current) {
        status.value = 'Вы в комнате.';
        if (
          kind === 'screen' &&
          participant.isScreenShareEnabled &&
          !participant.getTrackPublication(Track.Source.ScreenShareAudio)?.track
        )
          screenAudioNote.value =
            'Браузер не передал звук. Запустите показ заново, выберите окно игры или приложения и включите передачу звука в окне выбора. Звук окна доступен в браузерах с поддержкой захвата звука приложения.';
      }
    } catch (error) {
      if (room === current) status.value = captureError(kind, error);
    } finally {
      if (room === current) {
        pending.value = '';
        sync();
      }
    }
  }
  async function toggleScreenAudio() {
    const current = room;
    if (!current || current.state !== 'connected' || pending.value || !screen.value) return;
    const publication = current.localParticipant.getTrackPublication(Track.Source.ScreenShareAudio);
    if (!publication?.track || publication.track.mediaStreamTrack.readyState !== 'live') return;
    pending.value = 'screen-audio';
    screenAudioNote.value = '';
    try {
      if (publication.isMuted) await publication.unmute();
      else await publication.mute();
    } catch {
      if (room === current)
        screenAudioNote.value = 'Не удалось переключить звук демонстрации. Попробуйте ещё раз.';
    } finally {
      if (room === current) {
        pending.value = '';
        sync();
      }
    }
  }
  async function selectSendQuality(value: string) {
    if (!Object.hasOwn(videoModes, value) || pending.value || joining.value) return;
    const previous = sendQuality.value;
    const current = room;
    if (current && current.state !== 'connected') return;
    sendQuality.value = value as SendQuality;
    syncSendReadout();
    if (!current) return;
    pending.value = 'send-quality';
    try {
      await applySend(current);
      if (room === current) qualityNote.value = '';
    } catch {
      if (room === current) {
        sendQuality.value = previous;
        try {
          await applySend(current);
        } catch {
          /* leave the live track intact */
        }
        qualityNote.value =
          'Браузер не смог изменить параметры видео. Попробуйте ещё раз; звонок продолжается.';
      }
    } finally {
      if (room === current) {
        pending.value = '';
        sync();
      }
    }
  }
  function selectReceiveQuality(value: string) {
    if (value !== 'audio' && !Object.hasOwn(videoModes, value)) return;
    receiveQuality.value = value as ReceiveQuality;
    applyReceive();
  }
  async function selectQuality(value: string) {
    await selectSendQuality(value);
    // Keep both directions on the successfully applied mode, including rollback.
    selectReceiveQuality(sendQuality.value);
  }
  return {
    moveTo,
    moveRequested,
    linkQuality,
    isOwnConnection,
    effects,
    selectCamera,
    volumeFor,
    setParticipantVolume,
    videoTiles,
    screenViewers,
    bindVideoHost,
    refreshVideoLayout: applyReceive,
    videoCount,
    selectQuality,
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
    screenAudio,
    screenAudioAvailable,
    screenAudioNote,
    toggleScreenAudio,
    mutedScreens,
    audibleScreens,
    toggleScreenPlayback,
    supportsScreen,
    screenUnavailable,
    sendQuality,
    sendQualityHeight,
    receiveQuality,
    qualityNote,
    selectSendQuality,
    selectReceiveQuality,
    join,
    leave,
    toggle,
    playAudio,
  };
}

function captureError(kind: 'mic' | 'camera' | 'screen', error: unknown): string {
  const name = error && typeof error === 'object' && 'name' in error ? String(error.name) : '';
  const device = kind === 'camera' ? 'камере' : kind === 'mic' ? 'микрофону' : 'экрану';
  if (kind === 'screen' && name === 'NotSupportedError') return screenUnavailable;
  let message: string;
  if (name === 'NotAllowedError' || name === 'SecurityError') {
    message = `Доступ к ${device} не разрешён или запрос отменён. Проверьте разрешение сайта и приложения в настройках конфиденциальности системы.`;
  } else if (name === 'NotReadableError' || name === 'TrackStartError' || name === 'AbortError') {
    message = `Не удалось запустить захват: устройство может быть занято другим браузером или приложением. Выключите его там и попробуйте снова.`;
  } else if (name === 'NotFoundError' || name === 'DevicesNotFoundError') {
    message =
      kind === 'camera'
        ? 'Камера не найдена. Проверьте её подключение.'
        : 'Устройство захвата не найдено. Проверьте подключение.';
  } else if (name === 'OverconstrainedError') {
    message = 'Устройство не поддерживает запрошенные параметры захвата.';
  } else {
    message = `Не удалось включить захват. Попробуйте ещё раз или откройте Nimbo в Chrome.`;
  }
  // Show a bounded standard code, never raw errors containing URLs or tokens.
  const known = [
    'NotAllowedError',
    'SecurityError',
    'NotReadableError',
    'TrackStartError',
    'AbortError',
    'NotFoundError',
    'DevicesNotFoundError',
    'OverconstrainedError',
  ];
  return `${message}${known.includes(name) ? ` (${name})` : ''} Звонок продолжается.`;
}
