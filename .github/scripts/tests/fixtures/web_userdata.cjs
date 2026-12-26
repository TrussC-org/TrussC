// Deterministic tests of the shipped preRun code. No browser, clock waits or packages.
const { test } = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const upstream = fs.readFileSync(__dirname + '/emscripten_idbfs.js', 'utf8');
const DIR = 0x4000, FILE = 0x8000, LINK = 0xa000;

function fixture({ name = 'probe', records = new Map(), blocked = false, openError = null, preRun = [] } = {}) {
    const root = '/userdata/' + Buffer.from(name).toString('hex');
    const jobs = [], timers = new Map(), warnings = [], dependencies = new Set();
    const documentEvents = {}, windowEvents = {}, nodes = new Map();
    let serial = 0, syncRequests = 0, mounted, saves = [], inFlight = null;
    const modeIs = kind => mode => (mode & 0xf000) === kind;
    const baseNodeOps = {
        setattr(node, attrs) { Object.assign(node, attrs); },
        mknod(parent, name, mode) { return makeNode(parent.path + '/' + name, mode); },
        symlink(parent, name, link) { const node = makeNode(parent.path + '/' + name, LINK); node.link = link; return node; },
        unlink(parent, name) { nodes.delete(parent.path + '/' + name); },
        rmdir(parent, name) { nodes.delete(parent.path + '/' + name); },
        rename(node, parent, name) { nodes.delete(node.path); node.path = parent.path + '/' + name; nodes.set(node.path, node); }
    };
    const baseStreamOps = {
        write(stream, contents) { stream.node.contents = contents; return contents.length; },
        allocate() {}, msync() {}
    };
    function makeNode(path, mode) {
        const node = { path, mode, node_ops: baseNodeOps, stream_ops: baseStreamOps };
        nodes.set(path, node);
        return node;
    }
    const FS = {
        isDir: modeIs(DIR), isFile: modeIs(FILE), isLink: modeIs(LINK),
        mkdirTree(path, mode = DIR) {
            if (!nodes.has(path)) {
                const parent = nodes.get(path.slice(0, path.lastIndexOf('/')));
                if (parent) return FS.mkdir(path);
                makeNode(path, mode);
            }
        },
        writeFile(path, contents) {
            assert(contents instanceof Uint8Array, 'production must normalize file bytes');
            const split = path.lastIndexOf('/'), parent = nodes.get(path.slice(0, split));
            const node = parent.node_ops.mknod(parent, path.slice(split + 1), FILE);
            node.stream_ops.write({ node }, contents);
        },
        symlink(link, path) {
            const split = path.lastIndexOf('/'), parent = nodes.get(path.slice(0, split));
            parent.node_ops.symlink(parent, path.slice(split + 1), link);
        },
        chmod(path, mode) { nodes.get(path).mode = mode; },
        utime(path, atime, mtime) { nodes.get(path).mtime = mtime; },
        mkdir(path) {
            const split = path.lastIndexOf('/');
            const parent = nodes.get(path.slice(0, split));
            return parent.node_ops.mknod(parent, path.slice(split + 1), DIR);
        },
        lstat(path) { if (!nodes.has(path)) throw { errno: 44 }; return nodes.get(path); },
        mount(type, opts, path) {
            const mount = { type, opts, mountpoint: path };
            mount.node = type.mount(mount); mounted = mount;
        },
        unmount(path) { for (const key of nodes.keys()) if (key === path || key.startsWith(path + '/')) nodes.delete(key); },
        syncfs(populate, callback) {
            ++syncRequests;
            mounted.type.syncfs(mounted, populate, error => { --syncRequests; callback(error); });
        }
    };
    const MEMFS = { mount: mount => makeNode(mount.mountpoint, DIR) };
    const db = { transaction() {
        let index = 0;
        const entries = [...records].sort(([a], [b]) => a.localeCompare(b));
        const tx = {
            aborted: false, error: null,
            abort() { this.aborted = true; jobs.push(() => tx.onabort?.({ preventDefault() {} })); },
            objectStore() { return { openCursor() {
                const request = {};
                function advance() {
                    if (tx.aborted) return;
                    if (index === entries.length) {
                        request.onsuccess({ target: { result: null } });
                        jobs.push(() => { if (!tx.aborted) tx.oncomplete(); });
                        return;
                    }
                    const [primaryKey, value] = entries[index++];
                    request.onsuccess({ target: { result: { primaryKey, value, continue() { jobs.push(advance); } } } });
                }
                jobs.push(advance);
                return request;
            } }; }
        };
        return tx;
    } };
    const upstreamIDBFS = vm.runInNewContext(upstream + '\nIDBFS;', { FS, MEMFS });
    const IDBFS = {
        storeLocalEntry: upstreamIDBFS.storeLocalEntry,
        DB_STORE_NAME: 'FILE_DATA', mount: MEMFS.mount,
        getDB(name, callback) { jobs.push(() => callback(openError, db)); },
        getLocalSet(mount, callback) { callback(null, { entries: {} }); },
        getRemoteSet(mount, callback) { callback(null, { entries: Object.fromEntries(records) }); },
        reconcile(local, remote, callback) {
            saves.push([...nodes].filter(([path]) => path.startsWith(root + '/')));
            inFlight = callback;
        }
    };
    const Module = { preRun }, document = { visibilityState: 'visible', addEventListener(name, callback) { documentEvents[name] = callback; } };
    const context = {
        Module, FS, MEMFS, IDBFS, Date, Uint8Array, ArrayBuffer, DataView, Number,
        console: { warn(...args) { warnings.push(args); } }, document,
        window: { addEventListener(name, callback) { windowEvents[name] = callback; } },
        addRunDependency(name) { dependencies.add(name); },
        removeRunDependency(name) { assert(dependencies.delete(name)); },
        setTimeout(callback, ms) { timers.set(++serial, { callback, ms }); return serial; },
        clearTimeout(id) { timers.delete(id); }
    };
    vm.runInNewContext(template.replace('@_TC_WEB_APP_ID@', Buffer.from(name).toString('hex')), context);
    for (const callback of Module.preRun) callback();
    const api = {
        root, nodes, warnings, dependencies, timers, saves, document,
        get syncRequests() { return syncRequests; },
        drain() { while (jobs.length) jobs.shift()(); },
        tick() { assert(jobs.length); jobs.shift()(); },
        fire(ms) { const item = [...timers].find(([, value]) => value.ms === ms); assert(item, 'scheduled timer'); timers.delete(item[0]); item[1].callback(); },
        write(name = 'counter.txt') {
            const parent = nodes.get(root);
            const node = nodes.get(root + '/' + name) || parent.node_ops.mknod(parent, name, FILE);
            node.stream_ops.write({ node }, new Uint8Array([42]));
        },
        complete(error = null) { assert(inFlight); const callback = inFlight; inFlight = null; callback(error); },
        hidden() { document.visibilityState = 'hidden'; documentEvents.visibilitychange?.(); },
        pagehide() { windowEvents.pagehide?.(); },
        restored(path) { return nodes.has(root + '/' + path); },
        nodeOps() { return nodes.get(root).node_ops; }
    };
    if (!blocked) api.drain();
    return api;
}
// Produce records through Emscripten's loadLocalEntry, then exercise its
// storeRemoteEntry/loadRemoteEntry structured-clone round trip.
function record(mode = FILE | 0o644, extra = {}) {
    const node = { mode, mtime: new Date(1234), contents: new Int8Array([7]), usedBytes: 1, link: 'target' };
    const FS = {
        lookupPath: () => ({ node }), lstat: () => node,
        isDir: mode => (mode & 0xf000) === DIR,
        isFile: mode => (mode & 0xf000) === FILE,
        isLink: mode => (mode & 0xf000) === LINK
    };
    const MEMFS = { getFileDataAsTypedArray: node => node.contents.subarray(0, node.usedBytes) };
    const idbfs = vm.runInNewContext(upstream + '\nIDBFS;', { FS, MEMFS });
    let entry;
    idbfs.loadLocalEntry('/file', (error, value) => { if (!error) entry = value; });
    // Unsupported modes are deliberately malformed inputs in corruption tests.
    if (!entry) entry = { mode, timestamp: node.mtime };
    Object.assign(entry, extra);
    const store = {
        put(value) { this.value = structuredClone(value); return {}; },
        get() { return this.request = {}; }
    };
    idbfs.storeRemoteEntry(store, '/file', entry, () => {});
    let loaded;
    idbfs.loadRemoteEntry(store, '/file', (error, value) => { assert.ifError(error); loaded = value; });
    store.request.onsuccess({ target: { result: store.value } });
    return loaded;
}

