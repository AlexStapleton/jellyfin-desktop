// Checks the media notifications in native/inputPlugin.js against a stubbed
// native player and a stubbed Jellyfin Web. Run:
//   node tests/js/test_input_plugin.js <inputPlugin.js>
//
// The page tells the app about playback (metadata, position, length, rate)
// for MPRIS on Linux. Elsewhere nothing listens to most of it, so only the
// playback state and stop (used for power management) may be sent.
'use strict';
const fs = require('fs');
const assert = require('assert');

const src = fs.readFileSync(process.argv[2], 'utf8');
console.log = () => {};
console.error = (...a) => { throw new Error('console.error: ' + a.join(' ')); };

function signal() {
    const slots = [];
    return {
        connect: (f) => slots.push(f),
        disconnect: (f) => { const i = slots.indexOf(f); if (i >= 0) slots.splice(i, 1); },
        emit: (...a) => slots.slice().forEach((f) => f(...a)),
    };
}

// Jellyfin Web's Events: handlers per object and event name.
function makeEvents() {
    const table = new Map();
    const list = (obj, name) => {
        if (!table.has(obj)) table.set(obj, {});
        const t = table.get(obj);
        return t[name] || (t[name] = []);
    };
    return {
        on: (obj, name, f) => list(obj, name).push(f),
        off: (obj, name, f) => {
            const l = list(obj, name);
            const i = l.indexOf(f);
            if (i >= 0) l.splice(i, 1);
        },
        trigger: (obj, name, args = []) => list(obj, name).slice().forEach((f) => f({ type: name }, ...args)),
        count: () => [...table.values()].reduce((n, t) => n + Object.values(t).reduce((m, l) => m + l.length, 0), 0),
    };
}

const Item = {
    Id: 'item1', Name: 'Minions', Type: 'Movie', MediaType: 'Video', ProductionYear: 2015,
    RunTimeTicks: 54000000000, Overview: 'A long overview the app does not need.',
    MediaSources: [{ Id: 'ms1', MediaStreams: [{ Type: 'Audio', Index: 1 }] }],
    People: [{ Name: 'Someone' }], UserData: { PlaybackPositionTicks: 0 },
};

async function makeEnv(systemMediaControls) {
    const calls = [];
    const recorder = (name) => (...args) => calls.push([name, ...args]);
    const player = { playbackRateChanged: signal() };
    for (const name of ['notifyQueueChange', 'notifyPosition', 'notifySeek', 'notifyRateChange',
                        'notifyPlaybackStop', 'notifyMetadata', 'notifyVolumeChange',
                        'notifyDurationChange', 'notifyShuffleChange', 'notifyRepeatChange',
                        'notifyPlaybackState']) {
        player[name] = recorder(name);
    }
    const api = {
        player,
        input: { hostInput: signal(), volumeChanged: signal(), rateChanged: signal(), positionSeek: signal() },
        system: { hello: () => {} },
    };

    const Events = makeEvents();
    let timeMs = 0;
    let durationTicks = 0;
    let isVideo = true;
    const mediaPlayer = { getVolume: () => 80, getPlaybackRate: () => 1 };
    const playbackManager = {
        _currentPlayer: mediaPlayer,
        isPlayingVideo: (player) => player === mediaPlayer && isVideo,
        _playQueueManager: { getPlaylist: () => [Item], getCurrentPlaylistIndex: () => 0 },
        getPlayerState: () => ({ NowPlayingItem: Item }),
        currentTime: () => timeMs,
        duration: () => durationTicks,
        getQueueShuffleMode: () => 'Sorted',
        getRepeatMode: () => 'RepeatNone',
        seekPercent: () => {},
    };

    global.window = {
        Events,
        apiPromise: Promise.resolve(api),
        jmpInfo: { systemMediaControls, settings: { main: { fullscreen: false } }, settingsUpdate: [] },
    };
    new Function(src)();
    const plugin = new window._inputPlugin({ inputManager: { handleCommand: () => {} }, playbackManager });
    await new Promise((r) => setImmediate(r));

    return {
        calls, api, Events, plugin, playbackManager, mediaPlayer,
        setTime: (ms) => { timeMs = ms; },
        setDuration: (ticks) => { durationTicks = ticks; },
        setVideo: (video) => { isVideo = video; },
        names: () => calls.map((c) => c[0]),
        of: (name) => calls.filter((c) => c[0] === name),
    };
}

