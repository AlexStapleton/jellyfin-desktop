// Checks native/desktopCastPlayer.js against a stubbed native cast component
// and a stubbed Jellyfin Web. Run: node tests/js/test_cast_player.js <player.js>
//
// Covers joining a receiver that is already playing (after an app restart, a
// page reload or a lost connection). The Jellyfin receiver answers Identify
// with a 'playbackstop' message that carries the current item; read as a real
// stop, Jellyfin Web showed no title and gave no control.
'use strict';
const fs = require('fs');
const assert = require('assert');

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
    MediaSources: [{ MediaStreams: [{ Type: 'Audio', Index: 1 }] }],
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
        PlayState: { PositionTicks: positionTicks, IsPaused: false, VolumeLevel: 70, IsMuted: false },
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
        serverAddress: () => 'http://server', serverInfo: () => ({}), getCurrentUserId: () => 'u',
        deviceId: () => 'd', accessToken: () => 't', serverId: () => 's', serverVersion: () => '10',
        getUser: () => Promise.resolve({ Configuration: { CastReceiverId: 'ABCDEF01' } }),
        getItem: (userId, id) => { itemRequests.push(id); return Promise.resolve(id === Minions.Id ? Minions : null); },
    };
    const connections = { currentApiClient: () => apiClient, getApiClient: () => apiClient };
    const events = [];
    const player = new Player({
        events: { trigger: (o, name, args) => events.push({ name, state: args?.[0] }), on() {} },
        playbackManager: pm, appSettings: { get: () => '', maxChromecastBitrate: () => 0 },
        globalize: { translate: (k) => k }, toast: () => {}, ServerConnections: connections,
    });
    return {
        native, pm, player, events, itemRequests,
        state: (...a) => native.sessionStateChanged.emit(...a),
        receive: (type, data) => native.messageReceived.emit(JSON.stringify({ type, data })),
        names: () => events.map((e) => e.name),
    };
}

const wait = (ms) => new Promise((r) => setTimeout(r, ms));
const identified = (e) => e.native.sent.some((m) => m.command === 'Identify');

const checks = {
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
        assert.strictEqual(e.player.audioTracks().length, 1, 'streams known, so controls work');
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
        assert.strictEqual(e.player.audioTracks().length, 1);
        assert.deepStrictEqual(e.itemRequests, ['item1'], 'fetched once');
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
    }
    await wait(10);
    if (unhandled.length) {
        failed++;
        console.log('FAIL unhandled rejections: ' + unhandled.map(String).join('; '));
    }
    process.exit(failed ? 1 : 0);
})();