test('restores before releasing startup; initialization never schedules a write', () => {
    const root = '/userdata/70726f6265';
    const h = fixture({ blocked: true, records: new Map([[root + '/counter.txt', record()]]) });
    assert.equal(h.dependencies.size, 1);
    assert(!h.restored('counter.txt'));
    h.drain();
    assert(h.restored('counter.txt'));
    assert.equal(h.dependencies.size, 0);
    assert.equal(h.timers.size, 0);
    assert.equal(h.saves.length, 0);
});

test('batches changes, serializes syncs and saves changes made during a sync', () => {
    const h = fixture();
    h.write(); h.write();
    assert.equal(h.timers.size, 1);
    h.fire(100);
    h.write('second.txt'); h.fire(100);
    assert.equal(h.saves.length, 1);
    h.complete(); h.fire(100);
    assert.equal(h.saves.length, 2);
    h.complete();
    assert.equal(h.timers.size, 0);
});

test('hidden and pagehide flush pending changes immediately', () => {
    const h = fixture();
    h.write(); h.hidden();
    assert.equal(h.saves.length, 1);
    h.complete(); h.write(); h.pagehide();
    assert.equal(h.saves.length, 2);
    h.complete();
    assert.equal(h.timers.size, 0);
});

test('each failed write warns once, retains memory, and retries on next event', () => {
    const h = fixture();
    h.write(); h.pagehide(); h.complete(new Error('quota'));
    assert.equal(h.warnings.length, 1);
    assert(h.restored('counter.txt'));
    assert.equal(h.timers.size, 0);
    h.hidden(); h.complete(new Error('quota'));
    assert.equal(h.warnings.length, 2);
    h.pagehide(); h.complete();
    assert.equal(h.warnings.length, 2);
});

