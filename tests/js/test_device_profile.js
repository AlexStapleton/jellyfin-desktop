// Checks the video range conditions getDeviceProfile() in native/nativeshell.js
// sends for the "force transcode" settings. Run:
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
console.log('device profile: all checks passed');
