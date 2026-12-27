// Checks native/desktopCastPlayer.js against a stubbed native cast component
// and a stubbed Jellyfin Web. Run: node tests/js/test_cast_player.js <player.js>
//
// Covers joining a receiver that is already playing (after an app restart, a
// page reload or a lost connection). The Jellyfin receiver answers Identify
// with a 'playbackstop' message that carries the current item; read as a real
// stop, Jellyfin Web showed no title and gave no control.
//
// Also covers the offer to start a video again when the TV stops it by itself
// part-way through, and the diagnosis when a play command starts nothing.
'use strict';
const fs = require('fs');
const assert = require('assert');
const { mock } = require('node:test');
const realSetTimeout = setTimeout;

const src = fs.readFileSync(process.argv[2], 'utf8');
const unhandled = [];
process.on('unhandledRejection', (e) => unhandled.push(e));
console.info = () => {};
console.debug = () => {};
console.warn = () => {};

function signal() {
    const slots = [];
    return {
        connect: (f) => slots.push(f),
        disconnect: (f) => { const i = slots.indexOf(f); if (i >= 0) slots.splice(i, 1); },
        emit: (...a) => slots.slice().forEach((f) => f(...a)),
    };
}

const Minions = {
    Id: 'item1', Name: 'Minions', Type: 'Movie', MediaType: 'Video', ServerId: 's',
    ImageTags: { Primary: 'p1' }, BackdropImageTags: ['b1'], RunTimeTicks: 54000000000,
    MediaSources: [{ MediaStreams: [{ Type: 'Audio', Index: 1 }, { Type: 'Audio', Index: 2 },
        { Type: 'Subtitle', Index: 3 }] }],
    Chapters: [{ StartPositionTicks: 0, Name: 'Start' }, { StartPositionTicks: 30000000000, Name: 'Heist' }],
    Trickplay: { ms1: { 320: { Width: 320 } } },
};

// What the receiver sends for a playing item (getSenderReportingData).
function report(item, positionTicks, withDetails = true) {
    const nowPlaying = { Id: item.Id, RunTimeTicks: item.RunTimeTicks };
    if (withDetails) {
        Object.assign(nowPlaying, {
            ServerId: item.ServerId, Name: item.Name, Type: item.Type, MediaType: item.MediaType,
            MediaStreams: item.MediaSources[0].MediaStreams,
            PrimaryImageItemId: item.Id, PrimaryImageTag: item.ImageTags.Primary,
        });
    }
    return {
        ItemId: item.Id,
        PlayState: {
            PositionTicks: positionTicks, IsPaused: false, VolumeLevel: 70, IsMuted: false,
            MediaSourceId: 'ms1', AudioStreamIndex: 1, SubtitleStreamIndex: 3,
        },
        NowPlayingItem: nowPlaying,
    };
}