test('tracks creation, truncation, deletion, rename, symlinks and mmap writes', () => {
    const h = fixture(), parent = h.nodes.get(h.root), ops = h.nodeOps();
    for (const mutate of [
        () => ops.mknod(parent, 'a', FILE),
        () => h.nodes.get(h.root + '/a').node_ops.setattr(h.nodes.get(h.root + '/a'), { size: 0 }),
        () => h.nodes.get(h.root + '/a').stream_ops.msync(),
        () => h.nodes.get(h.root + '/a').stream_ops.allocate(),
        () => ops.rename(h.nodes.get(h.root + '/a'), parent, 'b'),
        () => ops.unlink(parent, 'b'),
        () => ops.mknod(parent, 'dir', DIR),
        () => ops.rmdir(parent, 'dir'),
        () => ops.symlink(parent, 'link', 'target')
    ]) {
        mutate(); h.fire(100); h.complete();
    }
    assert.equal(h.saves.length, 9);
});

test('blocked or unavailable storage releases startup with empty memory', () => {
    const blocked = fixture({ blocked: true });
    blocked.fire(15000);
    assert.equal(blocked.dependencies.size, 0);
    assert.equal(blocked.syncRequests, 0);
    assert.equal(blocked.warnings.length, 1);
    blocked.write(); blocked.drain();
    assert(blocked.restored('counter.txt')); // late DB open must not erase app files
    assert.equal(blocked.timers.size, 0);
    const denied = fixture({ openError: new Error('blocked') });
    assert.equal(denied.dependencies.size, 0);
    assert.equal(denied.warnings.length, 1);
});

test('corrupt records discard partial restore, reject traversal, and never write storage', () => {
    const root = '/userdata/70726f6265';
    for (const [path, bad] of [
        [root + '/bad', record(FILE, { timestamp: 'invalid' })],
        [root + '/bad', record(FILE, { contents: {} })],
        [root + '/bad', record(FILE, { contents: new DataView(new ArrayBuffer(2)) })],
        [root + '/bad', record(FILE, { contents: new ArrayBuffer(2) })],
        [root + '/bad', record(FILE, { contents: [1, 2] })],
        [root + '/bad', record(FILE, { timestamp: new Date(NaN) })],
        ['/data/escaped', record()], [root + '/../escaped', record()],
        [root + '/bad', record(0)], [root + '//bad', record()]
    ]) {
        const h = fixture({ records: new Map([[root + '/aaa', record()], [path, bad]]) });
        assert.equal(h.dependencies.size, 0);
        assert.equal(h.warnings.length, 1);
        assert(!h.restored('aaa'));
        assert.equal(h.saves.length, 0);
    }
});

test('stored symlink cannot redirect a child record outside the mount', () => {
    const root = '/userdata/70726f6265';
    const h = fixture({ records: new Map([
        [root + '/link', record(LINK, { link: '/data' })],
        [root + '/link/escape', record()]
    ]) });
    assert.equal(h.warnings.length, 1);
    assert.equal(h.dependencies.size, 0);
});

