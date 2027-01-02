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
void tcxLuaGenShard_11(const std::shared_ptr<sol::state>& lua) {
    {
        sol::usertype<trussc::AudioRecordSettings> t = lua->new_usertype<trussc::AudioRecordSettings>("AudioRecordSettings");
        t["channelMap"] = &trussc::AudioRecordSettings::channelMap;
        t["format"] = &trussc::AudioRecordSettings::format;
    }
    {
        sol::usertype<trussc::CameraNode> t = lua->new_usertype<trussc::CameraNode>("CameraNode");
        t["localMatrixChanged"] = tcx_lua_detail::eventProperty<trussc::CameraNode>(&trussc::CameraNode::localMatrixChanged);
        t["addChild"] = sol::overload([](trussc::CameraNode& self, trussc::CameraNode::Ptr child) { return self.addChild(child); }, [](trussc::CameraNode& self, trussc::CameraNode::Ptr child, bool keepGlobalPosition) { return self.addChild(child, keepGlobalPosition); });
        t["callAfter"] = &trussc::CameraNode::callAfter;
        t["callEvery"] = &trussc::CameraNode::callEvery;
        t["callEveryCatchUp"] = &trussc::CameraNode::callEveryCatchUp;
        t["cancelAllTimers"] = &trussc::CameraNode::cancelAllTimers;
        t["cancelTimer"] = &trussc::CameraNode::cancelTimer;
        t["cleanup"] = &trussc::CameraNode::cleanup;
        t["destroy"] = &trussc::CameraNode::destroy;
        t["disableClear"] = &trussc::CameraNode::disableClear;
        t["disableEvents"] = &trussc::CameraNode::disableEvents;
        t["draw"] = &trussc::CameraNode::draw;
        t["enableClear"] = &trussc::CameraNode::enableClear;
        t["enableEvents"] = &trussc::CameraNode::enableEvents;
        t["findByInstanceId"] = &trussc::CameraNode::findByInstanceId;
        t["findHitNode"] = &trussc::CameraNode::findHitNode;
        t["findHitNodeFromScreen"] = &trussc::CameraNode::findHitNodeFromScreen;
        t["getActive"] = &trussc::CameraNode::getActive;
        t["getCameraContext"] = &trussc::CameraNode::getCameraContext;
        t["getChildCount"] = &trussc::CameraNode::getChildCount;
        t["getChildIndex"] = &trussc::CameraNode::getChildIndex;
        t["getChildren"] = &trussc::CameraNode::getChildren;
        t["getClearColor"] = &trussc::CameraNode::getClearColor;
        t["getDisplayName"] = &trussc::CameraNode::getDisplayName;
        t["getEuler"] = &trussc::CameraNode::getEuler;
        t["getEulerDeg"] = &trussc::CameraNode::getEulerDeg;
        t["getFarClip"] = &trussc::CameraNode::getFarClip;
        t["getFov"] = &trussc::CameraNode::getFov;
        t["getFovDeg"] = &trussc::CameraNode::getFovDeg;
        t["getGlobalMatrix"] = &trussc::CameraNode::getGlobalMatrix;
        t["getGlobalMatrixInverse"] = &trussc::CameraNode::getGlobalMatrixInverse;
        t["getGlobalPos"] = &trussc::CameraNode::getGlobalPos;
        t["getInstanceId"] = &trussc::CameraNode::getInstanceId;
        t["getLocalMatrix"] = &trussc::CameraNode::getLocalMatrix;
        t["getModByTypeName"] = &trussc::CameraNode::getModByTypeName;
        t["getModTypeNames"] = &trussc::CameraNode::getModTypeNames;
        t["getMods"] = &trussc::CameraNode::getMods;
        t["getMousePos"] = &trussc::CameraNode::getMousePos;
        t["getMouseX"] = &trussc::CameraNode::getMouseX;
        t["getMouseY"] = &trussc::CameraNode::getMouseY;
        t["getName"] = &trussc::CameraNode::getName;
        t["getNearClip"] = &trussc::CameraNode::getNearClip;
        t["getOrthoHeight"] = &trussc::CameraNode::getOrthoHeight;
        t["getPMousePos"] = &trussc::CameraNode::getPMousePos;
        t["getPMouseX"] = &trussc::CameraNode::getPMouseX;
        t["getPMouseY"] = &trussc::CameraNode::getPMouseY;
        t["getParent"] = &trussc::CameraNode::getParent;
        t["getPos"] = &trussc::CameraNode::getPos;
        t["getQuaternion"] = &trussc::CameraNode::getQuaternion;
        t["getRot"] = &trussc::CameraNode::getRot;
        t["getRotDeg"] = &trussc::CameraNode::getRotDeg;
        t["getScale"] = &trussc::CameraNode::getScale;
        t["getScaleX"] = &trussc::CameraNode::getScaleX;
        t["getScaleY"] = &trussc::CameraNode::getScaleY;
        t["getScaleZ"] = &trussc::CameraNode::getScaleZ;
        t["getTypeName"] = &trussc::CameraNode::getTypeName;
        t["getViewportNormalized"] = &trussc::CameraNode::getViewportNormalized;
        t["getVisible"] = &trussc::CameraNode::getVisible;
        t["getX"] = &trussc::CameraNode::getX;
        t["getY"] = &trussc::CameraNode::getY;
        t["getZ"] = &trussc::CameraNode::getZ;
        t["globalToLocal"] = [](trussc::CameraNode& self, const trussc::Vec3 & global) { return self.globalToLocal(global); };
        t["hasFbo"] = &trussc::CameraNode::hasFbo;
        t["hasName"] = &trussc::CameraNode::hasName;
        t["insertChild"] = sol::overload([](trussc::CameraNode& self, size_t index, trussc::CameraNode::Ptr child) { return self.insertChild(index, child); }, [](trussc::CameraNode& self, size_t index, trussc::CameraNode::Ptr child, bool keepGlobalPosition) { return self.insertChild(index, child, keepGlobalPosition); });
        t["isActive"] = &trussc::CameraNode::isActive;
        t["isCastShadow"] = &trussc::CameraNode::isCastShadow;
        t["isClearEnabled"] = &trussc::CameraNode::isClearEnabled;
        t["isDead"] = &trussc::CameraNode::isDead;
        t["isEventsEnabled"] = &trussc::CameraNode::isEventsEnabled;
        t["isMouseOver"] = &trussc::CameraNode::isMouseOver;
        t["isOrtho"] = &trussc::CameraNode::isOrtho;
        t["isVisible"] = &trussc::CameraNode::isVisible;
        t["localToGlobal"] = [](trussc::CameraNode& self, const trussc::Vec3 & local) { return self.localToGlobal(local); };
        t["moveToBack"] = &trussc::CameraNode::moveToBack;
        t["moveToFront"] = &trussc::CameraNode::moveToFront;
        t["onChildAdded"] = &trussc::CameraNode::onChildAdded;
        t["onChildRemoved"] = &trussc::CameraNode::onChildRemoved;
        t["removeAllChildren"] = &trussc::CameraNode::removeAllChildren;
        t["removeChild"] = &trussc::CameraNode::removeChild;
        t["resetFbo"] = &trussc::CameraNode::resetFbo;
        t["setActive"] = &trussc::CameraNode::setActive;
        t["setCameraContext"] = &trussc::CameraNode::setCameraContext;
        t["setCastShadow"] = &trussc::CameraNode::setCastShadow;
        t["setClearColor"] = &trussc::CameraNode::setClearColor;
        t["setEuler"] = sol::overload([](trussc::CameraNode& self, const trussc::Vec3 & euler) { return self.setEuler(euler); }, [](trussc::CameraNode& self, float pitch, float yaw, float roll) { return self.setEuler(pitch, yaw, roll); });
        t["setEulerDeg"] = &trussc::CameraNode::setEulerDeg;
        t["setFarClip"] = &trussc::CameraNode::setFarClip;
        t["setFbo"] = &trussc::CameraNode::setFbo;
        t["setFov"] = &trussc::CameraNode::setFov;
        t["setFovDeg"] = &trussc::CameraNode::setFovDeg;
        t["setGlobalPos"] = sol::overload([](trussc::CameraNode& self, const trussc::Vec3 & global) { return self.setGlobalPos(global); }, [](trussc::CameraNode& self, float x, float y) { return self.setGlobalPos(x, y); }, [](trussc::CameraNode& self, float x, float y, float z) { return self.setGlobalPos(x, y, z); });
        t["setIsActive"] = &trussc::CameraNode::setIsActive;
        t["setIsVisible"] = &trussc::CameraNode::setIsVisible;
        t["setMatrices"] = &trussc::CameraNode::setMatrices;
        t["setName"] = &trussc::CameraNode::setName;
        t["setNearClip"] = &trussc::CameraNode::setNearClip;
        t["setOrtho"] = &trussc::CameraNode::setOrtho;
        t["setPerspective"] = &trussc::CameraNode::setPerspective;
        t["setPos"] = sol::overload([](trussc::CameraNode& self, const trussc::Vec3 & pos) { return self.setPos(pos); }, [](trussc::CameraNode& self, float x, float y) { return self.setPos(x, y); }, [](trussc::CameraNode& self, float x, float y, float z) { return self.setPos(x, y, z); });
        t["setProjection"] = &trussc::CameraNode::setProjection;
        t["setQuaternion"] = &trussc::CameraNode::setQuaternion;
        t["setRot"] = &trussc::CameraNode::setRot;
        t["setRotDeg"] = &trussc::CameraNode::setRotDeg;
        t["setScale"] = sol::overload([](trussc::CameraNode& self, const trussc::Vec3 & s) { return self.setScale(s); }, [](trussc::CameraNode& self, float uniform) { return self.setScale(uniform); }, [](trussc::CameraNode& self, float sx, float sy) { return self.setScale(sx, sy); }, [](trussc::CameraNode& self, float sx, float sy, float sz) { return self.setScale(sx, sy, sz); });
        t["setScaleX"] = &trussc::CameraNode::setScaleX;
        t["setScaleY"] = &trussc::CameraNode::setScaleY;
        t["setScaleZ"] = &trussc::CameraNode::setScaleZ;
        t["setViewportNormalized"] = &trussc::CameraNode::setViewportNormalized;
        t["setVisible"] = &trussc::CameraNode::setVisible;
        t["setX"] = &trussc::CameraNode::setX;
        t["setY"] = &trussc::CameraNode::setY;
        t["setZ"] = &trussc::CameraNode::setZ;
        t["setup"] = &trussc::CameraNode::setup;
        t["update"] = &trussc::CameraNode::update;
        t["useNodePose"] = &trussc::CameraNode::useNodePose;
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
    {
        auto constructors = tcxLuaConstructors<trussc::ColorOKLab
            , trussc::ColorOKLab()
            , trussc::ColorOKLab(float, float, float)
            , trussc::ColorOKLab(float, float, float, float)
        >();
        sol::usertype<trussc::ColorOKLab> t = lua->new_usertype<trussc::ColorOKLab>("ColorOKLab", constructors, sol::call_constructor, constructors);
        t["L"] = &trussc::ColorOKLab::L;
        t["a"] = &trussc::ColorOKLab::a;
        t["alpha"] = &trussc::ColorOKLab::alpha;
        t["b"] = &trussc::ColorOKLab::b;
        t["lerp"] = &trussc::ColorOKLab::lerp;
        t["toHSB"] = &trussc::ColorOKLab::toHSB;
        t["toLinear"] = &trussc::ColorOKLab::toLinear;
        t["toOKLCH"] = &trussc::ColorOKLab::toOKLCH;
        t["toRGB"] = &trussc::ColorOKLab::toRGB;
    }
    lua->new_usertype<trussc::KinsokuLevel>("KinsokuLevel",
        sol::meta_function::equal_to, [](trussc::KinsokuLevel a, trussc::KinsokuLevel b){ return a == b; },
        "Off", sol::var(trussc::KinsokuLevel::Off),
        "PunctuationOnly", sol::var(trussc::KinsokuLevel::PunctuationOnly),
        "Standard", sol::var(trussc::KinsokuLevel::Standard));
    {
        sol::usertype<trussc::Platform> t = lua->new_usertype<trussc::Platform>("Platform");
        t["isAndroid"] = &trussc::Platform::isAndroid;
        t["isApple"] = &trussc::Platform::isApple;
        t["isDesktop"] = &trussc::Platform::isDesktop;
        t["isIOS"] = &trussc::Platform::isIOS;
        t["isLinux"] = &trussc::Platform::isLinux;
        t["isMacOS"] = &trussc::Platform::isMacOS;
        t["isMobile"] = &trussc::Platform::isMobile;
        t["isWeb"] = &trussc::Platform::isWeb;
        t["isWindows"] = &trussc::Platform::isWindows;
        t["name"] = &trussc::Platform::name;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::Ray
            , trussc::Ray()
            , trussc::Ray(const trussc::Vec3 &, const trussc::Vec3 &)
        >();
        sol::usertype<trussc::Ray> t = lua->new_usertype<trussc::Ray>("Ray", constructors, sol::call_constructor, constructors);
        t["direction"] = &trussc::Ray::direction;
        t["origin"] = &trussc::Ray::origin;
        t["at"] = &trussc::Ray::at;
        t["intersectAABB"] = [](trussc::Ray& self, const trussc::Vec3 & boxMin, const trussc::Vec3 & boxMax) { return self.intersectAABB(boxMin, boxMax); };
        t["intersectPlane"] = [](trussc::Ray& self, const trussc::Vec3 & planeNormal, float planeD) { return self.intersectPlane(planeNormal, planeD); };
        t["intersectSphere"] = [](trussc::Ray& self, float radius) { return self.intersectSphere(radius); };
        t["intersectZPlane"] = [](trussc::Ray& self) { return self.intersectZPlane(); };
        t["transformed"] = &trussc::Ray::transformed;
        t["fromScreenPoint2D"] = sol::overload([](float screenX, float screenY) { return trussc::Ray::fromScreenPoint2D(screenX, screenY); }, [](float screenX, float screenY, float startZ) { return trussc::Ray::fromScreenPoint2D(screenX, screenY, startZ); });
    }
    {
        sol::usertype<trussc::Ray::Hit> t = lua->new_usertype<trussc::Ray::Hit>("RayHit");
        t["hit"] = &trussc::Ray::Hit::hit;
        t["point"] = &trussc::Ray::Hit::point;
        t["t"] = &trussc::Ray::Hit::t;
    }
    lua->new_usertype<trussc::ScrollBar::Direction>("ScrollBarDirection",
        sol::meta_function::equal_to, [](trussc::ScrollBar::Direction a, trussc::ScrollBar::Direction b){ return a == b; },
        "Vertical", sol::var(trussc::ScrollBar::Direction::Vertical),
        "Horizontal", sol::var(trussc::ScrollBar::Direction::Horizontal));
    {
        sol::usertype<trussc::SerialDeviceInfo> t = lua->new_usertype<trussc::SerialDeviceInfo>("SerialDeviceInfo");
        t["deviceId"] = &trussc::SerialDeviceInfo::deviceId;
        t["deviceName"] = &trussc::SerialDeviceInfo::deviceName;
        t["devicePath"] = &trussc::SerialDeviceInfo::devicePath;
        t["getDeviceID"] = &trussc::SerialDeviceInfo::getDeviceID;
        t["getDeviceName"] = &trussc::SerialDeviceInfo::getDeviceName;
        t["getDevicePath"] = &trussc::SerialDeviceInfo::getDevicePath;
    }
    lua->new_usertype<trussc::TextureFilter>("TextureFilter",
        sol::meta_function::equal_to, [](trussc::TextureFilter a, trussc::TextureFilter b){ return a == b; },
        "Nearest", sol::var(trussc::TextureFilter::Nearest),
        "Linear", sol::var(trussc::TextureFilter::Linear));
    lua->new_usertype<trussc::ThermalState>("ThermalState",
        sol::meta_function::equal_to, [](trussc::ThermalState a, trussc::ThermalState b){ return a == b; },
        "Nominal", sol::var(trussc::ThermalState::Nominal),
        "Fair", sol::var(trussc::ThermalState::Fair),
        "Serious", sol::var(trussc::ThermalState::Serious),
        "Critical", sol::var(trussc::ThermalState::Critical));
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
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
