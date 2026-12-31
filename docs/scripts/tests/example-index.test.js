const assert = require('node:assert/strict');
const { test, after } = require('node:test');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const vm = require('node:vm');
const { createRequire } = require('node:module');

const scripts = path.resolve(__dirname, '..');
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'tc-example-index-'));
after(() => fs.rmSync(tmp, { recursive: true, force: true }));
const project = path.join(tmp, 'examples/test/fixtureExample');
fs.mkdirSync(path.join(project, 'src'), { recursive: true });
fs.writeFileSync(path.join(project, 'addons.make'), '');
const sourceFile = path.join(project, 'src/tcApp.cpp');

// Run the real scanner against a tiny example tree, without changing the repo's examples.
const scanner = { exports: {} };
vm.runInNewContext(fs.readFileSync(path.join(scripts, 'scan-examples.js'), 'utf8'), {
    require: createRequire(path.join(scripts, 'scan-examples.js')),
    __dirname: path.join(tmp, 'docs/scripts'), module: scanner,
});
const funcs = new Set(['toString', 'constructor', 'valueOf', 'hasOwnProperty', 'focused']);
function scan(threshold, source = 'void draw() { toString(); constructor(); focused(); }') {
    fs.writeFileSync(sourceFile, source);
    return scanner.exports.buildReverseIndex({ funcs, types: new Set(), threshold });
}

function emitExamples(buildReverseIndex, { unreadable = false, manual = {} } = {}) {
    const file = path.join(scripts, 'emit-web.js');
    const realRequire = createRequire(file);
    const ref = Object.fromEntries([...funcs].map(name => [name, {
        id: name, name, kind: 'func', signatures: [{ ret: 'void', params: '' }],
    }]));
    const ctx = {
        require: name => name === './scan-examples.js' ? { buildReverseIndex }
            : name === 'child_process' ? { execSync: () => 'fixture' }
            : name === 'fs' ? { ...fs,
                existsSync: f => f.endsWith('api-definition.yaml') ? false : fs.existsSync(f),
                readFileSync: (f, ...args) => {
                    if (f.endsWith('reference-data.json')) return JSON.stringify(ref);
                    if (f.endsWith('extras.json')) return JSON.stringify({ examples_manual: manual, constants: {}, keywords: [] });
                    if (f.endsWith('examples/examples.json')) {
                        if (unreadable) throw new Error('fixture missing');
                        return JSON.stringify({ examples: { test: { items: [
                            { name: 'fixtureExample' }, { name: 'nativeExample', webSupported: false },
                        ] } } });
                    }
                    return fs.readFileSync(f, ...args);
                },
            } : realRequire(name),
        __dirname: scripts, process: { argv: ['node', file] }, console: { log() {} },
    };
    vm.runInNewContext(fs.readFileSync(file, 'utf8').replace(/main\(\);\s*$/,
        'globalThis.links = buildExamplesMap(); globalThis.output = build(links);'), ctx);
    return JSON.parse(JSON.stringify({ links: ctx.links, output: ctx.output }));
}

function assertNoExamples(result) {
    assert.deepEqual(result.links, {});
    for (const fn of result.output.categories.flatMap(c => c.functions)) {
        assert.equal(Object.hasOwn(fn, 'examples'), false, fn.name);
    }
}

test('suppressed and unreferenced prototype names have no example links', () => {
    const rev = scan(0);
    assert.equal(Object.getPrototypeOf(rev.index), null);
    for (const name of ['toString', 'constructor']) assert.ok(rev.suppressed.has(name));
    for (const name of ['valueOf', 'hasOwnProperty']) assert.equal(rev.suppressed.has(name), false);
    for (const name of funcs) assert.equal(rev.index[name], undefined);
    assertNoExamples(emitExamples(() => rev));
});

test('unreferenced toString and constructor resolve to no examples', () => {
    const rev = scan(0, 'void draw() {}');
    for (const name of funcs) {
        assert.equal(rev.suppressed.has(name), false);
        assert.equal(rev.index[name], undefined);
    }
    assertNoExamples(emitExamples(() => rev));
});

test('own-key lookup ignores prototype members even on an ordinary index object', () => {
    assertNoExamples(emitExamples(() => ({ index: {} })));
});

test('scan failure and missing example metadata produce no inherited links', () => {
    assertNoExamples(emitExamples(() => { throw new Error('fixture scan failed'); }));
    assertNoExamples(emitExamples(() => assert.fail('scan should be skipped'), { unreadable: true }));
});

test('referenced prototype names and ordinary symbols retain ranked links', () => {
    const rev = scan(1);
    const result = emitExamples(() => rev);
    for (const name of ['toString', 'constructor', 'focused']) {
        assert.ok(Object.hasOwn(rev.index, name));
        assert.deepEqual(result.links[name], [{ name: 'fixtureExample', group: 'test' }]);
        const fn = result.output.categories.flatMap(c => c.functions).find(f => f.name === name);
        assert.deepEqual(fn.examples, result.links[name]);
    }
    assert.equal(Object.hasOwn(result.links, 'valueOf'), false);
});

test('manual links still override suppression and filter non-web examples', () => {
    const result = emitExamples(() => scan(0), {
        manual: { toString: ['nativeExample', 'fixtureExample'], constructor: ['fixtureExample'] },
    });
    for (const name of ['toString', 'constructor']) {
        assert.deepEqual(result.links[name], [{ name: 'fixtureExample', group: 'test' }]);
    }
});
