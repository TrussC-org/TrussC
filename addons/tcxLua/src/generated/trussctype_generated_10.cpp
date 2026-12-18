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
    {
        auto constructors = tcxLuaConstructors<trussc::TweenMod
            , trussc::TweenMod()
        >();
        sol::usertype<trussc::TweenMod> t = lua->new_usertype<trussc::TweenMod>("TweenMod", constructors, sol::call_constructor, constructors);
        t["complete"] = tcx_lua_detail::eventProperty<trussc::TweenMod>(&trussc::TweenMod::complete);
        t["delay"] = &trussc::TweenMod::delay;
        t["duration"] = &trussc::TweenMod::duration;
        t["ease"] = sol::overload([](trussc::TweenMod& self, trussc::EaseType type) -> decltype(auto) { return self.ease(type); }, [](trussc::TweenMod& self, trussc::EaseType type, trussc::EaseMode mode) -> decltype(auto) { return self.ease(type, mode); }, [](trussc::TweenMod& self, trussc::EaseFunction fn) -> decltype(auto) { return self.ease(fn); }, [](trussc::TweenMod& self, trussc::EaseFunction fn, trussc::EaseMode mode) -> decltype(auto) { return self.ease(fn, mode); });
        t["getDelay"] = &trussc::TweenMod::getDelay;
        t["getDuration"] = &trussc::TweenMod::getDuration;
        t["getEaseMode"] = &trussc::TweenMod::getEaseMode;
        t["getEaseType"] = &trussc::TweenMod::getEaseType;
        t["getOwner"] = [](trussc::TweenMod& self) { return self.getOwner(); };
        t["getProgress"] = &trussc::TweenMod::getProgress;
        t["isComplete"] = &trussc::TweenMod::isComplete;
        t["isPlaying"] = &trussc::TweenMod::isPlaying;
        t["moveBy"] = sol::overload([](trussc::TweenMod& self, float dx, float dy) -> decltype(auto) { return self.moveBy(dx, dy); }, [](trussc::TweenMod& self, float dx, float dy, float dz) -> decltype(auto) { return self.moveBy(dx, dy, dz); }, [](trussc::TweenMod& self, const trussc::Vec3 & delta) -> decltype(auto) { return self.moveBy(delta); }, [](trussc::TweenMod& self, const trussc::Vec2 & delta) -> decltype(auto) { return self.moveBy(delta); });
        t["moveFrom"] = sol::overload([](trussc::TweenMod& self, float x, float y) -> decltype(auto) { return self.moveFrom(x, y); }, [](trussc::TweenMod& self, float x, float y, float z) -> decltype(auto) { return self.moveFrom(x, y, z); }, [](trussc::TweenMod& self, const trussc::Vec3 & pos) -> decltype(auto) { return self.moveFrom(pos); });
        t["moveTo"] = sol::overload([](trussc::TweenMod& self, float x, float y) -> decltype(auto) { return self.moveTo(x, y); }, [](trussc::TweenMod& self, float x, float y, float z) -> decltype(auto) { return self.moveTo(x, y, z); }, [](trussc::TweenMod& self, const trussc::Vec3 & pos) -> decltype(auto) { return self.moveTo(pos); }, [](trussc::TweenMod& self, const trussc::Vec2 & pos) -> decltype(auto) { return self.moveTo(pos); });
        t["pause"] = &trussc::TweenMod::pause;
        t["reset"] = &trussc::TweenMod::reset;
        t["resume"] = &trussc::TweenMod::resume;
        t["rotateBy"] = &trussc::TweenMod::rotateBy;
        t["rotateFrom"] = sol::overload([](trussc::TweenMod& self, float radians) -> decltype(auto) { return self.rotateFrom(radians); }, [](trussc::TweenMod& self, const trussc::Quaternion & q) -> decltype(auto) { return self.rotateFrom(q); });
        t["rotateTo"] = sol::overload([](trussc::TweenMod& self, float radians) -> decltype(auto) { return self.rotateTo(radians); }, [](trussc::TweenMod& self, const trussc::Quaternion & q) -> decltype(auto) { return self.rotateTo(q); });
        t["rotateXBy"] = &trussc::TweenMod::rotateXBy;
        t["rotateXFrom"] = &trussc::TweenMod::rotateXFrom;
        t["rotateXTo"] = &trussc::TweenMod::rotateXTo;
        t["rotateYBy"] = &trussc::TweenMod::rotateYBy;
        t["rotateYFrom"] = &trussc::TweenMod::rotateYFrom;
        t["rotateYTo"] = &trussc::TweenMod::rotateYTo;
        t["rotateZBy"] = &trussc::TweenMod::rotateZBy;
        t["rotateZTo"] = &trussc::TweenMod::rotateZTo;
        t["scaleBy"] = sol::overload([](trussc::TweenMod& self, float factor) -> decltype(auto) { return self.scaleBy(factor); }, [](trussc::TweenMod& self, float sx, float sy) -> decltype(auto) { return self.scaleBy(sx, sy); }, [](trussc::TweenMod& self, float sx, float sy, float sz) -> decltype(auto) { return self.scaleBy(sx, sy, sz); });
        t["scaleFrom"] = sol::overload([](trussc::TweenMod& self, float uniform) -> decltype(auto) { return self.scaleFrom(uniform); }, [](trussc::TweenMod& self, float sx, float sy) -> decltype(auto) { return self.scaleFrom(sx, sy); }, [](trussc::TweenMod& self, float sx, float sy, float sz) -> decltype(auto) { return self.scaleFrom(sx, sy, sz); });
        t["scaleTo"] = sol::overload([](trussc::TweenMod& self, float uniform) -> decltype(auto) { return self.scaleTo(uniform); }, [](trussc::TweenMod& self, float sx, float sy) -> decltype(auto) { return self.scaleTo(sx, sy); }, [](trussc::TweenMod& self, float sx, float sy, float sz) -> decltype(auto) { return self.scaleTo(sx, sy, sz); }, [](trussc::TweenMod& self, const trussc::Vec3 & s) -> decltype(auto) { return self.scaleTo(s); });
        t["start"] = &trussc::TweenMod::start;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::Rect
            , trussc::Rect()
            , trussc::Rect(float, float, float, float)
            , trussc::Rect(const trussc::Vec2 &, float, float)
            , trussc::Rect(const trussc::Vec3 &, float, float)
            , trussc::Rect(float, float, float, float, float)
        >();
        sol::usertype<trussc::Rect> t = lua->new_usertype<trussc::Rect>("Rect", constructors, sol::call_constructor, constructors);
        t["height"] = &trussc::Rect::height;
        t["width"] = &trussc::Rect::width;
        t["x"] = &trussc::Rect::x;
        t["y"] = &trussc::Rect::y;
        t["contains"] = &trussc::Rect::contains;
        t["getBottom"] = &trussc::Rect::getBottom;
        t["getCenter"] = &trussc::Rect::getCenter;
        t["getCenterX"] = &trussc::Rect::getCenterX;
        t["getCenterY"] = &trussc::Rect::getCenterY;
        t["getRight"] = &trussc::Rect::getRight;
        t["intersects"] = &trussc::Rect::intersects;
        t["set"] = sol::overload([](trussc::Rect& self, float x_, float y_, float w_, float h_) -> decltype(auto) { return self.set(x_, y_, w_, h_); }, [](trussc::Rect& self, const trussc::Vec2 & pos, float w_, float h_) -> decltype(auto) { return self.set(pos, w_, h_); });
    }
    {
        auto constructors = tcxLuaConstructors<trussc::Logger
            , trussc::Logger()
        >();
        sol::usertype<trussc::Logger> t = lua->new_usertype<trussc::Logger>("Logger", constructors, sol::call_constructor, constructors);
        t["onLog"] = tcx_lua_detail::eventProperty<trussc::Logger>(&trussc::Logger::onLog);
        t["closeFile"] = &trussc::Logger::closeFile;
        t["getConsoleLogLevel"] = &trussc::Logger::getConsoleLogLevel;
        t["getFileLogLevel"] = &trussc::Logger::getFileLogLevel;
        t["getLogFilePath"] = &trussc::Logger::getLogFilePath;
        t["getSystemLogLevel"] = &trussc::Logger::getSystemLogLevel;
        t["isFileOpen"] = &trussc::Logger::isFileOpen;
        t["log"] = &trussc::Logger::log;
        t["setConsoleLogLevel"] = &trussc::Logger::setConsoleLogLevel;
        t["setFileLogLevel"] = &trussc::Logger::setFileLogLevel;
        t["setLogFile"] = &trussc::Logger::setLogFile;
        t["setLogLevel"] = &trussc::Logger::setLogLevel;
        t["setSystemLogLevel"] = &trussc::Logger::setSystemLogLevel;
    }
    {
        sol::usertype<trussc::MouseEventArgs> t = lua->new_usertype<trussc::MouseEventArgs>("MouseEventArgs");
        t["alt"] = &trussc::MouseEventArgs::alt;
        t["button"] = &trussc::MouseEventArgs::button;
        t["consumed"] = &trussc::MouseEventArgs::consumed;
        t["ctrl"] = &trussc::MouseEventArgs::ctrl;
        t["globalPos"] = &trussc::MouseEventArgs::globalPos;
        t["injected"] = &trussc::MouseEventArgs::injected;
        t["pos"] = &trussc::MouseEventArgs::pos;
        t["shift"] = &trussc::MouseEventArgs::shift;
        t["sourceTag"] = &trussc::MouseEventArgs::sourceTag;
        t["super"] = &trussc::MouseEventArgs::super;
        t["x"] = &trussc::MouseEventArgs::x;
        t["y"] = &trussc::MouseEventArgs::y;
        t["syncLegacy"] = &trussc::MouseEventArgs::syncLegacy;
    }
    {
        sol::usertype<trussc::AudioSettings> t = lua->new_usertype<trussc::AudioSettings>("AudioSettings");
        t["backend"] = &trussc::AudioSettings::backend;
        t["bufferSize"] = &trussc::AudioSettings::bufferSize;
        t["channels"] = &trussc::AudioSettings::channels;
        t["contentType"] = &trussc::AudioSettings::contentType;
        t["device"] = &trussc::AudioSettings::device;
        t["deviceName"] = &trussc::AudioSettings::deviceName;
        t["maxPolyphony"] = &trussc::AudioSettings::maxPolyphony;
        t["performanceProfile"] = &trussc::AudioSettings::performanceProfile;
        t["sampleRate"] = &trussc::AudioSettings::sampleRate;
    }
    {
        sol::usertype<trussc::SaveResult> t = lua->new_usertype<trussc::SaveResult>("SaveResult");
        t["error"] = &trussc::SaveResult::error;
        t["message"] = &trussc::SaveResult::message;
        t["ok"] = &trussc::SaveResult::ok;
        t["fail"] = sol::overload([](trussc::SaveError error) { return trussc::SaveResult::fail(error); }, [](trussc::SaveError error, std::string message) { return trussc::SaveResult::fail(error, message); });
        t["success"] = &trussc::SaveResult::success;
    }
    lua->new_usertype<trussc::LogLevel>("LogLevel",
        sol::meta_function::equal_to, [](trussc::LogLevel a, trussc::LogLevel b){ return a == b; },
        "Verbose", sol::var(trussc::LogLevel::Verbose),
        "Notice", sol::var(trussc::LogLevel::Notice),
        "Warning", sol::var(trussc::LogLevel::Warning),
        "Error", sol::var(trussc::LogLevel::Error),
        "Fatal", sol::var(trussc::LogLevel::Fatal),
        "Silent", sol::var(trussc::LogLevel::Silent));
    {
        sol::usertype<trussc::AudioInBuffer> t = lua->new_usertype<trussc::AudioInBuffer>("AudioInBuffer");
        t["channels"] = &trussc::AudioInBuffer::channels;
        t["frameCount"] = &trussc::AudioInBuffer::frameCount;
        t["framePosition"] = &trussc::AudioInBuffer::framePosition;
        t["sampleRate"] = &trussc::AudioInBuffer::sampleRate;
    }
    {
        sol::usertype<trussc::UdpReceiveEventArgs> t = lua->new_usertype<trussc::UdpReceiveEventArgs>("UdpReceiveEventArgs");
        t["data"] = &trussc::UdpReceiveEventArgs::data;
        t["remoteHost"] = &trussc::UdpReceiveEventArgs::remoteHost;
        t["remotePort"] = &trussc::UdpReceiveEventArgs::remotePort;
    }
    {
        sol::usertype<trussc::FileDialogResult> t = lua->new_usertype<trussc::FileDialogResult>("FileDialogResult");
        t["fileName"] = &trussc::FileDialogResult::fileName;
        t["filePath"] = &trussc::FileDialogResult::filePath;
        t["success"] = &trussc::FileDialogResult::success;
    }
    {
        sol::usertype<trussc::CurveStyle> t = lua->new_usertype<trussc::CurveStyle>("CurveStyle");
        t["mode"] = &trussc::CurveStyle::mode;
        t["resolution"] = &trussc::CurveStyle::resolution;
        t["tolerance"] = &trussc::CurveStyle::tolerance;
    }
    {
        sol::usertype<trussc::ClipboardPastedEventArgs> t = lua->new_usertype<trussc::ClipboardPastedEventArgs>("ClipboardPastedEventArgs");
        t["text"] = &trussc::ClipboardPastedEventArgs::text;
    }
    {
        sol::usertype<trussc::FocusEventArgs> t = lua->new_usertype<trussc::FocusEventArgs>("FocusEventArgs");
        t["focused"] = &trussc::FocusEventArgs::focused;
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