function makeEnv(opts = {}) {
    const native = {
        devicesChanged: signal(), sessionStateChanged: signal(), messageReceived: signal(), receiverVolumeChanged: signal(),
        sent: [], resumes: [],
        live: opts.live || { state: 'idle' },
        sessionState: (cb) => cb(Object.assign({ appId: 'ABCDEF01', sessionId: 'sess' }, native.live)),
        connectDevice: (id, app, cb) => cb(true),
        resumeSession: (d, a, s, cb) => { native.resumes.push(d); cb(true); },
        sendMessage: (json, cb) => { native.sent.push(JSON.parse(json)); cb(true); },
        devices: (cb) => cb([]), startDiscovery() {}, refresh() {},
        endSession() {}, setVolume() {},
    };
    const store = {};
    if (opts.saved) store['desktopCast.session'] = JSON.stringify(opts.saved);
    global.window = { apiPromise: Promise.resolve({ cast: native }) };
    global.localStorage = {
        getItem: (k) => store[k] ?? null,
        setItem: (k, v) => { store[k] = v; },
        removeItem: (k) => { delete store[k]; },
    };
    eval(src);
    const Player = window._desktopCastPlayer;
    const pm = {
        active: null,
        getCurrentPlayer: () => pm.active,
        setActivePlayer() { pm.active = player; },
        removeActivePlayer() { pm.active = null; },
    };
    const itemRequests = [];
    const apiClient = {
        serverAddress: () => opts.address || 'http://server', serverInfo: () => ({}), getCurrentUserId: () => 'u',
        deviceId: () => 'd', accessToken: () => 't', serverId: () => 's', serverVersion: () => '10',
        getUser: () => Promise.resolve({ Configuration: { CastReceiverId: 'ABCDEF01' } }),
        // The server's sessions; opts.sessions is replaced as the TV checks in.
        getSessions: () => (opts.sessions ? Promise.resolve(opts.sessions) : Promise.reject(new Error('offline'))),
        getItem: (userId, id) => { itemRequests.push(id); return Promise.resolve(id === Minions.Id ? Minions : null); },
    };
    const connections = { currentApiClient: () => apiClient, getApiClient: () => apiClient };
    const events = [];
    // Jellyfin Web's confirm(): resolves for the confirm button, rejects for
    // cancel. Answered by the test through env.answer().
    const asked = [];
    const confirm = (opts) => new Promise((resolve, reject) => asked.push({ opts, resolve, reject }));
    const player = new Player({
        events: { trigger: (o, name, args) => events.push({ name, state: args?.[0] }), on() {} },
        playbackManager: pm, appSettings: { get: () => '', maxChromecastBitrate: () => 0 },
        globalize: { translate: (k) => k }, toast: () => {}, ServerConnections: connections,
        confirm: opts.noConfirm ? undefined : confirm,
    });
    return {
        native, pm, player, events, itemRequests, asked,
        state: (...a) => native.sessionStateChanged.emit(...a),
        receive: (type, data) => native.messageReceived.emit(JSON.stringify({ type, data })),
        names: () => events.map((e) => e.name),
    };
}

const wait = (ms) => new Promise((r) => realSetTimeout(r, ms));
const identified = (e) => e.native.sent.some((m) => m.command === 'Identify');
const Second = 10000000;
const playNows = (e) => e.native.sent.filter((m) => m.command === 'PlayNow');

// Connected to 'Loft TV' and playing Minions from the start.
async function playing(opts) {
    const e = makeEnv(opts);
    await wait(20);
    const paired = e.player.tryPair({ id: 'desktopcast:A' });
    await wait(20);
    e.state('connecting', 'A', 'Loft TV', '');
    e.state('connected', 'A', 'Loft TV', '');
    await paired;
    e.pm.active = e.player;
    e.receive('playbackstart', report(Minions, 0));
    return e;
}

// A session on the server as the Jellyfin receiver on 'Loft TV' reports it.
const tvSession = (last, extra = {}) =>
    ({ Id: 'sess-tv', Client: 'Chromecast', DeviceId: btoa('Loft TV'), LastActivityDate: last, ...extra });

// Connected to a TV with nothing playing, then told to play Minions, on fake
// time. `checksIn` changes the server's sessions once the TV has the command.
async function sentPlay(opts, checksIn) {
    opts = { address: 'https://media.example.test', ...opts };
    const e = makeEnv(opts);
    await wait(5);
    const paired = e.player.tryPair({ id: 'desktopcast:A' });
    await wait(5);
    mock.timers.enable({ apis: ['setTimeout', 'Date'], now: 1e12 });
    e.native.live = { state: 'connected', launched: opts.launched !== false };
    e.state('connecting', 'A', 'Loft TV', '');
    e.state('connected', 'A', 'Loft TV', '');
    await paired;
    e.pm.active = e.player;
    e.play = async () => { await e.player.play({ items: [Minions], serverId: 's' }); await wait(5); };
    e.pass = async (seconds) => { mock.timers.tick(seconds * 1000); await wait(5); };
    await e.play();
    if (checksIn) opts.sessions = checksIn;
    return e;
}

