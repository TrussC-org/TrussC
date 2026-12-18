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
    {
        auto constructors = tcxLuaConstructors<trussc::VideoPlayerBase
            , trussc::VideoPlayerBase()
        >();
        sol::usertype<trussc::VideoPlayerBase> t = lua->new_usertype<trussc::VideoPlayerBase>("VideoPlayerBase", constructors, sol::call_constructor, constructors);
        t["onError"] = tcx_lua_detail::eventProperty<trussc::VideoPlayerBase>(&trussc::VideoPlayerBase::onError);
        t["close"] = &trussc::VideoPlayerBase::close;
        t["draw"] = sol::overload([](trussc::VideoPlayerBase& self, float x, float y) { return self.draw(x, y); }, [](trussc::VideoPlayerBase& self, float x, float y, float w, float h) { return self.draw(x, y, w, h); });
        t["extractAudioData"] = &trussc::VideoPlayerBase::extractAudioData;
        t["firstFrame"] = &trussc::VideoPlayerBase::firstFrame;
        t["getAudioChannels"] = &trussc::VideoPlayerBase::getAudioChannels;
        t["getAudioCodec"] = &trussc::VideoPlayerBase::getAudioCodec;
        t["getAudioData"] = &trussc::VideoPlayerBase::getAudioData;
        t["getAudioSampleRate"] = &trussc::VideoPlayerBase::getAudioSampleRate;
        t["getCurrentFrame"] = &trussc::VideoPlayerBase::getCurrentFrame;
        t["getCurrentTime"] = &trussc::VideoPlayerBase::getCurrentTime;
        t["getDuration"] = &trussc::VideoPlayerBase::getDuration;
        t["getErrorMessage"] = &trussc::VideoPlayerBase::getErrorMessage;
        t["getFrameRate"] = &trussc::VideoPlayerBase::getFrameRate;
        t["getHeight"] = &trussc::VideoPlayerBase::getHeight;
        t["getHwAccelName"] = &trussc::VideoPlayerBase::getHwAccelName;
        t["getMagFilter"] = &trussc::VideoPlayerBase::getMagFilter;
        t["getMinFilter"] = &trussc::VideoPlayerBase::getMinFilter;
        t["getPan"] = &trussc::VideoPlayerBase::getPan;
        t["getPos"] = &trussc::VideoPlayerBase::getPos;
        t["getPosition"] = &trussc::VideoPlayerBase::getPosition;
        t["getResyncThreshold"] = &trussc::VideoPlayerBase::getResyncThreshold;
        t["getSpeed"] = &trussc::VideoPlayerBase::getSpeed;
        t["getTexture"] = [](trussc::VideoPlayerBase& self) -> decltype(auto) { return self.getTexture(); };
        t["getTotalFrames"] = &trussc::VideoPlayerBase::getTotalFrames;
        t["getVolume"] = &trussc::VideoPlayerBase::getVolume;
        t["getWidth"] = &trussc::VideoPlayerBase::getWidth;
        t["getWrapU"] = &trussc::VideoPlayerBase::getWrapU;
        t["getWrapV"] = &trussc::VideoPlayerBase::getWrapV;
        t["hasAudio"] = &trussc::VideoPlayerBase::hasAudio;
        t["hasError"] = &trussc::VideoPlayerBase::hasError;
        t["hasTexture"] = &trussc::VideoPlayerBase::hasTexture;
        t["isDone"] = &trussc::VideoPlayerBase::isDone;
        t["isFrameNew"] = &trussc::VideoPlayerBase::isFrameNew;
        t["isLoaded"] = &trussc::VideoPlayerBase::isLoaded;
        t["isLoop"] = &trussc::VideoPlayerBase::isLoop;
        t["isPaused"] = &trussc::VideoPlayerBase::isPaused;
        t["isPlaying"] = &trussc::VideoPlayerBase::isPlaying;
        t["isReady"] = &trussc::VideoPlayerBase::isReady;
        t["isUsingHwAccel"] = &trussc::VideoPlayerBase::isUsingHwAccel;
        t["load"] = &trussc::VideoPlayerBase::load;
        t["nextFrame"] = &trussc::VideoPlayerBase::nextFrame;
        t["play"] = &trussc::VideoPlayerBase::play;
        t["previousFrame"] = &trussc::VideoPlayerBase::previousFrame;
        t["save"] = &trussc::VideoPlayerBase::save;
        t["setCurrentTime"] = &trussc::VideoPlayerBase::setCurrentTime;
        t["setFilter"] = &trussc::VideoPlayerBase::setFilter;
        t["setFrame"] = &trussc::VideoPlayerBase::setFrame;
        t["setLoop"] = &trussc::VideoPlayerBase::setLoop;
        t["setMagFilter"] = &trussc::VideoPlayerBase::setMagFilter;
        t["setMinFilter"] = &trussc::VideoPlayerBase::setMinFilter;
        t["setPan"] = &trussc::VideoPlayerBase::setPan;
        t["setPaused"] = &trussc::VideoPlayerBase::setPaused;
        t["setPos"] = &trussc::VideoPlayerBase::setPos;
        t["setPosition"] = &trussc::VideoPlayerBase::setPosition;
        t["setResyncThreshold"] = &trussc::VideoPlayerBase::setResyncThreshold;
        t["setSpeed"] = &trussc::VideoPlayerBase::setSpeed;
        t["setVolume"] = &trussc::VideoPlayerBase::setVolume;
        t["setWrap"] = &trussc::VideoPlayerBase::setWrap;
        t["setWrapU"] = &trussc::VideoPlayerBase::setWrapU;
        t["setWrapV"] = &trussc::VideoPlayerBase::setWrapV;
        t["stop"] = &trussc::VideoPlayerBase::stop;
        t["togglePause"] = &trussc::VideoPlayerBase::togglePause;
        t["update"] = &trussc::VideoPlayerBase::update;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::LayoutMod
            , trussc::LayoutMod()
            , trussc::LayoutMod(trussc::LayoutDirection)
            , trussc::LayoutMod(trussc::LayoutDirection, float)
        >();
        sol::usertype<trussc::LayoutMod> t = lua->new_usertype<trussc::LayoutMod>("LayoutMod", constructors, sol::call_constructor, constructors);
        t["getCrossAxis"] = &trussc::LayoutMod::getCrossAxis;
        t["getDirection"] = &trussc::LayoutMod::getDirection;
        t["getMainAxis"] = &trussc::LayoutMod::getMainAxis;
        t["getOwner"] = [](trussc::LayoutMod& self) { return self.getOwner(); };
        t["getPaddingBottom"] = &trussc::LayoutMod::getPaddingBottom;
        t["getPaddingLeft"] = &trussc::LayoutMod::getPaddingLeft;
        t["getPaddingRight"] = &trussc::LayoutMod::getPaddingRight;
        t["getPaddingTop"] = &trussc::LayoutMod::getPaddingTop;
        t["getSpacing"] = &trussc::LayoutMod::getSpacing;
        t["setCrossAxis"] = &trussc::LayoutMod::setCrossAxis;
        t["setDirection"] = &trussc::LayoutMod::setDirection;
        t["setMainAxis"] = &trussc::LayoutMod::setMainAxis;
        t["setPadding"] = sol::overload([](trussc::LayoutMod& self, float padding) -> decltype(auto) { return self.setPadding(padding); }, [](trussc::LayoutMod& self, float vertical, float horizontal) -> decltype(auto) { return self.setPadding(vertical, horizontal); }, [](trussc::LayoutMod& self, float top, float right, float bottom, float left) -> decltype(auto) { return self.setPadding(top, right, bottom, left); });
        t["setPaddingBottom"] = &trussc::LayoutMod::setPaddingBottom;
        t["setPaddingLeft"] = &trussc::LayoutMod::setPaddingLeft;
        t["setPaddingRight"] = &trussc::LayoutMod::setPaddingRight;
        t["setPaddingTop"] = &trussc::LayoutMod::setPaddingTop;
        t["setSpacing"] = &trussc::LayoutMod::setSpacing;
        t["updateLayout"] = &trussc::LayoutMod::updateLayout;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::IVec2
            , trussc::IVec2()
            , trussc::IVec2(int, int)
            , trussc::IVec2(int)
        >();
        sol::usertype<trussc::IVec2> t = lua->new_usertype<trussc::IVec2>("IVec2", constructors, sol::call_constructor, constructors);
        t[sol::meta_function::multiplication] = [](const trussc::IVec2& a, int b){ return a * b; };
        t[sol::meta_function::addition] = [](const trussc::IVec2& a, const trussc::IVec2 & b){ return a + b; };
        t[sol::meta_function::subtraction] = [](const trussc::IVec2& a, const trussc::IVec2 & b){ return a - b; };
        t[sol::meta_function::unary_minus] = [](const trussc::IVec2& a){ return -a; };
        t[sol::meta_function::equal_to] = [](const trussc::IVec2& a, const trussc::IVec2 & b){ return a == b; };
        t["x"] = &trussc::IVec2::x;
        t["y"] = &trussc::IVec2::y;
        t["toVec2"] = &trussc::IVec2::toVec2;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::IesProfile
            , trussc::IesProfile()
        >();
        sol::usertype<trussc::IesProfile> t = lua->new_usertype<trussc::IesProfile>("IesProfile", constructors, sol::call_constructor, constructors);
        t["getMaxCandela"] = &trussc::IesProfile::getMaxCandela;
        t["getMaxVerticalAngle"] = &trussc::IesProfile::getMaxVerticalAngle;
        t["getSampler"] = &trussc::IesProfile::getSampler;
        t["getTextureWidth"] = &trussc::IesProfile::getTextureWidth;
        t["getView"] = &trussc::IesProfile::getView;
        t["isLoaded"] = &trussc::IesProfile::isLoaded;
        t["load"] = &trussc::IesProfile::load;
        t["loadFromString"] = &trussc::IesProfile::loadFromString;
    }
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
        sol::usertype<trussc::AudioDeviceInfo> t = lua->new_usertype<trussc::AudioDeviceInfo>("AudioDeviceInfo");
        t["backend"] = &trussc::AudioDeviceInfo::backend;
        t["channels"] = &trussc::AudioDeviceInfo::channels;
        t["isDefault"] = &trussc::AudioDeviceInfo::isDefault;
        t["name"] = &trussc::AudioDeviceInfo::name;
        t["sampleRates"] = &trussc::AudioDeviceInfo::sampleRates;
        t["uniqueId"] = &trussc::AudioDeviceInfo::uniqueId;
    }
    {
        sol::usertype<trussc::TcpSendCompleteEventArgs> t = lua->new_usertype<trussc::TcpSendCompleteEventArgs>("TcpSendCompleteEventArgs");
        t["bytesSent"] = &trussc::TcpSendCompleteEventArgs::bytesSent;
        t["clientId"] = &trussc::TcpSendCompleteEventArgs::clientId;
        t["error"] = &trussc::TcpSendCompleteEventArgs::error;
        t["sendId"] = &trussc::TcpSendCompleteEventArgs::sendId;
    }
    lua->new_usertype<trussc::FitMode>("FitMode",
        sol::meta_function::equal_to, [](trussc::FitMode a, trussc::FitMode b){ return a == b; },
        "None", sol::var(trussc::FitMode::None),
        "Fit", sol::var(trussc::FitMode::Fit),
        "Fill", sol::var(trussc::FitMode::Fill),
        "Stretch", sol::var(trussc::FitMode::Stretch));
    lua->new_usertype<trussc::LayoutDirection>("LayoutDirection",
        sol::meta_function::equal_to, [](trussc::LayoutDirection a, trussc::LayoutDirection b){ return a == b; },
        "Vertical", sol::var(trussc::LayoutDirection::Vertical),
        "Horizontal", sol::var(trussc::LayoutDirection::Horizontal));
    lua->new_usertype<trussc::EaseMode>("EaseMode",
        sol::meta_function::equal_to, [](trussc::EaseMode a, trussc::EaseMode b){ return a == b; },
        "In", sol::var(trussc::EaseMode::In),
        "Out", sol::var(trussc::EaseMode::Out),
        "InOut", sol::var(trussc::EaseMode::InOut));
    {
        sol::usertype<trussc::DeviceLostEventArgs> t = lua->new_usertype<trussc::DeviceLostEventArgs>("DeviceLostEventArgs");
        t["cancel"] = &trussc::DeviceLostEventArgs::cancel;
        t["reason"] = &trussc::DeviceLostEventArgs::reason;
    }
    {
        sol::usertype<trussc::HeadlessSettings> t = lua->new_usertype<trussc::HeadlessSettings>("HeadlessSettings");
        t["targetFps"] = &trussc::HeadlessSettings::targetFps;
        t["setFps"] = &trussc::HeadlessSettings::setFps;
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
