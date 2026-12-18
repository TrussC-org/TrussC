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
        auto constructors = tcxLuaConstructors<trussc::ChipSoundNote
            , trussc::ChipSoundNote()
            , trussc::ChipSoundNote(trussc::Wave, float, float)
            , trussc::ChipSoundNote(trussc::Wave, float, float, float)
        >();
        sol::usertype<trussc::ChipSoundNote> t = lua->new_usertype<trussc::ChipSoundNote>("ChipSoundNote", constructors, sol::call_constructor, constructors);
        t["attack"] = &trussc::ChipSoundNote::attack;
        t["decay"] = &trussc::ChipSoundNote::decay;
        t["duration"] = &trussc::ChipSoundNote::duration;
        t["hz"] = &trussc::ChipSoundNote::hz;
        t["release"] = &trussc::ChipSoundNote::release;
        t["sustain"] = &trussc::ChipSoundNote::sustain;
        t["volume"] = &trussc::ChipSoundNote::volume;
        t["wave"] = &trussc::ChipSoundNote::wave;
        t["build"] = &trussc::ChipSoundNote::build;
        t["generateBuffer"] = &trussc::ChipSoundNote::generateBuffer;
        t["getTotalDuration"] = &trussc::ChipSoundNote::getTotalDuration;
    }
    {
        sol::usertype<trussc::JsonWriteReflector> t = lua->new_usertype<trussc::JsonWriteReflector>("JsonWriteReflector");
        t["derived"] = &trussc::JsonWriteReflector::derived;
        t["includeDerived"] = &trussc::JsonWriteReflector::includeDerived;
        t["members"] = &trussc::JsonWriteReflector::members;
        t["endGroup"] = &trussc::JsonWriteReflector::endGroup;
        t["isDerived"] = &trussc::JsonWriteReflector::isDerived;
        t["isReadOnly"] = &trussc::JsonWriteReflector::isReadOnly;
        t["popDerived"] = &trussc::JsonWriteReflector::popDerived;
        t["popReadOnly"] = &trussc::JsonWriteReflector::popReadOnly;
        t["pushDerived"] = &trussc::JsonWriteReflector::pushDerived;
        t["pushReadOnly"] = &trussc::JsonWriteReflector::pushReadOnly;
    }
    lua->new_usertype<trussc::ImeCompositionEventArgs::Style>("ImeCompositionEventArgsStyle",
        sol::meta_function::equal_to, [](trussc::ImeCompositionEventArgs::Style a, trussc::ImeCompositionEventArgs::Style b){ return a == b; },
        "Unspecified", sol::var(trussc::ImeCompositionEventArgs::Style::Unspecified),
        "Input", sol::var(trussc::ImeCompositionEventArgs::Style::Input),
        "Converted", sol::var(trussc::ImeCompositionEventArgs::Style::Converted),
        "Target", sol::var(trussc::ImeCompositionEventArgs::Style::Target),
        "Error", sol::var(trussc::ImeCompositionEventArgs::Style::Error));
    {
        sol::usertype<trussc::Reflector> t = lua->new_usertype<trussc::Reflector>("Reflector");
        t["endGroup"] = &trussc::Reflector::endGroup;
        t["isDerived"] = &trussc::Reflector::isDerived;
        t["isReadOnly"] = &trussc::Reflector::isReadOnly;
        t["popDerived"] = &trussc::Reflector::popDerived;
        t["popReadOnly"] = &trussc::Reflector::popReadOnly;
        t["pushDerived"] = &trussc::Reflector::pushDerived;
        t["pushReadOnly"] = &trussc::Reflector::pushReadOnly;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::EventListener
            , trussc::EventListener()
        >();
        sol::usertype<trussc::EventListener> t = lua->new_usertype<trussc::EventListener>("EventListener", constructors, sol::call_constructor, constructors);
        t["disconnect"] = &trussc::EventListener::disconnect;
        t["isConnected"] = &trussc::EventListener::isConnected;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::LogStream
            , trussc::LogStream(trussc::LogLevel)
            , trussc::LogStream(trussc::LogLevel, const std::string &)
        >();
        sol::usertype<trussc::LogStream> t = lua->new_usertype<trussc::LogStream>("LogStream", constructors, sol::call_constructor, constructors);
    }
    {
        sol::usertype<trussc::UdpReceiveEventArgs> t = lua->new_usertype<trussc::UdpReceiveEventArgs>("UdpReceiveEventArgs");
        t["data"] = &trussc::UdpReceiveEventArgs::data;
        t["remoteHost"] = &trussc::UdpReceiveEventArgs::remoteHost;
        t["remotePort"] = &trussc::UdpReceiveEventArgs::remotePort;
    }
    lua->new_usertype<trussc::SoundSource::Kind>("SoundSourceKind",
        sol::meta_function::equal_to, [](trussc::SoundSource::Kind a, trussc::SoundSource::Kind b){ return a == b; },
        "Eager", sol::var(trussc::SoundSource::Kind::Eager),
        "Stream", sol::var(trussc::SoundSource::Kind::Stream));
    lua->new_usertype<trussc::MixMode>("MixMode",
        sol::meta_function::equal_to, [](trussc::MixMode a, trussc::MixMode b){ return a == b; },
        "Auto", sol::var(trussc::MixMode::Auto),
        "DownmixMono", sol::var(trussc::MixMode::DownmixMono));
    {
        sol::usertype<trussc::Ray::Hit> t = lua->new_usertype<trussc::Ray::Hit>("RayHit");
        t["hit"] = &trussc::Ray::Hit::hit;
        t["point"] = &trussc::Ray::Hit::point;
        t["t"] = &trussc::Ray::Hit::t;
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
