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
void tcxLuaGenShard_10(const std::shared_ptr<sol::state>& lua) {
    {
        sol::usertype<trussc::LayerNode> t = lua->new_usertype<trussc::LayerNode>("LayerNode");
        t["localMatrixChanged"] = tcx_lua_detail::eventProperty<trussc::LayerNode>(&trussc::LayerNode::localMatrixChanged);
        t["mouseDragged"] = tcx_lua_detail::eventProperty<trussc::LayerNode>(&trussc::LayerNode::mouseDragged);
        t["mousePressed"] = tcx_lua_detail::eventProperty<trussc::LayerNode>(&trussc::LayerNode::mousePressed);
        t["mouseReleased"] = tcx_lua_detail::eventProperty<trussc::LayerNode>(&trussc::LayerNode::mouseReleased);
        t["mouseScrolled"] = tcx_lua_detail::eventProperty<trussc::LayerNode>(&trussc::LayerNode::mouseScrolled);
        t["addChild"] = sol::overload([](trussc::LayerNode& self, trussc::LayerNode::Ptr child) { return self.addChild(child); }, [](trussc::LayerNode& self, trussc::LayerNode::Ptr child, bool keepGlobalPosition) { return self.addChild(child, keepGlobalPosition); });
        t["callAfter"] = &trussc::LayerNode::callAfter;
        t["callEvery"] = &trussc::LayerNode::callEvery;
        t["callEveryCatchUp"] = &trussc::LayerNode::callEveryCatchUp;
        t["cancelAllTimers"] = &trussc::LayerNode::cancelAllTimers;
        t["cancelTimer"] = &trussc::LayerNode::cancelTimer;
        t["cleanup"] = &trussc::LayerNode::cleanup;
        t["destroy"] = &trussc::LayerNode::destroy;
        t["disableClear"] = &trussc::LayerNode::disableClear;
        t["disableEvents"] = &trussc::LayerNode::disableEvents;
        t["draw"] = &trussc::LayerNode::draw;
        t["enableClear"] = &trussc::LayerNode::enableClear;
        t["enableEvents"] = &trussc::LayerNode::enableEvents;
        t["findByInstanceId"] = &trussc::LayerNode::findByInstanceId;
        t["findHitNode"] = &trussc::LayerNode::findHitNode;
        t["findHitNodeFromScreen"] = &trussc::LayerNode::findHitNodeFromScreen;
        t["getActive"] = &trussc::LayerNode::getActive;
        t["getBottom"] = &trussc::LayerNode::getBottom;
        t["getCameraContext"] = &trussc::LayerNode::getCameraContext;
        t["getChildCount"] = &trussc::LayerNode::getChildCount;
        t["getChildIndex"] = &trussc::LayerNode::getChildIndex;
        t["getChildren"] = &trussc::LayerNode::getChildren;
        t["getDisplayName"] = &trussc::LayerNode::getDisplayName;
        t["getEuler"] = &trussc::LayerNode::getEuler;
        t["getEulerDeg"] = &trussc::LayerNode::getEulerDeg;
        t["getFbo"] = [](trussc::LayerNode& self) -> decltype(auto) { return self.getFbo(); };
        t["getGlobalMatrix"] = &trussc::LayerNode::getGlobalMatrix;
        t["getGlobalMatrixInverse"] = &trussc::LayerNode::getGlobalMatrixInverse;
        t["getGlobalPos"] = &trussc::LayerNode::getGlobalPos;
        t["getHeight"] = &trussc::LayerNode::getHeight;
        t["getInstanceId"] = &trussc::LayerNode::getInstanceId;
        t["getLeft"] = &trussc::LayerNode::getLeft;
        t["getLocalMatrix"] = &trussc::LayerNode::getLocalMatrix;
        t["getModByTypeName"] = &trussc::LayerNode::getModByTypeName;
        t["getModTypeNames"] = &trussc::LayerNode::getModTypeNames;
        t["getMods"] = &trussc::LayerNode::getMods;
        t["getMouseX"] = &trussc::LayerNode::getMouseX;
        t["getMouseY"] = &trussc::LayerNode::getMouseY;
        t["getName"] = &trussc::LayerNode::getName;
        t["getPMouseX"] = &trussc::LayerNode::getPMouseX;
        t["getPMouseY"] = &trussc::LayerNode::getPMouseY;
        t["getParent"] = &trussc::LayerNode::getParent;
        t["getPos"] = &trussc::LayerNode::getPos;
        t["getQuaternion"] = &trussc::LayerNode::getQuaternion;
        t["getRight"] = &trussc::LayerNode::getRight;
        t["getRot"] = &trussc::LayerNode::getRot;
        t["getRotDeg"] = &trussc::LayerNode::getRotDeg;
        t["getScale"] = &trussc::LayerNode::getScale;
        t["getScaleX"] = &trussc::LayerNode::getScaleX;
        t["getScaleY"] = &trussc::LayerNode::getScaleY;
        t["getScaleZ"] = &trussc::LayerNode::getScaleZ;
        t["getSize"] = &trussc::LayerNode::getSize;
        t["getTop"] = &trussc::LayerNode::getTop;
        t["getTypeName"] = &trussc::LayerNode::getTypeName;
        t["getVisible"] = &trussc::LayerNode::getVisible;
        t["getWidth"] = &trussc::LayerNode::getWidth;
        t["getX"] = &trussc::LayerNode::getX;
        t["getY"] = &trussc::LayerNode::getY;
        t["getZ"] = &trussc::LayerNode::getZ;
        t["globalToLocal"] = [](trussc::LayerNode& self, const trussc::Vec3 & global) { return self.globalToLocal(global); };
        t["hasName"] = &trussc::LayerNode::hasName;
        t["hitTest"] = [](trussc::LayerNode& self, trussc::Vec2 local) { return self.hitTest(local); };
        t["insertChild"] = sol::overload([](trussc::LayerNode& self, size_t index, trussc::LayerNode::Ptr child) { return self.insertChild(index, child); }, [](trussc::LayerNode& self, size_t index, trussc::LayerNode::Ptr child, bool keepGlobalPosition) { return self.insertChild(index, child, keepGlobalPosition); });
        t["isActive"] = &trussc::LayerNode::isActive;
        t["isClipping"] = &trussc::LayerNode::isClipping;
        t["isDead"] = &trussc::LayerNode::isDead;
        t["isEventsEnabled"] = &trussc::LayerNode::isEventsEnabled;
        t["isMouseOver"] = &trussc::LayerNode::isMouseOver;
        t["isVisible"] = &trussc::LayerNode::isVisible;
        t["localToGlobal"] = [](trussc::LayerNode& self, const trussc::Vec3 & local) { return self.localToGlobal(local); };
        t["moveToBack"] = &trussc::LayerNode::moveToBack;
        t["moveToFront"] = &trussc::LayerNode::moveToFront;
        t["onChildAdded"] = &trussc::LayerNode::onChildAdded;
        t["onChildRemoved"] = &trussc::LayerNode::onChildRemoved;
        t["removeAllChildren"] = &trussc::LayerNode::removeAllChildren;
        t["removeChild"] = &trussc::LayerNode::removeChild;
        t["setActive"] = &trussc::LayerNode::setActive;
        t["setCameraContext"] = &trussc::LayerNode::setCameraContext;
        t["setClearColor"] = &trussc::LayerNode::setClearColor;
        t["setClipping"] = &trussc::LayerNode::setClipping;
        t["setEuler"] = sol::overload([](trussc::LayerNode& self, const trussc::Vec3 & euler) { return self.setEuler(euler); }, [](trussc::LayerNode& self, float pitch, float yaw, float roll) { return self.setEuler(pitch, yaw, roll); });
        t["setEulerDeg"] = &trussc::LayerNode::setEulerDeg;
        t["setGlobalPos"] = sol::overload([](trussc::LayerNode& self, const trussc::Vec3 & global) { return self.setGlobalPos(global); }, [](trussc::LayerNode& self, float x, float y) { return self.setGlobalPos(x, y); }, [](trussc::LayerNode& self, float x, float y, float z) { return self.setGlobalPos(x, y, z); });
        t["setHeight"] = &trussc::LayerNode::setHeight;
        t["setIsActive"] = &trussc::LayerNode::setIsActive;
        t["setIsVisible"] = &trussc::LayerNode::setIsVisible;
        t["setName"] = &trussc::LayerNode::setName;
        t["setOpacity"] = &trussc::LayerNode::setOpacity;
        t["setPos"] = sol::overload([](trussc::LayerNode& self, const trussc::Vec3 & pos) { return self.setPos(pos); }, [](trussc::LayerNode& self, float x, float y) { return self.setPos(x, y); }, [](trussc::LayerNode& self, float x, float y, float z) { return self.setPos(x, y, z); });
        t["setQuaternion"] = &trussc::LayerNode::setQuaternion;
        t["setRect"] = &trussc::LayerNode::setRect;
        t["setRot"] = &trussc::LayerNode::setRot;
        t["setRotDeg"] = &trussc::LayerNode::setRotDeg;
        t["setScale"] = sol::overload([](trussc::LayerNode& self, const trussc::Vec3 & s) { return self.setScale(s); }, [](trussc::LayerNode& self, float uniform) { return self.setScale(uniform); }, [](trussc::LayerNode& self, float sx, float sy) { return self.setScale(sx, sy); }, [](trussc::LayerNode& self, float sx, float sy, float sz) { return self.setScale(sx, sy, sz); });
        t["setScaleX"] = &trussc::LayerNode::setScaleX;
        t["setScaleY"] = &trussc::LayerNode::setScaleY;
        t["setScaleZ"] = &trussc::LayerNode::setScaleZ;
        t["setSize"] = sol::overload([](trussc::LayerNode& self, float w, float h) { return self.setSize(w, h); }, [](trussc::LayerNode& self, float size) { return self.setSize(size); }, [](trussc::LayerNode& self, const trussc::Vec2 & s) { return self.setSize(s); });
        t["setVisible"] = &trussc::LayerNode::setVisible;
        t["setWidth"] = &trussc::LayerNode::setWidth;
        t["setX"] = &trussc::LayerNode::setX;
        t["setY"] = &trussc::LayerNode::setY;
        t["setZ"] = &trussc::LayerNode::setZ;
        t["setup"] = &trussc::LayerNode::setup;
        t["update"] = &trussc::LayerNode::update;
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
    lua->new_usertype<trussc::Cursor>("Cursor",
        sol::meta_function::equal_to, [](trussc::Cursor a, trussc::Cursor b){ return a == b; },
        "Default", sol::var(trussc::Cursor::Default),
        "Arrow", sol::var(trussc::Cursor::Arrow),
        "IBeam", sol::var(trussc::Cursor::IBeam),
        "Crosshair", sol::var(trussc::Cursor::Crosshair),
        "Hand", sol::var(trussc::Cursor::Hand),
        "ResizeEW", sol::var(trussc::Cursor::ResizeEW),
        "ResizeNS", sol::var(trussc::Cursor::ResizeNS),
        "ResizeNWSE", sol::var(trussc::Cursor::ResizeNWSE),
        "ResizeNESW", sol::var(trussc::Cursor::ResizeNESW),
        "ResizeAll", sol::var(trussc::Cursor::ResizeAll),
        "NotAllowed", sol::var(trussc::Cursor::NotAllowed),
        "Custom0", sol::var(trussc::Cursor::Custom0),
        "Custom1", sol::var(trussc::Cursor::Custom1),
        "Custom2", sol::var(trussc::Cursor::Custom2),
        "Custom3", sol::var(trussc::Cursor::Custom3),
        "Custom4", sol::var(trussc::Cursor::Custom4),
        "Custom5", sol::var(trussc::Cursor::Custom5),
        "Custom6", sol::var(trussc::Cursor::Custom6),
        "Custom7", sol::var(trussc::Cursor::Custom7),
        "Custom8", sol::var(trussc::Cursor::Custom8),
        "Custom9", sol::var(trussc::Cursor::Custom9),
        "Custom10", sol::var(trussc::Cursor::Custom10),
        "Custom11", sol::var(trussc::Cursor::Custom11),
        "Custom12", sol::var(trussc::Cursor::Custom12),
        "Custom13", sol::var(trussc::Cursor::Custom13),
        "Custom14", sol::var(trussc::Cursor::Custom14),
        "Custom15", sol::var(trussc::Cursor::Custom15));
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
        sol::usertype<trussc::CameraContext> t = lua->new_usertype<trussc::CameraContext>("CameraContext");
        t["pickable"] = &trussc::CameraContext::pickable;
        t["projection"] = &trussc::CameraContext::projection;
        t["view"] = &trussc::CameraContext::view;
        t["viewH"] = &trussc::CameraContext::viewH;
        t["viewW"] = &trussc::CameraContext::viewW;
        t["viewX"] = &trussc::CameraContext::viewX;
        t["viewY"] = &trussc::CameraContext::viewY;
        t["viewportBounded"] = &trussc::CameraContext::viewportBounded;
        t["containsScreenPoint"] = &trussc::CameraContext::containsScreenPoint;
        t["screenPointToRay"] = &trussc::CameraContext::screenPointToRay;
        t["worldToScreen"] = &trussc::CameraContext::worldToScreen;
    }
    {
        sol::usertype<trussc::CharEventArgs> t = lua->new_usertype<trussc::CharEventArgs>("CharEventArgs");
        t["alt"] = &trussc::CharEventArgs::alt;
        t["codepoint"] = &trussc::CharEventArgs::codepoint;
        t["consumed"] = &trussc::CharEventArgs::consumed;
        t["ctrl"] = &trussc::CharEventArgs::ctrl;
        t["injected"] = &trussc::CharEventArgs::injected;
        t["isRepeat"] = &trussc::CharEventArgs::isRepeat;
        t["shift"] = &trussc::CharEventArgs::shift;
        t["sourceTag"] = &trussc::CharEventArgs::sourceTag;
        t["super"] = &trussc::CharEventArgs::super;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::LogEventArgs
            , trussc::LogEventArgs(trussc::LogLevel, const std::string &)
        >();
        sol::usertype<trussc::LogEventArgs> t = lua->new_usertype<trussc::LogEventArgs>("LogEventArgs", constructors, sol::call_constructor, constructors);
        t["level"] = &trussc::LogEventArgs::level;
        t["message"] = &trussc::LogEventArgs::message;
        t["timestamp"] = &trussc::LogEventArgs::timestamp;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::EventListener
            , trussc::EventListener()
        >();
        sol::usertype<trussc::EventListener> t = lua->new_usertype<trussc::EventListener>("EventListener", constructors, sol::call_constructor, constructors);
        t["disconnect"] = &trussc::EventListener::disconnect;
        t["isConnected"] = &trussc::EventListener::isConnected;
    }
    lua->new_usertype<trussc::FitMode>("FitMode",
        sol::meta_function::equal_to, [](trussc::FitMode a, trussc::FitMode b){ return a == b; },
        "None", sol::var(trussc::FitMode::None),
        "Fit", sol::var(trussc::FitMode::Fit),
        "Fill", sol::var(trussc::FitMode::Fill),
        "Stretch", sol::var(trussc::FitMode::Stretch));
    {
        sol::usertype<trussc::Location> t = lua->new_usertype<trussc::Location>("Location");
        t["accuracy"] = &trussc::Location::accuracy;
        t["altitude"] = &trussc::Location::altitude;
        t["latitude"] = &trussc::Location::latitude;
        t["longitude"] = &trussc::Location::longitude;
    }
    {
        sol::usertype<trussc::RuntimeSettings> t = lua->new_usertype<trussc::RuntimeSettings>("RuntimeSettings");
        t["uniformBufferReserve"] = &trussc::RuntimeSettings::uniformBufferReserve;
        t["reserveUniformBuffer"] = &trussc::RuntimeSettings::reserveUniformBuffer;
    }
    lua->new_usertype<trussc::MixMode>("MixMode",
        sol::meta_function::equal_to, [](trussc::MixMode a, trussc::MixMode b){ return a == b; },
        "Auto", sol::var(trussc::MixMode::Auto),
        "DownmixMono", sol::var(trussc::MixMode::DownmixMono));
    {
        sol::usertype<trussc::TcpReceiveEventArgs> t = lua->new_usertype<trussc::TcpReceiveEventArgs>("TcpReceiveEventArgs");
        t["data"] = &trussc::TcpReceiveEventArgs::data;
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
