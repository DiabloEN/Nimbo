import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { useCall } from './useCall';

const sdk = vi.hoisted(() => {
  class MockRoom {
    static instances: MockRoom[] = [];
    state = 'disconnected';
    canPlaybackAudio = true;
    remoteParticipants = new Map();
    options: { audioCaptureDefaults?: { deviceId?: string } };
    localParticipant = {
      identity: 'local',
      name: 'Tester',
      isSpeaking: false,
      isMicrophoneEnabled: false,
      isCameraEnabled: false,
      isScreenShareEnabled: false,
      setMicrophoneEnabled: vi.fn(
        async (_enabled: boolean, _options?: { deviceId?: string }) => undefined as unknown,
      ),
      setCameraEnabled: vi.fn(
        async (_enabled: boolean, _options?: unknown) => undefined as unknown,
      ),
      createScreenTracks: vi.fn(async () => [] as unknown[]),
      trackPublications: new Map<string, { track: any }>(),
      publishTrack: vi.fn(async (track: any) => {
        this.localParticipant.trackPublications.set(track.source, { track });
        return { track };
      }),
      setScreenShareEnabled: vi.fn(async () => undefined),
      publishData: vi.fn(async (_bytes: Uint8Array, _options: unknown) => undefined),
      getTrackPublication: vi.fn(() => undefined as { track: unknown } | undefined),
      unpublishTrack: vi.fn(async (_track: unknown, _stop: boolean) => undefined),
      videoTrackPublications: new Map<string, { track: any }>(),
    };
    handlers = new Map<string, ((...args: any[]) => void)[]>();
    on = vi.fn((event: string, handler: (...args: any[]) => void) => {
      this.handlers.set(event, [...(this.handlers.get(event) || []), handler]);
      return this;
    });
    emit(event: string, ...args: any[]) {
      this.handlers.get(event)?.forEach((handler) => handler(...args));
    }
    off = vi.fn().mockReturnThis();
    startAudio = vi.fn(async () => undefined);
    connect = vi.fn(async () => {
      this.state = 'connected';
    });
    disconnect = vi.fn(async () => {
      this.state = 'disconnected';
      this.localParticipant.isMicrophoneEnabled = false;
    });
    getActiveDevice = vi.fn((kind: string) =>
      kind === 'audioinput' ? this.options.audioCaptureDefaults?.deviceId || 'default' : 'default',
    );
    constructor(options: MockRoom['options']) {
      this.options = options;
      MockRoom.instances.push(this);
    }
  }
  return { MockRoom };
});

vi.mock('livekit-client', () => ({
  Room: sdk.MockRoom,
  Track: {
    Source: {
      Camera: 'camera',
      Microphone: 'microphone',
      ScreenShare: 'screen',
      ScreenShareAudio: 'screen_audio',
    },
  },
  AudioPresets: { musicHighQualityStereo: {} },
  VideoPresets: { h360: {}, h720: {} },
  VideoQuality: { LOW: 0, MEDIUM: 1, HIGH: 2 },
  RoomEvent: Object.fromEntries(
    [
      'DataReceived',
      'TrackPublished',
      'TrackUnpublished',
      'TrackSubscribed',
      'TrackUnsubscribed',
      'LocalTrackPublished',
      'LocalTrackUnpublished',
      'ParticipantConnected',
      'ParticipantDisconnected',
      'ActiveSpeakersChanged',
      'TrackMuted',
      'TrackUnmuted',
      'Reconnecting',
      'Reconnected',
      'Disconnected',
      'AudioPlaybackStatusChanged',
    ].map((name) => [name, name]),
  ),
  setLogLevel: vi.fn(),
}));

vi.mock('./captureScreen', () => ({
  captureScreen: () => sdk.MockRoom.instances.at(-1)!.localParticipant.createScreenTracks(),
}));

function deferred<T>() {
  let resolve!: (value: T) => void;
  const promise = new Promise<T>((done) => {
    resolve = done;
  });
  return { promise, resolve };
}

function createDevices() {
  const devices = {
    inputId: { value: 'usb-microphone' },
    outputId: { value: 'headphones' },
    supportsOutput: true,
    bindRoom: vi.fn((room: Parameters<Parameters<typeof useCall>[0]['bindRoom']>[0]) => {
      if (room) {
        devices.inputId.value = room.getActiveDevice('audioinput') || devices.inputId.value;
        devices.outputId.value = room.getActiveDevice('audiooutput') || devices.outputId.value;
      }
    }),
    selectOutput: vi.fn(async (_id: string) => true),
    refresh: vi.fn(async (_permission?: boolean) => undefined),
  };
  return devices;
}
const form = { name: 'Tester', password: 'local-test-password', room: 'test', withMic: false };
const invitation = {
  ok: true,
  json: async () => ({ url: 'ws://localhost:7880', token: 'test-token' }),
};

