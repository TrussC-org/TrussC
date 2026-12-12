#pragma once

#include "sol/sol.hpp"
#include "tcxLuaPathAdapter.h"  // sol2 <-> std::filesystem::path (Lua string) conversion; must precede any path binding TU
#include "TrussC.h"
#include <fstream>
#include "tcxLuaEvents.h"

namespace tcx::lua {

class Bindings {
public:
    struct ModulePreferences {
        bool base = true;
        bool math = true;
        bool string = true;
        bool table = true;
        bool coroutine = true;
        bool io = false;
        bool package = false;
        bool os = false;
        bool debug = false;
        bool bit32 = false;
        bool ffi = false;
        bool utf8 = false;

        ModulePreferences() {}
    };

    using LuaModulePreferences [[deprecated("Use ModulePreferences. Will be removed in v1.0.0")]] = ModulePreferences;

    std::shared_ptr<sol::state> createState(ModulePreferences module_preference = ModulePreferences());
    [[deprecated("Use createState. Will be removed in v1.0.0")]]
    std::shared_ptr<sol::state> getLuaState(ModulePreferences preferences = ModulePreferences()) {
        return createState(preferences);
    }
    void setBindings(const std::shared_ptr<sol::state>& lua);

    /// @brief Get Estimated Lua version by checking Lua feature from Lua code side
    /// @return 
    std::string getLuaVersionEstimated(const std::shared_ptr<sol::state>& lua);

    /// @brief Estimate LuaJIT is used or not by checking Lua feature from Lua code side
    /// @return 
    bool isLuaJITUsedEstimated(const std::shared_ptr<sol::state>& lua);

    /// @brief Get able to use LuaJIT or not from Sol2
    /// @return 
    bool canUseLuaJITFromSol2();

    // -------------------------------------------------------------------------
    // Error-contained entry points
    // -------------------------------------------------------------------------
    // Neither helper throws: a Lua error is logged with logError("tcxLua") and
    // reported as false, so the app keeps running (also on the Web, where C++
    // exceptions cannot be caught). sol2's own defaults are unchanged.

    /// @brief Call the global Lua function `fn` with `args` through sol::protected_function.
    /// @return true if the call succeeded. false if it raised a Lua error (logged)
    ///         or if `fn` is nil (nothing is called, nothing is logged).
    template<typename... Args>
    static bool call(sol::state& lua, const char* fn, Args&&... args) {
        sol::object target = lua[fn];
        if (target.get_type() == sol::type::lua_nil || target.get_type() == sol::type::none) {
            return false;
        }
        if (target.get_type() != sol::type::function) {
            trussc::logError("tcxLua") << fn << ": expected a Lua function";
            return false;
        }
        sol::protected_function f = target;
        sol::protected_function_result result = f(std::forward<Args>(args)...);
        if (!result.valid()) {
            sol::error err = result;
            trussc::logError("tcxLua") << err.what();
            return false;
        }
        return true;
    }

    /// @brief Load and run a text Lua file; binary chunks are rejected.
    /// Initial sketch loads and reloads use this entry point. Script-visible
    /// standard loaders retain the Lua engine's standard behavior.
    /// @return true if the file loaded and ran. false on a missing file, a syntax
    ///         error or a runtime error (logged).
    static bool runFile(sol::state& lua, const std::filesystem::path& path);

    // Host reloads through runFile clear subscriptions automatically. Hosts that
    // replace scripts directly through sol2 must call this before replacement.
    static void clearEventListeners(sol::state& lua);

protected:
    void setEventBindings(const std::shared_ptr<sol::state>& lua);
    void setTrussCGeneratedBindings(const std::shared_ptr<sol::state>& lua);
    void setGeneratedTypeBindings(const std::shared_ptr<sol::state>& lua);   // luagen-types (Phase 2 usertypes)
    void setTypeBindings(const std::shared_ptr<sol::state>& lua);
    void setConstBindings(const std::shared_ptr<sol::state>& lua);
    void setColorConstBindings(const std::shared_ptr<sol::state>& lua);
    void setMathBindings(const std::shared_ptr<sol::state>& lua);

    template<typename TweenT, typename TweenValue>
    void defineTween(const std::shared_ptr<sol::state>& lua, std::string name){
        using EaseType = trussc::EaseType;
        using EaseMode = trussc::EaseMode;

        sol::usertype<TweenT> tween_t = lua->new_usertype<TweenT>(name,
            sol::constructors<
                TweenT(),
                TweenT(TweenValue, TweenValue, float),
                TweenT(TweenValue, TweenValue, float, EaseType),
                TweenT(TweenValue, TweenValue, float, EaseType, EaseMode)
                // FIXME: move constructor?
            >(),
            sol::call_constructor, sol::constructors<
                TweenT(),
                TweenT(TweenValue, TweenValue, float),
                TweenT(TweenValue, TweenValue, float, EaseType),
                TweenT(TweenValue, TweenValue, float, EaseType, EaseMode)
            >(),
            "complete", sol::property([](TweenT& tween, sol::this_state state) {
                return tcx_lua_detail::eventView(*tween.complete, state);
            }),
            "from", &TweenT::from,
            "to", &TweenT::to,
            "duration", &TweenT::duration,
            "ease", sol::overload(
                [](TweenT& x, EaseType t) -> TweenT& { return x.ease(t); },
                [](TweenT& x, EaseType t, EaseMode m) -> TweenT& { return x.ease(t, m); },
                [](TweenT& x, EaseType t, EaseType o) -> TweenT& { return x.ease(t, o); }
            ),
            "loop", &TweenT::loop,
            "yoyo", &TweenT::yoyo,
            "delay", &TweenT::delay,
            "start", &TweenT::start,
            "pause", &TweenT::pause,
            "resume", &TweenT::resume,
            "reset", &TweenT::reset,
            "finish", &TweenT::finish,
            "getValue", &TweenT::getValue,
            "getProgress", &TweenT::getProgress,
            "getElapsed", &TweenT::getElapsed,
            "getDuration", &TweenT::getDuration,
            "isPlaying", &TweenT::isPlaying,
            "isComplete", &TweenT::isComplete,
            "getStart", &TweenT::getStart,
            "getEnd", &TweenT::getEnd,
            "getLoopCount", &TweenT::getLoopCount
        );
    }
};

} // namespace tcx::lua

using tcxLua [[deprecated("Use tcx::lua::Bindings. Will be removed in v1.0.0")]] = tcx::lua::Bindings;
