// Checks what getDeviceProfile() in native/nativeshell.js sends for the
// "force transcode" settings: the video range conditions, and the codecs the
// server may convert to. Run:
//   node tests/js/test_device_profile.js <nativeshell.js>
//
// The server lets the first matching codec profile set the range to convert to.
// With both HDR and Dolby Vision forced, only the SDR condition may be sent:
// a "not Dolby Vision" condition before it would let the server keep HDR.
'use strict';
const fs = require('fs');
const assert = require('assert');

// Git may check the file out with CRLF line ends on Windows.
const src = fs.readFileSync(process.argv[2], 'utf8').replace(/\r\n/g, '\n');
const start = src.indexOf('function getDeviceProfile()');
const end = src.indexOf('\n}\n', start);
assert(start >= 0 && end > start, 'getDeviceProfile() not found');
const build = new Function('jmpInfo', src.slice(start, end + 2) + '\nreturn getDeviceProfile();');

function rangeConditions(video) {
    const profile = build({ settings: { video, audio: { channels: '2.0' } } });
    return profile.CodecProfiles.flatMap((p) => p.Conditions)
        .filter((c) => c.Property === 'VideoRangeType')
        .map((c) => `${c.Condition} ${c.Value}`);
}

assert.deepStrictEqual(rangeConditions({}), []);
assert.deepStrictEqual(rangeConditions({ force_transcode_dovi: true }), ['NotEquals DOVI']);
assert.deepStrictEqual(rangeConditions({ force_transcode_hdr: true }), ['Equals SDR']);
assert.deepStrictEqual(rangeConditions({ force_transcode_dovi: true, force_transcode_hdr: true }), ['Equals SDR']);

// HEVC is blocked with a "width equals 0" condition, which the server would also
// apply to its own HEVC output: it then ignores the 4K limit and does not scale.
// So HEVC may not be a target while it is forced to be converted.
function videoTargets(video) {
    const profile = build({ settings: { video, audio: { channels: '2.0' } } });
    return profile.TranscodingProfiles.find((p) => p.Type === 'Video').VideoCodec.split(',');
}
const hasHevc = (video) => videoTargets(video).some((c) => c === 'hevc' || c === 'h265');

assert.strictEqual(hasHevc({}), false);
assert.strictEqual(hasHevc({ allow_transcode_to_hevc: true }), true);
assert.strictEqual(videoTargets({ allow_transcode_to_hevc: true, prefer_transcode_to_h265: true })[0], 'h265');
for (const prefer of [false, true]) {
    const forced = { force_transcode_hevc: true, allow_transcode_to_hevc: true, prefer_transcode_to_h265: prefer };
    assert.strictEqual(hasHevc(forced), false, 'HEVC is both blocked and a target');
    assert.strictEqual(videoTargets(forced)[0], 'h264');
}
console.log('device profile: all checks passed');
