// Lua availability follows C++ declaration existence, never TC_PLATFORMS.
// reference-data.json has no source locations or surrounding preprocessor
// conditions. Keep this small source-audited fallback until it carries them.
// Conditions below are copied from the declaration's surrounding #if, not
// inferred from its TC_PLATFORMS list. Keep REPORT.md in sync with this table.
const DECLARATION_GUARDS = {
    // core/include/tc/gpu/tcStorageBuffer.h:99-125. Currently unbindable (void*).
    'StorageBuffer::read': '!defined(__EMSCRIPTEN__) && !defined(SOKOL_WGPU)',
    // core/include/tc/utils/tcMCP.h:986-994. Namespace types are currently skipped.
    'mcp::McpRequest': '!defined(__EMSCRIPTEN__)',
};
function declarationGuard(entry) {
    if (!entry) return null;
    const id = entry.id || [entry.owner || entry.ns, entry.name].filter(Boolean).join('::');
    // A member/nested type cannot exist if its owning type is absent.
    for (const [name, condition] of Object.entries(DECLARATION_GUARDS)) {
        if (id === name || id.startsWith(name + '::')) return condition;
    }
    return null;
}

// bindcheck runs on native hosts. Both allowlisted declarations exist there
// with its native backend; only Web removes them by platform.
function offHost(entry, host) {
    return host === 'web' && !!declarationGuard(entry);
}
module.exports = { declarationGuard, offHost };
