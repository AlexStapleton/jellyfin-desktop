(function() {
// Chromecast support for Jellyfin Desktop.
//
// Qt WebEngine has no chrome.cast, so Jellyfin Web's own "Google Cast" player
// never finds a receiver. This player does the same job through the native
// `cast` component (src/cast): the app discovers receivers with mDNS, opens
// the Cast channel and launches the Jellyfin receiver app, and this file
// speaks the Jellyfin receiver protocol over urn:x-cast:com.connectsdk, as
// jellyfin-web/src/plugins/chromecastPlayer/plugin.js does.
//
// The player name differs from Web's ("Google Cast") so both can be loaded.

const PlayerName = 'Chromecast';
const PlayerId = 'desktopcast';
const TargetPrefix = PlayerId + ':';
// Receiver app used by servers that predate the CastReceiverId user setting.
const DefaultReceiverId = 'F007D354';
// The first menu after discovery starts waits for receivers to answer: until
// no new one has appeared for DiscoveryQuietMs, at most DiscoveryWaitMs. Once
// discovery has run for DiscoveryWarmMs, the menu shows what is known.
const DiscoveryWaitMs = 2500;
const DiscoveryQuietMs = 300;
const DiscoveryWarmMs = 3000;
const PairTimeoutMs = 45000;
// How long after Identify a 'playbackstop' is read as the receiver's answer.
const DeviceStateWaitMs = 10000;
// When the TV stops a video by itself part-way through, Desktop offers to
// start it again a little before that point (the server then converts from
// there). Not near the start, where a failed conversion stops it at once and
// a retry fails the same way, and not near the end, where it simply finished.
const ResumeMinTicks = 60 * 10000000;
const ResumeEndMarginTicks = 3 * 60 * 10000000;
const ResumeRewindTicks = 10 * 10000000;
// Cast diagnosis. After a play command the TV contacts the server itself; when
// it cannot, the Jellyfin receiver stays on "Ready to cast" and reports
// nothing. It must have checked in with the server ReachCheckMs after the
// command, and play StartCheckMs after it (a video conversion can be slow).
const ReachCheckMs = 20000;
const StartCheckMs = 60000;
const ReceiverClient = 'chromecast';
const PlayCommands = ['PlayNow', 'Shuffle', 'InstantMix'];
// Where the running session is remembered, so Desktop can rejoin it after a
// restart (Chrome's sender does this with its auto-join policy).
const SavedSessionKey = 'desktopCast.session';
const ResumeLoginWaitMs = 60000;

const SupportedCommands = [
    'VolumeUp',
    'VolumeDown',
    'Mute',
    'Unmute',
    'ToggleMute',
    'SetVolume',
    'SetAudioStreamIndex',
    'SetSubtitleStreamIndex',
    'DisplayContent',
    'SetRepeatMode',
    'EndSession'
];

function callNative(method, ...args) {
    return new Promise((resolve) => method(...args, resolve));
}

function normalizeImages(state) {
    if (state?.NowPlayingItem) {
        const item = state.NowPlayingItem;

        if ((!item.ImageTags?.Primary) && item.PrimaryImageTag) {
            item.ImageTags = item.ImageTags || {};
            item.ImageTags.Primary = item.PrimaryImageTag;
        }
        if (item.BackdropImageTag && item.BackdropItemId === item.Id) {
            item.BackdropImageTags = [item.BackdropImageTag];
        }
        if (item.BackdropImageTag && item.BackdropItemId !== item.Id) {
            item.ParentBackdropImageTags = [item.BackdropImageTag];
            item.ParentBackdropItemId = item.BackdropItemId;
        }
    }
}

// The properties of obj that are set (not null or undefined).
function definedOnly(obj) {
    return Object.fromEntries(Object.entries(obj).filter(([, v]) => v != null));
}

// 1:02:03 or 6:19.
function formatTicks(ticks) {
    const total = Math.floor(ticks / 10000000);
    const h = Math.floor(total / 3600);
    const m = Math.floor(total / 60) % 60;
    const sec = String(total % 60).padStart(2, '0');
    return h ? `${h}:${String(m).padStart(2, '0')}:${sec}` : `${m}:${sec}`;
}

function isLocalhost(serverAddress) {
    try {
        const hostname = new URL(serverAddress).hostname;
        return hostname === 'localhost' || hostname.startsWith('127.') || hostname === '[::1]';
    } catch {
        return false;
    }
}

// The device id the Jellyfin receiver uses with the server, made from the
// receiverName it is sent. Empty when the name has no usable characters.
function receiverServerId(name) {
    try {
        return btoa((name || '').replace(/[^\w\s]/gi, ''));
    } catch {
        return '';
    }
}

class desktopCastPlayer {
    constructor({ events, playbackManager, appSettings, globalize, toast, confirm, ServerConnections }) {
        this.name = PlayerName;
        this.type = 'mediaplayer';
        this.id = PlayerId;
        this.isLocalPlayer = false;
        this.priority = 1;
        this.lastPlayerData = {};

        this._events = events;
        this._playbackManager = playbackManager;
        this._appSettings = appSettings;
        this._globalize = globalize;
        this._toastFn = toast;
        this._confirm = confirm;
        this._connections = ServerConnections;

        this._devices = [];
        this._discoveryStarted = false;
        this._discoveryStartedAt = 0;
        // The receiver app id of the signed-in user, fetched when the menu
        // opens so pairing need not wait for it: { key, promise }.
        this._appIdLookup = null;
        this._state = 'idle';
        this._deviceId = null;
        this._deviceName = null;
        this._receiverVolume = { level: null, muted: false };
        this._pending = null; // { deviceId, resolve, reject, timer }
        // True from 'connected' until the next 'idle': this player holds a
        // session (or is switching receivers) and must be released on idle.
        this._sessionActive = false;
        this._playNextAfterEnded = false;
        // Becoming the active player without a menu choice is only right for
        // a session this page resumed or took over (set by
        // _resumeSavedSession), or after a lost connection when this player
        // was active and the user did not switch away meanwhile.
        this._autoActivate = false;
        this._activeBeforeLoss = false;
        // Changes when a session starts or ends, so a delayed endSession()
        // does not close a session the user picked since.
        this._sessionGeneration = 0;
        // Until this time a 'playbackstop' is the answer to Identify (see
        // _identify()), not the end of playback.
        this._deviceStateDeadline = 0;
        // The playing item's full details ({ id, item }): from the play
        // command when Desktop started it, otherwise read from the server.
        this._itemDetails = null;
        // Full items Desktop recently sent to the receiver, by id. Jellyfin
        // Web loads them with chapters, media sources and trickplay before
        // it plays them; keeping them gives the player screen those at
        // 'playbackstart' instead of a moment later.
        this._knownItems = new Map();
        // What is known about the TV reaching the server in this session
        // ({ serverId, baseline, reached }), and the play command that has
        // not started playback yet. See "cast diagnosis" below.
        this._reach = null;
        this._attempt = null;

        this._apiPromise = window.apiPromise.then((api) => {
            const cast = api.cast;
            if (!cast) {
                console.warn('[desktopCast] native cast component is missing');
                return null;
            }
            cast.devicesChanged.connect((devices) => {
                this._devices = devices || [];
            });
            cast.sessionStateChanged.connect((state, deviceId, deviceName, error) => {
                this._onSessionState(state, deviceId, deviceName, error);
            });
            cast.messageReceived.connect((json) => this._onMessage(json));
            cast.receiverVolumeChanged.connect((level, muted) => {
                this._receiverVolume = { level, muted };
            });
            return cast;
        });

        this._events.on?.(playbackManager, 'playerchange', (e, newPlayer) => {
            // The user chose another player while the receiver was out of
            // reach: do not take over again when it comes back.
            if (newPlayer !== this) {
                this._activeBeforeLoss = false;
            }
        });

        this._resumeSavedSession();
    }

    // ---- remembering the session ----------------------------------------

    _readSavedSession() {
        try {
            return JSON.parse(localStorage.getItem(SavedSessionKey) || 'null');
        } catch {
            return null;
        }
    }

    async _saveSession() {
        const cast = await this._apiPromise;
        if (!cast) return;
        const state = await callNative(cast.sessionState);
        if (state?.state !== 'connected' || !state.sessionId) return;
        try {
            localStorage.setItem(SavedSessionKey, JSON.stringify({
                deviceId: state.deviceId,
                appId: state.appId,
                sessionId: state.sessionId,
                serverId: this._connections.currentApiClient()?.serverId()
            }));
        } catch {
            // storage full or disabled: nothing to resume later
        }
    }

    _forgetSession() {
        try {
            localStorage.removeItem(SavedSessionKey);
        } catch {
            // ignore
        }
    }

    // Waits for sign-in: the receiver needs the user's server and token.
    async _waitForSignIn() {
        const deadline = Date.now() + ResumeLoginWaitMs;
        while (Date.now() < deadline) {
            const apiClient = this._connections.currentApiClient();
            if (apiClient?.getCurrentUserId()) return apiClient;
            await new Promise((resolve) => setTimeout(resolve, 2000));
        }
        return null;
    }

    async _resumeSavedSession() {
        const cast = await this._apiPromise;
        if (!cast) return;

        // The native session outlives the page: after a reload it may still
        // be connected. Take it over instead of starting a new one.
        const live = await callNative(cast.sessionState);
        if (live?.state && live.state !== 'idle' && live.deviceId) {
            await this._adoptSession(live);
            return;
        }

        const saved = this._readSavedSession();
        if (!saved?.deviceId || !saved.appId || !saved.sessionId) return;

        const apiClient = await this._waitForSignIn();
        if (!apiClient || (saved.serverId && apiClient.serverId() !== saved.serverId)) {
            return;
        }
        if (this._state !== 'idle' || this._pending) {
            // The user picked a receiver meanwhile.
            return;
        }

        this._discoveryStarted = true; // resumeSession starts discovery
        this._discoveryStartedAt = Date.now();
        this._autoActivate = true;
        const ok = await callNative(cast.resumeSession, saved.deviceId, saved.appId, saved.sessionId);
        if (!ok) {
            this._autoActivate = false;
            this._forgetSession();
        }
    }

    // Asks the receiver for its state. One that is playing answers with a
    // 'playbackstop' message that carries the current item and position (the
    // Jellyfin receiver reuses that type for it); _onMessage() reads that as
    // the state to show, not as the end of playback.
    _identify() {
        this._deviceStateDeadline = Date.now() + DeviceStateWaitMs;
        this._command('Identify');
    }

    async _adoptSession(live) {
        console.info('[desktopCast] taking over the running cast session');
        this._discoveryStarted = true; // the native side has been discovering
        this._state = live.state;
        this._deviceId = live.deviceId;
        this._deviceName = live.deviceName || null;
        this._sessionGeneration++;

        if (live.state === 'connecting') {
            // A pairing or resume from before the reload is in progress;
            // _onSessionState() finishes it.
            this._autoActivate = true;
            return;
        }

        this._sessionActive = true;
        this._autoActivate = true;
        const saved = this._readSavedSession();
        const apiClient = await this._waitForSignIn();
        if (!this._autoActivate || this._pending || this._deviceId !== live.deviceId ||
            (this._state !== 'connected' && this._state !== 'reconnecting')) {
            // Already handled by a state change, or replaced by a new choice.
            return;
        }
        this._autoActivate = false;
        if (!apiClient || (saved?.serverId && apiClient.serverId() !== saved.serverId)) {
            // Signed out, or now on another server: the session stays
            // listed as this player's, but it does not take over playback.
            return;
        }
        if (this._state === 'reconnecting') {
            this._activeBeforeLoss = true;
        }
        if (this._playbackManager.getCurrentPlayer?.() !== this) {
            this._playbackManager.setActivePlayer(PlayerName, this.getCurrentTargetInfo());
        }
        if (this._state === 'connected') {
            this.lastPlayerData = null; // so the next report fires statechange
            this._identify();
            this._saveSession();
        }
    }

    // ---- discovery and pairing ------------------------------------------

    async getTargets() {
        const cast = await this._apiPromise;
        if (!cast) return [];

        // Look up the receiver app now, so choosing a TV need not wait for it.
        this._lookupReceiverAppId();

        if (!this._discoveryStarted) {
            // Discovery starts on first use, so the firewall prompt for mDNS
            // (Windows) appears when the user opens the cast menu.
            this._discoveryStarted = true;
            this._discoveryStartedAt = Date.now();
            cast.startDiscovery();
        } else {
            cast.refresh();
        }

        this._devices = await callNative(cast.devices);
        if (Date.now() - this._discoveryStartedAt < DiscoveryWarmMs) {
            // Discovery has just started: give receivers a moment to answer,
            // until none has appeared for a short while.
            await this._waitForQuietDiscovery(cast, this._devices.length > 0);
            this._devices = await callNative(cast.devices);
        }
        return this._devices.map((device) => this._targetFor(device.id, device.name));
    }

    _waitForQuietDiscovery(cast, haveDevices) {
        return new Promise((resolve) => {
            let quietTimer = null;
            const done = () => {
                clearTimeout(capTimer);
                clearTimeout(quietTimer);
                cast.devicesChanged.disconnect(changed);
                resolve();
            };
            const changed = () => {
                clearTimeout(quietTimer);
                quietTimer = setTimeout(done, DiscoveryQuietMs);
            };
            const capTimer = setTimeout(done, DiscoveryWaitMs);
            cast.devicesChanged.connect(changed);
            if (haveDevices) {
                changed();
            }
        });
    }

    _targetFor(deviceId, deviceName) {
        return {
            name: deviceName || PlayerName,
            id: TargetPrefix + deviceId,
            playerName: PlayerName,
            playableMediaTypes: ['Audio', 'Video'],
            isLocalPlayer: false,
            appName: PlayerName,
            deviceName: deviceName,
            deviceType: 'cast',
            supportedCommands: SupportedCommands
        };
    }

    getCurrentTargetInfo() {
        return this._targetFor(this._deviceId, this._deviceName);
    }

    async tryPair(target) {
        const cast = await this._apiPromise;
        if (!cast || !target?.id?.startsWith(TargetPrefix)) {
            throw new Error('not a cast target');
        }
        const deviceId = target.id.substring(TargetPrefix.length);

        if (this._state === 'connected' && this._deviceId === deviceId) {
            return;
        }

        if (this._pending) {
            this._failPending('superseded');
        }

        const appId = await this._lookupReceiverAppId(true);

        return new Promise((resolve, reject) => {
            const timer = setTimeout(() => this._failPending('timed out'), PairTimeoutMs);
            this._pending = { deviceId, resolve, reject, timer };
            this._watchReach();
            callNative(cast.connectDevice, deviceId, appId).then((ok) => {
                if (!ok) this._failPending('device unavailable');
            });
        });
    }

    // The receiver app chosen in the user's settings. getTargets() starts a
    // fresh lookup each time the menu opens; tryPair() reuses it when it is
    // for the same server and user, so pairing costs no extra round trip.
    _lookupReceiverAppId(reuse = false) {
        let key = null;
        try {
            const apiClient = this._connections.currentApiClient();
            key = apiClient ? apiClient.serverId() + '/' + apiClient.getCurrentUserId() : null;
        } catch {
            key = null;
        }
        if (reuse && this._appIdLookup && this._appIdLookup.key === key) {
            return this._appIdLookup.promise;
        }
        const lookup = { key, promise: null };
        lookup.promise = this._receiverAppId().then((result) => {
            if (!result.ok && this._appIdLookup === lookup) {
                this._appIdLookup = null; // try again next time
            }
            return result.id;
        });
        this._appIdLookup = lookup;
        return lookup.promise;
    }

    async _receiverAppId() {
        try {
            const apiClient = this._connections.currentApiClient();
            const user = await apiClient.getUser(apiClient.getCurrentUserId());
            return { ok: true, id: user?.Configuration?.CastReceiverId || DefaultReceiverId };
        } catch (err) {
            console.warn('[desktopCast] could not read the cast receiver setting', err);
            return { ok: false, id: DefaultReceiverId };
        }
    }

    _failPending(reason) {
        const pending = this._pending;
        if (!pending) return;
        this._pending = null;
        clearTimeout(pending.timer);
        console.warn('[desktopCast] pairing failed: ' + reason);
        pending.reject(new Error(reason));
    }

    _onSessionState(state, deviceId, deviceName, error) {
        const rejoining = this._state === 'reconnecting';
        this._state = state;

        if (state === 'reconnecting') {
            // The TV may still be playing; the native side is rejoining it.
            // Keep this player active until that succeeds or gives up.
            console.warn('[desktopCast] connection lost, reconnecting: ' + error);
            if (!rejoining) {
                this._activeBeforeLoss = this._playbackManager.getCurrentPlayer?.() === this;
            }
            return;
        }

        if (state === 'connecting') {
            this._sessionGeneration++;
            this._endAttempt();
            if (this._sessionActive && deviceId !== this._deviceId) {
                // Switching receivers: the native side dropped the previous
                // one without an 'idle'. Report its playback as stopped and
                // forget it, but stay the active player until the new
                // receiver connects or fails.
                this._endPlayback();
                this._forgetSession();
            }
            return;
        }

        if (state === 'connected') {
            this._deviceId = deviceId;
            this._deviceName = deviceName || this._deviceName;
            this._sessionActive = true;
            if (!rejoining) {
                this.lastPlayerData = null; // so the next report fires statechange
            }

            this._identify();

            const pending = this._pending;
            const takeOver = this._autoActivate || (rejoining && this._activeBeforeLoss);
            this._autoActivate = false;
            this._activeBeforeLoss = false;
            if (pending && pending.deviceId === deviceId) {
                this._pending = null;
                clearTimeout(pending.timer);
                pending.resolve();
            } else if (!pending && takeOver && this._playbackManager.getCurrentPlayer?.() !== this) {
                // Rejoined without a menu choice (after a restart, a reload or
                // a lost connection): become the active player again, as
                // Web's Chromecast player does on auto-join.
                this._playbackManager.setActivePlayer(PlayerName, this.getCurrentTargetInfo());
            }
            this._saveSession();
            return;
        }

        if (state === 'idle') {
            const hadSession = this._sessionActive;
            this._sessionActive = false;
            this._autoActivate = false;
            this._activeBeforeLoss = false;
            this._sessionGeneration++;
            this._endAttempt();
            this._reach = null;
            this._deviceStateDeadline = 0;
            this._itemDetails = null;
            this._forgetSession();
            if (this._pending) {
                this._failPending(error || 'session ended');
            }
            this._deviceId = null;
            this._deviceName = null;
            this._receiverVolume = { level: null, muted: false };
            if (hadSession) {
                this._endPlayback();
                this.lastPlayerData = {};
                this._playbackManager.removeActivePlayer(PlayerName);
                if (error) {
                    this._toast(this._globalize.translate('MessageChromecastConnectionError'));
                }
            }
        }
    }

    // Reports the receiver's current item as stopped, once.
    _endPlayback() {
        if (this.lastPlayerData?.NowPlayingItem) {
            this._events.trigger(this, 'playbackstop', [this.getPlayerStateInternal()]);
        }
        this.lastPlayerData = null;
    }

    // ---- receiver -> sender ---------------------------------------------

    _onMessage(json) {
        let message;
        try {
            message = JSON.parse(json);
        } catch {
            return;
        }
        if (!message || typeof message.type !== 'string') return;

        const data = message.data;
        switch (message.type) {
            case 'playbackerror':
                console.warn('[desktopCast] receiver playback error', data);
                this._endAttempt();
                this._toast(this._globalize.translate('MessagePlaybackError' + data));
                break;
            case 'connectionerror':
                this._endAttempt();
                this._toast(this._globalize.translate('MessageChromecastConnectionError'));
                break;
            case 'playbackstart': {
                this._deviceStateDeadline = 0;
                console.info('[desktopCast] the TV started playback');
                this._endAttempt();
                if (this._reach) this._reach.reached = true;
                this._useKnownItem(data?.NowPlayingItem);
                const state = this.getPlayerStateInternal(data);
                this._events.trigger(this, 'playbackstart', [state]);
                this._playNextAfterEnded = true;
                if (state?.NowPlayingItem?.Id) this._fetchItemDetails(state.NowPlayingItem);
                break;
            }
            case 'playbackstop': {
                if (Date.now() < this._deviceStateDeadline) {
                    // The answer to Identify from a receiver that is playing.
                    this._deviceStateDeadline = 0;
                    this._onDeviceState(data);
                    break;
                }
                console.info('[desktopCast] the TV stopped playback');
                if (this._attempt && !this.lastPlayerData?.NowPlayingItem) {
                    // It gave up on the item before playing it (a failed
                    // conversion ends this way).
                    this._checkAttempt(this._attempt, true);
                }
                const state = this.getPlayerStateInternal(data);
                // Desktop clears this when it sends Stop itself: a stop with it
                // still set came from the TV (or another sender).
                const stoppedByReceiver = this._playNextAfterEnded;
                if (!this._playNextAfterEnded) {
                    state.nextItem = null;
                    state.NextMediaType = null;
                }
                this._events.trigger(this, 'playbackstop', [state]);

                const playState = this.lastPlayerData?.PlayState || {};
                this.lastPlayerData = {
                    PlayState: {
                        VolumeLevel: playState.VolumeLevel || 0.5,
                        IsMuted: playState.IsMuted || false
                    }
                };
                if (stoppedByReceiver) this._offerResume(state);
                break;
            }
            case 'playbackprogress':
                if (data?.NowPlayingItem?.Id && !this.lastPlayerData?.NowPlayingItem) {
                    // Playing an item this page has not seen start (the answer
                    // to Identify was lost, or another sender started it).
                    this._deviceStateDeadline = 0;
                    this._endAttempt();
                    this._onDeviceState(data);
                    break;
                }
                this._events.trigger(this, 'timeupdate', [this.getPlayerStateInternal(data)]);
                break;
            case 'playstatechange':
                this._events.trigger(this, 'pause', [this.getPlayerStateInternal(data)]);
                break;
            case 'timeupdate':
            case 'pause':
            case 'unpause':
            case 'volumechange':
            case 'repeatmodechange':
            case 'shufflequeuemodechange':
                if (data?.ItemId) {
                    this._events.trigger(this, message.type, [this.getPlayerStateInternal(data)]);
                }
                break;
            default:
                break;
        }
    }

    // The receiver's current playback, reported when this page joins a
    // session that is already playing. Jellyfin Web learns of an item only
    // from 'playbackstart': without it, the now playing bar and the remote
    // control have no title and no controls.
    _onDeviceState(data) {
        if (!data?.NowPlayingItem?.Id) return;
        if (this._attempt?.options.items?.some((i) => i.Id === data.NowPlayingItem.Id)) {
            this._endAttempt();
        }
        const knownId = this.lastPlayerData?.NowPlayingItem?.Id;
        this._useKnownItem(data.NowPlayingItem);
        const state = this.getPlayerStateInternal(data);
        if (knownId === data.NowPlayingItem.Id) {
            // Rejoined after a lost connection: still the same item.
            this._events.trigger(this, 'timeupdate', [state]);
            return;
        }
        this._events.trigger(this, 'playbackstart', [state]);
        this._playNextAfterEnded = true;
        this._fetchItemDetails(state.NowPlayingItem);
    }

    // Reads the playing item from the server once per item. The receiver
    // reports only part of it: the title and images are missing when it no
    // longer had the item's details, and chapters, media sources and
    // trickplay never come with it. Jellyfin Web's player screen needs those
    // through currentItem() and currentMediaSource().
    async _fetchItemDetails(nowPlaying) {
        this._useKnownItem(nowPlaying);
        if (this._itemDetails?.id === nowPlaying.Id) return;
        this._itemDetails = { id: nowPlaying.Id, item: null };
        try {
            const apiClient = (nowPlaying.ServerId && this._connections.getApiClient(nowPlaying.ServerId)) ||
                this._connections.currentApiClient();
            const item = await apiClient.getItem(apiClient.getCurrentUserId(), nowPlaying.Id);
            if (this._itemDetails?.id !== nowPlaying.Id || !item) return;
            this._itemDetails.item = item;
            if (this.lastPlayerData?.NowPlayingItem?.Id === nowPlaying.Id) {
                const state = this.getPlayerStateInternal();
                this._events.trigger(this, 'statechange', [state]);
            }
        } catch (err) {
            console.warn('[desktopCast] could not read the playing item', err);
        }
    }

    _rememberItems(items) {
        for (const item of items || []) {
            // Only full items: a bare reference has no chapters or sources.
            if (!item?.Id || !item.MediaSources) continue;
            this._knownItems.delete(item.Id);
            this._knownItems.set(item.Id, item);
        }
        while (this._knownItems.size > 100) {
            this._knownItems.delete(this._knownItems.keys().next().value);
        }
    }

    _useKnownItem(nowPlaying) {
        const item = nowPlaying?.Id ? this._knownItems.get(nowPlaying.Id) : null;
        if (item && this._itemDetails?.item !== item) {
            this._itemDetails = { id: nowPlaying.Id, item };
        }
    }

    _applyItemDetails(state) {
        const nowPlaying = state?.NowPlayingItem;
        const item = this._itemDetails?.item;
        if (!nowPlaying || !item || this._itemDetails.id !== nowPlaying.Id) return;
        for (const key of ['Name', 'ServerId', 'Type', 'MediaType', 'SeriesName', 'IndexNumber',
            'IndexNumberEnd', 'ParentIndexNumber', 'ProductionYear', 'PremiereDate', 'Album',
            'Artists', 'Chapters', 'RunTimeTicks', 'Trickplay']) {
            if (nowPlaying[key] == null && item[key] != null) nowPlaying[key] = item[key];
        }
        if (!nowPlaying.MediaStreams?.length && item.MediaSources?.[0]?.MediaStreams) {
            nowPlaying.MediaStreams = item.MediaSources[0].MediaStreams;
        }
        if (!nowPlaying.PrimaryImageTag) {
            if (item.SeriesPrimaryImageTag) {
                nowPlaying.PrimaryImageItemId = item.SeriesId;
                nowPlaying.PrimaryImageTag = item.SeriesPrimaryImageTag;
            } else if (item.ImageTags?.Primary) {
                nowPlaying.PrimaryImageItemId = item.Id;
                nowPlaying.PrimaryImageTag = item.ImageTags.Primary;
            }
        }
        if (!nowPlaying.BackdropImageTag && item.BackdropImageTags?.length) {
            nowPlaying.BackdropItemId = item.Id;
            nowPlaying.BackdropImageTag = item.BackdropImageTags[0];
        }
    }

    // The TV ended a video part-way through without saying why (the Jellyfin
    // receiver reports decode and network errors as an ordinary stop). Ask
    // whether to start it again from shortly before that point.
    _offerResume(state) {
        const item = state?.NowPlayingItem;
        const playState = state?.PlayState || {};
        const position = playState.PositionTicks || 0;
        const runTime = item?.RunTimeTicks || 0;
        if (typeof this._confirm !== 'function' || !item?.Id || item.MediaType === 'Audio' || !runTime) return;
        if (position < ResumeMinTicks || runTime - position < ResumeEndMarginTicks) return;

        const generation = this._sessionGeneration;
        const startTicks = Math.max(0, position - ResumeRewindTicks);
        const serverId = item.ServerId || this._connections.currentApiClient()?.serverId();
        const title = item.Name || 'The video';
        const tv = this._deviceName || 'the TV';
        let asked;
        try {
            asked = Promise.resolve(this._confirm({
                title: 'Playback stopped',
                text: `${title} stopped on ${tv} at ${formatTicks(position)}. ` +
                    `Start it again from ${formatTicks(startTicks)}?`,
                confirmText: 'Resume',
                cancelText: 'Close'
            }));
        } catch {
            return;
        }
        asked.then(() => {
            // Only if nothing else started meanwhile and it is still the same
            // session (the TV may have moved on to the next item).
            if (this._sessionGeneration !== generation || this._state !== 'connected' ||
                this.lastPlayerData?.NowPlayingItem) {
                return;
            }
            return this._report('Resume', this.play({
                ids: [item.Id],
                serverId,
                startPositionTicks: startTicks,
                mediaSourceId: playState.MediaSourceId,
                audioStreamIndex: playState.AudioStreamIndex,
                subtitleStreamIndex: playState.SubtitleStreamIndex
            }));
        }, () => {});
    }

    // ---- cast diagnosis -------------------------------------------------
    //
    // The TV's Jellyfin app reports its capabilities to the server once per
    // launch, after a bitrate test, and tries again on each command until that
    // works. The report appears as a "Chromecast" session on the server, so
    // comparing the sessions with those from before this cast session tells
    // whether the TV could reach (and trust) the server.

    async _receiverSessions(apiClient) {
        const sessions = await apiClient.getSessions();
        return sessions.filter((s) => (s.Client || '').toLowerCase() === ReceiverClient);
    }

    // Before the TV hears of the server: remember its sessions there.
    _watchReach() {
        this._reach = null;
        try {
            const apiClient = this._connections.currentApiClient();
            this._reach = {
                serverId: apiClient.serverId(),
                reached: false,
                baseline: this._receiverSessions(apiClient).catch(() => null)
            };
        } catch {
            // not signed in: the diagnosis says it could not tell
        }
    }

    // 'playing', 'reached', 'unreached', or 'unknown'.
    async _receiverReach(apiClient) {
        const reach = this._reach?.serverId === apiClient.serverId() ? this._reach : null;
        const id = receiverServerId(this._deviceName);
        let sessions;
        try {
            sessions = (await this._receiverSessions(apiClient)).filter((s) => !id || s.DeviceId === id);
        } catch (err) {
            console.warn('[desktopCast] could not read the sessions on the server', err);
            return reach?.reached ? 'reached' : 'unknown';
        }
        const baseline = await reach?.baseline;
        const fresh = baseline ? sessions.filter((s) =>
            !baseline.some((b) => b.Id === s.Id && b.LastActivityDate === s.LastActivityDate)) : [];
        if (fresh.some((s) => s.NowPlayingItem)) return 'playing';
        if (fresh.length) reach.reached = true;
        if (reach?.reached) return 'reached';
        // An app that was already running may have reported before this
        // session began, so its silence means nothing.
        const cast = await this._apiPromise;
        const native = await callNative(cast.sessionState);
        return baseline && native?.launched ? 'unreached' : 'unknown';
    }

    _watchAttempt(apiClient, address, options, command) {
        const now = Date.now();
        const previous = this._attempt;
        this._endAttempt();
        const attempt = {
            apiClient, address, options, command,
            generation: this._sessionGeneration,
            sentAt: now,
            // Pressing play again does not give the TV more time to check in.
            waitingSince: previous?.apiClient === apiClient ? previous.waitingSince : now
        };
        this._attempt = attempt;
        this._scheduleCheck(attempt, attempt.waitingSince + ReachCheckMs - now);
    }

    _scheduleCheck(attempt, delay) {
        attempt.timer = setTimeout(() => this._checkAttempt(attempt), Math.max(delay, 0));
    }

    _endAttempt() {
        clearTimeout(this._attempt?.timer);
        this._attempt = null;
    }

    async _checkAttempt(attempt, stopped = false) {
        clearTimeout(attempt.timer);
        if (this._state !== 'connected' && !stopped) {
            // Reconnecting: the TV may have reported a start meanwhile.
            this._scheduleCheck(attempt, 5000);
            return;
        }
        const reach = await this._receiverReach(attempt.apiClient);
        if (this._attempt !== attempt) return; // started, stopped or replaced
        if (reach === 'playing' && !stopped) {
            this._endAttempt();
            return;
        }
        const remaining = attempt.sentAt + StartCheckMs - Date.now();
        if (reach !== 'unreached' && remaining > 0 && !stopped) {
            this._scheduleCheck(attempt, remaining);
            return;
        }
        this._endAttempt();
        this._reportNotStarted(attempt, reach);
    }

    _reportNotStarted(attempt, reach) {
        console.warn('[desktopCast] playback did not start on the TV: ' + ({
            unreached: 'the server has not heard from it',
            unknown: 'could not tell whether it reached the server'
        }[reach] || 'it reached the server'));

        const tv = this._deviceName || 'The TV';
        const name = attempt.options.items?.[0]?.Name || 'the video';
        let host = 'the server';
        let https = false;
        try {
            const url = new URL(attempt.address);
            host = url.host;
            https = url.protocol === 'https:';
        } catch {
            // keep the general wording
        }
        let title = 'Playback did not start';
        let text;
        if (reach === 'unreached') {
            title = 'The TV cannot reach your server';
            text = `${tv} was asked to play ${name}, but ${host} has not heard from it. ` +
                'This computer can use that address; the TV has to reach it by itself. ' +
                'Usual causes: the address needs IPv6 or a VPN that the TV does not have' +
                (https ? ', or the server does not send its full certificate chain.' : '.');
        } else if (reach === 'unknown') {
            text = `${tv} did not start ${name}, and Desktop could not tell whether it reached ${host}. ` +
                'Disconnect, choose Yes to stop the TV, and cast again to find out.';
        } else {
            text = `${tv} reached the server, but did not start ${name}. ` +
                'The server may have failed to convert it, or the TV cannot play it. ' +
                'The newest FFmpeg log in the server\'s Dashboard usually says why.';
        }

        if (typeof this._confirm !== 'function') {
            this._toast(text);
            return;
        }
        let asked;
        try {
            asked = Promise.resolve(this._confirm({ title, text, confirmText: 'Try again', cancelText: 'Close' }));
        } catch {
            return;
        }
        asked.then(() => {
            // Only if it is still the same session and nothing plays by now.
            if (this._sessionGeneration !== attempt.generation || this._state !== 'connected' ||
                this._attempt || this.lastPlayerData?.NowPlayingItem) {
                return;
            }
            return this._report(attempt.command, this.playWithCommand({ ...attempt.options }, attempt.command));
        }, () => {});
    }

    _toast(text) {
        console.warn('[desktopCast] ' + text);
        try {
            this._toastFn?.(text);
        } catch {
            // a missing toast is not worth failing playback over
        }
    }

    getPlayerStateInternal(data) {
        let triggerStateChange = false;
        if (data && !this.lastPlayerData) {
            triggerStateChange = true;
        }

        data = data || this.lastPlayerData;
        this.lastPlayerData = data;

        // The receiver reports no playback rate; the TV always plays at
        // normal speed. Jellyfin Web's video OSD computes "Ends at" from it
        // and printed "Invalid Date" without it.
        if (data?.PlayState && data.PlayState.PlaybackRate == null) {
            data.PlayState.PlaybackRate = 1;
        }
        // Likewise its settings menu printed "Repeat Modeundefined" without
        // a repeat mode.
        if (data?.PlayState && data.PlayState.RepeatMode == null) {
            data.PlayState.RepeatMode = 'RepeatNone';
        }

        this._applyItemDetails(data);
        normalizeImages(data);

        if (triggerStateChange) {
            this._events.trigger(this, 'statechange', [data]);
        }

        return data;
    }

    // ---- sender -> receiver ---------------------------------------------

    sendMessage(message) {
        // Always a promise: a missing server connection rejects it instead of
        // throwing at the caller.
        try {
            return this._sendMessage(message);
        } catch (err) {
            return Promise.reject(err);
        }
    }

    _sendMessage(message) {
        let apiClient;
        if (message.options?.ServerId) {
            apiClient = this._connections.getApiClient(message.options.ServerId);
        } else if (message.options?.items?.length) {
            apiClient = this._connections.getApiClient(message.options.items[0].ServerId);
        } else {
            apiClient = this._connections.currentApiClient();
        }
        if (!apiClient) {
            return Promise.reject(new Error('no server connection'));
        }

        // A receiver cannot reach "localhost"; use the server's LAN address then.
        const serverAddress = apiClient.serverAddress();
        const receiverAddress = isLocalhost(serverAddress)
            ? apiClient.serverInfo().LocalAddress
            : serverAddress;

        Object.assign(message, {
            userId: apiClient.getCurrentUserId(),
            deviceId: apiClient.deviceId(),
            accessToken: apiClient.accessToken(),
            serverAddress: receiverAddress,
            serverId: apiClient.serverId(),
            serverVersion: apiClient.serverVersion(),
            receiverName: this._deviceName
        });

        const bitrate = this._appSettings.maxChromecastBitrate?.();
        if (bitrate) {
            message.maxBitrate = bitrate;
        }

        if (message.options?.items) {
            // Web also sends the user's subtitle appearance; plugins have no
            // access to userSettings, so the receiver keeps its defaults.
            message.subtitleBurnIn = this._appSettings.get('subtitleburnin') || '';
        }

        const { command, options } = message;
        console.debug('[desktopCast] command ' + command);
        return this._apiPromise.then((cast) => {
            if (!cast) throw new Error('no cast component');
            return callNative(cast.sendMessage, JSON.stringify(message));
        }).then((ok) => {
            if (!ok) throw new Error('cast message not sent');
            if (PlayCommands.includes(command)) {
                this._watchAttempt(apiClient, receiverAddress, options, command);
            }
        });
    }

    _command(command, options = {}) {
        return this._report(command, this.sendMessage({ options, command }));
    }

    async playWithCommand(options, command) {
        if (!options.items) {
            const apiClient = this._connections.getApiClient(options.serverId);
            const item = await apiClient.getItem(apiClient.getCurrentUserId(), options.ids[0]);
            options.items = [item];
        }

        if (options.items.length > 1 && options.ids) {
            options.items.sort((a, b) => options.ids.indexOf(a.Id) - options.ids.indexOf(b.Id));
        }
        this._rememberItems(options.items);

        options.items = options.items.map((i) => ({
            Id: i.Id,
            ServerId: i.ServerId,
            Name: i.Name,
            Type: i.Type,
            MediaType: i.MediaType,
            IsFolder: i.IsFolder
        }));

        return this.sendMessage({ options, command });
    }

    async play(options) {
        if (!options.items) {
            if (!options.serverId) {
                throw new Error('serverId required!');
            }
            const apiClient = this._connections.getApiClient(options.serverId);
            const userId = apiClient.getCurrentUserId();
            if (options.ids?.length === 1) {
                options.items = [await apiClient.getItem(userId, options.ids[0])];
            } else {
                const result = await apiClient.getItems(userId, {
                    Ids: options.ids.join(','),
                    Limit: 100,
                    ExcludeLocationTypes: 'Virtual',
                    EnableTotalRecordCount: false
                });
                options.items = result.Items;
            }
        }
        return this.playWithCommand(options, 'PlayNow');
    }

    async _playFetched(item, command) {
        const apiClient = this._connections.getApiClient(item.ServerId);
        const fetched = await apiClient.getItem(apiClient.getCurrentUserId(), item.Id);
        return this.playWithCommand({ items: [fetched] }, command);
    }

    _report(command, promise) {
        return promise.catch((err) => {
            console.warn('[desktopCast] ' + command + ' failed', err);
        });
    }

    shuffle(item) { return this._report('Shuffle', this._playFetched(item, 'Shuffle')); }
    instantMix(item) { return this._report('InstantMix', this._playFetched(item, 'InstantMix')); }
    queue(options) { return this._report('PlayLast', this.playWithCommand(options, 'PlayLast')); }
    queueNext(options) { return this._report('PlayNext', this.playWithCommand(options, 'PlayNext')); }

    seek(position) {
        this._command('Seek', { position: parseInt(position, 10) / 10000000 });
    }

    currentTime(val) {
        if (val != null) {
            return this.seek(val * 10000);
        }
        const state = this.lastPlayerData?.PlayState || {};
        return state.PositionTicks / 10000;
    }

    setAudioStreamIndex(index) { this._command('SetAudioStreamIndex', { index }); }
    setSubtitleStreamIndex(index) { this._command('SetSubtitleStreamIndex', { index }); }
    setMaxStreamingBitrate(options) { this._command('SetMaxStreamingBitrate', options); }
    nextTrack() { this._command('NextTrack'); }
    previousTrack() { this._command('PreviousTrack'); }
    unpause() { this._command('Unpause'); }
    playPause() { this._command('PlayPause'); }
    pause() { this._command('Pause'); }
    displayContent(options) { this._command('DisplayContent', options); }
    setRepeatMode(mode) { this._command('SetRepeatMode', { RepeatMode: mode }); }
    toggleMute() { this._command('ToggleMute'); }
    setMute(isMuted) { this._command(isMuted ? 'Mute' : 'Unmute'); }

    stop() {
        this._playNextAfterEnded = false;
        this._endAttempt();
        return this.sendMessage({ options: {}, command: 'Stop' }).catch(() => {});
    }

    endSession() {
        // Give the receiver a moment to act on Stop, then close the app, but
        // only if the session is still the one the user ended: not when it
        // ended already or the user picked another receiver meanwhile.
        const generation = this._sessionGeneration;
        const deviceId = this._deviceId;
        this.stop().then(() => {
            setTimeout(() => {
                if (this._sessionGeneration !== generation || this._deviceId !== deviceId ||
                    this._pending || this._state === 'idle') {
                    return;
                }
                this._apiPromise.then((cast) => cast?.endSession(true));
            }, 1000);
        });
    }

    _setReceiverVolume(level) {
        level = Math.min(Math.max(level, 0), 1);
        this._receiverVolume.level = level;
        this._apiPromise.then((cast) => cast?.setVolume(level));
    }

    volumeUp() {
        const level = this._receiverVolume.level ?? 0.5;
        this._setReceiverVolume(level + 0.05);
    }

    volumeDown() {
        const level = this._receiverVolume.level ?? 0.5;
        this._setReceiverVolume(level - 0.05);
    }

    setVolume(vol) {
        this._setReceiverVolume(Math.min(Math.max(vol, 0), 100) / 100);
    }

    // ---- state queries --------------------------------------------------

    _playState() { return this.lastPlayerData?.PlayState || {}; }
    _nowPlaying() { return this.lastPlayerData?.NowPlayingItem || {}; }

    isFullscreen() { return this._playState().IsFullscreen; }
    getRepeatMode() { return this._playState().RepeatMode || 'RepeatNone'; }
    getQueueShuffleMode() { return this._playState().ShuffleMode; }
    getAudioStreamIndex() { return this._playState().AudioStreamIndex; }
    getSubtitleStreamIndex() { return this._playState().SubtitleStreamIndex; }
    getMaxStreamingBitrate() { return this._playState().MaxStreamingBitrate; }
    getBufferedRanges() { return this._playState().BufferedRanges || []; }
    paused() { return this._playState().IsPaused; }
    isMuted() { return this._playState().IsMuted; }
    duration() { return this._nowPlaying().RunTimeTicks; }

    // Jellyfin Web's video OSD calls these on every time update when it stays
    // open after playback moved from Desktop to the TV; without them each
    // update threw and the timeline stopped.
    playbackStartTime() { return this._playState().PlaybackStartTimeTicks ?? null; }
    getPlaybackRate() { return this._playState().PlaybackRate ?? 1; }

    // Jellyfin Web asks the player for these first and otherwise falls back
    // to what it recorded when it started playback itself, which is nothing
    // for a cast session. Its settings menu, chapter keys and subtitle offset
    // then read properties of null and stopped.
    currentItem() {
        const nowPlaying = this.lastPlayerData?.NowPlayingItem;
        if (!nowPlaying?.Id) return null;
        const item = this._itemDetails?.id === nowPlaying.Id ? this._itemDetails.item : null;
        return item ? { ...item, ...definedOnly(nowPlaying) } : nowPlaying;
    }

    currentMediaSource() {
        const nowPlaying = this.lastPlayerData?.NowPlayingItem;
        if (!nowPlaying?.Id) return null;
        const playState = this._playState();
        const item = this._itemDetails?.id === nowPlaying.Id ? this._itemDetails.item : null;
        const sources = item?.MediaSources || [];
        const source = sources.find((s) => s.Id === playState.MediaSourceId) || sources[0];
        const streams = nowPlaying.MediaStreams?.length ? nowPlaying.MediaStreams : source?.MediaStreams || [];
        return {
            ...source,
            Id: source?.Id || playState.MediaSourceId || nowPlaying.Id,
            RunTimeTicks: source?.RunTimeTicks || nowPlaying.RunTimeTicks,
            MediaStreams: streams,
        };
    }

    playMethod() { return this._playState().PlayMethod || null; }

    // Jellyfin Web's video player screen reads player.streamInfo.mediaSource.Id
    // directly (for seek preview thumbnails); playback started elsewhere
    // left it undefined and the read threw.
    get streamInfo() {
        return { item: this.currentItem(), mediaSource: this.currentMediaSource() || {} };
    }

    // Picture in picture, AirPlay, secondary subtitles, aspect ratio,
    // brightness and playback speed are local-player features. Jellyfin Web
    // calls this without checking that it exists (the subtitle menu threw).
    supports() { return false; }

    // The TV plays at normal speed only. Jellyfin Web's speed keys index into
    // this list and threw on an empty one.
    getSupportedPlaybackRates() { return [{ name: '1x', id: 1 }]; }

    getSecondarySubtitleStreamIndex() { return -1; }
    isShowingSubtitleOffsetEnabled() { return false; }

    // Jellyfin Web's "change audio track" and "change subtitle track"
    // commands (keyboard and remote control) call these for a remote player.
    changeAudioStream() { this._cycleStream('Audio'); }
    changeSubtitleStream() { this._cycleStream('Subtitle'); }

    _cycleStream(type) {
        const tracks = (this.currentMediaSource()?.MediaStreams || []).filter((s) => s.Type === type);
        const current = type === 'Audio' ? this.getAudioStreamIndex() : this.getSubtitleStreamIndex();
        // Subtitles cycle through "off" (-1) as well, as Jellyfin Web does.
        const choices = (type === 'Subtitle' ? [-1] : []).concat(tracks.map((s) => s.Index));
        if (choices.length < 2) return;
        const next = choices[(choices.indexOf(current) + 1) % choices.length];
        if (type === 'Audio') this.setAudioStreamIndex(next);
        else this.setSubtitleStreamIndex(next);
    }

    // The receiver keeps its own queue: Desktop does not know what is next.
    // Jellyfin Web's "up next" card asks near the end of an episode.
    nextItem() { return Promise.reject(new Error('the receiver keeps the queue')); }
    movePlaylistItem() { return Promise.resolve(); }

    getVolume() {
        const level = this._playState().VolumeLevel;
        return level == null ? 100 : level;
    }

    audioTracks() {
        return (this.currentMediaSource()?.MediaStreams || []).filter((s) => s.Type === 'Audio');
    }

    subtitleTracks() {
        return (this.currentMediaSource()?.MediaStreams || []).filter((s) => s.Type === 'Subtitle');
    }

    isPlaying(mediaType) {
        const item = this.lastPlayerData?.NowPlayingItem;
        return item != null && (item.MediaType === mediaType || !mediaType);
    }

    isPlayingVideo() { return this._nowPlaying().MediaType === 'Video'; }
    isPlayingAudio() { return this._nowPlaying().MediaType === 'Audio'; }

    canPlayMediaType(mediaType) {
        mediaType = (mediaType || '').toLowerCase();
        return mediaType === 'audio' || mediaType === 'video';
    }

    canQueueMediaType(mediaType) {
        return this.canPlayMediaType(mediaType);
    }

    getPlayerState() { return this.getPlayerStateInternal() || {}; }
    getCurrentPlaylistIndex() { return this.getPlayerStateInternal()?.NowPlayingItem?.IndexNumber; }

    playTrailers() { console.warn('[desktopCast] Playing trailers is not supported.'); }
    setQueueShuffleMode() { console.warn('[desktopCast] Setting shuffle queue mode is not supported.'); }
    toggleFullscreen() {}
    beginPlayerUpdates() {}
    endPlayerUpdates() {}
    getPlaylist() { return Promise.resolve([]); }
    getCurrentPlaylistItemId() {}
    setCurrentPlaylistItem() { return Promise.resolve(); }
    removeFromPlaylist() { return Promise.resolve(); }
    clearQueue() {}
}

window._desktopCastPlayer = desktopCastPlayer;
})();