const checks = {
    // The owner's report (2026-12-26): the TV cannot reach the server, so it
    // reports nothing at all. Pressing play again does not postpone the answer.
    async tvCannotReachServer() {
        const e = await sentPlay({ sessions: [tvSession('old')] });
        await e.pass(15);
        await e.play();
        assert.strictEqual(e.asked.length, 0, 'not before the TV had time');
        await e.pass(6);
        assert.strictEqual(e.asked.length, 1);
        const { title, text } = e.asked[0].opts;
        assert.strictEqual(title, 'The TV cannot reach your server');
        assert(text.includes('Loft TV') && text.includes('media.example.test') && text.includes('certificate'), text);
        assert(!text.includes('https://') && !text.includes('sess'), text);
        await e.pass(120);
        assert.strictEqual(e.asked.length, 1, 'asked once');
        // Try again sends the same command.
        const before = playNows(e).length;
        e.asked[0].resolve();
        await wait(5);
        assert.strictEqual(playNows(e).length, before + 1);
        assert.strictEqual(playNows(e).at(-1).options.items[0].Id, 'item1');
    },

    // Plain http: the certificate cannot be the cause.
    async noCertificateHintForHttp() {
        const e = await sentPlay({ sessions: [], address: 'http://10.0.0.5:8096' });
        await e.pass(21);
        assert(!e.asked[0].opts.text.includes('certificate'), e.asked[0].opts.text);
    },

    // The TV checked in but does not play (a slow or failed conversion).
    async tvReachedServerButNoPlayback() {
        const e = await sentPlay({ sessions: [tvSession('old')] }, [tvSession('new')]);
        await e.pass(21);
        assert.strictEqual(e.asked.length, 0, 'a slow start is not a failure yet');
        await e.pass(40);
        assert.strictEqual(e.asked.length, 1);
        assert.strictEqual(e.asked[0].opts.title, 'Playback did not start');
        assert(e.asked[0].opts.text.includes('reached the server'), e.asked[0].opts.text);
    },

    // A failed conversion ends with a stop for an item that never played.
    async tvGivesUpBeforePlaying() {
        const e = await sentPlay({ sessions: [] }, [tvSession('new')]);
        await e.pass(35);
        e.receive('playbackstop', report(Minions, 0));
        await wait(5);
        assert.strictEqual(e.asked.length, 1, 'said at once');
        assert(e.asked[0].opts.text.includes('reached the server'));
    },

    // Another TV checking in says nothing about this one.
    async otherTvDoesNotCount() {
        const other = { ...tvSession('new'), Id: 'sess-den', DeviceId: btoa('Den TV') };
        const e = await sentPlay({ sessions: [] }, [other]);
        await e.pass(21);
        assert.strictEqual(e.asked[0]?.opts.title, 'The TV cannot reach your server');
    },

    // An app that was already running reports only once, maybe long ago: do
    // not blame the network. The same without an answer from the server.
    async cannotTell() {
        for (const opts of [{ sessions: [tvSession('old')], launched: false }, {}]) {
            const e = await sentPlay(opts);
            await e.pass(21);
            assert.strictEqual(e.asked.length, 0);
            await e.pass(40);
            assert.strictEqual(e.asked.length, 1);
            assert(e.asked[0].opts.text.includes('could not tell'), e.asked[0].opts.text);
            mock.timers.reset();
        }
    },

    // Nothing is said when playback starts, by any report, or when the user
    // stops, disconnects, or the TV already said what is wrong.
    async noDiagnosisWhenNotNeeded() {
        const ends = {
            start: (e) => e.receive('playbackstart', report(Minions, 0)),
            progress: (e) => e.receive('playbackprogress', report(Minions, 0)),
            identifyAnswer: (e) => e.receive('playbackstop', report(Minions, 0)),
            userStop: (e) => e.player.stop(),
            disconnected: (e) => e.state('idle', 'A', 'Loft TV', ''),
            tvError: (e) => e.receive('playbackerror', 'NoCompatibleStream'),
        };
        for (const [name, end] of Object.entries(ends)) {
            const e = await sentPlay({ sessions: [] });
            await e.pass(5);
            end(e);
            await e.pass(120);
            assert.strictEqual(e.asked.length, 0, name);
            mock.timers.reset();
        }
    },

    // The server knows it plays although no event arrived here.
    async playingAccordingToServer() {
        const e = await sentPlay({ sessions: [] }, [tvSession('new', { NowPlayingItem: { Id: 'item1' } })]);
        await e.pass(120);
        assert.strictEqual(e.asked.length, 0);
    },

    // While the connection to the TV is lost, the check waits.
    async waitsWhileReconnecting() {
        const e = await sentPlay({ sessions: [] });
        e.state('reconnecting', 'A', 'Loft TV', 'lost');
        await e.pass(30);
        assert.strictEqual(e.asked.length, 0);
        e.state('connected', 'A', 'Loft TV', '');
        await e.pass(6);
        assert.strictEqual(e.asked.length, 1);
    },

    // The app restarts while the TV plays: resume, Identify, and the answer
    // is shown as the playing item.
    async restartWhilePlaying() {
        const e = makeEnv({ saved: { deviceId: 'A', appId: 'ABCDEF01', sessionId: 'sess', serverId: 's' } });
        await wait(20);
        assert.deepStrictEqual(e.native.resumes, ['A']);
        e.state('connecting', 'A', '', '');
        e.state('connected', 'A', 'Loft TV', '');
        assert.strictEqual(e.pm.active, e.player, 'rejoined session is the active player');
        await wait(5);
        assert(identified(e), 'Identify sent');
        e.receive('playbackstop', report(Minions, 1000));
        assert(e.names().includes('playbackstart'), 'playbackstart for the playing item: ' + e.names());
        assert(!e.names().includes('playbackstop'), 'the answer is not a stop: ' + e.names());
        assert.strictEqual(e.player.getPlayerState().NowPlayingItem?.Name, 'Minions');
        assert.strictEqual(e.player.isPlayingVideo(), true);
        assert.strictEqual(e.player.audioTracks().length, 2, 'streams known, so controls work');
        e.receive('playbackprogress', report(Minions, 2000));
        assert.strictEqual(e.events.at(-1).name, 'timeupdate');
        assert.strictEqual(e.player.currentTime(), 0.2);
        assert.strictEqual(e.player.getPlayerState().NowPlayingItem?.Name, 'Minions');
    },

    // A page reload while connected takes over the live session the same way.
    async reloadWhilePlaying() {
        const e = makeEnv({ live: { state: 'connected', deviceId: 'A', deviceName: 'Loft TV' } });
        await wait(20);
        assert.strictEqual(e.pm.active, e.player);
        assert(identified(e));
        e.receive('playbackstop', report(Minions, 1000));
        assert(e.names().includes('playbackstart'), e.names());
        assert.strictEqual(e.player.getPlayerState().NowPlayingItem?.Name, 'Minions');
    },

    // A lost connection comes back while the same item plays: no stop, no
    // second start.
    async rejoinSameItem() {
        const e = makeEnv();
        await wait(20);
        const paired = e.player.tryPair({ id: 'desktopcast:A' });
        await wait(20);
        e.state('connecting', 'A', 'Loft TV', '');
        e.state('connected', 'A', 'Loft TV', '');
        await paired;
        e.pm.active = e.player;
        e.receive('playbackstart', report(Minions, 0));
        e.state('reconnecting', 'A', 'Loft TV', 'lost');
        e.state('connected', 'A', 'Loft TV', '');
        const before = e.events.length;
        e.receive('playbackstop', report(Minions, 5000));
        const after = e.events.slice(before).map((x) => x.name);
        assert.deepStrictEqual(after, ['timeupdate'], 'rejoin keeps playing: ' + after);
        assert.strictEqual(e.player.getPlayerState().NowPlayingItem?.Name, 'Minions');
    },

    // A real stop after playback started is still a stop.
    async realStop() {
        const e = makeEnv();
        await wait(20);
        const paired = e.player.tryPair({ id: 'desktopcast:A' });
        await wait(20);
        e.state('connecting', 'A', 'Loft TV', '');
        e.state('connected', 'A', 'Loft TV', '');
        await paired;
        e.receive('playbackstart', report(Minions, 0));
        e.receive('playbackstop', report(Minions, 9000));
        assert.strictEqual(e.events.at(-1).name, 'playbackstop');
        assert.strictEqual(e.player.getPlayerState().NowPlayingItem, undefined, 'nothing playing after a stop');
    },

    // The answer to Identify was missed: the first progress report with an
    // item starts it.
    async progressWithoutStart() {
        const e = makeEnv({ live: { state: 'connected', deviceId: 'A', deviceName: 'Loft TV' } });
        await wait(20);
        e.receive('playbackprogress', report(Minions, 3000));
        assert(e.names().includes('playbackstart'), e.names());
        e.receive('playbackprogress', report(Minions, 4000));
        assert.strictEqual(e.events.at(-1).name, 'timeupdate');
        assert.strictEqual(e.names().filter((n) => n === 'playbackstart').length, 1);
    },

    // The receiver sent only the item id: the title comes from the server and
    // stays through later reports.
    async itemWithoutDetails() {
        const e = makeEnv({ live: { state: 'connected', deviceId: 'A', deviceName: 'Loft TV' } });
        await wait(20);
        e.receive('playbackstop', report(Minions, 1000, false));
        assert(e.names().includes('playbackstart'));
        await wait(5);
        assert.deepStrictEqual(e.itemRequests, ['item1']);
        assert.strictEqual(e.events.at(-1).name, 'statechange', 'title update announced');
        assert.strictEqual(e.events.at(-1).state.NowPlayingItem.Name, 'Minions');
        e.receive('playbackprogress', report(Minions, 2000, false));
        const nowPlaying = e.player.getPlayerState().NowPlayingItem;
        assert.strictEqual(nowPlaying.Name, 'Minions');
        assert.strictEqual(nowPlaying.ImageTags?.Primary, 'p1');
        assert.strictEqual(e.player.audioTracks().length, 2);
        assert.deepStrictEqual(e.itemRequests, ['item1'], 'fetched once');
    },

    // The TV stops by itself at 6:19: offer to start again from 6:09 with
    // the same version and tracks.
    async resumeAfterReceiverStop() {
        const e = await playing();
        e.receive('playbackstop', report(Minions, 379 * Second));
        assert.strictEqual(e.events.at(-1).name, 'playbackstop', 'still reported as a stop');
        assert.strictEqual(e.asked.length, 1, 'asked once');
        const text = e.asked[0].opts.text;
        assert(text.includes('Minions') && text.includes('Loft TV') && text.includes('6:19') && text.includes('6:09'), text);
        assert.strictEqual(e.asked[0].opts.confirmText, 'Resume');
        e.asked[0].resolve();
        await wait(10);
        const sent = playNows(e);
        assert.strictEqual(sent.length, 1, 'PlayNow sent');
        const o = sent[0].options;
        assert.strictEqual(o.startPositionTicks, 369 * Second);
        assert.deepStrictEqual(o.items.map((i) => i.Id), ['item1']);
        assert.strictEqual(o.mediaSourceId, 'ms1');
        assert.strictEqual(o.audioStreamIndex, 1);
        assert.strictEqual(o.subtitleStreamIndex, 3);
    },

    // Close: nothing is sent.
    async resumeDeclined() {
        const e = await playing();
        e.receive('playbackstop', report(Minions, 379 * Second));
        e.asked[0].reject();
        await wait(10);
        assert.strictEqual(playNows(e).length, 0);
    },

    // Desktop's own Stop (the stop button, theme music, switching player) is
    // not offered back.
    async noOfferAfterDesktopStop() {
        const e = await playing();
        e.player.stop();
        e.receive('playbackstop', report(Minions, 379 * Second));
        assert.strictEqual(e.asked.length, 0);
    },

    // Not at the start (a failed conversion: a retry fails the same way) and
    // not near the end (it finished).
    async noOfferNearStartOrEnd() {
        const e = await playing();
        e.receive('playbackstop', report(Minions, 20 * Second));
        e.receive('playbackstart', report(Minions, 0));
        e.receive('playbackstop', report(Minions, Minions.RunTimeTicks - 60 * Second));
        assert.strictEqual(e.asked.length, 0);
    },

    // The TV moved on to something else while the question was open.
    async noResumeWhenSomethingElsePlays() {
        const e = await playing();
        e.receive('playbackstop', report(Minions, 379 * Second));
        e.receive('playbackstart', report(Minions, 0));
        e.asked[0].resolve();
        await wait(10);
        assert.strictEqual(playNows(e).length, 0);
    },

    // The session ended while the question was open.
    async noResumeAfterSessionEnds() {
        const e = await playing();
        e.receive('playbackstop', report(Minions, 379 * Second));
        e.state('idle', 'A', 'Loft TV', '');
        e.asked[0].resolve();
        await wait(10);
        assert.strictEqual(playNows(e).length, 0);
    },

    // Playing in Desktop, then switched to the TV: Jellyfin Web's video OSD
    // stays open and draws its timeline from this player. On 'playbackstart'
    // it reads the state (PlaybackRate included, for "Ends at"); on
    // 'timeupdate' it calls playbackManager.duration, currentTime,
    // playbackStartTime and getPlaybackRate, which call the player's own
    // methods for a remote player. Without playbackStartTime() every update
    // threw and the timeline stayed at 0 with "Ends at Invalid Date".
    async videoOsdTimeline() {
        const e = await playing();
        const endsAt = (runTime, position, rate) =>
            new Date(Date.now() + (1 / rate) * ((runTime - position) / 10000));
        const start = e.events.find((x) => x.name === 'playbackstart').state;
        const startRate = start.PlayState.PlaybackRate;
        assert(Number.isFinite(endsAt(start.NowPlayingItem.RunTimeTicks, start.PlayState.PositionTicks, startRate)
            .getTime()), 'Ends at from the playbackstart state is a date (PlaybackRate ' + startRate + ')');

        e.receive('playbackprogress', report(Minions, 90 * Second));
        const p = e.player;
        // playbackManager's remote-player paths, as in Jellyfin Web.
        const duration = p.duration();
        const position = p.currentTime() * 10000;
        assert.strictEqual(typeof p.playbackStartTime, 'function', 'playbackStartTime()');
        p.playbackStartTime();
        const rate = p.getPlaybackRate ? p.getPlaybackRate() : null;
        assert.strictEqual(duration, Minions.RunTimeTicks);
        assert.strictEqual(position, 90 * Second);
        assert.strictEqual(rate, 1);
        assert(Number.isFinite(endsAt(duration, position, rate).getTime()), 'Ends at is a date');
    },

    // The rest of Jellyfin Web's video player screen with a cast session
    // (owner report, 2026-12-12): the subtitle menu, the settings menu, the
    // chapter keys, the speed keys and the seek preview threw before.
    async videoOsdMenus() {
        const e = await playing();
        await wait(10);
        const p = e.player;
        // The receiver reported the title, but chapters and media sources
        // come only from the server: read once.
        assert.deepStrictEqual(e.itemRequests, ['item1'], 'item read from the server once');
        e.receive('playbackprogress', report(Minions, 90 * Second));
        assert.deepStrictEqual(e.itemRequests, ['item1'], 'not again on progress');

        // playbackManager.playerHasSecondarySubtitleSupport (subtitle menu).
        assert.strictEqual(Boolean(p.supports('SecondarySubtitles')), false);
        // playbackManager.currentMediaSource(player).RunTimeTicks (settings menu).
        const source = p.currentMediaSource();
        assert.strictEqual(source.RunTimeTicks, Minions.RunTimeTicks);
        assert.strictEqual(source.Id, 'ms1', 'the receiver\'s media source id');
        // playbackManager.currentItem(player).Chapters (chapter keys and buttons).
        assert.strictEqual(p.currentItem().Chapters.length, 2);
        assert.strictEqual(p.currentItem().Name, 'Minions');
        // The player screen's seek preview reads player.streamInfo.mediaSource.Id.
        assert.strictEqual(p.streamInfo.mediaSource.Id, 'ms1');
        assert(p.getPlayerState().NowPlayingItem.Trickplay.ms1, 'trickplay info for the seek preview');
        // increasePlaybackRate / decreasePlaybackRate index into this list.
        const rates = p.getSupportedPlaybackRates();
        assert(rates.some((r) => r.id === p.getPlaybackRate()), 'the current rate is in the list');
        assert.strictEqual(p.getSecondarySubtitleStreamIndex(), -1);
        assert.strictEqual(p.isShowingSubtitleOffsetEnabled(), false);
        assert.deepStrictEqual(p.audioTracks().map((t) => t.Index), [1, 2]);
        assert.deepStrictEqual(p.subtitleTracks().map((t) => t.Index), [3]);

        // "Change audio track" and "change subtitle track" commands.
        e.native.sent.length = 0;
        p.changeAudioStream();
        p.changeSubtitleStream();
        await wait(10);
        const sent = e.native.sent.map((m) => [m.command, m.options?.index]);
        assert.deepStrictEqual(sent, [['SetAudioStreamIndex', 2], ['SetSubtitleStreamIndex', -1]]);

        // "Up next" asks near the end of an episode: no answer, no throw.
        await p.nextItem().then(() => assert.fail('no next item known'), () => {});
        await p.movePlaylistItem('x', 1);

        // Nothing playing: no item, but no throw either.
        e.receive('playbackstop', report(Minions, 5390 * Second));
        assert.strictEqual(p.currentItem(), null);
        assert.strictEqual(p.currentMediaSource(), null);
        assert.deepStrictEqual(p.streamInfo.mediaSource, {});
    },

    // Desktop starts the item: Jellyfin Web passes the full item, so the
    // player screen gets chapters (its chapter buttons) and the seek preview
    // at 'playbackstart', without reading the item from the server again.
    async playbackStartHasChapters() {
        const e = await playing();
        await wait(10);
        e.receive('playbackstop', report(Minions, 10 * Second));
        const other = { ...Minions, Id: 'item2', Name: 'Despicable Me' };
        e.native.sent.length = 0;
        e.itemRequests.length = 0;
        await e.player.play({ items: [other], serverId: 's' });
        const sent = e.native.sent.find((m) => m.command === 'PlayNow');
        assert.strictEqual(sent.options.items[0].Id, 'item2');
        assert(!('MediaSources' in sent.options.items[0]) && !('Chapters' in sent.options.items[0]),
            'only a reference goes to the TV');
        e.receive('playbackstart', report(other, 0));
        const start = e.events.filter((x) => x.name === 'playbackstart').at(-1).state;
        assert.strictEqual(start.NowPlayingItem.Chapters?.length, 2, 'chapters at playbackstart');
        assert(start.NowPlayingItem.Trickplay?.ms1, 'trickplay at playbackstart');
        assert.strictEqual(start.PlayState.RepeatMode, 'RepeatNone', 'repeat mode for the settings menu');
        assert.strictEqual(e.player.getRepeatMode(), 'RepeatNone');
        await wait(10);
        assert.deepStrictEqual(e.itemRequests, [], 'no server read');
    },

    // An older Jellyfin Web without confirm(): no question, no error.
    async noConfirmAvailable() {
        const e = await playing({ noConfirm: true });
        e.receive('playbackstop', report(Minions, 379 * Second));
        assert.strictEqual(e.events.at(-1).name, 'playbackstop');
    },
};

(async () => {
    let failed = 0;
    for (const [name, check] of Object.entries(checks)) {
        try {
            await check();
            console.log('PASS ' + name);
        } catch (err) {
            failed++;
            console.log('FAIL ' + name + ': ' + err.message);
        }
        mock.timers.reset();
    }
    await wait(10);
    if (unhandled.length) {
        failed++;
        console.log('FAIL unhandled rejections: ' + unhandled.map(String).join('; '));
    }
    process.exit(failed ? 1 : 0);
})();
