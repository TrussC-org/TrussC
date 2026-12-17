// AUTO-GENERATED usertype bindings from reference-data.json by luagen-types.js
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
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4996)
#else
#pragma GCC diagnostic push
#pragma clang diagnostic push
// Lua retains deprecated compatibility names, including inherited ones.
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
void tcxLuaGenShard_09(const std::shared_ptr<sol::state>& lua) {
    {
        sol::usertype<trussc::ViewportNode> t = lua->new_usertype<trussc::ViewportNode>("ViewportNode");
        t["localMatrixChanged"] = tcx_lua_detail::eventProperty<trussc::ViewportNode>(&trussc::ViewportNode::localMatrixChanged);
        t["mouseDragged"] = tcx_lua_detail::eventProperty<trussc::ViewportNode>(&trussc::ViewportNode::mouseDragged);
        t["mousePressed"] = tcx_lua_detail::eventProperty<trussc::ViewportNode>(&trussc::ViewportNode::mousePressed);
        t["mouseReleased"] = tcx_lua_detail::eventProperty<trussc::ViewportNode>(&trussc::ViewportNode::mouseReleased);
        t["mouseScrolled"] = tcx_lua_detail::eventProperty<trussc::ViewportNode>(&trussc::ViewportNode::mouseScrolled);
        t["addChild"] = sol::overload([](trussc::ViewportNode& self, trussc::ViewportNode::Ptr child) { return self.addChild(child); }, [](trussc::ViewportNode& self, trussc::ViewportNode::Ptr child, bool keepGlobalPosition) { return self.addChild(child, keepGlobalPosition); });
        t["callAfter"] = &trussc::ViewportNode::callAfter;
        t["callEvery"] = &trussc::ViewportNode::callEvery;
        t["callEveryCatchUp"] = &trussc::ViewportNode::callEveryCatchUp;
        t["cancelAllTimers"] = &trussc::ViewportNode::cancelAllTimers;
        t["cancelTimer"] = &trussc::ViewportNode::cancelTimer;
        t["cleanup"] = &trussc::ViewportNode::cleanup;
        t["destroy"] = &trussc::ViewportNode::destroy;
        t["disableEvents"] = &trussc::ViewportNode::disableEvents;
        t["draw"] = &trussc::ViewportNode::draw;
        t["enableEvents"] = &trussc::ViewportNode::enableEvents;
        t["findByInstanceId"] = &trussc::ViewportNode::findByInstanceId;
        t["findHitNode"] = &trussc::ViewportNode::findHitNode;
        t["findHitNodeFromScreen"] = &trussc::ViewportNode::findHitNodeFromScreen;
        t["getActive"] = &trussc::ViewportNode::getActive;
        t["getBottom"] = &trussc::ViewportNode::getBottom;
        t["getCameraContext"] = &trussc::ViewportNode::getCameraContext;
        t["getChildCount"] = &trussc::ViewportNode::getChildCount;
        t["getChildIndex"] = &trussc::ViewportNode::getChildIndex;
        t["getChildren"] = &trussc::ViewportNode::getChildren;
        t["getDisplayName"] = &trussc::ViewportNode::getDisplayName;
        t["getEuler"] = &trussc::ViewportNode::getEuler;
        t["getEulerDeg"] = &trussc::ViewportNode::getEulerDeg;
        t["getGlobalMatrix"] = &trussc::ViewportNode::getGlobalMatrix;
        t["getGlobalMatrixInverse"] = &trussc::ViewportNode::getGlobalMatrixInverse;
        t["getGlobalPos"] = &trussc::ViewportNode::getGlobalPos;
        t["getHeight"] = &trussc::ViewportNode::getHeight;
        t["getInstanceId"] = &trussc::ViewportNode::getInstanceId;
        t["getLeft"] = &trussc::ViewportNode::getLeft;
        t["getLocalMatrix"] = &trussc::ViewportNode::getLocalMatrix;
        t["getModByTypeName"] = &trussc::ViewportNode::getModByTypeName;
        t["getModTypeNames"] = &trussc::ViewportNode::getModTypeNames;
        t["getMods"] = &trussc::ViewportNode::getMods;
        t["getMouseX"] = &trussc::ViewportNode::getMouseX;
        t["getMouseY"] = &trussc::ViewportNode::getMouseY;
        t["getName"] = &trussc::ViewportNode::getName;
        t["getPMouseX"] = &trussc::ViewportNode::getPMouseX;
        t["getPMouseY"] = &trussc::ViewportNode::getPMouseY;
        t["getParent"] = &trussc::ViewportNode::getParent;
        t["getPos"] = &trussc::ViewportNode::getPos;
        t["getQuaternion"] = &trussc::ViewportNode::getQuaternion;
        t["getRight"] = &trussc::ViewportNode::getRight;
        t["getRot"] = &trussc::ViewportNode::getRot;
        t["getRotDeg"] = &trussc::ViewportNode::getRotDeg;
        t["getScale"] = &trussc::ViewportNode::getScale;
        t["getScaleX"] = &trussc::ViewportNode::getScaleX;
        t["getScaleY"] = &trussc::ViewportNode::getScaleY;
        t["getScaleZ"] = &trussc::ViewportNode::getScaleZ;
        t["getSize"] = &trussc::ViewportNode::getSize;
        t["getTop"] = &trussc::ViewportNode::getTop;
        t["getTypeName"] = &trussc::ViewportNode::getTypeName;
        t["getVisible"] = &trussc::ViewportNode::getVisible;
        t["getWidth"] = &trussc::ViewportNode::getWidth;
        t["getX"] = &trussc::ViewportNode::getX;
        t["getY"] = &trussc::ViewportNode::getY;
        t["getZ"] = &trussc::ViewportNode::getZ;
        t["globalToLocal"] = [](trussc::ViewportNode& self, const trussc::Vec3 & global) { return self.globalToLocal(global); };
        t["hasName"] = &trussc::ViewportNode::hasName;
        t["hitTest"] = [](trussc::ViewportNode& self, trussc::Vec2 local) { return self.hitTest(local); };
        t["insertChild"] = sol::overload([](trussc::ViewportNode& self, size_t index, trussc::ViewportNode::Ptr child) { return self.insertChild(index, child); }, [](trussc::ViewportNode& self, size_t index, trussc::ViewportNode::Ptr child, bool keepGlobalPosition) { return self.insertChild(index, child, keepGlobalPosition); });
        t["isActive"] = &trussc::ViewportNode::isActive;
        t["isClipping"] = &trussc::ViewportNode::isClipping;
        t["isDead"] = &trussc::ViewportNode::isDead;
        t["isEventsEnabled"] = &trussc::ViewportNode::isEventsEnabled;
        t["isMouseOver"] = &trussc::ViewportNode::isMouseOver;
        t["isVisible"] = &trussc::ViewportNode::isVisible;
        t["localToGlobal"] = [](trussc::ViewportNode& self, const trussc::Vec3 & local) { return self.localToGlobal(local); };
        t["moveToBack"] = &trussc::ViewportNode::moveToBack;
        t["moveToFront"] = &trussc::ViewportNode::moveToFront;
        t["onChildAdded"] = &trussc::ViewportNode::onChildAdded;
        t["onChildRemoved"] = &trussc::ViewportNode::onChildRemoved;
        t["removeAllChildren"] = &trussc::ViewportNode::removeAllChildren;
        t["removeChild"] = &trussc::ViewportNode::removeChild;
        t["setActive"] = &trussc::ViewportNode::setActive;
        t["setCameraContext"] = &trussc::ViewportNode::setCameraContext;
        t["setClipping"] = &trussc::ViewportNode::setClipping;
        t["setEuler"] = sol::overload([](trussc::ViewportNode& self, const trussc::Vec3 & euler) { return self.setEuler(euler); }, [](trussc::ViewportNode& self, float pitch, float yaw, float roll) { return self.setEuler(pitch, yaw, roll); });
        t["setEulerDeg"] = &trussc::ViewportNode::setEulerDeg;
        t["setGlobalPos"] = sol::overload([](trussc::ViewportNode& self, const trussc::Vec3 & global) { return self.setGlobalPos(global); }, [](trussc::ViewportNode& self, float x, float y) { return self.setGlobalPos(x, y); }, [](trussc::ViewportNode& self, float x, float y, float z) { return self.setGlobalPos(x, y, z); });
        t["setHeight"] = &trussc::ViewportNode::setHeight;
        t["setIsActive"] = &trussc::ViewportNode::setIsActive;
        t["setIsVisible"] = &trussc::ViewportNode::setIsVisible;
        t["setName"] = &trussc::ViewportNode::setName;
        t["setPos"] = sol::overload([](trussc::ViewportNode& self, const trussc::Vec3 & pos) { return self.setPos(pos); }, [](trussc::ViewportNode& self, float x, float y) { return self.setPos(x, y); }, [](trussc::ViewportNode& self, float x, float y, float z) { return self.setPos(x, y, z); });
        t["setQuaternion"] = &trussc::ViewportNode::setQuaternion;
        t["setRect"] = &trussc::ViewportNode::setRect;
        t["setRot"] = &trussc::ViewportNode::setRot;
        t["setRotDeg"] = &trussc::ViewportNode::setRotDeg;
        t["setScale"] = sol::overload([](trussc::ViewportNode& self, const trussc::Vec3 & s) { return self.setScale(s); }, [](trussc::ViewportNode& self, float uniform) { return self.setScale(uniform); }, [](trussc::ViewportNode& self, float sx, float sy) { return self.setScale(sx, sy); }, [](trussc::ViewportNode& self, float sx, float sy, float sz) { return self.setScale(sx, sy, sz); });
        t["setScaleX"] = &trussc::ViewportNode::setScaleX;
        t["setScaleY"] = &trussc::ViewportNode::setScaleY;
        t["setScaleZ"] = &trussc::ViewportNode::setScaleZ;
        t["setSize"] = sol::overload([](trussc::ViewportNode& self, float w, float h) { return self.setSize(w, h); }, [](trussc::ViewportNode& self, float size) { return self.setSize(size); }, [](trussc::ViewportNode& self, const trussc::Vec2 & s) { return self.setSize(s); });
        t["setVisible"] = &trussc::ViewportNode::setVisible;
        t["setWidth"] = &trussc::ViewportNode::setWidth;
        t["setX"] = &trussc::ViewportNode::setX;
        t["setY"] = &trussc::ViewportNode::setY;
        t["setZ"] = &trussc::ViewportNode::setZ;
        t["setup"] = &trussc::ViewportNode::setup;
        t["update"] = &trussc::ViewportNode::update;
    }
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__) || (defined(__APPLE__) && defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
    {
        auto constructors = tcxLuaConstructors<trussc::ScreenRecorder
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__) || (defined(__APPLE__) && defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
            , trussc::ScreenRecorder()
#endif
        >();
        sol::usertype<trussc::ScreenRecorder> t = lua->new_usertype<trussc::ScreenRecorder>("ScreenRecorder", constructors, sol::call_constructor, constructors);
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__) || (defined(__APPLE__) && defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
        t["getFrameCount"] = &trussc::ScreenRecorder::getFrameCount;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__) || (defined(__APPLE__) && defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
        t["getPath"] = &trussc::ScreenRecorder::getPath;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__) || (defined(__APPLE__) && defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
        t["getRejectedFrameCount"] = &trussc::ScreenRecorder::getRejectedFrameCount;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__) || (defined(__APPLE__) && defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
        t["isRecording"] = &trussc::ScreenRecorder::isRecording;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__) || (defined(__APPLE__) && defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
        t["start"] = sol::overload([](trussc::ScreenRecorder& self, const fs::path & path) { return self.start(path); }, [](trussc::ScreenRecorder& self, const fs::path & path, const trussc::VideoRecordSettings & settings) { return self.start(path, settings); }, [](trussc::ScreenRecorder& self, const trussc::Fbo & fbo, const fs::path & path) { return self.start(fbo, path); }, [](trussc::ScreenRecorder& self, const trussc::Fbo & fbo, const fs::path & path, const trussc::VideoRecordSettings & settings) { return self.start(fbo, path, settings); }, [](trussc::ScreenRecorder& self, const fs::path & path, float durationSec) { return self.start(path, durationSec); }, [](trussc::ScreenRecorder& self, const trussc::Fbo & fbo, const fs::path & path, float durationSec) { return self.start(fbo, path, durationSec); });
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__) || (defined(__APPLE__) && defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
        t["stop"] = &trussc::ScreenRecorder::stop;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__) || (defined(__APPLE__) && defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
        t["writer"] = &trussc::ScreenRecorder::writer;
#endif
    }
#endif
    {
        auto constructors = tcxLuaConstructors<trussc::Vec4
            , trussc::Vec4()
            , trussc::Vec4(float, float, float, float)
            , trussc::Vec4(float)
            , trussc::Vec4(const trussc::Vec3 &)
            , trussc::Vec4(const trussc::Vec3 &, float)
            , trussc::Vec4(const trussc::Vec2 &)
            , trussc::Vec4(const trussc::Vec2 &, float)
            , trussc::Vec4(const trussc::Vec2 &, float, float)
        >();
        sol::usertype<trussc::Vec4> t = lua->new_usertype<trussc::Vec4>("Vec4", constructors, sol::call_constructor, constructors);
        t[sol::meta_function::multiplication] = sol::overload([](const trussc::Vec4& a, const trussc::Vec4 & b){ return a * b; }, [](const trussc::Vec4& a, float b){ return a * b; });
        t[sol::meta_function::addition] = [](const trussc::Vec4& a, const trussc::Vec4 & b){ return a + b; };
        t[sol::meta_function::subtraction] = [](const trussc::Vec4& a, const trussc::Vec4 & b){ return a - b; };
        t[sol::meta_function::unary_minus] = [](const trussc::Vec4& a){ return -a; };
        t[sol::meta_function::division] = sol::overload([](const trussc::Vec4& a, const trussc::Vec4 & b){ return a / b; }, [](const trussc::Vec4& a, float b){ return a / b; });
        t[sol::meta_function::equal_to] = [](const trussc::Vec4& a, const trussc::Vec4 & b){ return a == b; };
        t[sol::meta_function::index] = [](const trussc::Vec4& a, int b){ return a[b]; };
        t["w"] = &trussc::Vec4::w;
        t["x"] = &trussc::Vec4::x;
        t["y"] = &trussc::Vec4::y;
        t["z"] = &trussc::Vec4::z;
        t["dot"] = &trussc::Vec4::dot;
        t["length"] = &trussc::Vec4::length;
        t["lengthSquared"] = &trussc::Vec4::lengthSquared;
        t["lerp"] = &trussc::Vec4::lerp;
        t["normalize"] = &trussc::Vec4::normalize;
        t["normalized"] = &trussc::Vec4::normalized;
        t["set"] = sol::overload([](trussc::Vec4& self, float x_, float y_, float z_, float w_) -> decltype(auto) { return self.set(x_, y_, z_, w_); }, [](trussc::Vec4& self, const trussc::Vec4 & v) -> decltype(auto) { return self.set(v); });
        t["xy"] = &trussc::Vec4::xy;
        t["xyz"] = &trussc::Vec4::xyz;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::ColorHSB
            , trussc::ColorHSB()
            , trussc::ColorHSB(float, float, float)
            , trussc::ColorHSB(float, float, float, float)
        >();
        sol::usertype<trussc::ColorHSB> t = lua->new_usertype<trussc::ColorHSB>("ColorHSB", constructors, sol::call_constructor, constructors);
        t["a"] = &trussc::ColorHSB::a;
        t["b"] = &trussc::ColorHSB::b;
        t["h"] = &trussc::ColorHSB::h;
        t["s"] = &trussc::ColorHSB::s;
        t["lerp"] = sol::overload([](trussc::ColorHSB& self, const trussc::ColorHSB & target, float t) { return self.lerp(target, t); }, [](trussc::ColorHSB& self, const trussc::ColorHSB & target, float t, bool shortestPath) { return self.lerp(target, t, shortestPath); });
        t["toLinear"] = &trussc::ColorHSB::toLinear;
        t["toOKLCH"] = &trussc::ColorHSB::toOKLCH;
        t["toOKLab"] = &trussc::ColorHSB::toOKLab;
        t["toRGB"] = &trussc::ColorHSB::toRGB;
    }
    lua->new_usertype<trussc::TextureFormat>("TextureFormat",
        sol::meta_function::equal_to, [](trussc::TextureFormat a, trussc::TextureFormat b){ return a == b; },
        "RGBA8", sol::var(trussc::TextureFormat::RGBA8),
        "RGBA16F", sol::var(trussc::TextureFormat::RGBA16F),
        "RGBA32F", sol::var(trussc::TextureFormat::RGBA32F),
        "R8", sol::var(trussc::TextureFormat::R8),
        "R16F", sol::var(trussc::TextureFormat::R16F),
        "R32F", sol::var(trussc::TextureFormat::R32F),
        "RG8", sol::var(trussc::TextureFormat::RG8),
        "RG16F", sol::var(trussc::TextureFormat::RG16F),
        "RG32F", sol::var(trussc::TextureFormat::RG32F),
        "BGRA8", sol::var(trussc::TextureFormat::BGRA8),
        "RGBA16", sol::var(trussc::TextureFormat::RGBA16));
    {
        sol::usertype<trussc::KeyEventArgs> t = lua->new_usertype<trussc::KeyEventArgs>("KeyEventArgs");
        t["alt"] = &trussc::KeyEventArgs::alt;
        t["consumed"] = &trussc::KeyEventArgs::consumed;
        t["ctrl"] = &trussc::KeyEventArgs::ctrl;
        t["injected"] = &trussc::KeyEventArgs::injected;
        t["isRepeat"] = &trussc::KeyEventArgs::isRepeat;
        t["key"] = &trussc::KeyEventArgs::key;
        t["shift"] = &trussc::KeyEventArgs::shift;
        t["sourceTag"] = &trussc::KeyEventArgs::sourceTag;
        t["super"] = &trussc::KeyEventArgs::super;
    }
    {
        sol::usertype<trussc::GraphicsBackend> t = lua->new_usertype<trussc::GraphicsBackend>("GraphicsBackend");
        t["isD3D11"] = &trussc::GraphicsBackend::isD3D11;
        t["isMetal"] = &trussc::GraphicsBackend::isMetal;
        t["isOpenGL"] = &trussc::GraphicsBackend::isOpenGL;
        t["isVulkan"] = &trussc::GraphicsBackend::isVulkan;
        t["isWebGL2"] = &trussc::GraphicsBackend::isWebGL2;
        t["isWebGPU"] = &trussc::GraphicsBackend::isWebGPU;
        t["name"] = &trussc::GraphicsBackend::name;
    }
    lua->new_usertype<trussc::ThermalState>("ThermalState",
        sol::meta_function::equal_to, [](trussc::ThermalState a, trussc::ThermalState b){ return a == b; },
        "Nominal", sol::var(trussc::ThermalState::Nominal),
        "Fair", sol::var(trussc::ThermalState::Fair),
        "Serious", sol::var(trussc::ThermalState::Serious),
        "Critical", sol::var(trussc::ThermalState::Critical));
    lua->new_usertype<trussc::AudioPerformanceProfile>("AudioPerformanceProfile",
        sol::meta_function::equal_to, [](trussc::AudioPerformanceProfile a, trussc::AudioPerformanceProfile b){ return a == b; },
        "LowLatency", sol::var(trussc::AudioPerformanceProfile::LowLatency),
        "Conservative", sol::var(trussc::AudioPerformanceProfile::Conservative));
    lua->new_usertype<trussc::StrokeJoin>("StrokeJoin",
        sol::meta_function::equal_to, [](trussc::StrokeJoin a, trussc::StrokeJoin b){ return a == b; },
        "Miter", sol::var(trussc::StrokeJoin::Miter),
        "Round", sol::var(trussc::StrokeJoin::Round),
        "Bevel", sol::var(trussc::StrokeJoin::Bevel));
    lua->new_usertype<trussc::AxisMode>("AxisMode",
        sol::meta_function::equal_to, [](trussc::AxisMode a, trussc::AxisMode b){ return a == b; },
        "None", sol::var(trussc::AxisMode::None),
        "Fill", sol::var(trussc::AxisMode::Fill),
        "Content", sol::var(trussc::AxisMode::Content));
    {
        sol::usertype<trussc::HeadlessSettings> t = lua->new_usertype<trussc::HeadlessSettings>("HeadlessSettings");
        t["targetFps"] = &trussc::HeadlessSettings::targetFps;
        t["setFps"] = &trussc::HeadlessSettings::setFps;
    }
    {
        sol::usertype<trussc::ResizeEventArgs> t = lua->new_usertype<trussc::ResizeEventArgs>("ResizeEventArgs");
        t["height"] = &trussc::ResizeEventArgs::height;
        t["width"] = &trussc::ResizeEventArgs::width;
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
