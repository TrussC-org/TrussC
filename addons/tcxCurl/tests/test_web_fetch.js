// Execute the production EM_JS functions against real byte streams, no network.
const fs = require('fs');
const path = require('path');
const assert = require('assert');
const source = fs.readFileSync(path.join(__dirname, '../src/tcxCurl_web.cpp'), 'utf8');
function extract(name, args) {
    const marker = `EM_JS(`;
    const start = source.indexOf(name + ',');
    assert(start > source.indexOf(marker));
    const body = source.slice(source.indexOf(' {\n', start) + 3).split('\n});')[0];
    return new Function(...args, body);
}
// C++ option admission remains outside EM_JS. Guard its contract here; the
// browser loopback suite exercises both call sites and counts Logger warnings.
const optionPolicy = source.split('bool unsupportedWebOptions(')[1].split('} // namespace')[0];
assert(optionPolicy.includes('const bool rejected = customCa || !follow;'));
assert(optionPolicy.includes('if (verbose) warning = "verbose mode has no effect on Web";'));
assert(!optionPolicy.includes('response.error += " verbose'));
assert.strictEqual((optionPolicy.match(/trussc::logWarning/g) || []).length, 1);
assert(optionPolicy.includes('return rejected;'));
assert.strictEqual((source.match(/if \(unsupportedWebOptions\(!tlsCaPem_\.empty\(\), verbose_, followRedirects_, response\)\) return response;/g) || []).length, 2);
const start = extract('startWebRequest', ['options', 'state', 'timeout', 'limit']);
const active = extract('webWaitActive', []);
const done = extract('webRequestDone', ['state']);
const take = extract('takeWebResponse', ['state', 'result']);
global.Module = {};
global.Asyncify = {currData: null, state: 0};
global.UTF8ToString = value => value;
global.lengthBytesUTF8 = value => Buffer.byteLength(value);
global.HEAPU8 = new Uint8Array(400000);
global.HEAPU32 = new Uint32Array(HEAPU8.buffer);
let allocated = 0, freed = 0, aborted = false, received;
const NativeAbortController = global.AbortController;
global.AbortController = class extends NativeAbortController {
    abort() { aborted = true; super.abort(); }
};
global._malloc = size => { allocated += size; return 32; };
global._free = () => { ++freed; };
async function run({size = 18, status = 200, limit = 131072, chunkSize = 8192,
                    timeout = 0, fail = false, stall = false, metadata = false, file = false, missingFile = false} = {}) {
    allocated = freed = 0; aborted = false;
    global.FS = {readFile: name => {
        assert.strictEqual(name, '/data/test.bin');
        if (missingFile) throw new Error('missing file');
        return new Uint8Array([0, 255]);
    }};
    global.fetch = async (url, options) => {
        received = options;
        options.signal.addEventListener('abort', () => { aborted = true; });
        if (fail) throw new TypeError('network');
        if (stall) return new Promise((resolve, reject) => options.signal.addEventListener('abort', () => reject(new Error())));
        let sent = 0;
        return {status, headers: new Headers(metadata ? {'X-Test': 'x'.repeat(65537)} : {'X-Test': 'visible'}),
            body: new ReadableStream({pull(controller) {
                if (sent === size) { controller.close(); return; }
                const count = Math.min(size - sent, chunkSize);
                // Short views of large arrays must not be retained per chunk.
                const data = new Uint8Array(16384);
                data.fill(97); controller.enqueue(data.subarray(0, count)); sent += count;
            }})};
    };
    start(JSON.stringify({url: 'http://loopback/200', method: 'PATCH', headers: [['X-Test', 'yes']],
        body: [0, 255], contentType: 'application/octet-stream', ...(file ? {file: '/data/test.bin'} : {})}), 7, timeout, limit);
    for (let turns = 0; !done(7); ++turns) {
        assert(turns < 10000, 'completion watchdog');
        await new Promise(resolve => setTimeout(resolve, 1));
    }
    take(7, 0);
    assert.strictEqual(Module.tcCurlRequests.size, 0);
    assert(aborted, 'all paths abort/release transport');
    return Array.from(HEAPU32.subarray(0, 4));
}
(async () => {
    assert(!active()); Asyncify.currData = {}; assert(active());
    Asyncify.currData = null; Asyncify.state = 1; assert(active()); Asyncify.state = 0;
    let result = await run({});
    assert.deepStrictEqual(result, [200, 32, 18, 0]);
    assert.deepStrictEqual(Array.from(received.body), [0, 255]);
    assert.strictEqual(received.method, 'PATCH');
    assert.strictEqual(received.headers.get('X-Test'), 'yes');
    assert.strictEqual((await run({status: 404}))[0], 404);
    assert.strictEqual((await run({limit: -2147483648}))[2], 18, 'size_t i32 import is unsigned');
    assert.strictEqual((await run({size: 131072}))[2], 131072);
    assert.deepStrictEqual(await run({size: 131073}), [0, 0, 0, 2]);
    assert.strictEqual(allocated, 0, 'over-limit response never allocates final body');
    assert.strictEqual((await run({size: 10000, chunkSize: 1}))[2], 10000);
    assert.deepStrictEqual(await run({metadata: true}), [0, 0, 0, 3]);
    assert.deepStrictEqual(await run({fail: true}), [0, 0, 0, 1]);
    assert.deepStrictEqual(await run({stall: true, timeout: 1}), [0, 0, 0, 4]);
    await run({file: true});
    const upload = received.body.get('file');
    assert.strictEqual(upload.name, 'test.bin');
    assert.deepStrictEqual(Array.from(new Uint8Array(await upload.arrayBuffer())), [0, 255]);
    assert.deepStrictEqual(await run({file: true, missingFile: true}), [0, 0, 0, 5]);
    global._malloc = () => 0;
    assert.deepStrictEqual(await run({}), [0, 0, 0, 6]);
    console.log('tcxCurl Web fetch PASS');
})().catch(error => { console.error(error); process.exitCode = 1; });