// A start, a few seconds of playback, a pause, a seek and a stop.
function playThrough(env) {
    const { Events, playbackManager, mediaPlayer } = env;
    Events.trigger(playbackManager, 'playbackstart', [mediaPlayer]);
    Events.trigger(mediaPlayer, 'playing');
    for (let t = 1; t <= 8; t++) {
        env.setTime(t * 250);
        if (t === 3) env.setDuration(Item.RunTimeTicks);  // mpv reports the length late
        Events.trigger(mediaPlayer, 'timeupdate');
    }
    Events.trigger(mediaPlayer, 'pause');
    env.api.input.positionSeek.emit(60000);
    Events.trigger(mediaPlayer, 'playing');
    Events.trigger(playbackManager, 'playbackstop', [{}]);
    Events.trigger(mediaPlayer, 'playbackstop');
}

const tests = [];
const test = (name, f) => tests.push([name, f]);

test('with MPRIS: metadata carries only the fields MPRIS reads', async () => {
    const env = await makeEnv(true);
    playThrough(env);
    const meta = env.of('notifyMetadata');
    assert.strictEqual(meta.length, 1);
    assert.deepStrictEqual(Object.keys(meta[0][1]).sort(),
        ['Id', 'MediaType', 'Name', 'ProductionYear', 'RunTimeTicks', 'Type']);
});

test('with MPRIS: the length is sent once, as soon as it is known, without a timer', async () => {
    const env = await makeEnv(true);
    const { Events, playbackManager, mediaPlayer } = env;
    Events.trigger(playbackManager, 'playbackstart', [mediaPlayer]);
    Events.trigger(mediaPlayer, 'playing');
    assert.strictEqual(env.of('notifyDurationChange').length, 0, 'no length yet');
    env.setDuration(Item.RunTimeTicks);  // mpv reports the length after playback starts
    env.setTime(250);
    Events.trigger(mediaPlayer, 'timeupdate');
    assert.deepStrictEqual(env.of('notifyDurationChange').map((c) => c[1]), [5400000]);
    playThrough(env);
    assert.strictEqual(env.of('notifyDurationChange').length, 1, 'an unchanged length was sent again');
});

test('with MPRIS: no rate of 0 is sent on pause or seek', async () => {
    const env = await makeEnv(true);
    playThrough(env);
    const rates = env.of('notifyRateChange').map((c) => c[1]);
    assert.ok(rates.length >= 1, 'the rate is reported when playing');
    assert.ok(rates.every((r) => r > 0), 'rates sent: ' + rates.join(', '));
});

test('with MPRIS: state, position and stop are reported', async () => {
    const env = await makeEnv(true);
    playThrough(env);
    const names = new Set(env.names());
    for (const n of ['notifyPlaybackState', 'notifyPosition', 'notifyPlaybackStop', 'notifyVolumeChange', 'notifyQueueChange']) {
        assert.ok(names.has(n), n + ' was not sent');
    }
});

test('without MPRIS: only playback state and stop are sent', async () => {
    const env = await makeEnv(false);
    playThrough(env);
    assert.deepStrictEqual([...new Set(env.names())].sort(), ['notifyPlaybackState', 'notifyPlaybackStop']);
    assert.deepStrictEqual(env.of('notifyPlaybackState').map((c) => c[1]), ['Playing', 'Paused', 'Playing']);
});

test('only video that is playing keeps the screen awake', async () => {
    for (const mpris of [true, false]) {
        const env = await makeEnv(mpris);
        playThrough(env);
        env.setVideo(false);  // then music, in the same player
        playThrough(env);
        assert.deepStrictEqual(env.of('notifyPlaybackState').map((c) => c.slice(1)), [
            ['Playing', true], ['Paused', false], ['Playing', true],
            ['Playing', false], ['Paused', false], ['Playing', false],
        ]);
    }
});

test('destroy removes every handler it added', async () => {
    const env = await makeEnv(true);
    const before = env.Events.count();
    env.Events.trigger(env.playbackManager, 'playbackstart', [env.mediaPlayer]);
    assert.ok(env.Events.count() > before);
    env.plugin.destroy();
    assert.strictEqual(env.Events.count(), 0);
    const n = env.calls.length;
    env.Events.trigger(env.playbackManager, 'playbackstart', [env.mediaPlayer]);
    env.Events.trigger(env.mediaPlayer, 'playing');
    assert.strictEqual(env.calls.length, n, 'handlers still ran after destroy');
});

(async () => {
    let failed = 0;
    for (const [name, f] of tests) {
        try {
            await f();
            process.stdout.write('ok   ' + name + '\n');
        } catch (e) {
            failed++;
            process.stdout.write('FAIL ' + name + '\n     ' + (e && e.message) + '\n');
        }
    }
    process.stdout.write(`${tests.length - failed}/${tests.length} passed\n`);
    process.exit(failed ? 1 : 0);
})();
