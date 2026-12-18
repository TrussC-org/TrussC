#!/usr/bin/env node
// luagen-types.js — Phase 2: generate tcxLua Sol2 USERTYPE bindings (constructors,
// properties, methods, static methods, operators) from reference-data.json.
//
//   node luagen-types.js <reference-data.json> [colors.json]   # writes src/generated/ (16 shards + aggregator)
//
// Pairs with luagen.js (Phase 1 = free functions). Custom Lua glue (Json/Xml
// get_string etc.) is NOT in reference-data, so those stay hand-written; this only
// emits the structural surface. Correctness is verified by compiling the output.

const fs = require('fs');
const nodePath = require('path');
// Output: SHARDS shard TUs + an aggregator, written straight into
// src/generated/. Splitting the sol2 template instantiations across TUs keeps
// peak compiler memory sane: the old single 100-usertype TU needed ~8 GB RSS
// (unbuildable on an 8 GB Raspberry Pi 5 even at -j1); one shard needs ~1.3 GB.
// 16 balances Mac (-j16 ~ 20 GB) and RPi5 (-j4 ~ 5 GB); to change it, edit the
// constant and regenerate.
const { SHARDS, MAX_SHARD_BYTES, MAX_MEAN_RATIO, assignBlocks, shardStats } = require('./stable-shards');
const ASSIGNMENTS = nodePath.join(__dirname, 'shard-assignments.json');
const OUTDIR = nodePath.join(__dirname, '../../src/generated');
const path = process.argv[2];
if (!path) { console.error('usage: node luagen-types.js <reference-data.json> [colors.json]'); process.exit(1); }
const data = JSON.parse(fs.readFileSync(path, 'utf8'));
const colorsPath = process.argv[3];
const colorsData = colorsPath ? JSON.parse(fs.readFileSync(colorsPath, 'utf8')) : null;

const skip = { template: 0, unbindable: 0, op: 0 };
const report = [];

// ---- shared helpers (same rules as luagen.js) --------------------------
const TRUSSC_TYPES = [];
for (const id in data) { const e = data[id]; if ((e.kind === 'type' || e.kind === 'enum' || e.kind === 'typedef') && !e.owner && !e.ns) TRUSSC_TYPES.push(e.name); }
function qualifyType(t) {
    let out = t;
    for (const name of TRUSSC_TYPES) out = out.replace(new RegExp('(^|[^:\\w])(' + name + ')(?![\\w])', 'g'), '$1trussc::$2');
    return out;
}
// TC_LUA_SKIP types have no usertype, so a parameter of that type cannot be
// passed from Lua. An overload taking one stays C++ only, even when its method
// is bound through an unskipped overload (lua_skip is tracked per symbol).
const LUA_SKIP_TYPES = new Set();
for (const id in data) { const e = data[id]; if (e.kind === 'type' && e.lua_skip && !e.owner && !e.ns) LUA_SKIP_TYPES.add(e.name); }
function namesLuaSkippedType(type) {
    const base = type.replace(/[&*]/g, ' ').replace(/\b(const|volatile)\b/g, ' ').trim().replace(/^(?:trussc|tc)::/, '');
    return LUA_SKIP_TYPES.has(base);
}
const PRIM = new Set(['void','bool','char','short','int','long','float','double','unsigned','signed','size_t','wchar_t','char16_t','char32_t','int8_t','int16_t','int32_t','int64_t','uint8_t','uint16_t','uint32_t','uint64_t']);
function argBindable(a) {
    if (/\bstd::span\s*</.test(a.type)) return false; // non-owning C++ buffers have no Lua representation
    if (a.isArray || a.isPointer) return false;
    if (/\binternal::/.test(a.type)) return false;   // internal:: types are incomplete / not public API
    if (/&&/.test(a.type)) return false;             // move-in param: no Lua equivalent, sol2 cannot wrap it
    if (a.isRef && !a.isConst && !/&&/.test(a.type)) {
        const base = a.type.replace(/[&*]/g, '').replace(/\bconst\b/g, '').trim();
        const allPrim = base.split(/\s+/).every(w => PRIM.has(w));
        const stdValue = base.includes('std::') || /\b(string|basic_string|vector|map|set|pair|tuple|function)\b/.test(base);
        if (allPrim || stdValue) return false;
    }
    return true;
}
// types-only param list (for sol::constructors<T(...)>), qualified
function typeList(args) { return args.map(a => qualifyType(a.type)).join(', '); }
// "decltype-or-value" not needed for members; we use member pointers / simple lambdas.

