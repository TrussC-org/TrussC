#!/usr/bin/env node
// Regression checks of the resolved-list contract, with no generated files.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { createRequire } = require('node:module');

const data = {
    Derived: { id: 'Derived', kind: 'type', name: 'Derived', platforms: ['linux'],
        constructors: [{ args: [], platforms: ['windows'] },
            { args: [{ type: 'int', name: 'value' }], platforms: ['macos'] }] },
    'Derived::inherited': { kind: 'method', name: 'inherited', owner: 'Derived',
        declaredIn: 'Base', platforms: ['web'], signatures: [{ ret: 'void', args: [] }] },
    'Derived::value': { kind: 'field', name: 'value', owner: 'Derived', type: 'int', platforms: ['ios'] },
    'Derived::operator-': { kind: 'method', name: 'operator-', owner: 'Derived',
        platforms: ['windows'], signatures: [{ ret: 'Derived', args: [] },
            { ret: 'Derived', args: [{ type: 'const Derived &', isRef: true, isConst: true }] }] },
    'Derived::onLoad': { kind: 'field', name: 'onLoad', owner: 'Derived', type: 'Event<LoadResult>' },
    'Derived::buffer': { kind: 'method', name: 'buffer', owner: 'Derived', signatures: [
        { ret: 'size_t', args: [{ type: 'float *', isPointer: true }, { type: 'size_t' }] },
        { ret: 'size_t', args: [{ type: 'std::span<float>' }] },
        { ret: 'size_t', tmpl: true, args: [{ type: 'R &&' }] },
    ] },
    buffer: { kind: 'func', name: 'buffer', signatures: [
        { ret: 'size_t', args: [{ type: 'float *', isPointer: true }, { type: 'size_t' }] },
        { ret: 'size_t', args: [{ type: 'std::span<float>' }] },
        { ret: 'size_t', tmpl: true, args: [{ type: 'R &&' }] },
    ] },
    Base: { id: 'Base', kind: 'type', name: 'Base' },
    'Base::Result': { id: 'Base::Result', kind: 'type', name: 'Result', owner: 'Base' },
    'Derived::Result': { id: 'Derived::Result', kind: 'type', name: 'Result', owner: 'Derived', declaredIn: 'Base' },
    'Base::Result::hit': { kind: 'method', name: 'hit', owner: 'Base::Result', signatures: [{ ret: 'bool', args: [] }] },
    'Base::Result::distance': { kind: 'field', name: 'distance', owner: 'Base::Result', type: 'float' },
    VideoPlayerBase: { id: 'VideoPlayerBase', kind: 'type', name: 'VideoPlayerBase' },
    guarded: { kind: 'func', name: 'guarded', platforms: ['android'], signatures: [{ ret: 'void', args: [] }] },
    unrestricted: { kind: 'func', name: 'unrestricted', signatures: [{ ret: 'void', args: [] }] },
};
function generate(script) {
    const files = new Map(); let stdout = '';
    const filename = path.join(__dirname, script);
    vm.runInNewContext(fs.readFileSync(filename, 'utf8'), {
        require: name => name === 'fs' ? {
            readFileSync: file => file === 'input' ? JSON.stringify(data) : fs.readFileSync(file, 'utf8'),
            readdirSync: () => [],
            writeFileSync: (file, content) => files.set(file, content),
        } : createRequire(filename)(name),
        __dirname: path.dirname(filename),
        process: { argv: ['node', filename, 'input'], stdout: { write: s => { stdout += s; } },
            exit: code => { throw new Error(`generator exited ${code}`); } },
        console: { error: () => {} },
    }, { filename });
    return stdout + [...files.values()].join('\n');
}
const types = generate('luagen-types/luagen-types.js');
// Runtime support metadata must never suppress a binding, including inherited
// members, constructors, properties, operators and whole type registrations.
assert.doesNotMatch(types, /^#if .*defined\(/m);
assert.match(types, /, trussc::Derived\(\)/);
assert.match(types, /, trussc::Derived\(int\)/);
assert.match(types, /t\["inherited"\] = &trussc::Derived::inherited;/);
assert.match(types, /t\["value"\] = &trussc::Derived::value;/);
for (const meta of ['unary_minus', 'subtraction']) {
    assert.match(types, new RegExp(`t\\[sol::meta_function::${meta}\\] = `));
}
assert.match(types, /new_usertype<trussc::VideoPlayerBase>/);
assert.match(types, /new_usertype<trussc::Base::Result>\("BaseResult"/);
assert.match(types, /t\["hit"\] = &trussc::Base::Result::hit;/);
assert.match(types, /t\["distance"\] = &trussc::Base::Result::distance;/);
assert.doesNotMatch(types, /DerivedResult|new_usertype<[^>]*Derived::Result>/);
assert.doesNotMatch(types, /registry\(\)|registered\.as|\(\*lua\)\["Derived"\] = t;/);
assert.match(types, /t\["onLoad"\] = tcx_lua_detail::eventProperty<trussc::Derived>\(&trussc::Derived::onLoad\);/);
const funcs = generate('luagen/luagen.js');
assert.doesNotMatch(types, /t\["buffer"\]/);
assert.doesNotMatch(funcs, /set_function\("buffer"/);
for (const generated of [types, funcs]) {
    assert.match(generated, /#ifdef _MSC_VER\n#pragma warning\(push\)\n#pragma warning\(disable: 4996\)\n#else/);
    assert.match(generated, /#ifdef _MSC_VER\n#pragma warning\(pop\)\n#else/);
}
assert.doesNotMatch(funcs, /^#if .*defined\(/m);
assert.match(funcs, /lua->set_function\("guarded"/);
assert.match(funcs, /lua->set_function\("unrestricted"/);
console.log('Lua generators: platform metadata never guards bindings PASS');

// The reference artifact lacks source conditions. Exercise the explicit
// source-audited fallback independently of (even contradictory) metadata.
const { declarationGuard, offHost } = require('./platform-guards');
assert.equal(declarationGuard(data.Derived), null);
assert.equal(declarationGuard({ name: 'getSystemVolume', platforms: ['macos'] }), null);
assert.equal(declarationGuard({ name: 'empty', platforms: [] }), null);
assert.equal(declarationGuard({ owner: 'StorageBuffer', name: 'read', platforms: ['web'] }),
    '!defined(__EMSCRIPTEN__) && !defined(SOKOL_WGPU)');
assert.equal(declarationGuard({ id: 'mcp::McpRequest::body' }), '!defined(__EMSCRIPTEN__)');
assert.equal(offHost({ id: 'mcp::McpRequest' }, 'web'), true);
assert.equal(offHost({ id: 'mcp::McpRequest' }, 'linux'), false);
// Safe synthetic signatures let the real emitter exercise its guard placement.
data.StorageBuffer = { id: 'StorageBuffer', kind: 'type', name: 'StorageBuffer' };
data['StorageBuffer::read'] = { kind: 'method', owner: 'StorageBuffer', name: 'read',
    platforms: ['web'], signatures: [{ ret: 'bool', args: [] }] };
assert.match(generate('luagen-types/luagen-types.js'),
    /#if !defined\(__EMSCRIPTEN__\) && !defined\(SOKOL_WGPU\)\n\s*t\["read"\].*\n#endif/);
// A namespace-free fixture exercises whole-type guarding; the real namespaced
// type is excluded before emission by the current namespace rule.
data.ConditionalType = { id: 'mcp::McpRequest', kind: 'type', name: 'McpRequest',
    platforms: ['web'], constructors: [{ args: [], platforms: ['web'] }] };
assert.match(generate('luagen-types/luagen-types.js'),
    /#if !defined\(__EMSCRIPTEN__\)\n\s*\{[\s\S]*?new_usertype<trussc::McpRequest>/);
console.log('Lua generators: source declaration guards retained PASS');
let names = '';
const done = new Error('names filtered');
try {
    vm.runInNewContext(fs.readFileSync(path.join(__dirname, '../bindcheck/classify_members.js'), 'utf8'), {
        require: name => name === '../tools/platform-guards' ? require('./platform-guards') : ({
            readFileSync: file => file === 0 ? 'guarded\nunrestricted\nDerived\nVideoPlayerBase\n' : JSON.stringify(data),
        }),
        process: { argv: ['node', 'classify_members.js', 'input', '--names'], platform: 'linux',
            stdout: { write: s => { names += s; } }, exit: () => { throw done; } },
    });
} catch (error) { if (error !== done) throw error; }
assert.equal(names, 'guarded\nunrestricted\nDerived\nVideoPlayerBase\n');
console.log('bindcheck: expected names ignore runtime support lists PASS');
require('./test-stable-shards');
