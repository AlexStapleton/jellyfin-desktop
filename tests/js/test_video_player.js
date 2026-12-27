// Checks the mpv video player plugin (native/mpvVideoPlayer.js) against a
// stubbed native player, page and Jellyfin Web. Run:
//   node tests/js/test_video_player.js <mpvVideoPlayer.js>
//
// Jellyfin Web keeps the player alive when an episode ends with another one
// queued and autoplay off. The page must then scroll again and show the
// backdrop, not a black screen. And every 'waiting' event needs a 'canplay'
// after it: Jellyfin Web 13 shows its loading spinner in between.
'use strict';
const fs = require('fs');
const assert = require('assert');

const src = fs.readFileSync(process.argv[2], 'utf8');
console.log = () => {};
console.debug = () => {};

function signal() {
    const slots = [];
    return {
        connect: (f) => slots.push(f),
        disconnect: (f) => { const i = slots.indexOf(f); if (i >= 0) slots.splice(i, 1); },
        emit: (...a) => slots.slice().forEach((f) => f(...a)),
    };
}

function classList() {
    const names = new Set();
    return { add: (n) => names.add(n), remove: (n) => names.delete(n), contains: (n) => names.has(n) };
}

const Backdrop = 'http://server/backdrop.jpg';

async function makeEnv() {
    const children = [];
    const body = {
        classList: classList(),
        firstChild: null,
        insertBefore: (e) => { e.parentNode = body; children.push(e); },
        removeChild: (e) => children.splice(children.indexOf(e), 1),
    };
    const pageShown = new Set();
    global.document = {
        body,
        addEventListener: (name, f) => { assert.strictEqual(name, 'viewshow'); pageShown.add(f); },
        removeEventListener: (name, f) => { assert.strictEqual(name, 'viewshow'); pageShown.delete(f); },
        querySelector: (s) => { assert.strictEqual(s, '.videoPlayerContainer'); return children[0] || null; },
        createElement: () => ({ classList: classList(), style: {} }),
    };

    const native = {};
    for (const name of ['playing', 'positionUpdate', 'finished', 'updateDuration', 'error', 'paused',
                        'buffering', 'bufferedRangesUpdated']) {
        native[name] = signal();
    }
    for (const name of ['setVideoRectangle', 'setVolume', 'setPlaybackRate', 'setSubtitleDelay', 'setMuted']) {
        native[name] = () => {};
    }
    let stops = 0;
    native.stop = () => { stops++; };
    native.load = (url, options, stream, audio, subtitle, done) => done();

    global.jmpInfo = { userAgent: 'test', settings: { video: {}, audio: {} } };
    global.window = { api: { player: native }, jmpInfo: global.jmpInfo, jmpPlaybackServerAddress: () => '' };
    new Function(src)();

    const events = [];
    let transparency = 0;
    const player = new window._mpvVideoPlayer({
        events: { trigger: (obj, name) => events.push(name) },
        loading: { show: () => {}, hide: () => {} },
        appRouter: { showVideoOsd: () => {} },
        globalize: {}, appHost: {}, confirm: {},
        appSettings: { get: () => null, set: () => {} },
        dashboard: { default: { setBackdropTransparency: (level) => { transparency = level; } } },
    });
    const play = () => player.play({
        url: 'http://server/video', fullscreen: true, backdropUrl: Backdrop, item: {},
        mediaSource: { MediaStreams: [] },
    });
    return {
        native, player, events, play,
        dialog: () => children[0],
        stops: () => stops,
        transparency: () => transparency,
        showPage: () => [...pageShown].forEach((f) => f()),
        pageListeners: () => pageShown.size,
        scrollLocked: () => body.classList.contains('hide-scroll'),
        // Whether the spinner of Jellyfin Web 13 shows after these events.
        spinner: () => events.lastIndexOf('waiting') > events.lastIndexOf('canplay'),
    };
}

const tests = [];
const test = (name, f) => tests.push([name, f]);

test('the end of an episode unlocks scrolling and brings the backdrop back', async () => {
    const env = await makeEnv();
    await env.play();
    env.native.playing.emit();
    assert.ok(env.scrollLocked(), 'locked while playing');
    assert.strictEqual(env.dialog().style.backgroundImage, '', 'no backdrop over the video');

    env.native.finished.emit();  // the player is kept: a next episode is queued
    assert.ok(!env.scrollLocked(), 'pages stay locked');
    assert.ok(env.dialog().style.backgroundImage.includes(Backdrop), 'the screen stays black');
});

test('the next episode locks scrolling and hides the backdrop again', async () => {
    const env = await makeEnv();
    await env.play();
    env.native.playing.emit();
    env.native.finished.emit();
    await env.play();
    env.native.playing.emit();
    assert.ok(env.scrollLocked());
    assert.strictEqual(env.dialog().style.backgroundImage, '');
});

test('leaving the player screen after the end removes the video layer', async () => {
    const env = await makeEnv();
    await env.play();
    env.native.playing.emit();
    env.native.finished.emit();
    const stops = env.stops();
    env.showPage();
    assert.strictEqual(env.dialog(), undefined, 'the backdrop stays behind every page');
    assert.strictEqual(env.transparency(), 0);
    assert.strictEqual(env.stops(), stops, 'mpv was stopped: it may be playing music by now');
    assert.strictEqual(env.pageListeners(), 0);

    await env.play();  // and the player still works
    env.native.playing.emit();
    assert.ok(env.dialog() && env.scrollLocked());
    assert.strictEqual(env.transparency(), 2);
    assert.strictEqual(env.events.filter((e) => e === 'playing').length, 2, 'player signals connected twice or lost');
});

test('a page shown while a video plays leaves it alone', async () => {
    const env = await makeEnv();
    await env.play();
    env.native.playing.emit();
    env.showPage();
    assert.ok(env.dialog(), 'first video');
    env.native.finished.emit();
    await env.play();  // the next episode
    env.showPage();
    assert.ok(env.dialog(), 'next video');
});

test('stopping for good removes the video layer', async () => {
    const env = await makeEnv();
    await env.play();
    env.native.playing.emit();
    await env.player.stop(true);
    assert.ok(!env.scrollLocked());
    assert.strictEqual(env.dialog(), undefined);
});

for (const [name, act] of [
    ['playing again', (env) => env.native.playing.emit()],
    ['a pause', (env) => env.native.paused.emit()],
    ['a new video', (env) => env.play()],
    ['stopping', (env) => env.player.stop(true)],
]) {
    test('the loading spinner goes away after ' + name, async () => {
        const env = await makeEnv();
        await env.play();
        env.native.playing.emit();
        env.native.buffering.emit(10);
        assert.ok(env.spinner(), 'buffering is reported');
        await act(env);
        assert.ok(!env.spinner(), 'the spinner stays');
    });
}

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
