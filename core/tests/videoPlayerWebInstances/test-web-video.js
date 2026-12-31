// Run production JS bridges with a deterministic DOM, including stale callbacks.
const fs = require('node:fs');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const source = fs.readFileSync('core/platform/web/tcVideoPlayer_web.cpp', 'utf8');
assert(!source.includes('_trussc_player_'), 'no shared player globals');
assert(!/emscripten_run_script(?:_int|_string)?\(/.test(source), 'all bridges receive typed arguments');
const videos = [], revoked = [];
const context = vm.createContext({
    Module: {}, console: {log() {}}, Blob, HEAPU8: new Uint8Array(256),
    UTF8ToString: ptr => ptr === 1 ? 'a.mp4' : 'b.mp4',
    FS: {lookupPath() { return {node: {contents: new Uint8Array(4), usedBytes: 4}}; }},
    URL: {createObjectURL: () => 'blob:' + videos.length, revokeObjectURL: url => revoked.push(url)},
    document: {body: {appendChild() {}}, createElement(kind) {
        if (kind === 'video') {
            const video = {style: {}, videoWidth: videos.length ? 1 : 2, videoHeight: 1,
                duration: 10, currentTime: 0, readyState: 2,
                setAttribute() {}, removeAttribute() {},
                load() {}, play() { this.paused = false; }, pause() { this.paused = true; },
                remove() { this.removed = true; }};
            videos.push(video);
            return video;
        }
        let marker;
        return {getContext() { return {
            drawImage(video) { marker = video === videos[0] ? 11 : 22; },
            getImageData(x, y, w, h) { return {data: new Uint8Array(w * h * 4).fill(marker)}; },
        }; }};
    }},
});
const load = source.match(/EM_JS\(int, tcVideoBeginLoad,[^\n]*\{([\s\S]*?)^\}\);/m)[1];
vm.runInContext(`function load(id, pathPtr, pathLength) {${load}}`, context);
function bridge(name, marker) {
    const method = source.split('VideoPlayer::' + name + '(')[1].split('\n}\n')[0];
    const body = marker ? method.slice(method.indexOf(marker)) : method;
    const match = body.match(/EM_ASM(?:_INT|_PTR)?\(\{([\s\S]*?)\n\s*\}, reinterpret_cast/);
    assert(match, name);
    return (id, ...args) => {
        Object.assign(context, {$0: id, $1: args[0], $2: args[1], $3: args[2]});
        return vm.runInContext(`(function(){${match[1]}})()`, context);
    };
}
context.load(1, 1, 1);
context.load(2, 2, 1);
const states = context.Module.tcVideoPlayers;
videos.forEach(video => video.onloadedmetadata());
assert.equal(states.size, 2);
assert(!videos[0].removed);
bridge('playPlatform')(1); bridge('playPlatform')(2);
assert(videos.every(video => !video.paused));
bridge('setVolumePlatform')(1, 0.2); bridge('setVolumePlatform')(2, 0.8);
bridge('setSpeedPlatform')(1, 0.5); bridge('setLoopPlatform')(2, true);
bridge('setPosPlatform')(1, 0.25); bridge('setPosPlatform')(2, 0.75);
assert.equal(videos[0].volume, 0.2); assert.equal(videos[1].volume, 0.8);
assert.equal(videos[0].playbackRate, 0.5); assert.equal(videos[1].loop, true);
assert.equal(bridge('getPosPlatform')(1), 250);
assert.equal(bridge('getPosPlatform')(2), 750);
const copy = bridge('updatePlatform', '// Get pixel data from JavaScript');
assert.equal(copy(1, 2, 1, 0), 1);
assert.equal(copy(2, 1, 1, 32), 1);
assert.equal(context.HEAPU8[0], 11); assert.equal(context.HEAPU8[32], 22);
assert.equal(bridge('hasNewFramePlatform')(1), 1);
assert.equal(bridge('hasNewFramePlatform')(1), 0);
assert.equal(bridge('hasNewFramePlatform')(2), 1);
videos[0].onended();
assert.equal(bridge('isFinishedPlatform')(1), 1);
assert.equal(bridge('isFinishedPlatform')(2), 0);
videos[0].error = {code: 3, message: 'first only'};
const lateMetadata = videos[0].onloadedmetadata;
const lateError = videos[0].onerror;
const lateEnded = videos[0].onended;
lateError();
assert.equal(states.get(1).error.code, 3);
assert.equal(states.get(2).error, null);
bridge('stopPlatform')(1);
assert.equal(videos[0].currentTime, 0); assert.equal(videos[1].currentTime, 7.5);
bridge('closePlatform')(1);
bridge('closePlatform')(1); // idempotent and moved-from-safe
lateMetadata(); lateError(); lateEnded();
assert.equal(states.size, 1);
assert.deepEqual(revoked, ['blob:1']);
assert(!videos[1].removed);
assert.equal(copy(2, 1, 1, 64), 1);
bridge('setPosPlatform')(2, 0.5);
assert.equal(videos[1].currentTime, 5);
context.load(3, 1, 1);
lateMetadata(); lateError();
assert.equal(states.get(3).ready, false);
assert.equal(states.get(3).error, null);
bridge('closePlatform')(3);
bridge('closePlatform')(2);
assert.equal(states.size, 0);
assert.equal(revoked.length, 3);
console.log('PASS: independent load, play, controls, seek, pixels, frame flags, errors, close, stale callbacks and reload');
