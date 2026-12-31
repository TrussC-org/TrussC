const fs = require('fs');
const vm = require('vm');
const assert = require('assert');
const source = fs.readFileSync(require('path').resolve(__dirname, '../../include/tc/graphics/tcBoundedFontFetch.cpp'), 'utf8');
function body(name) {
    const start = source.indexOf('EM_JS(void, ' + name);
    const open = source.indexOf('{', start);
    const end = source.indexOf('\n});', open);
    return source.slice(open + 1, end);
}
const events = [];
let requestFetch;
const ctx = { Module: {}, HEAPU8: new Uint8Array(4096), AbortController,
    setTimeout, clearTimeout, UTF8ToString: x => x,
    _malloc: () => 64, _free: () => {},
    getWasmTableEntry: () => (request, buffer, size, status) => events.push({request, buffer, size, status}),
    fetch: (...args) => requestFetch(...args),
};
vm.createContext(ctx);
vm.runInContext('function start(url, request, timeout, limit, done) {' + body('startFontStream') + '}\nfunction cancel(request) {' + body('cancelFontStream') + '}', ctx);
async function flush() { for (let i = 0; i < 15; ++i) await new Promise(resolve => setImmediate(resolve)); }
async function test(name, response, expected) {
    requestFetch = async () => response;
    const index = events.length;
    ctx.start('/fixture', index + 1, 1000, 4, 0);
    await flush();
    assert.equal(events.length, index + 1, name + ' exactly one completion');
    const event = events[index];
    assert.equal(event.status, expected, name + ' status');
    assert.equal(ctx.Module.tcFontStreams.size, 0, name + ' releases registry');
    if (expected < 200 || expected >= 300) assert.equal(event.size, 0, name + ' discards payload');
    console.log('PASS', name);
}
(async () => {
    await test('success at bound', new Response(new Uint8Array([1, 2, 3, 4])), 200);
    await test('read failure after HTTP success', new Response(new ReadableStream({start(controller) {controller.error(new Error('read failed'));}})), 0);
    await test('missing response body', new Response(null), 0);
    await test('404', new Response('missing', {status: 404}), 404);
    await test('content length over bound', new Response('abcde', {headers: {'Content-Length': '5'}}), -1);
    await test('stream over bound', new Response(new Uint8Array([1, 2, 3, 4, 5])), -1);
    await test('second rejected stream still completes once', new Response(new Uint8Array([1, 2, 3, 4, 5])), -1);
    let resolve;
    requestFetch = () => new Promise(r => {resolve = r;});
    const before = events.length;
    ctx.start('/late', 99, 1000, 4, 0);
    ctx.cancel(99);
    resolve(new Response(new Uint8Array([1, 2])));
    await flush();
    assert.equal(events.length, before, 'no callback after cancellation');
    assert.equal(ctx.Module.tcFontStreams.size, 0);
    console.log('PASS late response after cancellation');
})().catch(error => {console.error(error); process.exitCode = 1;});
