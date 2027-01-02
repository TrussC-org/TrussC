# luagen-types (Phase 2 — usertype generation)

Generates tcxLua Sol2 **usertype** bindings (constructors, properties, methods,
static methods, operators), **enums** (47, same usertype+`sol::var` style as the
old hand bindings), the **`colors` constant table** (from `colors.json`, 149
colors), and **45 global constants** — all from `docs/reference/`.
Pairs with `luagen/` (Phase 1 = free fns).
`TC_PLATFORMS` describes runtime support and never guards Lua registrations.
Functions, types and members remain available wherever their C++ declarations
exist; unsupported calls report the same failure as C++. Only declarations
compiled out of C++ need guards. The source-audited fallback lives in
`../platform-guards.js`, because the reference artifact does not retain source
conditions. Reference badges continue to use `TC_PLATFORMS`.

Regenerate on macOS from the repository root:

```bash
docs/scripts/regenerate.sh
```

See the [reference pipeline](../../../../docs/reference/README.md) for prerequisites,
all outputs and the CI freshness check.

## Status — 124 generated types

Generated from reference-data, verified by compiling against the real headers.
Derives everything from the data:
- **constructors** from the type's `constructors[]` (copy/move ctors dropped — non-copyable types)
- **operators** `+ - * / [] ==` (and `< <=`) → `sol::meta_function`; compound-assign / `=` / `<<` / `!=` skipped (no Lua equivalent)
- **properties** = fields, **methods** / **static methods** = member fns
- skips **protected/private** members (`access`), **template** members, **unbindable**
  args (out-param / pointer / array), **`internal::`** incomplete types, and **fields**
  whose `type` is internal::/pointer/array (reference-data now carries field `type`)
- skips method **overloads taking a `TC_LUA_SKIP` type** (e.g. `drawVertices(const IndexBuffer&)`):
  `lua_skip` is per symbol, so a C++-only overload of a bound method is dropped here
- **trailing-default arity expansion** (Lua optional args), like luagen Phase 1
- **reference returns** use `-> decltype(auto)` (chaining `*this`, non-copyable refs)
- qualifies TrussC types (`trussc::Vec2`), nested types (`trussc::SoundSource::Kind`),
  and falls back to owner-nested for unrecorded member typedefs (`Node::Ptr`)

### Excluded and handwritten types

`Thread` and `Environment` are not bound. `SoundSource` has handwritten bindings.
These three are excluded from generation because of incomplete internal types.
`Serial`, `Node` and `VideoPlayerBase` are generated; the abstract
`VideoPlayerBase` has methods but no constructor. Namespaced APIs (`ns`) remain
excluded by both generators.

`Json`/`Xml` keep custom Lua glue. The other 13 handwritten custom types are
AudioEngine, EasyCam, Fbo, Image, Light, Mat3, Mat4, Material, MicInput, Pixels,
Shader, SoundBuffer and Texture. Their custom overloads and new members must be
maintained separately from generation.

`Tween` is excluded for a different reason: `defineTween` in `tcxLua.cpp` owns it and
registers the same C++ types under different Lua names (`TweenFloat` vs a generated
`Tween_float`). sol2 keeps **one metatable per C++ type**, so emitting both made one
registration silently lose its methods — and since both Lua names still resolved,
bindcheck's name-presence check stayed green while `tween:loop(-1)` crashed at
runtime. `TC_LUA_BIND` on `Tween<T>` stays: the two sketch-doc emitters read it and
document the `defineTween` surface. A **collision guard** now fails generation (exit
1, nothing written) if any C++ type is registered by both this generator and
`tcxLua.cpp` — including via a `defineXxx<T, …>(lua, "Name")` helper, whose runtime
name is invisible to literal-string greps.

## Integration — IN PRODUCTION
`setGeneratedTypeBindings()` (in `src/generated/trussctype_generated.cpp`) is called
from `setBindings()` and registers **124 generated usertypes**, **47 enums**,
**149 colors** and **45 global constants**. Counts describe generated registrations
rather than the entire Lua surface.
Custom types and Tween remain handwritten as described above.

## Verify after regenerating
`cd ../../bindcheck && ./run_bindcheck.sh --regen` (existence + call asserts, incl.
regression checks for ctor default-arity and unary minus), then `./sweep_examples.sh`
for constructor/overload changes — a past ctor-arity bug passed the existence check
but crashed `Color.new(1,0,0)` at runtime. See `bindcheck/README.md`.

## Stable translation units

`shard-assignments.json` pins each generated C++ type (including nested types,
template specializations and enums) to one of 16 shards. Its initial assignments
preserve the previous greedy packing: the largest payload is 26,723 UTF-8 bytes.
Existing assignments never move when a binding grows or another type disappears.
Removed names stay in the table so reintroducing one restores its shard. The
generator appends unseen names to the lightest live shard, breaking ties by shard
number; multiple unseen names and each shard's output use locale-independent name order.
Commit the updated table together with regenerated bindings. Platform filtering
never prunes the table. The aggregator continues to call all 16 shards, so a
pure type addition/removal normally leaves its contents unchanged.

The generator prints largest/smallest payload bytes and warns if the largest
exceeds 29,395 bytes (10% over the switch-over baseline) or 1.5 times the mean.
These are source-size proxies for compilation load, not RSS limits. If a warning
appears, review the new bindings and measure their compile load before accepting
further growth; there is no public API for rebalancing shards. The generator does
not automatically move existing types. Deliberately changing an existing
assignment requires reviewing the resulting shard diff and build cost.

Run the generator regressions without writing generated files:

```bash
node addons/tcxLua/tools/test-luagen.js
```