// ---- operator symbol -> sol::meta_function ------------------------------
// Only operators Lua/sol support. Compound-assign (+=…), !=, =, << are skipped.
const OP_BINARY = { '+': 'addition', '-': 'subtraction', '*': 'multiplication', '/': 'division',
    '%': 'modulus', '==': 'equal_to', '<': 'less_than', '<=': 'less_than_or_equal_to', '[]': 'index' };
const OP_UNARY = { '-': 'unary_minus' };

// substitute a template param (Tween<T>: T->float) inside a type string
function subT(type, T) { return T ? type.replace(/\bT\b/g, T) : type; }

const { platformGuard } = require('../platform-guards');

// ---- emit one usertype --------------------------------------------------
// `cppType` = the C++ type to bind (e.g. "Vec2" or "Tween<float>"),
// `luaName` = the Lua-facing name ("Vec2" or "Tween_float"),
// `T` = template arg to substitute (or null).
function emitType(typeEntry, cppType, luaName, T) {
    const owner = typeEntry.id;          // members have owner == this id
    const Q = qualifyType(cppType);      // qualified C++ type for new_usertype<>
    const bare = typeEntry.name.replace(/<.*>/, '');

    // nested types/enums of this owner (e.g. SoundSource::Kind) — qualify bare refs.
    const nested = new Set();
    const oesc = owner.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
    for (const id in data) { const m = id.match(new RegExp('^' + oesc + '::([A-Za-z_]\\w*)$')); if (m && (data[id].kind === 'type' || data[id].kind === 'enum')) nested.add(m[1]); }
    function qual(type) {
        let t = qualifyType(subT(type, T));                      // top-level trussc types
        for (const n of nested) t = t.replace(new RegExp('(^|[^:\\w])(' + n + ')(?![\\w])', 'g'), `$1trussc::${owner}::$2`);
        // fallback: a still-bare PascalCase token (not yet qualified, not primitive) is
        // almost certainly a member typedef/nested type of this owner not recorded in
        // reference-data (e.g. Node::Ptr, Font::GlyphVisitor) — qualify as owner-nested.
        t = t.replace(/(^|[^:\w])([A-Z]\w*)(?![\w])/g, (full, pre, w) => PRIM.has(w) ? full : `${pre}trussc::${owner}::${w}`);
        return t;
    }

    const ctorTypes = (typeEntry.constructors || [])
        .filter(c => {
            const a = c.args || [];
            if (!a.map(x => ({ ...x, type: subT(x.type, T) })).every(argBindable)) return false;  // unbindable/internal arg
            if (a.length !== 1) return true;
            const b = a[0].type.replace(/[&]/g, '').replace(/\bconst\b/g, '').replace(/<.*>/, '').trim();
            return b !== bare;   // drop copy/move ctor (non-copyable types delete it)
        })
        // expand trailing-default args into one ctor signature per arity, so e.g.
        // Color(float,float,float,float a=1) yields BOTH Color(f,f,f) and Color(f,f,f,f).
        .flatMap(c => {
            const a = c.args || [];
            let fd = a.length;
            a.forEach((x, i) => { if (x.hasDefault && fd === a.length) fd = i; });
            const out = [];
            for (let k = fd; k <= a.length; k++) out.push({
                signature: `${Q}(${a.slice(0, k).map(x => qual(x.type)).join(', ')})`,
                guard: platformGuard(c.platforms),
            });
            return out;
        });

    // lambdas for a member fn with trailing-default arity expansion (Lua optional args)
    function memberLambdas(name, sigs, isStatic) {
        const lams = [];
        for (const sig of sigs) {
            const refRet = /&\s*$/.test(sig.ret || '');   // preserve reference (non-copyable / chaining) returns
            const args = (sig.args || []).map((a, i) => ({ type: qual(a.type), nm: a.name || `a${i}`, hasDefault: a.hasDefault }));
            let firstDefault = args.length;
            args.forEach((a, i) => { if (a.hasDefault && firstDefault === args.length) firstDefault = i; });
            for (let k = firstDefault; k <= args.length; k++) {
                const slice = args.slice(0, k);
                const decl = (isStatic ? [] : [`${Q}& self`]).concat(slice.map(a => `${a.type} ${a.nm}`)).join(', ');
                const call = `${isStatic ? `${Q}::${name}` : `self.${name}`}(${slice.map(a => a.nm).join(', ')})`;
                lams.push(`[](${decl})${refRet ? ' -> decltype(auto)' : ''} { return ${call}; }`);
            }
        }
        return [...new Set(lams)];
    }

    // collect members owned by this type
    const ops = {};        // meta_function -> { lams, guard }
    const props = [], methods = {}, statics = {};
    for (const id in data) {
        const e = data[id];
        if (e.owner !== owner) continue;
        if (e.lua_skip) { skip.luaSkip = (skip.luaSkip || 0) + 1; continue; }   // TC_LUA_SKIP: not exposed to Lua
        if (e.access && e.access !== 'public') { skip.nonpublic = (skip.nonpublic || 0) + 1; continue; }  // protected/private
        if (e.tparams && e.tparams.length) { skip.template++; continue; }
        const opm = e.name.match(/^operator(.+)$/);
        if (opm) {
            const sym = opm[1];
            for (const sig of (e.signatures || [])) {   // an operator can have unary + binary overloads
                if (sig.tmpl) continue;
                const args = (sig.args || []).map(a => ({ ...a, type: subT(a.type, T) }));
                if (!args.every(argBindable)) { skip.unbindable++; continue; }
                let meta, lam;
                if (args.length === 0 && OP_UNARY[sym]) { meta = OP_UNARY[sym]; lam = `[](const ${Q}& a){ return -a; }`; }
                else if (args.length === 1 && OP_BINARY[sym]) {
                    meta = OP_BINARY[sym];
                    const at = qual(args[0].type);
                    const expr = sym === '[]' ? `a[b]` : `a ${sym} b`;
                    lam = `[](const ${Q}& a, ${at} b){ return ${expr}; }`;
                } else { skip.op++; continue; }   // unsupported (+=, <<, =, !=, …)
                (ops[meta] ||= { lams: [], guard: platformGuard(e.platforms) }).lams.push(lam);
            }
            continue;
        }
        if (e.kind === 'field') {
            const ft = subT(e.type || '', T);
            // skip fields of incomplete internal:: types, raw pointers, or C arrays
            if (!ft || /\binternal::/.test(ft) || /\*/.test(ft) || /\[/.test(ft)) { skip.unbindable++; continue; }
            props.push({ name: e.name, event: /^(?:trussc::)?Event</.test(ft), guard: platformGuard(e.platforms) });
            continue;
        }
        if (e.kind === 'method') {
            const sigs = (e.signatures || []).filter(s => !s.tmpl);
            if (!sigs.length) continue;
            // bindability: every overload's args must be bindable to use a member ptr;
            // skip individual unbindable overloads when emitting lambdas.
            const usable = sigs.filter(s => !/\binternal::/.test(s.ret || '')   // skip internal:: (incomplete) returns
                && !(s.args || []).some(a => namesLuaSkippedType(a.type))  // C++-only overloads
                && (s.args || []).map(a => ({ ...a, type: subT(a.type, T) })).every(argBindable));
            if (!usable.length) { skip.unbindable++; continue; }
            const target = e.static ? statics : methods;
            target[e.name] = { sigs: usable, total: sigs.length, guard: platformGuard(e.platforms) };
        }
    }

    let s = `    {\n`;
    // Keep each constructor's resolved guard. The fixed owner argument lets
    // guarded signatures use leading commas even when every ctor is absent.
    if (ctorTypes.length) {
        s += `        auto constructors = tcxLuaConstructors<${Q}\n`;
        for (const { signature, guard } of [...new Map(ctorTypes.map(c => [JSON.stringify(c), c])).values()]) {
            const line = `            , ${signature}\n`;
            s += guard ? `#if ${guard}\n${line}#endif\n` : line;
        }
        s += `        >();\n`;
    }
    s += `        sol::usertype<${Q}> t = lua->new_usertype<${Q}>("${luaName}"`;
    // Positional constructors provide Type.new(...); sol::call_constructor
    // additionally enables the Type(...) call form.
    if (ctorTypes.length) s += `, constructors, sol::call_constructor, constructors`;
    s += `);\n`;
    for (const meta in ops) {
        const { guard } = ops[meta];
        const lams = [...new Set(ops[meta].lams)];
        const line = `        t[sol::meta_function::${meta}] = ` +
            (lams.length === 1 ? lams[0] : `sol::overload(${lams.join(', ')})`) + `;\n`;
        s += guard ? `#if ${guard}\n${line}#endif\n` : line;
    }
    const seenProps = new Set();
    for (const p of props) {
        if (seenProps.has(p.name)) continue;
        seenProps.add(p.name);
        const value = p.event ? `tcx_lua_detail::eventProperty<${Q}>(&${Q}::${p.name})` : `&${Q}::${p.name}`;
        const line = `        t["${p.name}"] = ${value};\n`;
        s += p.guard ? `#if ${p.guard}\n${line}#endif\n` : line;
    }
    const emitFns = (map, isStatic) => {
        for (const name in map) {
            const { sigs, total, guard } = map[name];
            const hasDefaults = sigs.some(sg => (sg.args || []).some(a => a.hasDefault));
            let line;
            if (total === 1 && !hasDefaults) {
                line = `        t["${name}"] = &${Q}::${name};\n`;   // single C++ overload, no defaults -> member ptr (clean)
            } else {
                const lams = memberLambdas(name, sigs, isStatic);  // defaults -> arity overloads
                line = `        t["${name}"] = ${lams.length === 1 ? lams[0] : `sol::overload(${lams.join(', ')})`};\n`;
            }
            s += guard ? `#if ${guard}\n${line}#endif\n` : line;
        }
    };
    emitFns(methods, false);
    emitFns(statics, true);
    s += `    }\n`;
    return s;
}

// ---- drive over all types ----------------------------------------------
// Types not generated structurally:
//  - Json/Xml: custom Lua glue (get_string/table index) not in reference-data.
//  - Shader/Thread: have protected members that reference-data does NOT flag
//    (no access modifier) -> generator can't filter them. Needs reference-data
//    to mark access; until then, hand-written. [report -> 本体側]
//  - SoundSource: references nested type SoundSource::Kind (generator only
//    qualifies top-level types yet).
//  - FileWriter/FileReader: non-copyable (deleted copy ctor / operator=).
const EXCLUDE = new Set([
    'Json', 'Xml',   // custom Lua glue (get_string / table index) not in reference-data
    // These 3 embed/inherit an incomplete internal:: type (internal::StreamInstance) in
    // their C++ definition — not visible in reference-data (no private members/bases), so
    // `new_usertype<T>` fails to instantiate sol's type traits on the incomplete type.
    // (Serial/Node were earlier mis-excluded via a clang cascade; they compile fine.)
    'Thread', 'SoundSource', 'Environment',
    // --- still hand-written: these have custom members the generator can't produce
    // (raw-pointer/out-param marshalling, Lua-keyword renames like end_fbo, texture
    // setters). v2 migrated the 14 gen⊇hand types (Vec2/Color/Mesh/… now generated).
    'AudioEngine', 'EasyCam', 'Fbo', 'Image', 'Light', 'Mat3', 'Mat4', 'Material',
    'MicInput', 'Pixels', 'Shader', 'SoundBuffer', 'Texture',
    // --- Tween<T>: owned by defineTween() in tcxLua.cpp, which registers the SAME
    // C++ types under different Lua names (TweenFloat vs the generated Tween_float).
    // sol2 keeps one metatable per C++ type, so emitting these too made the two
    // registrations collide: the generated one carries constructors only, so the
    // hand-written methods went missing and `tween:loop(-1)` crashed at runtime.
    // Both sketch-doc emitters already skip Tween for the same reason
    // (emit-sketch-api.js / emit-sketch-reference.js) and document the defineTween
    // surface instead; this keeps the C++ generator consistent with them. The
    // TC_LUA_BIND annotation on Tween<T> stays — those emitters read it.
    'Tween',
]);

// Heavy blocks (usertypes + enums) are collected individually so they can be
// assigned by stable C++ type name to shard TUs; light tail bindings
// (constants, colors) stay in the aggregator.
const blocks = [];
function addBlock(name, code) { blocks.push({ name, code }); }
let count = 0;
// wrap a whole usertype block when the TYPE itself is platform-restricted
function guardedType(code, e) {
    const g = platformGuard(e.platforms);
    return g ? `#if ${g}\n${code}#endif\n` : code;
}
// Lua has no namespaces, so a nested type's parent qualifier is folded into the
// name: Node::HitResult -> NodeHitResult, Ray::Hit -> RayHit, SoundSource::Kind
// -> SoundSourceKind. Registering them is not cosmetic. An UNregistered type
// reaches Lua as an opaque userdata with no metatable, so a bound method that
// returns one hands back a value nothing can read -- `node:findHitNode(ray)` gave
// Lua a HitResult whose .node/.distance/.localPoint were all inaccessible, and
// the hand-written `soundSource:kind()` did the same with SoundSource::Kind.
// These types have no declared constructors (they are results, not things Lua
// builds), so they get a read-only surface, which is exactly what is wanted.
const flatName = (e) => (e.owner ? e.owner.replace(/::/g, '') : '') + e.name;

for (const id in data) {
    const e = data[id];
    // Inherited TYPE entries are documentation copies of one C++ type.
    // Inherited members remain eligible in emitType's owner loop.
    if (e.kind !== 'type' || e.ns || e.declaredIn) continue;
    if (EXCLUDE.has(e.owner ? `${e.owner}::${e.name}` : e.name)) { report.push(`${id}: excluded (custom Lua glue, hand-written)`); continue; }
    if (e.lua_skip) { skip.luaSkip = (skip.luaSkip || 0) + 1; report.push(`${id}: TC_LUA_SKIP (skipped)`); continue; }
    if (e.owner) {
        try { addBlock(`${e.owner}::${e.name}`, guardedType(emitType(e, `${e.owner}::${e.name}`, flatName(e), null), e)); count++; }
        catch (err) { report.push(`${id}: ${err.message}`); }
        continue;
    }
    if (e.tparams && e.tparams.length) {
        // templated type: instantiate per lua_bind entry, else report
        if (!e.lua_bind || !e.lua_bind.length) { report.push(`${e.name}: templated, no lua_bind (skipped)`); continue; }
        for (const T of e.lua_bind) {
            const base = e.name.replace(/<.*>/, '');
            try { addBlock(`${base}<${T}>`, guardedType(emitType(e, `${base}<${T}>`, `${base}_${T.replace(/[^A-Za-z0-9]/g, '')}`, T), e)); count++; }
            catch (err) { report.push(`${e.name}<${T}>: ${err.message}`); }
        }
        continue;
    }
    try { addBlock(e.name, guardedType(emitType(e, e.name, e.name, null), e)); count++; }
    catch (err) { report.push(`${e.name}: ${err.message}`); }
}

// ---- enums ----------------------------------------------------------------
// Same style as the previous hand bindings (usertype + equal_to + sol::var per
// value) so semantics don't change: values are usertype instances, == works via
// the metamethod, and C++ enum returns compare equal to the constants.
// Enums are constants declared on every platform -> no platform guards.
let enumCount = 0;
for (const id in data) {
    const e = data[id];
    if (e.kind !== 'enum' || e.ns) continue;
    if (!e.members || !e.members.length) { report.push(`${id}: enum without members (skipped)`); continue; }
    // nested enums are flattened the same way as nested types (SoundSource::Kind
    // -> SoundSourceKind); an unregistered one returned by a bound method is just
    // as unreadable from Lua as an unregistered struct.
    const Q = `trussc::${e.owner ? e.owner + '::' : ''}${e.name}`;
    let s2 = `    lua->new_usertype<${Q}>("${flatName(e)}",\n`;
    s2 += `        sol::meta_function::equal_to, [](${Q} a, ${Q} b){ return a == b; }`;
    for (const m of e.members) s2 += `,\n        "${m.name}", sol::var(${Q}::${m.name})`;
    s2 += `);\n`;
    addBlock(Q.replace(/^trussc::/, ''), s2); enumCount++;
}

// ---- constants (kind:var) --------------------------------------------------
// Top-level non-hidden constants (TAU, KEY_*, MOUSE_BUTTON_*, VSYNC, Direction
// shorthands Left/Center/...). Plain assignments; sol converts values as usual.
let constCount = 0;
let tail = '';   // light bindings kept in the aggregator TU (constants, colors)
tail += `    // constants\n`;
for (const id in data) {
    const e = data[id];
    if (e.kind !== 'var' || e.owner || e.ns || e.hidden) continue;
    tail += `    (*lua)["${e.name}"] = trussc::${e.name};\n`;
    constCount++;
}

// ---- colors ---------------------------------------------------------------
// colors.json is the canonical color list (docs/reference/). Emit the same
// `colors` table the hand binding used: colors.white etc. as sol::var constants.
let colorCount = 0;
if (colorsData) {
    // `colors` is just a named table; use a file-local tag struct (emitted in the
    // prelude below) as the usertype key — there is no trussc::Colors.
    tail += `    {\n        sol::usertype<TcxLuaColorsTable> t = lua->new_usertype<TcxLuaColorsTable>("colors");\n`;
    for (const group of colorsData) for (const item of group.items) {
        tail += `        t["${item.name}"] = sol::var(trussc::colors::${item.name});\n`;
        colorCount++;
    }
    tail += `    }\n`;
}

// ---- collision guard ------------------------------------------------------
// sol2 keeps ONE metatable per C++ type, so registering a type here AND in the
// hand-written glue breaks whichever registration loses -- silently, with no
// error, and with BOTH Lua names still resolvable. A name-presence check like
// bindcheck therefore stays green while the methods are gone: that is how the
// generated `Tween_float` shadowed defineTween's `TweenFloat` and made
// `tween:loop(-1)` crash at runtime. Fail generation instead -- a type the hand
// glue owns belongs in EXCLUDE above.
{
    // tcxLua.cpp is compiled with `using namespace trussc`, so its registrations
    // are unqualified; compare on a normalized form.
    const norm = (t) => t.replace(/\btrussc::/g, '').replace(/\s+/g, '');
    // read the balanced <...> starting at s[i] === '<', return [inner, nextIndex]
    const readAngles = (s, i) => {
        let depth = 0;
        for (let j = i; j < s.length; j++) {
            if (s[j] === '<') depth++;
            else if (s[j] === '>') { if (--depth === 0) return [s.slice(i + 1, j), j + 1]; }
        }
        return null;
    };
    const splitTop = (s) => {
        const out = []; let depth = 0, start = 0;
        for (let j = 0; j < s.length; j++) {
            const c = s[j];
            if (c === '<' || c === '(') depth++;
            else if (c === '>' || c === ')') depth--;
            else if (c === ',' && depth === 0) { out.push(s.slice(start, j)); start = j + 1; }
        }
        out.push(s.slice(start));
        return out;
    };
    // every `new_usertype<T>(` — T is the registered C++ type
    const registered = (text) => {
        const out = [];
        for (const m of text.matchAll(/\bnew_usertype\s*</g)) {
            const r = readAngles(text, m.index + m[0].length - 1);
            if (r && /^\s*\(/.test(text.slice(r[1]))) out.push(norm(r[0]));
        }
        return out;
    };
    // every `defineTween<Tween<float>, float>(lua, "TweenFloat")`-style helper:
    // the helper body calls new_usertype<T>(name) with a RUNTIME name, so the
    // type is only visible at the call site, in the first template argument.
    const viaHelper = (text) => {
        const out = [];
        for (const m of text.matchAll(/\bdefine[A-Z][A-Za-z0-9_]*\s*</g)) {
            const r = readAngles(text, m.index + m[0].length - 1);
            if (r && /^\s*\(/.test(text.slice(r[1]))) out.push(norm(splitTop(r[0])[0]));
        }
        return out;
    };
    const strip = (t) => t.split('\n').filter((l) => !/^\s*\/\//.test(l)).join('\n');
    const hand = strip(fs.readFileSync(nodePath.join(__dirname, '../../src/tcxLua.cpp'), 'utf8'));
    const owned = new Set([...registered(hand), ...viaHelper(hand)]);
    const clash = [...new Set(registered(blocks.map(b => b.code).join('')))].filter((t) => owned.has(t));
    if (clash.length) {
        console.error('[luagen-types] ERROR: these C++ types are registered by BOTH the generator');
        console.error('  and the hand-written glue in tcxLua.cpp -- sol2 allows only one metatable');
        console.error('  per type, so one registration would be silently lost:');
        for (const t of clash) console.error(`    ${t}`);
        console.error('  Add the type to EXCLUDE in luagen-types.js (the hand glue owns it), or drop');
        console.error('  the hand-written registration. Nothing was written.');
        process.exit(1);
    }
}

const PRELUDE = (needsColorsTag) => `// AUTO-GENERATED usertype bindings from reference-data.json by luagen-types.js
#include "tcxLua.h"
#include "TrussC.h"
using namespace trussc;
using namespace std;
// Abstract bases (e.g. VideoPlayerBase) expose members but cannot be constructed.
// An empty guarded constructor list must not enable sol2's automatic default ctor.
namespace {
template<typename Owner, typename... Signatures>
auto tcxLuaConstructors() {
    if constexpr (std::is_abstract_v<Owner> || sizeof...(Signatures) == 0) return sol::no_constructor;
    else return sol::constructors<Signatures...>();
}
}
${needsColorsTag ? 'namespace { struct TcxLuaColorsTable {}; }   // tag for the `colors` constant table\n' : ''}#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4996)
#else
#pragma GCC diagnostic push
#pragma clang diagnostic push
// Lua retains deprecated compatibility names, including inherited ones.
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
`;
const POSTLUDE = `#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
`;

{
    // Existing assignments are immutable; newly seen types alone are balanced.
    const { buckets, assignments, added } = assignBlocks(blocks,
        JSON.parse(fs.readFileSync(ASSIGNMENTS, 'utf8')));
    const stats = shardStats(buckets);
    if (stats.warning) {
        console.error(`[luagen-types] WARNING: shard imbalance: largest ${stats.largest} bytes, smallest ${stats.smallest} bytes; thresholds: largest > ${MAX_SHARD_BYTES} bytes or > ${MAX_MEAN_RATIO}x mean (${stats.mean.toFixed(1)} bytes). Review new bindings; existing assignments stay fixed.`);
    }
    if (added) {
        const sorted = Object.fromEntries(Object.entries(assignments).sort(([a], [b]) => a < b ? -1 : a > b ? 1 : 0));
        fs.writeFileSync(ASSIGNMENTS, JSON.stringify(sorted, null, 2) + '\n');
    }
    const outdir = OUTDIR;
    // Remove stale shard files from a previous (different-N) run.
    for (const f of fs.readdirSync(outdir)) {
        if (/^trussctype_generated_\d+\.cpp$/.test(f)) fs.unlinkSync(nodePath.join(outdir, f));
    }
    const decls = [];
    buckets.forEach((bk, i) => {
        const nn = String(i).padStart(2, '0');
        const fn = `tcxLuaGenShard_${nn}`;
        decls.push(fn);
        fs.writeFileSync(nodePath.join(outdir, `trussctype_generated_${nn}.cpp`),
            `${PRELUDE(false)}void ${fn}(const std::shared_ptr<sol::state>& lua) {
${bk.parts.map(b => b.code).join('')}}
${POSTLUDE}`);
    });
    fs.writeFileSync(nodePath.join(outdir, 'trussctype_generated.cpp'),
        `${PRELUDE(true)}${decls.map((d) => `void ${d}(const std::shared_ptr<sol::state>& lua);`).join('\n')}
void tcx::lua::Bindings::setGeneratedTypeBindings(const std::shared_ptr<sol::state>& lua) {
${decls.map((d) => `    ${d}(lua);`).join('\n')}
${tail}}
${POSTLUDE}`);
    console.error(`[luagen-types] wrote ${SHARDS} shard TUs + aggregator to ${outdir} (largest shard ${stats.largest} bytes, smallest shard ${stats.smallest} bytes)`);
}
console.error(`[luagen-types] usertypes: ${count} | enums: ${enumCount} | colors: ${colorCount} | consts: ${constCount} | skipped members: template ${skip.template}, unbindable ${skip.unbindable}, unsupported-op ${skip.op} | TC_LUA_SKIP ${skip.luaSkip || 0}`);
for (const r of report) console.error('  ' + r);
