// Run via .github/scripts/tests/test_web_shell_webgpu.py (repository root cwd).
// Exercise the real shell script with a minimal DOM, without a browser/GPU.
const fs = require('node:fs');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const template = fs.readFileSync('core/platform/web/shell.html', 'utf8');
const backend = fs.readFileSync('core/include/tc/app/backend/tc_app.h', 'utf8');
const callback = backend.slice(backend.indexOf('_SOKOL_PRIVATE void _sapp_tc_wgpu_request_adapter_cb('));
const notification = callback.match(/EM_ASM\(\{([\s\S]*?)\}\);/)[1];

function load(requiresWebGPU, hasGPU, html = template) {
    const script = html.match(/<script>([\s\S]*?)<\/script>/)[1];
    const hidden = new Set();
    const status = {textContent: ''};
    const spinner = {style: {}};
    const loading = {classList: {add: c => hidden.add(c), remove: c => hidden.delete(c)},
        querySelector: () => spinner};
    const canvas = {addEventListener() {}, focus() {}};
    const listeners = {};
    let adapterRequests = 0;
    const context = {navigator: hasGPU ? {gpu: {requestAdapter() { ++adapterRequests; }}} : {},
        document: {getElementById: id => ({status, loading, canvas})[id],
                   addEventListener() {}, removeEventListener() {}},
        console: {log() {}, error() {}}, Event: class {constructor(type) { this.type = type; }},
        window: {addEventListener: (type, fn) => { listeners[type] = fn; },
            dispatchEvent: event => listeners[event.type]?.(event)}};
    vm.createContext(context);
    vm.runInContext(script.replace('@TC_WEB_REQUIRES_WEBGPU@', String(requiresWebGPU)), context);
    return {context, status, spinner, hidden, requests: () => adapterRequests};
}

function assertMessage(page) {
    assert.match(page.status.textContent, /This app needs WebGPU/);
    for (const browser of ['Chrome', 'Edge', 'Firefox', 'Safari'])
        assert.ok(page.status.textContent.includes(browser));
    assert.equal(page.hidden.has('hidden'), false);
    assert.equal(page.spinner.style.display, 'none');
}

// Missing navigator.gpu: visible before preInit, runtime is prevented from starting.
let page = load(true, false);
assertMessage(page);
assert.throws(() => page.context.Module.preInit(), /This app needs WebGPU/);
page.context.Module.monitorRunDependencies(0);
page.context.window.onerror('abort');
assertMessage(page);
assert.equal(page.requests(), 0);

// Available WebGPU: no probe, normal dependency completion hides loading.
page = load(true, true);
page.context.Module.preInit();
assert.equal(page.status.textContent, 'Loading...');
page.context.Module.monitorRunDependencies(0);
assert.equal(page.hidden.has('hidden'), true);
assert.equal(page.requests(), 0);

// Execute the actual adapter callback's notification after loading was hidden.
vm.runInContext(notification, page.context);
assertMessage(page);
page.context.Module.setStatus('');
page.context.window.onerror('WGPU_REQUEST_ADAPTER_STATUS_UNAVAILABLE');
assertMessage(page);

// WebGL2 ignores WebGPU absence and even a stray notification.
for (const hasGPU of [false, true]) {
    page = load(false, hasGPU);
    page.context.Module.preInit();
    vm.runInContext(notification, page.context);
    assert.equal(page.status.textContent, 'Loading...');
    page.context.Module.monitorRunDependencies(0);
    assert.equal(page.hidden.has('hidden'), true);
    page.context.window.onerror('unrelated failure');
    assert.equal(page.status.textContent, 'Error: See console for details');
    assert.equal(page.hidden.has('hidden'), true);
    assert.equal(page.requests(), 0);
}
// Optionally exercise real CMake/Emscripten output: WGPU page, then GLES3 page.
if (process.argv.length > 2) {
    assert.equal(process.argv.length, 4);
    for (const [index, filename] of process.argv.slice(2).entries()) {
        const html = fs.readFileSync(filename, 'utf8');
        assert.ok(!html.includes('@TC_WEB_REQUIRES_WEBGPU@'));
        page = load(undefined, false, html);
        if (index === 0) assertMessage(page);
        else {
            page.context.Module.preInit();
            vm.runInContext(notification, page.context);
            assert.equal(page.status.textContent, 'Loading...');
        }
    }
}
console.log('PASS: WebGPU shell messages, persistent errors, normal startup, and WebGL2 isolation');