test('app identities are stable, independent, and do not include the page URL', () => {
    assert.equal(fixture({ name: 'app A' }).root, fixture({ name: 'app A' }).root);
    assert.notEqual(fixture({ name: 'app A' }).root, fixture({ name: 'app B' }).root);
    assert.notEqual(fixture({ name: 'a/b' }).root, fixture({ name: 'a_b' }).root);
});

test('timed-out partial restore cannot overwrite files created by setup', () => {
    const root = '/userdata/70726f6265';
    const h = fixture({ blocked: true, records: new Map([
        [root + '/aaa', record()], [root + '/counter.txt', record()]
    ]) });
    h.tick(); // open database
    h.tick(); // restore first record, with another cursor callback pending
    assert(h.restored('aaa'));
    h.fire(15000);
    h.write(); h.drain();
    assert.equal(h.dependencies.size, 0);
    assert(!h.restored('aaa'));
    assert.deepEqual(h.nodes.get(root + '/counter.txt').contents, new Uint8Array([42]));
    assert.equal(h.warnings.length, 1);
});

test('invalid remote metadata introduced after startup reports a failed save', () => {
    const root = '/userdata/70726f6265', records = new Map();
    const h = fixture({ records });
    records.set(root + '/bad', { timestamp: 'invalid' });
    h.write(); h.fire(100);
    assert.equal(h.warnings.length, 1);
    assert.equal(h.saves.length, 0);
    assert(h.restored('counter.txt'));
});

test('preserves an existing Emscripten preRun function', () => {
    let calls = 0;
    const h = fixture({ preRun: () => ++calls });
    assert.equal(calls, 1);
    assert.equal(h.dependencies.size, 0);
});


test('restores upstream file, directory and symlink records with Date timestamps', () => {
    const root = '/userdata/70726f6265';
    const directory = record(DIR | 0o755), link = record(LINK | 0o777, { link: 'nested/file' });
    assert.deepEqual(Object.keys(directory).sort(), ['mode', 'timestamp']);
    assert.deepEqual(Object.keys(link).sort(), ['link', 'mode', 'timestamp']);
    const body = record();
    assert(body.contents instanceof Int8Array);
    assert(body.timestamp instanceof Date);
    const h = fixture({ records: new Map([
        [root + '/nested', directory], [root + '/nested/file', body], [root + '/shortcut', link]
    ]) });
    assert.equal(h.warnings.length, 0);
    assert.deepEqual([...h.nodes.get(root + '/nested/file').contents], [7]);
    assert.equal(h.nodes.get(root + '/shortcut').link, 'nested/file');
    assert.equal(h.nodes.get(root + '/nested').mode, DIR | 0o755);
    assert.equal(h.nodes.get(root + '/nested/file').mtime.getTime(), 1234);
});

test('typed array bodies preserve exact bytes and view bounds', () => {
    for (const contents of [
        new Int8Array([99, -1, -128, 88]).subarray(1, 3),
        new Uint8Array([99, 255, 128, 88]).subarray(1, 3),
        new Uint8ClampedArray([99, 255, 128, 88]).subarray(1, 3),
        new Uint16Array([1234, 5678]).subarray(1), new Int8Array(0)
    ]) {
        const h = fixture({ records: new Map([
            ['/userdata/70726f6265/body', record(FILE, { contents })]
        ]) });
        assert.equal(h.warnings.length, 0);
        assert.deepEqual([...h.nodes.get(h.root + '/body').contents],
            [...new Uint8Array(contents.buffer, contents.byteOffset, contents.byteLength)]);
    }
});

test('upstream DB opens use fixed version 21 across syncs and page instances', () => {
    const opens = [], jobs = [], db = {};
    const indexedDB = { open(name, version) {
        opens.push({ name, version });
        const request = { result: db };
        jobs.push(() => request.onsuccess());
        return request;
    } };
    for (let page = 0; page < 3; ++page) {
        const idbfs = vm.runInNewContext(upstream + '\nIDBFS;', { indexedDB });
        for (let sync = 0; sync < 3; ++sync) {
            idbfs.getDB('/userdata/70726f6265', (error, result) => {
                assert.ifError(error); assert.equal(result, db);
            });
            while (jobs.length) jobs.shift()();
        }
    }
    assert.deepEqual(opens, Array(3).fill({ name: '/userdata/70726f6265', version: 21 }));
});
