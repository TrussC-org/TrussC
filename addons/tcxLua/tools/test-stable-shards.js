#!/usr/bin/env node
// Exercise the real generator in memory: no reference AST or generated writes.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { createRequire } = require('node:module');
const { SHARDS, MAX_SHARD_BYTES, assignBlocks, shardStats } = require('./luagen-types/stable-shards');
const filename = path.join(__dirname, 'luagen-types/luagen-types.js');
const manifest = path.join(__dirname, 'luagen-types/shard-assignments.json');
const compare = (a, b) => a < b ? -1 : a > b ? 1 : 0;
function generate(data, assignments) {
    const files = new Map();
    const messages = [];
    vm.runInNewContext(fs.readFileSync(filename, 'utf8'), {
        require: name => name === 'fs' ? {
            readFileSync: file => file === 'input' ? JSON.stringify(data)
                : file === manifest ? JSON.stringify(assignments) : fs.readFileSync(file, 'utf8'),
            readdirSync: () => [],
            writeFileSync: (file, content) => files.set(file, content),
        } : createRequire(filename)(name),
        __dirname: path.dirname(filename),
        process: { argv: ['node', filename, 'input'],
            exit: code => { throw new Error(`generator exited ${code}`); } },
        console: { error: s => messages.push(s) },
    }, { filename });
    return { files, messages, assignments: files.has(manifest) ? JSON.parse(files.get(manifest)) : assignments };
}
function changed(a, b) {
    return [...new Set([...a.files.keys(), ...b.files.keys()])]
        .filter(f => f !== manifest && a.files.get(f) !== b.files.get(f))
        .map(f => path.basename(f)).sort(compare);
}
const type = name => ({ id: name, kind: 'type', name });
const data = Object.fromEntries(Array.from({ length: 32 }, (_, i) => [`Type${i}`, type(`Type${i}`)]));
data['Outer::Result'] = { id: 'Outer::Result', kind: 'type', name: 'Result', owner: 'Outer' };
data['Generic<T>'] = { id: 'Generic<T>', kind: 'type', name: 'Generic<T>', tparams: ['T'], lua_bind: ['float', 'double'] };
data.Mode = { id: 'Mode', kind: 'enum', name: 'Mode', members: [{ name: 'First' }] };
data.Guarded = { ...type('Guarded'), platforms: ['windows'] };
// A retained (currently absent) name exercises a rename across two shards.
const initial = generate(data, { Renamed: 0 });
const base = generate(data, initial.assignments);
assert(!base.files.has(manifest), 'idempotent generation must not rewrite assignments');
assert.deepEqual(changed(initial, base), []);
assert(Object.hasOwn(initial.assignments, 'Outer::Result'));
assert(Object.hasOwn(initial.assignments, 'Generic<float>'));
assert(Object.hasOwn(initial.assignments, 'Generic<double>'));
assert(Object.hasOwn(initial.assignments, 'Mode'));
const reverse = generate(Object.fromEntries(Object.entries(data).reverse()), initial.assignments);
assert.deepEqual(changed(base, reverse), [], 'input order must not change shards');
const simulations = [
    ['add', { ...data, Added: type('Added') }, 1],
    ['remove', Object.fromEntries(Object.entries(data).filter(([key]) => key !== 'Type0')), 1],
    ['rename', { ...Object.fromEntries(Object.entries(data).filter(([key]) => key !== 'Type0')), Renamed: type('Renamed') }, 2],
    ['grow', { ...data, 'Type0::method': { kind: 'method', owner: 'Type0', name: 'method', signatures: [{ ret: 'void', args: [] }] } }, 1],
];
for (const [label, input, limit] of simulations) {
    const output = generate(input, initial.assignments);
    const diff = changed(base, output);
    assert(diff.length >= 1 && diff.length <= limit, `${label}: ${diff}`);
    if (label === 'rename') assert.equal(diff.length, 2);
    assert(diff.every(f => /^trussctype_generated_\d\d\.cpp$/.test(f)));
    for (const [name, shard] of Object.entries(initial.assignments)) assert.equal(output.assignments[name], shard);
    if (label === 'remove') {
        assert(!output.files.has(manifest), 'removal must retain assignments');
        assert.deepEqual(changed(base, generate(data, output.assignments)), []);
    }
    console.log(`${label}: ${diff.join(', ')}; aggregator unchanged`);
}
// Check that the committed baseline covers all 16 shards.
const committed = JSON.parse(fs.readFileSync(manifest, 'utf8'));
assert(Object.keys(committed).length > 0);
assert.equal(new Set(Object.values(committed)).size, SHARDS);
assignBlocks([], committed); // validate every committed entry
const generatedDir = path.join(__dirname, '../src/generated');
for (let shard = 0; shard < SHARDS; shard++) {
    const file = `trussctype_generated_${String(shard).padStart(2, '0')}.cpp`;
    const code = fs.readFileSync(path.join(generatedDir, file), 'utf8');
    for (const match of code.matchAll(/new_usertype<(.+?)>\("/g)) {
        const name = match[1].replace(/^trussc::/, '');
        assert.equal(committed[name], shard, `${name} must retain its committed shard`);
    }
}
const freshReverse = generate(Object.fromEntries(Object.entries(data).reverse()), { Renamed: 0 });
assert.deepEqual(changed(initial, freshReverse), []);
assert.deepEqual(initial.assignments, freshReverse.assignments);
const unicode = assignBlocks([{ name: 'Unicode', code: 'é' }], {});
assert.equal(unicode.buckets[0].size, 2);
const huge = 'x'.repeat(MAX_SHARD_BYTES + 1);
assert(shardStats(assignBlocks([{ name: 'Huge', code: huge }], {}).buckets).warning);
const balanced = assignBlocks(Array.from({ length: SHARDS }, (_, i) => ({ name: `N${i}`, code: 'x' })), {}).buckets;
assert(!shardStats(balanced).warning);
const spread = balanced.map((b, i) => ({ ...b, size: i === 0 ? 10 : 1 }));
assert(shardStats(spread).warning);
const warningData = { Huge: type('Huge') };
for (let i = 0; i < 1000; i++) warningData[`Huge::field${i}`] = { kind: 'field', owner: 'Huge', name: `field${i}`, type: 'float' };
const warning = generate(warningData, {});
assert(warning.messages.some(s => /WARNING: shard imbalance: largest \d+ bytes, smallest \d+ bytes; thresholds:/.test(s)));
assert(warning.messages.some(s => /largest shard \d+ bytes, smallest shard \d+ bytes/.test(s)));
assert.throws(() => assignBlocks([], { Bad: SHARDS }), /Invalid shard assignment/);
assert.throws(() => assignBlocks([{ name: 'A', code: '' }, { name: 'A', code: '' }], {}), /Duplicate shard key/);
console.log('Stable Lua shards: deterministic assignment, stability, retained names and imbalance diagnostics PASS');
