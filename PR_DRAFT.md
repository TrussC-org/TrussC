fix: correct platform availability lists and preserve Lua bindings

Refs #2080

Correct the accepted Part 1 platform metadata and keep Lua bindings available wherever the C++ declarations exist. Calls on unsupported platforms now reach the same failure/stub behavior as C++ instead of finding a missing Lua function.

## Decision

Owner, 2026-12-29: "the Lua binding is generated for every platform, regardless of the `TC_PLATFORMS` list."

## Changes

- Integrate main through `cbf6658d9` (ten landed PRs) and regenerate all API outputs.
- Stop using `TC_PLATFORMS` to guard Lua functions, types, constructors and members; preserve reference metadata and badges.
- Keep a documented two-entry source-condition fallback for declarations actually compiled out of C++. Neither entry currently produces a binding because existing skip/namespace rules exclude them.
- Update generator regressions, bindcheck expectations and tcxLua docs. Regeneration removes 303 metadata-derived guard pairs without changing registration bodies.
- Record every expanded binding group, all source-condition exceptions with file:line, and CI risks in REPORT.md.

## Validation

- Full official regeneration and Lua generator/stable-shard regressions passed.
- Reference resolved-list regressions passed; reference and coverage platform behavior is unchanged.
- All 18 generated translation units passed native Linux and WebGPU syntax checks (36 total), with `-Werror`.
- Strict reference, Python encoding, generated-file and header-state checks passed. Full results and regeneration stability are in REPORT.md.

## Local limits

Non-Linux compilation/linking is left to CI, especially iOS Serial, Android media, non-macOS direct video submission, synchronous mobile dialogs and platform failure stubs. No device/browser execution was performed.

The actual merge history is retained in `.build/integration` because this checkout's Git metadata is read-only; the merged working files are also mirrored here.
