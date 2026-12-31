#pragma once
// tcxLuaLint — static "undefined global" lint for Lua chunks.
//
// Lua itself has no compile-time check for undefined variables: reading an
// unknown name silently yields nil at runtime. For live-coding hosts
// (TrussSketch hot reload, exampleLiveUpdate, ...) that is a poor experience —
// a typo'd name only surfaces as a nil-arithmetic error mid-frame, if at all.
//
// This lint compiles (WITHOUT running) each chunk and scans the resulting
// bytecode: every global read (GETTABUP _ENV "name") whose name is neither
// assigned anywhere in the given chunks (SETTABUP _ENV) nor already present
// in the state's globals is reported with its chunk name and line.
//
// Notes:
//  * Plain Lua 5.4 only. With LuaJIT (TCXLUA_USE_LUAJIT) the bytecode format
//    differs, so only compilation/bytecode structure checks run on that engine.
//  * Dynamic global access (_G["x"], rawset) is invisible to the scan; a read
//    of such a name is a false positive. Escape hatch: assign the name once
//    (even `name = nil` counts as a definition).

#include <string>
#include <utility>
#include <vector>

struct lua_State;

namespace tcx::lua {

struct LintIssue {
    std::string chunk;       // chunk (file) name the read occurs in
    int line;                // 1-based line of the read
    std::string name;        // the undefined global being read
    std::string suggestion;  // nearest known name (empty = no good match)
};

// Lint the given (chunkName, code) list against lua's current globals
// (bind everything BEFORE calling). Source chunks with syntax errors are skipped —
// the host's normal load path reports syntax errors with better context.
// A binary-structure/depth/allocation/lookup failure rejects that file's lint
// results and returns one diagnostic with its chunk name and line 0. Other
// files retain their results. Failure while building the shared global-name
// snapshot returns a "[lint]" diagnostic. If a failure diagnostic cannot be
// allocated, reports Error to stderr and returns an empty vector without throwing.
std::vector<LintIssue> lintUndefinedGlobals(
    lua_State* lua,
    const std::vector<std::pair<std::string, std::string>>& files);

} // namespace tcx::lua

using LuaLintIssue [[deprecated("Use tcx::lua::LintIssue. Will be removed in v1.0.0")]] = tcx::lua::LintIssue;
[[deprecated("Use tcx::lua::lintUndefinedGlobals. Will be removed in v1.0.0")]]
inline std::vector<tcx::lua::LintIssue> tcxLuaLintUndefinedGlobals(
    lua_State* lua, const std::vector<std::pair<std::string, std::string>>& files) {
    return tcx::lua::lintUndefinedGlobals(lua, files);
}
