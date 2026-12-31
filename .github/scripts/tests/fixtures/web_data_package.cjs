// Exercise the production packager loader in browser mode at relocated URLs.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

async function check(page, loader, output) {
    const packageName = path.basename(loader).replace(/-data\.js$/, '.data');
    const bytes = fs.readFileSync(path.join(output, packageName));
    const files = new Map();
    const dependencies = new Set();
    let fetched;
    let complete;
    const ready = new Promise(resolve => { complete = resolve; });
    const Module = {
        FS_createPath() {},
        FS_createDataFile(name, unused, data) { files.set(name, Buffer.from(data)); },
        addRunDependency(name) { dependencies.add(name); },
        removeRunDependency(name) {
            assert(dependencies.delete(name));
            if (name === 'datafile_' + packageName) complete();
        },
    };
    const context = vm.createContext({
        Module, console,
        window: {location: new URL(page), encodeURIComponent},
        fetch: async name => {
            fetched = new URL(name, page);
            assert.equal(fetched.href, new URL(packageName, page).href);
            let sent = false;
            return {
                ok: true, headers: {get: () => String(bytes.length)},
                body: {getReader: () => ({read: async () => {
                    if (sent) return {done: true};
                    sent = true;
                    return {done: false, value: new Uint8Array(bytes)};
                }})},
            };
        },
    });
    vm.runInContext(fs.readFileSync(loader, 'utf8'), context);
    await ready;
    assert.equal(dependencies.size, 0);
    assert(fetched);
    function compare(directory) {
        for (const entry of fs.readdirSync(directory, {withFileTypes: true})) {
            const local = path.join(directory, entry.name);
            if (entry.isDirectory()) compare(local);
            else {
                const mounted = '/data/' + path.relative(path.join(output, 'data'), local).split(path.sep).join('/');
                assert.deepEqual(files.get(mounted), fs.readFileSync(local), mounted);
                files.delete(mounted);
            }
        }
    }
    compare(path.join(output, 'data'));
    assert.equal(files.size, 0);
    assert.deepEqual(Object.keys(Module.preloadResults), [packageName]);
    console.log('PASS relocated package:', page);
}

let finished = false;
process.on('beforeExit', () => {
    if (!finished) {
        console.error('Package loading did not complete');
        process.exitCode = 1;
    }
});
(async () => {
    for (const page of ['https://example.invalid/renamed/index.html',
                        'https://example.invalid/exhibit/nested/renamed/index.html']) {
        await check(page, process.argv[2], process.argv[3]);
    }
    finished = true;
})().catch(error => { console.error(error); process.exitCode = 1; });
