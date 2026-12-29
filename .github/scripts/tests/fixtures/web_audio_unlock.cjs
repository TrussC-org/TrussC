// Exercise the actual shell hook without requiring a browser or audio hardware.
const assert = require('node:assert/strict');
const vm = require('node:vm');
const hook = productionShell.match(/\(function installAudioUnlock\(\) \{[\s\S]*?\n        \}\)\(\);/)[0];

class Events {
    listeners = new Map();
    addEventListener(type, callback, capture = false) {
        // The hook must bubble after the canvas's app input callback.
        assert.equal(capture, false);
        if (!this.listeners.has(type)) this.listeners.set(type, new Set());
        this.listeners.get(type).add(callback);
    }
    removeEventListener(type, callback) { this.listeners.get(type)?.delete(callback); }
    dispatch(type, appCallback) {
        appCallback?.();
        for (const callback of [...(this.listeners.get(type) || [])]) callback();
    }
    count(type) { return this.listeners.get(type)?.size || 0; }
}
function context(state = 'suspended') {
    const result = new Events();
    result.state = state;
    result.running = () => { result.state = 'running'; result.dispatch('statechange'); };
    return result;
}
function fixture() {
    const document = new Events();
    document.getElementById = () => new Events();
    const window = new Events();
    vm.runInNewContext(hook, {document, window});
    let calls = 0;
    function install(devices) {
        window.miniaudio = {devices, device_state: {started: 2}, unlock() { ++calls; }};
    }
    function listening(expected) {
        for (const event of ['keydown', 'pointerdown', 'click', 'touchend'])
            assert.equal(document.count(event), expected);
    }
    return {document, window, install, listening, calls: () => calls};
}
for (const event of ['keydown', 'pointerdown', 'click', 'touchend']) {
    const f = fixture();
    f.document.dispatch(event); // No miniaudio backend yet.
    f.listening(1);
    f.install([]);
    f.document.dispatch(event); // No device yet; retain the listeners.
    assert.equal(f.calls(), 0);
    const audio = context();
    f.window.miniaudio.devices.push(null, {state: 0, webaudio: context()}, {state: 2, webaudio: audio});
    f.document.dispatch(event); // App has now created/started a device.
    assert.equal(f.calls(), 1);
    f.listening(1); // A pending/rejected resume must not disable later attempts.
    f.document.dispatch(event);
    assert.equal(f.calls(), 2);
    assert.equal(audio.count('statechange'), 1);
    audio.running();
    f.listening(0);
    assert.equal(audio.count('statechange'), 0);
    f.document.dispatch(event);
    assert.equal(f.calls(), 2);
}
{
    const f = fixture();
    const audio = context();
    // No backend before the first key. Its app callback starts a device.
    f.document.dispatch('keydown', () => f.install([{state: 2, webaudio: audio}]));
    assert.equal(f.calls(), 1);
    audio.running();
    f.listening(0);
}
{
    const f = fixture();
    const audio = context();
    f.install([{state: 2, webaudio: audio}]);
    f.document.dispatch('pointerdown'); // Touch pointerdown may not activate audio.
    f.listening(1);
    f.document.dispatch('touchend'); // Still able to retry on touch release.
    assert.equal(f.calls(), 2);
    audio.running();
    f.listening(0);
}
{
    const f = fixture();
    f.install([{state: 2, webaudio: context('running')}]);
    f.document.dispatch('keydown');
    assert.equal(f.calls(), 0); // Already running is harmless.
    f.listening(0);
}
{
    const f = fixture();
    const first = context(), second = context();
    f.install([{state: 2, webaudio: first}, {state: 2, webaudio: second}]);
    f.document.dispatch('pointerdown');
    first.running();
    f.listening(1); // Wait for every started context.
    second.running();
    f.listening(0);
    assert.equal(first.count('statechange') + second.count('statechange'), 0);
}
console.log('PASS: Web audio key/pointer unlock, absent devices, retry, and listener cleanup');