describe('useCall lifecycle and audio devices', () => {
  const calls: ReturnType<typeof useCall>[] = [];
  function create(devices = createDevices()) {
    const call = useCall(devices, () => ({ videos: null, audio: null }));
    calls.push(call);
    return { call, devices };
  }
  beforeEach(() => {
    sdk.MockRoom.instances.length = 0;
    vi.stubGlobal('window', { isSecureContext: true, innerHeight: 1080, innerWidth: 1440, devicePixelRatio: 1 });
    vi.stubGlobal('navigator', { mediaDevices: { getDisplayMedia: vi.fn() } });
    vi.stubGlobal('fetch', vi.fn().mockResolvedValue(invitation));
  });
  afterEach(async () => {
    for (const call of calls.splice(0)) await call.leave();
    vi.useRealTimers();
    vi.unstubAllGlobals();
  });

  it('accepts move wakeups only from the server', async () => {
    const { call } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    room.emit('DataReceived', new Uint8Array(), { identity: 'other' }, 0, 'nimbo.voice-move');
    room.emit('DataReceived', new Uint8Array(), undefined, 0, 'other-topic');
    expect(call.moveRequested.value).toBe(0);
    room.emit('DataReceived', new Uint8Array(), undefined, 0, 'nimbo.voice-move');
    expect(call.moveRequested.value).toBe(1);
  });
  it('reads actual outbound height in auto, prioritizes the camera and clears on stop', async () => {
    vi.useFakeTimers();
    const { call } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    const peer = room.localParticipant;
    function video(height: number) {
      let framesSent = 0;
      let advancing = true;
      return { freeze: () => { advancing = false; }, mediaStreamTrack: { readyState: 'live' }, sender: { getStats: vi.fn(async () => new Map([
        ['video', { id: 'video', type: 'outbound-rtp', kind: 'video', framesSent: advancing ? ++framesSent : framesSent, frameHeight: height }],
      ])) } };
    }
    const cameraTrack = video(360), screenTrack = video(720);
    peer.getTrackPublication.mockImplementation((source?: unknown) => ({ track: source === 'camera' ? cameraTrack : screenTrack }));
    await vi.advanceTimersByTimeAsync(4000);
    expect(screenTrack.sender.getStats).not.toHaveBeenCalled();
    peer.isScreenShareEnabled = true;
    await vi.advanceTimersByTimeAsync(4000);
    expect(call.sendQualityHeight.value).toBe(720);
    peer.isCameraEnabled = true;
    await vi.advanceTimersByTimeAsync(2000);
    expect(call.sendQualityHeight.value).toBeUndefined();
    await vi.advanceTimersByTimeAsync(2000);
    expect(call.sendQualityHeight.value).toBe(360);
    cameraTrack.freeze();
    await vi.advanceTimersByTimeAsync(4000);
    expect(call.sendQualityHeight.value).toBe(360);
    await call.selectSendQuality('720');
    expect(call.sendQualityHeight.value).toBeUndefined();
    await call.selectSendQuality('auto');
    peer.isCameraEnabled = false;
    peer.isScreenShareEnabled = false;
    await vi.advanceTimersByTimeAsync(2000);
    expect(call.sendQualityHeight.value).toBeUndefined();
  });
  it('retains captures without reopening devices when moved to another room', async () => {
    const { call } = create();
    await call.join(form);
    const old = sdk.MockRoom.instances[0]!;
    const track = { source: 'screen', mediaStreamTrack: { readyState: 'live' }, stop: vi.fn() };
    old.localParticipant.trackPublications.set('screen', { track });
    expect(await call.moveTo('other', 'https://chat.example.org', 'session')).toBe(true);
    expect(old.disconnect).toHaveBeenCalledWith(false);
    const next = sdk.MockRoom.instances[1]!;
    expect(next.localParticipant.publishTrack).toHaveBeenCalledWith(track, { source: 'screen' });
    expect(next.localParticipant.setMicrophoneEnabled).not.toHaveBeenCalled();
    expect(track.stop).not.toHaveBeenCalled();
    expect(fetch).toHaveBeenLastCalledWith(
      'https://chat.example.org/api/join?annotations=1',
      expect.objectContaining({ method: 'POST' }),
    );
  });
  it('does not leave the old call when destination admission fails', async () => {
    const { call } = create();
    await call.join(form);
    vi.mocked(fetch).mockResolvedValueOnce({
      ok: false,
      json: async () => ({ error: 'Denied' }),
    } as Response);
    expect(await call.moveTo('other', 'https://chat.example.org', 'session')).toBe(false);
    expect(sdk.MockRoom.instances[0]!.disconnect).not.toHaveBeenCalled();
    expect(call.connected.value).toBe(true);
  });
  it('does not resurrect the call after leaving during transfer admission', async () => {
    const { call } = create();
    await call.join(form);
    const admission = deferred<Response>();
    vi.mocked(fetch).mockReturnValueOnce(admission.promise);
    const move = call.moveTo('other', 'https://chat.example.org', 'session');
    await call.leave();
    admission.resolve(invitation as Response);
    expect(await move).toBe(false);
    expect(sdk.MockRoom.instances).toHaveLength(1);
    expect(call.connected.value).toBe(false);
  });
  it('keeps a successful room connection when output switching returns false', async () => {
    const { call, devices } = create();
    devices.selectOutput.mockResolvedValue(false);
    await call.join(form);
    expect(call.connected.value).toBe(true);
    expect(call.status.value).toContain('Выход звука не переключился');
    expect(sdk.MockRoom.instances[0]!.disconnect).not.toHaveBeenCalled();
    expect(devices.selectOutput).toHaveBeenCalledWith('headphones');
  });

  it('plays distinct peer arrival and departure cues on the call output, ignoring duplicates, reconnects and old rooms', async () => {
    const played: string[] = [];
    const sinks: string[] = [];
    vi.stubGlobal(
      'Audio',
      class {
        constructor(private src: string) {}
        async setSinkId(id: string) {
          sinks.push(id);
        }
        async play() {
          played.push(this.src);
        }
      },
    );
    const { call, devices } = create();
    await call.join(form);
    devices.outputId.value = 'headphones';
    const room = sdk.MockRoom.instances[0]!;
    const peer = { identity: 'friend' };
    room.emit('ParticipantConnected', peer);
    room.emit('ParticipantConnected', peer);
    room.emit('ParticipantDisconnected', peer);
    room.emit('Reconnecting');
    room.remoteParticipants.set(peer.identity, peer);
    room.emit('ParticipantConnected', peer);
    room.emit('Reconnected');
    room.emit('ParticipantConnected', peer);
    await Promise.resolve();
    await call.leave();
    room.emit('ParticipantDisconnected', peer);
    expect(played).toHaveLength(2);
    expect(played[0]).not.toEqual(played[1]);
    expect(sinks).toEqual(['headphones', 'headphones']);
  });

  it('sounds remote media transitions once and stays quiet during resync and teardown', async () => {
    const played: string[] = [];
    vi.stubGlobal(
      'Audio',
      class {
        constructor(private src: string) {}
        async play() {
          played.push(this.src);
        }
      },
    );
    const { call } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    const peer = { identity: 'friend', isMicrophoneEnabled: true };
    room.remoteParticipants.set(peer.identity, peer);
    room.emit('Reconnecting');
    room.emit('Reconnected');
    for (const [event, source] of [
      ['TrackMuted', 'microphone'],
      ['TrackMuted', 'microphone'],
      ['TrackUnmuted', 'microphone'],
      ['TrackPublished', 'camera'],
      ['TrackUnmuted', 'camera'],
      ['TrackPublished', 'screen'],
      ['TrackPublished', 'screen_audio'],
      ['TrackUnpublished', 'screen'],
      ['TrackMuted', 'camera'],
      ['TrackUnpublished', 'camera'],
    ] as const)
      room.emit(event, { source }, peer);
    room.remoteParticipants.delete(peer.identity);
    room.emit('TrackUnpublished', { source: 'microphone' }, peer);
    expect(played).toHaveLength(6);
    expect(new Set(played).size).toBe(4);
    expect(played[2]).toBe(played[3]);
    expect(played[4]).toBe(played[5]);
    expect(played[2]).not.toBe(played[4]);
  });

  it('uses the same local on/off pair for camera and screen, including a browser stop', async () => {
    const played: string[] = [];
    vi.stubGlobal(
      'Audio',
      class {
        constructor(private src: string) {}
        async play() {
          played.push(this.src);
        }
      },
    );
    const { call } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    const me = room.localParticipant;
    room.emit('LocalTrackPublished', { source: 'camera' }, me);
    room.emit('TrackMuted', { source: 'camera' }, me);
    room.emit('LocalTrackPublished', { source: 'screen' }, me);
    room.emit('LocalTrackPublished', { source: 'screen_audio' }, me);
    room.emit('LocalTrackUnpublished', { source: 'screen' });
    room.emit('LocalTrackUnpublished', { source: 'screen_audio' });
    expect(played).toHaveLength(4);
    expect(played.slice(2)).toEqual(played.slice(0, 2));
    expect(played[0]).not.toBe(played[1]);
  });

  it('confirms local microphone changes and stays quiet for a cancelled share', async () => {
    const played: string[] = [];
    vi.stubGlobal(
      'Audio',
      class {
        constructor(private src: string) {}
        async play() {
          played.push(this.src);
        }
      },
    );
    const { call } = create();
    await call.join(form);
    const me = sdk.MockRoom.instances[0]!.localParticipant;
    me.setMicrophoneEnabled.mockImplementation(async (enabled) => {
      me.isMicrophoneEnabled = enabled;
    });
    me.createScreenTracks.mockRejectedValue(new Error('Cancelled'));
    await call.toggle('mic');
    await call.toggle('screen');
    await call.toggle('mic');
    expect(played).toHaveLength(2);
    expect(played[0]).not.toEqual(played[1]);
  });

  it('aborts token loading and ignores a response that arrives after leave', async () => {
    const response = deferred<typeof invitation>();
    const fetchMock = vi.fn().mockReturnValue(response.promise);
    vi.stubGlobal('fetch', fetchMock);
    const { call } = create();
    const joining = call.join(form);
    const signal = fetchMock.mock.calls[0]![1].signal as AbortSignal;
    await call.leave();
    expect(signal.aborted).toBe(true);
    response.resolve(invitation);
    await joining;
    expect(sdk.MockRoom.instances).toHaveLength(0);
    expect(call.hasRoom.value).toBe(false);
    expect(call.joining.value).toBe(false);
    expect(call.status.value).toBe('Вы вышли из комнаты.');
  });

  it('refreshes devices after enabling the microphone following a muted join', async () => {
    const { call, devices } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    expect(room.localParticipant.setMicrophoneEnabled).not.toHaveBeenCalled();
    devices.refresh.mockClear();
    room.localParticipant.setMicrophoneEnabled.mockImplementation(async (enabled) => {
      room.localParticipant.isMicrophoneEnabled = enabled;
    });
    await call.toggle('mic');
    expect(devices.refresh).toHaveBeenCalledExactlyOnceWith();
    expect(call.mic.value).toBe(true);
  });

  it('preserves the selected microphone when joining muted and enabling it later', async () => {
    const { call } = create();
    await call.join(form);
    await call.toggle('mic');
    expect(sdk.MockRoom.instances[0]!.localParticipant.setMicrophoneEnabled).toHaveBeenCalledWith(
      true,
      expect.objectContaining({ deviceId: { exact: 'usb-microphone' } }),
    );
  });

  it('stops a microphone capture that completes after leaving the room', async () => {
    const { call, devices } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    const publication = deferred<unknown>();
    const stop = vi.fn();
    room.localParticipant.setMicrophoneEnabled.mockReturnValue(publication.promise);
    devices.refresh.mockClear();
    const enabling = call.toggle('mic');
    await call.leave();
    publication.resolve({ track: { stop } });
    await enabling;
    expect(stop).toHaveBeenCalledOnce();
    expect(call.connected.value).toBe(false);
    expect(call.mic.value).toBe(false);
    expect(call.pending.value).toBe('');
    expect(devices.refresh).not.toHaveBeenCalled();
  });

  it.each(['camera', 'screen'])('removes a stopped native %s until it restarts', async (source) => {
    const figures: { remove: ReturnType<typeof vi.fn> }[] = [];
    vi.stubGlobal('document', {
      createElement: (tag: string) => {
        const element = { append: vi.fn(), remove: vi.fn(), className: '', textContent: '' };
        if (tag === 'figure') figures.push(element);
        return element;
      },
    });
    const element = {
      addEventListener: vi.fn(),
      removeEventListener: vi.fn(),
      play: vi.fn().mockResolvedValue(undefined),
      getBoundingClientRect: () => ({ width: 640, height: 360, top: 0, bottom: 360 }),
    };
    const track = {
      kind: 'video',
      source,
      isMuted: false,
      attach: vi.fn(() => element),
      detach: vi.fn(),
    };
    const publication = {
      track,
      source,
      trackName: source,
      isMuted: false,
      kind: 'video',
      setEnabled: vi.fn(),
      setVideoDimensions: vi.fn(),
    };
    const { call } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    room.emit('TrackSubscribed', track, publication, { name: 'Remote' });
    expect(figures).toHaveLength(1);
    track.isMuted = publication.isMuted = true;
    room.emit('TrackMuted', publication, { name: 'Remote' });
    expect(figures[0]!.remove).toHaveBeenCalledOnce();
    expect(track.detach).toHaveBeenCalledWith(element);
    // A late subscriber can receive a track before its mute flag catches up.
    track.isMuted = false;
    room.emit('TrackSubscribed', track, publication, { name: 'Remote' });
    expect(call.videoTiles.value).toHaveLength(0);
    track.isMuted = publication.isMuted = false;
    room.emit('TrackUnmuted', publication, { name: 'Remote' });
    room.emit('TrackSubscribed', track, publication, { name: 'Remote' });
    expect(figures).toHaveLength(2);
    expect(track.attach).toHaveBeenCalledTimes(2);
    room.emit('TrackUnsubscribed', track);
    expect(figures[1]!.remove).toHaveBeenCalledOnce();
  });

  it('does not create a black tile for a subscription that starts muted', async () => {
    const { call } = create();
    await call.join(form);
    const track = { kind: 'video', attach: vi.fn() };
    sdk.MockRoom.instances[0]!.emit(
      'TrackSubscribed',
      track,
      { isMuted: true },
      { name: 'Remote' },
    );
    expect(track.attach).not.toHaveBeenCalled();
  });

  it('clears the screen mark without a subscribed track, and never restores a muted stopped share after return', async () => {
    const { call } = create();
    await call.join(form);
    const first = sdk.MockRoom.instances[0]!;
    const publication = { trackSid: 'screen-1', source: 'screen', trackName: 'screen', isMuted: false };
    const author = { identity: 'author', getTrackPublication: vi.fn(() => publication as typeof publication | undefined) };
    first.remoteParticipants.set(author.identity, author);
    first.emit('TrackPublished', publication, author);
    expect(call.participants.value.find((peer) => peer.identity === author.identity)?.screen).toBe(true);
    expect(call.videoTiles.value).toEqual([]);
    publication.isMuted = true;
    first.emit('TrackMuted', publication, author);
    expect(call.participants.value.find((peer) => peer.identity === author.identity)?.screen).toBe(false);
    author.getTrackPublication.mockReturnValue(undefined);
    first.emit('TrackUnpublished', publication, author);
    expect(call.participants.value.find((peer) => peer.identity === author.identity)?.screen).toBe(false);

    await call.leave();
    await call.join(form);
    const second = sdk.MockRoom.instances[1]!;
    // The publisher stopped while the viewer was away, leaving a muted SDK publication.
    publication.isMuted = true;
    author.getTrackPublication.mockReturnValue(publication);
    second.remoteParticipants.set(author.identity, author);
    second.emit('ParticipantConnected', author);
    expect(call.participants.value.find((peer) => peer.identity === author.identity)?.screen).toBe(false);
    expect(call.videoTiles.value).toEqual([]);
    publication.isMuted = false;
    second.emit('TrackPublished', publication, author);
    first.emit('TrackUnpublished', publication, author);
    expect(call.participants.value.find((peer) => peer.identity === author.identity)?.screen).toBe(true);
  });

  it('reports only visible subscribed screen video, including heartbeat and false on unsubscribe and leave', async () => {
    vi.useFakeTimers();
    let covered = false;
    const documentState = {
      visibilityState: 'visible',
      elementFromPoint: () => ({}),
      createElement: () => ({ append: vi.fn(), remove: vi.fn(), contains: () => !covered }),
    };
    vi.stubGlobal('document', documentState);
    const { call } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    const author = { identity: 'author', name: 'Author' };
    room.remoteParticipants.set(author.identity, author);
    const rect = { width: 0, height: 0, top: 0, bottom: 0, left: 0, right: 0 };
    const video = {
      paused: false, readyState: 3, videoWidth: 640, videoHeight: 360,
      addEventListener: vi.fn(), removeEventListener: vi.fn(),
      play: vi.fn().mockResolvedValue(undefined), getBoundingClientRect: () => rect,
    };
    const track = { kind: 'video', source: 'screen', sid: 'screen-1', attach: vi.fn(() => video), detach: vi.fn(), isMuted: false };
    const publication = { trackSid: 'screen-1', kind: 'video', isSubscribed: true, isMuted: false, setEnabled: vi.fn(), setVideoDimensions: vi.fn() };
    room.emit('TrackSubscribed', track, publication, author);
    const send = room.localParticipant.publishData;
    const expected = (watching: boolean) => [
      new TextEncoder().encode(JSON.stringify({ sid: 'screen-1', watching })),
      { reliable: true, destinationIdentities: ['author'], topic: 'nimbo.screen.viewer.v1' },
    ];
    expect(send).not.toHaveBeenCalled();
    Object.assign(rect, { width: 640, height: 360, bottom: 360, right: 640 });
    call.refreshVideoLayout();
    expect(send).toHaveBeenLastCalledWith(...expected(true));
    vi.advanceTimersByTime(3000);
    expect(send).toHaveBeenCalledTimes(2);
    covered = true;
    call.refreshVideoLayout();
    expect(send).toHaveBeenLastCalledWith(...expected(false));
    covered = false;
    call.refreshVideoLayout();
    expect(send).toHaveBeenLastCalledWith(...expected(true));
    call.selectReceiveQuality('audio');
    expect(send).toHaveBeenLastCalledWith(...expected(false));
    call.selectReceiveQuality('auto');
    expect(send).toHaveBeenLastCalledWith(...expected(true));
    documentState.visibilityState = 'hidden';
    call.refreshVideoLayout();
    expect(send).toHaveBeenLastCalledWith(...expected(false));
    documentState.visibilityState = 'visible';
    call.refreshVideoLayout();
    expect(send).toHaveBeenLastCalledWith(...expected(true));
    room.emit('TrackUnsubscribed', track);
    expect(send).toHaveBeenLastCalledWith(...expected(false));
    room.emit('TrackSubscribed', track, publication, author);
    expect(send).toHaveBeenLastCalledWith(...expected(true));
    await call.leave();
    expect(send).toHaveBeenLastCalledWith(...expected(false));
    const count = send.mock.calls.length;
    vi.advanceTimersByTime(15000);
    expect(send).toHaveBeenCalledTimes(count);
  });

  it('keeps viewer leases only for the current publication and SDK peers, expires or clears them, and ignores ordinary call members', async () => {
    vi.useFakeTimers();
    const { call } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    const viewer = { identity: 'viewer', name: 'Viewer' };
    const member = { identity: 'member', name: 'Member' };
    room.remoteParticipants.set(viewer.identity, viewer);
    room.remoteParticipants.set(member.identity, member);
    const publication = { trackSid: 'screen-1', track: undefined, isMuted: false };
    room.localParticipant.getTrackPublication.mockReturnValue(publication);
    const receive = (sid: string, watching: boolean, peer = viewer, topic = 'nimbo.screen.viewer.v1') =>
      room.emit('DataReceived', new TextEncoder().encode(JSON.stringify({ sid, watching })), peer, undefined, topic);
    receive('old-share', true);
    receive('screen-1', true, { identity: 'unknown', name: 'Unknown' });
    receive('screen-1', true, viewer, 'other-topic');
    expect(call.screenViewers.value).toEqual([]);
    receive('screen-1', true);
    expect(call.screenViewers.value).toEqual([viewer]);
    vi.advanceTimersByTime(6000);
    receive('screen-1', true);
    vi.advanceTimersByTime(9000);
    expect(call.screenViewers.value).toEqual([viewer]);
    vi.advanceTimersByTime(3000);
    expect(call.screenViewers.value).toEqual([]);
    receive('screen-1', true);
    receive('screen-1', false);
    expect(call.screenViewers.value).toEqual([]);
    receive('screen-1', true);
    publication.trackSid = 'screen-2';
    receive('screen-1', true);
    expect(call.screenViewers.value).toEqual([]);
    receive('screen-2', true);
    room.remoteParticipants.delete(viewer.identity);
    room.emit('ParticipantDisconnected', viewer);
    expect(call.screenViewers.value).toEqual([]);
    room.remoteParticipants.set(viewer.identity, viewer);
    receive('screen-2', true);
    room.localParticipant.getTrackPublication.mockReturnValue(undefined);
    room.emit('LocalTrackUnpublished', { source: 'screen' });
    expect(call.screenViewers.value).toEqual([]);
  });

  it('keeps camera and screen separate and enlarges the existing screen element without recapture', async () => {
    const figures: any[] = [];
    vi.stubGlobal('document', {
      createElement: (tag: string) => {
        const node = { append: vi.fn(), remove: vi.fn(), parentElement: null };
        if (tag === 'figure') figures.push(node);
        return node;
      },
    });
    const makeTrack = (source: string) => ({
      kind: 'video',
      source,
      isMuted: false,
      attach: vi.fn(() => ({
        addEventListener: vi.fn(),
        removeEventListener: vi.fn(),
        play: vi.fn().mockResolvedValue(undefined),
        getBoundingClientRect: () => ({ width: 640, height: 360, top: 0, bottom: 360 }),
      })),
      detach: vi.fn(),
      stop: vi.fn(),
    });
    const cameraTrack = makeTrack('camera'),
      screenTrack = makeTrack('screen');
    const { call } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    room.emit('LocalTrackPublished', { track: cameraTrack }, room.localParticipant);
    room.emit('LocalTrackPublished', { track: screenTrack }, room.localParticipant);
    expect(
      (cameraTrack.attach.mock.results[0]!.value as unknown as HTMLElement).className,
    ).toContain('mirrored-call-camera');
    expect(
      (screenTrack.attach.mock.results[0]!.value as unknown as HTMLElement).className || '',
    ).not.toContain('mirrored-call-camera');
    expect(call.videoTiles.value.map((t) => [t.participantId, t.source])).toEqual([
      ['local', 'camera'],
      ['local', 'screen'],
    ]);
    const screenTile = call.videoTiles.value.find((t) => t.source === 'screen')!;
    function host() {
      return {
        append: vi.fn(function (this: any, node: any) {
          node.parentElement = this;
        }),
      } as unknown as HTMLElement;
    }
    const inline = host(),
      expanded = host();
    call.bindVideoHost(screenTile.id, inline);
    call.bindVideoHost(screenTile.id, expanded);
    call.bindVideoHost(screenTile.id, inline);
    expect(screenTrack.attach).toHaveBeenCalledOnce();
    expect(screenTrack.detach).not.toHaveBeenCalled();
    expect(screenTrack.stop).not.toHaveBeenCalled();
    expect(figures[1].parentElement).toBe(inline);
    expect(room.localParticipant.setScreenShareEnabled).not.toHaveBeenCalled();
    for (let i = 0; i < 5; i++) {
      screenTrack.isMuted = true;
      room.emit('TrackMuted', { track: screenTrack });
      expect(call.videoTiles.value.find((t) => t.id === screenTile.id)?.paused).toBe(true);
      screenTrack.isMuted = false;
      room.emit('TrackUnmuted', { track: screenTrack }, room.localParticipant);
      expect(call.videoTiles.value.find((t) => t.id === screenTile.id)?.paused).toBe(false);
    }
    expect(screenTrack.attach).toHaveBeenCalledOnce();
    expect(screenTrack.detach).not.toHaveBeenCalled();
    expect(figures[1].parentElement).toBe(inline);
    cameraTrack.isMuted = true;
    room.emit('TrackMuted', { track: cameraTrack });
    expect(call.videoTiles.value.map((t) => t.source)).toEqual(['screen']);
    expect(call.videoCount.value).toBe(1);
    room.emit('LocalTrackUnpublished', { track: screenTrack });
    expect(call.videoTiles.value).toEqual([]);
  });

  it.each(['NotAllowedError', 'NotReadableError', 'NotFoundError'])(
    'explains camera failure %s without dropping the call',
    async (name) => {
      const { call } = create();
      await call.join(form);
      sdk.MockRoom.instances[0]!.localParticipant.setCameraEnabled.mockRejectedValue(
        Object.assign(new Error('secret URL'), { name }),
      );
      await call.toggle('camera');
      expect(call.status.value).toContain(name);
      expect(call.status.value).not.toContain('secret URL');
      expect(call.connected.value).toBe(true);
    },
  );

  it('explains missing screen capture support without invoking the SDK or blocking other controls', async () => {
    vi.stubGlobal('navigator', { mediaDevices: {} });
    const { call } = create();
    await call.join(form);
    await call.toggle('screen');
    expect(call.supportsScreen).toBe(false);
    expect(call.status.value).toContain('не поддерживает показ своего экрана');
    expect(
      sdk.MockRoom.instances[0]!.localParticipant.setScreenShareEnabled,
    ).not.toHaveBeenCalled();
    expect(call.pending.value).toBe('');
    await call.toggle('mic');
    expect(sdk.MockRoom.instances[0]!.localParticipant.setMicrophoneEnabled).toHaveBeenCalled();
    expect(call.connected.value).toBe(true);
  });

  it('starts supported screen capture immediately within the button gesture', async () => {
    const { call } = create();
    await call.join(form);
    const capture = call.toggle('screen');
    expect(sdk.MockRoom.instances[0]!.localParticipant.createScreenTracks).toHaveBeenCalledOnce();
    await capture;
  });

  it.each([
    ['monitor', false, false],
    ['monitor', true, false],
    ['window', undefined, true],
    ['window', true, true],
    ['browser', false, true],
  ])(
    'only publishes isolated audio for %s with restrictOwnAudio=%s',
    async (surface, restricted, expected) => {
      vi.stubGlobal('navigator', {
        userAgent: 'Chrome/144.0',
        mediaDevices: {
          getDisplayMedia: vi.fn(),
          getSupportedConstraints: () => ({ restrictOwnAudio: true }),
        },
      });
      const { call } = create();
      await call.join(form);
      const me = sdk.MockRoom.instances[0]!.localParticipant;
      const video = {
        source: 'screen',
        mediaStreamTrack: { getSettings: () => ({ displaySurface: surface }) },
        stop: vi.fn(),
      };
      const audio = {
        source: 'screen_audio',
        mediaStreamTrack: { getSettings: () => ({ restrictOwnAudio: restricted }) },
        stop: vi.fn(),
      };
      me.createScreenTracks.mockResolvedValue([video, audio]);
      await call.toggle('screen');
      expect(me.publishTrack).toHaveBeenCalledWith(
        video,
        expect.objectContaining({ name: `nimbo-screen:${surface}` }),
      );
      expect(me.publishTrack.mock.calls.some(([track]) => track === audio)).toBe(expected);
      expect(audio.stop).toHaveBeenCalledTimes(expected ? 0 : 1);
    },
  );
  it('restores local per-person gain across room identities without changing microphone volume', async () => {
    const values = new Map<string, string>();
    vi.stubGlobal('localStorage', {
      getItem: (k: string) => values.get(k) || null,
      setItem: (k: string, v: string) => values.set(k, v),
    });
    const { call } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    const track = {
      kind: 'audio',
      attach: vi.fn(() => ({ play: vi.fn().mockResolvedValue(undefined), remove: vi.fn() })),
      detach: vi.fn(),
      setVolume: vi.fn(),
    };
    room.emit('TrackSubscribed', track, {}, { identity: 'person.connection1', name: 'Remote' });
    expect(call.volumeFor('person.connection1')).toBe(100);
    expect(track.setVolume).toHaveBeenLastCalledWith(2);
    const screen = { ...track, source: 'screen_audio', setVolume: vi.fn() };
    const peer = { identity: 'person.connection1', name: 'Remote' };
    room.emit('TrackSubscribed', screen, {}, peer);
    expect(screen.setVolume).toHaveBeenLastCalledWith(1);
    const elementOnly = {
      ...track,
      setVolume: vi.fn((gain: number) => {
        if (gain > 1) throw new DOMException('Volume exceeds 1', 'IndexSizeError');
      }),
    };
    room.emit('TrackSubscribed', elementOnly, {}, { ...peer, identity: 'other.connection1' });
    expect(elementOnly.setVolume).toHaveBeenLastCalledWith(1);
    call.setParticipantVolume(peer.identity, 0);
    expect(track.setVolume).toHaveBeenLastCalledWith(0);
    call.setParticipantVolume(peer.identity, 200);
    expect(track.setVolume).toHaveBeenLastCalledWith(8);
    expect(screen.setVolume).toHaveBeenLastCalledWith(2);
    call.toggleScreenPlayback(peer.identity);
    call.setParticipantVolume(peer.identity, 80);
    expect(track.setVolume).toHaveBeenLastCalledWith(1.6);
    expect(screen.setVolume).toHaveBeenLastCalledWith(0);
    call.toggleScreenPlayback(peer.identity);
    expect(screen.setVolume).toHaveBeenLastCalledWith(0.8);
    call.setParticipantVolume(peer.identity, 160);
    const second = create().call;
    expect(second.volumeFor('person.connection2')).toBe(160);
    expect(room.localParticipant.setMicrophoneEnabled).not.toHaveBeenCalled();
    call.setParticipantVolume('person.connection1', NaN);
    expect(second.volumeFor('person.connection2')).toBe(160);
  });

  it('updates screen proportions when metadata or resolution changes and removes listeners on unsubscribe', async () => {
    vi.stubGlobal('document', { createElement: () => ({ append: vi.fn(), remove: vi.fn() }) });
    const handlers = new Map<string, () => void>();
    const video = {
      videoWidth: 0,
      videoHeight: 0,
      play: vi.fn().mockResolvedValue(undefined),
      addEventListener: vi.fn((event: string, fn: () => void) => handlers.set(event, fn)),
      removeEventListener: vi.fn((event: string) => handlers.delete(event)),
      getBoundingClientRect: () => ({ width: 960, height: 270, top: 0, bottom: 270 }),
    };
    const track = {
      kind: 'video',
      source: 'screen',
      isMuted: false,
      attach: vi.fn(() => video),
      detach: vi.fn(),
    };
    const { call } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    room.emit('TrackSubscribed', track, { isMuted: false }, { identity: 'remote', name: 'Remote' });
    expect(call.videoTiles.value[0]?.aspectRatio).toBeUndefined();
    video.videoWidth = 3840;
    video.videoHeight = 1080;
    handlers.get('loadedmetadata')!();
    expect(call.videoTiles.value[0]?.aspectRatio).toBeCloseTo(32 / 9);
    const oldSnapshot = call.videoTiles.value[0];
    video.videoWidth = 1080;
    video.videoHeight = 1920;
    handlers.get('resize')!();
    expect(call.videoTiles.value[0]?.aspectRatio).toBeCloseTo(9 / 16);
    expect(oldSnapshot?.aspectRatio).toBeCloseTo(32 / 9);
    expect(track.attach).toHaveBeenCalledOnce();
    room.emit('TrackUnsubscribed', track);
    expect(handlers.size).toBe(0);
  });

  it('leaves incoming audio and microphone/output selection untouched when screen sharing starts', async () => {
    const audio = { volume: 0.8, muted: false, play: vi.fn().mockResolvedValue(undefined) };
    const track = { kind: 'audio', attach: vi.fn(() => audio), detach: vi.fn() };
    const { call, devices } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    room.emit('TrackSubscribed', track, {}, { identity: 'remote', name: 'Remote' });
    devices.selectOutput.mockClear();
    devices.refresh.mockClear();
    await call.toggle('screen');
    expect(audio.volume).toBe(0.8);
    expect(audio.muted).toBe(false);
    expect(track.attach).toHaveBeenCalledOnce();
    expect(track.detach).not.toHaveBeenCalled();
    expect(room.localParticipant.setMicrophoneEnabled).not.toHaveBeenCalled();
    expect(devices.selectOutput).not.toHaveBeenCalled();
    expect(devices.refresh).not.toHaveBeenCalled();
    // Disconnect cleanup expects a media element, including remove().
    Object.assign(audio, { remove: vi.fn() });
  });

  it('explains runtime screen capture rejection without ending the call', async () => {
    const { call } = create();
    await call.join(form);
    sdk.MockRoom.instances[0]!.localParticipant.createScreenTracks.mockRejectedValue(
      Object.assign(new Error('secret URL'), { name: 'NotSupportedError' }),
    );
    await call.toggle('screen');
    expect(call.status.value).toContain('не поддерживает показ своего экрана');
    expect(call.status.value).not.toContain('secret URL');
    expect(call.connected.value).toBe(true);
    expect(call.pending.value).toBe('');
  });

  it('keeps independent send/receive preferences without capturing a device', async () => {
    const { call } = create();
    expect(call.sendQuality.value).toBe('auto');
    expect(call.receiveQuality.value).toBe('auto');
    await call.selectSendQuality('720');
    call.selectReceiveQuality('audio');
    await call.join(form);
    expect(call.sendQuality.value).toBe('720');
    expect(call.receiveQuality.value).toBe('audio');
    expect(sdk.MockRoom.instances[0]!.localParticipant.setCameraEnabled).not.toHaveBeenCalled();
  });

  it('changes encoding without stopping, unpublishing or recapturing the camera', async () => {
    const { call } = create();
    await call.join(form);
    const room = sdk.MockRoom.instances[0]!;
    room.localParticipant.isCameraEnabled = true;
    room.localParticipant.isMicrophoneEnabled = true;
    const setParameters = vi.fn(async (_value: any) => {});
    const track = {
      stop: vi.fn(),
      mediaStreamTrack: { getSettings: () => ({ width: 1920, height: 1080 }) },
      sender: { getParameters: () => ({ encodings: [{ maxBitrate: 3_000_000 }] }), setParameters },
    };
    room.localParticipant.videoTrackPublications.set('camera', { track });
    await call.selectSendQuality('360');
    expect(room.localParticipant.unpublishTrack).not.toHaveBeenCalled();
    expect(room.localParticipant.setCameraEnabled).not.toHaveBeenCalled();
    expect(track.stop).not.toHaveBeenCalled();
    expect(setParameters).toHaveBeenCalledWith({
      encodings: [{ maxBitrate: 600_000, scaleResolutionDownBy: 3, maxFramerate: 30 }],
    });
    expect(room.disconnect).not.toHaveBeenCalled();
    expect(room.localParticipant.setMicrophoneEnabled).not.toHaveBeenCalled();
    expect(call.sendQuality.value).toBe('360');
    expect(call.mic.value).toBe(true);
  });

  it('applies one quality choice to both directions and rolls both back on encoding failure', async () => {
    const { call } = create();
    await call.join(form);
    await call.selectQuality('720');
    expect(call.sendQuality.value).toBe('720');
    expect(call.receiveQuality.value).toBe('720');
    const room = sdk.MockRoom.instances[0]!;
    room.localParticipant.videoTrackPublications.set('camera', {
      track: {
        mediaStreamTrack: { getSettings: () => ({ width: 1920, height: 1080 }) },
        sender: {
          getParameters: () => ({ encodings: [{ maxBitrate: 3_000_000 }] }),
          setParameters: vi.fn().mockRejectedValue(new Error('unsupported')),
        },
      },
    });
    await call.selectQuality('360');
    expect(call.sendQuality.value).toBe('720');
    expect(call.receiveQuality.value).toBe('720');
    expect(room.disconnect).not.toHaveBeenCalled();
  });
  it('does not turn on a muted camera when changing its quality', async () => {
    const { call } = create();
    await call.join(form);
    const participant = sdk.MockRoom.instances[0]!.localParticipant;
    participant.getTrackPublication.mockImplementation((source?: unknown) =>
      source === 'camera' ? { track: {} } : undefined,
    );
    await call.selectSendQuality('1080');
    expect(participant.setCameraEnabled).not.toHaveBeenCalled();
    expect(call.camera.value).toBe(false);
    expect(call.sendQuality.value).toBe('1080');
  });

  it('does not recapture if the user leaves during a queued quality change', async () => {
    const { call } = create();
    await call.join(form);
    const participant = sdk.MockRoom.instances[0]!.localParticipant;
    participant.isCameraEnabled = true;
    participant.getTrackPublication.mockImplementation((source?: unknown) =>
      source === 'camera' ? { track: {} } : undefined,
    );
    const changing = call.selectSendQuality('720');
    await call.leave();
    await changing;
    expect(participant.setCameraEnabled).not.toHaveBeenCalled();
    expect(call.pending.value).toBe('');
  });
});
