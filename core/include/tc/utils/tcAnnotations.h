#pragma once
// =============================================================================
// TC_* annotation macros — source-coupled metadata for the reference generator.
//
// These expand to `[[clang::annotate("tc:...")]]` under Clang, which the
// reference structure generator (docs/scripts/structure.js) reads back from
// the AST to enrich a symbol with information that can't be derived from its
// signature: which platforms it exists on, how a template should be
// instantiated for the Lua binding, and whether it is exposed to Lua at all. (Hiding an internal-but-public symbol is
// done doc-side with `hide = true` in api-reference.toml — no source macro.)
//
// In Web Clang builds, platform/backend annotations also warn at call sites.
// Native builds retain metadata-only expansion.
// Under non-Clang compilers (MSVC, GCC) they expand to NOTHING — pure no-ops
// with zero runtime, ABI or codegen effect. The reference is generated with
// Clang, so the annotations are always available where they matter.
//
// Usage (place the macro immediately before the declaration):
//
//     TC_PLATFORMS("macos,windows,linux") void grabScreen();   // desktop only
//     TC_LUA_BIND("float,Vec2,Vec3,Color") class Tween;        // bind these T
//     TC_LUA_SKIP void runOnWorker(std::function<void()> fn);  // not in Lua
//
// Note: the annotation STRING is not emitted into Clang's JSON AST, so the
// generator recovers it from the source via each AnnotateAttr's source range.
// Keep the macro on the same declaration it annotates.
// =============================================================================

#if defined(__clang__)
  #define TC_ANNOTATE(x) [[clang::annotate(x)]]
#else
  #define TC_ANNOTATE(x)
#endif

// Restrict a symbol to a comma-separated platform list in the reference.
// Platforms: macos, windows, linux, web, android, ios.
// Use comma + space: the list is printed verbatim in Web diagnostics.
// An optional second string adds a short hint after the supported list.
// TC_BACKENDS uses metal, d3d11, opengl, gles, vulkan, webgl2, webgpu;
// Web builds check webgl2 or webgpu according to SOKOL_GLES3 / SOKOL_WGPU.
#if defined(__clang__) && defined(__EMSCRIPTEN__)
namespace trussc::internal {
// Match complete CSV entries: "webgl2" must never satisfy "web".
constexpr bool annotationListContains(const char* list, const char* token) {
    while (*list) {
        while (*list == ' ' || *list == '\t') ++list;
        const char* entry = list;
        const char* wanted = token;
        while (*entry && *entry != ',' && *wanted && *entry == *wanted) {
            ++entry;
            ++wanted;
        }
        while (*entry == ' ' || *entry == '\t') ++entry;
        if (!*wanted && (!*entry || *entry == ',')) return true;
        while (*list && *list != ',') ++list;
        if (*list) ++list;
    }
    return false;
}
} // namespace trussc::internal
// Classes/fields/enums retain their metadata; diagnose_if applies to functions
// only. Annotate constructors explicitly with the class's same platform list.
// The push/pop suppresses applicability/extension diagnostics for the Clang
// attribute, while retaining the user-defined warning at the caller.
#define TC_WEB_DIAGNOSE(condition, message) \
    _Pragma("clang diagnostic push") \
    _Pragma("clang diagnostic ignored \"-Wignored-attributes\"") \
    _Pragma("clang diagnostic ignored \"-Wgcc-compat\"") \
    __attribute__((diagnose_if(condition, message, "warning"))) \
    _Pragma("clang diagnostic pop")
#define TC_PLATFORMS(list, ...) __attribute__((annotate("tc:platforms:" list))) \
    TC_WEB_DIAGNOSE(!::trussc::internal::annotationListContains(list, "web"), \
        "not available on Web (works on: " list ")" __VA_OPT__(" " __VA_ARGS__))
#if defined(SOKOL_WGPU)
#define TC_ANNOTATION_BACKEND "webgpu"
#define TC_ANNOTATION_BACKEND_NAME "WebGPU"
#else
#define TC_ANNOTATION_BACKEND "webgl2"
#define TC_ANNOTATION_BACKEND_NAME "WebGL2"
#endif
#define TC_BACKENDS(list, ...) __attribute__((annotate("tc:backends:" list))) \
    TC_WEB_DIAGNOSE(!::trussc::internal::annotationListContains(list, TC_ANNOTATION_BACKEND), \
        "not available with the " TC_ANNOTATION_BACKEND_NAME " backend (works with: " list ")" __VA_OPT__(" " __VA_ARGS__))
#else
#define TC_PLATFORMS(list, ...) TC_ANNOTATE("tc:platforms:" list)
#define TC_BACKENDS(list, ...) TC_ANNOTATE("tc:backends:" list)
#endif

// Internal variant: the list records unconditional platforms; Web needs pthreads.
#if defined(__clang__) && defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
#define TC_PLATFORMS_PTHREADS(list) __attribute__((annotate("tc:platforms:" list))) \
    TC_WEB_DIAGNOSE(true, "not available on Web without pthreads (works on: " list ")")
#else
#define TC_PLATFORMS_PTHREADS(list) TC_ANNOTATE("tc:platforms:" list)
#endif

// Lua: instantiate + bind this template at the given comma-separated types.
#define TC_LUA_BIND(types) TC_ANNOTATE("tc:lua_bind:" types)

// Lua: do not expose this declaration to Lua. The Lua binding generator and the
// sketch reference skip it. Use it for API that is unsafe to call from Lua, such
// as a callback that runs on a thread other than the main thread.
#define TC_LUA_SKIP TC_ANNOTATE("tc:lua_skip")
