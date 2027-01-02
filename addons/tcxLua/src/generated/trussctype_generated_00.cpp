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
void tcxLuaGenShard_00(const std::shared_ptr<sol::state>& lua) {
    {
        sol::usertype<trussc::LightNode> t = lua->new_usertype<trussc::LightNode>("LightNode");
        t["localMatrixChanged"] = tcx_lua_detail::eventProperty<trussc::LightNode>(&trussc::LightNode::localMatrixChanged);
        t["addChild"] = sol::overload([](trussc::LightNode& self, trussc::LightNode::Ptr child) { return self.addChild(child); }, [](trussc::LightNode& self, trussc::LightNode::Ptr child, bool keepGlobalPosition) { return self.addChild(child, keepGlobalPosition); });
        t["callAfter"] = &trussc::LightNode::callAfter;
        t["callEvery"] = &trussc::LightNode::callEvery;
        t["callEveryCatchUp"] = &trussc::LightNode::callEveryCatchUp;
        t["cancelAllTimers"] = &trussc::LightNode::cancelAllTimers;
        t["cancelTimer"] = &trussc::LightNode::cancelTimer;
        t["cleanup"] = &trussc::LightNode::cleanup;
        t["destroy"] = &trussc::LightNode::destroy;
        t["disable"] = &trussc::LightNode::disable;
        t["disableEvents"] = &trussc::LightNode::disableEvents;
        t["disableShadow"] = &trussc::LightNode::disableShadow;
        t["draw"] = &trussc::LightNode::draw;
        t["enable"] = &trussc::LightNode::enable;
        t["enableEvents"] = &trussc::LightNode::enableEvents;
        t["enableShadow"] = sol::overload([](trussc::LightNode& self) -> decltype(auto) { return self.enableShadow(); }, [](trussc::LightNode& self, int resolution) -> decltype(auto) { return self.enableShadow(resolution); });
        t["findByInstanceId"] = &trussc::LightNode::findByInstanceId;
        t["findHitNode"] = &trussc::LightNode::findHitNode;
        t["findHitNodeFromScreen"] = &trussc::LightNode::findHitNodeFromScreen;
        t["getActive"] = &trussc::LightNode::getActive;
        t["getCameraContext"] = &trussc::LightNode::getCameraContext;
        t["getChildCount"] = &trussc::LightNode::getChildCount;
        t["getChildIndex"] = &trussc::LightNode::getChildIndex;
        t["getChildren"] = &trussc::LightNode::getChildren;
        t["getDisplayName"] = &trussc::LightNode::getDisplayName;
        t["getEuler"] = &trussc::LightNode::getEuler;
        t["getEulerDeg"] = &trussc::LightNode::getEulerDeg;
        t["getGlobalMatrix"] = &trussc::LightNode::getGlobalMatrix;
        t["getGlobalMatrixInverse"] = &trussc::LightNode::getGlobalMatrixInverse;
        t["getGlobalPos"] = &trussc::LightNode::getGlobalPos;
        t["getInstanceId"] = &trussc::LightNode::getInstanceId;
        t["getLocalMatrix"] = &trussc::LightNode::getLocalMatrix;
        t["getModByTypeName"] = &trussc::LightNode::getModByTypeName;
        t["getModTypeNames"] = &trussc::LightNode::getModTypeNames;
        t["getMods"] = &trussc::LightNode::getMods;
        t["getMousePos"] = &trussc::LightNode::getMousePos;
        t["getMouseX"] = &trussc::LightNode::getMouseX;
        t["getMouseY"] = &trussc::LightNode::getMouseY;
        t["getName"] = &trussc::LightNode::getName;
        t["getPMousePos"] = &trussc::LightNode::getPMousePos;
        t["getPMouseX"] = &trussc::LightNode::getPMouseX;
        t["getPMouseY"] = &trussc::LightNode::getPMouseY;
        t["getParent"] = &trussc::LightNode::getParent;
        t["getPos"] = &trussc::LightNode::getPos;
        t["getQuaternion"] = &trussc::LightNode::getQuaternion;
        t["getRot"] = &trussc::LightNode::getRot;
        t["getRotDeg"] = &trussc::LightNode::getRotDeg;
        t["getScale"] = &trussc::LightNode::getScale;
        t["getScaleX"] = &trussc::LightNode::getScaleX;
        t["getScaleY"] = &trussc::LightNode::getScaleY;
        t["getScaleZ"] = &trussc::LightNode::getScaleZ;
        t["getShadowAreaCenter"] = &trussc::LightNode::getShadowAreaCenter;
        t["getShadowAreaRadius"] = &trussc::LightNode::getShadowAreaRadius;
        t["getShadowBias"] = &trussc::LightNode::getShadowBias;
        t["getShadowResolution"] = &trussc::LightNode::getShadowResolution;
        t["getShadowSamples"] = &trussc::LightNode::getShadowSamples;
        t["getShadowSoftness"] = &trussc::LightNode::getShadowSoftness;
        t["getTypeName"] = &trussc::LightNode::getTypeName;
        t["getVisible"] = &trussc::LightNode::getVisible;
        t["getX"] = &trussc::LightNode::getX;
        t["getY"] = &trussc::LightNode::getY;
        t["getZ"] = &trussc::LightNode::getZ;
        t["globalToLocal"] = [](trussc::LightNode& self, const trussc::Vec3 & global) { return self.globalToLocal(global); };
        t["hasName"] = &trussc::LightNode::hasName;
        t["insertChild"] = sol::overload([](trussc::LightNode& self, size_t index, trussc::LightNode::Ptr child) { return self.insertChild(index, child); }, [](trussc::LightNode& self, size_t index, trussc::LightNode::Ptr child, bool keepGlobalPosition) { return self.insertChild(index, child, keepGlobalPosition); });
        t["isActive"] = &trussc::LightNode::isActive;
        t["isCastShadow"] = &trussc::LightNode::isCastShadow;
        t["isDead"] = &trussc::LightNode::isDead;
        t["isEventsEnabled"] = &trussc::LightNode::isEventsEnabled;
        t["isMouseOver"] = &trussc::LightNode::isMouseOver;
        t["isShadowEnabled"] = &trussc::LightNode::isShadowEnabled;
        t["isVisible"] = &trussc::LightNode::isVisible;
        t["localToGlobal"] = [](trussc::LightNode& self, const trussc::Vec3 & local) { return self.localToGlobal(local); };
        t["moveToBack"] = &trussc::LightNode::moveToBack;
        t["moveToFront"] = &trussc::LightNode::moveToFront;
        t["onChildAdded"] = &trussc::LightNode::onChildAdded;
        t["onChildRemoved"] = &trussc::LightNode::onChildRemoved;
        t["removeAllChildren"] = &trussc::LightNode::removeAllChildren;
        t["removeChild"] = &trussc::LightNode::removeChild;
        t["setActive"] = &trussc::LightNode::setActive;
        t["setAmbient"] = sol::overload([](trussc::LightNode& self, const trussc::Color & color) -> decltype(auto) { return self.setAmbient(color); }, [](trussc::LightNode& self, float r, float g, float b) -> decltype(auto) { return self.setAmbient(r, g, b); }, [](trussc::LightNode& self, float r, float g, float b, float a) -> decltype(auto) { return self.setAmbient(r, g, b, a); });
        t["setAttenuation"] = &trussc::LightNode::setAttenuation;
        t["setCameraContext"] = &trussc::LightNode::setCameraContext;
        t["setCastShadow"] = &trussc::LightNode::setCastShadow;
        t["setDiffuse"] = sol::overload([](trussc::LightNode& self, const trussc::Color & color) -> decltype(auto) { return self.setDiffuse(color); }, [](trussc::LightNode& self, float r, float g, float b) -> decltype(auto) { return self.setDiffuse(r, g, b); }, [](trussc::LightNode& self, float r, float g, float b, float a) -> decltype(auto) { return self.setDiffuse(r, g, b, a); });
        t["setDirectional"] = sol::overload([](trussc::LightNode& self) -> decltype(auto) { return self.setDirectional(); }, [](trussc::LightNode& self, const trussc::Vec3 & direction) -> decltype(auto) { return self.setDirectional(direction); }, [](trussc::LightNode& self, float dx, float dy, float dz) -> decltype(auto) { return self.setDirectional(dx, dy, dz); });
        t["setEuler"] = sol::overload([](trussc::LightNode& self, const trussc::Vec3 & euler) { return self.setEuler(euler); }, [](trussc::LightNode& self, float pitch, float yaw, float roll) { return self.setEuler(pitch, yaw, roll); });
        t["setEulerDeg"] = &trussc::LightNode::setEulerDeg;
        t["setGlobalPos"] = sol::overload([](trussc::LightNode& self, const trussc::Vec3 & global) { return self.setGlobalPos(global); }, [](trussc::LightNode& self, float x, float y) { return self.setGlobalPos(x, y); }, [](trussc::LightNode& self, float x, float y, float z) { return self.setGlobalPos(x, y, z); });
        t["setIntensity"] = &trussc::LightNode::setIntensity;
        t["setIsActive"] = &trussc::LightNode::setIsActive;
        t["setIsVisible"] = &trussc::LightNode::setIsVisible;
        t["setLensShift"] = &trussc::LightNode::setLensShift;
        t["setName"] = &trussc::LightNode::setName;
        t["setPoint"] = sol::overload([](trussc::LightNode& self) -> decltype(auto) { return self.setPoint(); }, [](trussc::LightNode& self, const trussc::Vec3 & position) -> decltype(auto) { return self.setPoint(position); }, [](trussc::LightNode& self, float x, float y, float z) -> decltype(auto) { return self.setPoint(x, y, z); });
        t["setPos"] = sol::overload([](trussc::LightNode& self, const trussc::Vec3 & pos) { return self.setPos(pos); }, [](trussc::LightNode& self, float x, float y) { return self.setPos(x, y); }, [](trussc::LightNode& self, float x, float y, float z) { return self.setPos(x, y, z); });
        t["setProjectorAspect"] = &trussc::LightNode::setProjectorAspect;
        t["setQuaternion"] = &trussc::LightNode::setQuaternion;
        t["setRot"] = &trussc::LightNode::setRot;
        t["setRotDeg"] = &trussc::LightNode::setRotDeg;
        t["setScale"] = sol::overload([](trussc::LightNode& self, const trussc::Vec3 & s) { return self.setScale(s); }, [](trussc::LightNode& self, float uniform) { return self.setScale(uniform); }, [](trussc::LightNode& self, float sx, float sy) { return self.setScale(sx, sy); }, [](trussc::LightNode& self, float sx, float sy, float sz) { return self.setScale(sx, sy, sz); });
        t["setScaleX"] = &trussc::LightNode::setScaleX;
        t["setScaleY"] = &trussc::LightNode::setScaleY;
        t["setScaleZ"] = &trussc::LightNode::setScaleZ;
        t["setShadowArea"] = &trussc::LightNode::setShadowArea;
        t["setShadowBias"] = &trussc::LightNode::setShadowBias;
        t["setShadowSamples"] = &trussc::LightNode::setShadowSamples;
        t["setShadowSoftness"] = &trussc::LightNode::setShadowSoftness;
        t["setSpecular"] = sol::overload([](trussc::LightNode& self, const trussc::Color & color) -> decltype(auto) { return self.setSpecular(color); }, [](trussc::LightNode& self, float r, float g, float b) -> decltype(auto) { return self.setSpecular(r, g, b); }, [](trussc::LightNode& self, float r, float g, float b, float a) -> decltype(auto) { return self.setSpecular(r, g, b, a); });
        t["setSpot"] = sol::overload([](trussc::LightNode& self) -> decltype(auto) { return self.setSpot(); }, [](trussc::LightNode& self, float innerHalfAngle) -> decltype(auto) { return self.setSpot(innerHalfAngle); }, [](trussc::LightNode& self, float innerHalfAngle, float outerHalfAngle) -> decltype(auto) { return self.setSpot(innerHalfAngle, outerHalfAngle); }, [](trussc::LightNode& self, const trussc::Vec3 & position, const trussc::Vec3 & direction) -> decltype(auto) { return self.setSpot(position, direction); }, [](trussc::LightNode& self, const trussc::Vec3 & position, const trussc::Vec3 & direction, float innerHalfAngle) -> decltype(auto) { return self.setSpot(position, direction, innerHalfAngle); }, [](trussc::LightNode& self, const trussc::Vec3 & position, const trussc::Vec3 & direction, float innerHalfAngle, float outerHalfAngle) -> decltype(auto) { return self.setSpot(position, direction, innerHalfAngle, outerHalfAngle); }, [](trussc::LightNode& self, float px, float py, float pz, float dx, float dy, float dz) -> decltype(auto) { return self.setSpot(px, py, pz, dx, dy, dz); }, [](trussc::LightNode& self, float px, float py, float pz, float dx, float dy, float dz, float innerHalfAngle) -> decltype(auto) { return self.setSpot(px, py, pz, dx, dy, dz, innerHalfAngle); }, [](trussc::LightNode& self, float px, float py, float pz, float dx, float dy, float dz, float innerHalfAngle, float outerHalfAngle) -> decltype(auto) { return self.setSpot(px, py, pz, dx, dy, dz, innerHalfAngle, outerHalfAngle); });
        t["setVisible"] = &trussc::LightNode::setVisible;
        t["setX"] = &trussc::LightNode::setX;
        t["setY"] = &trussc::LightNode::setY;
        t["setZ"] = &trussc::LightNode::setZ;
        t["setup"] = &trussc::LightNode::setup;
        t["update"] = &trussc::LightNode::update;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::VideoPlayer
            , trussc::VideoPlayer()
        >();
        sol::usertype<trussc::VideoPlayer> t = lua->new_usertype<trussc::VideoPlayer>("VideoPlayer", constructors, sol::call_constructor, constructors);
        t["onError"] = tcx_lua_detail::eventProperty<trussc::VideoPlayer>(&trussc::VideoPlayer::onError);
        t["onLoad"] = tcx_lua_detail::eventProperty<trussc::VideoPlayer>(&trussc::VideoPlayer::onLoad);
        t["close"] = &trussc::VideoPlayer::close;
        t["draw"] = sol::overload([](trussc::VideoPlayer& self, float x, float y) { return self.draw(x, y); }, [](trussc::VideoPlayer& self, float x, float y, float w, float h) { return self.draw(x, y, w, h); });
        t["extractAudioData"] = &trussc::VideoPlayer::extractAudioData;
        t["firstFrame"] = &trussc::VideoPlayer::firstFrame;
        t["getAudioChannels"] = &trussc::VideoPlayer::getAudioChannels;
        t["getAudioCodec"] = &trussc::VideoPlayer::getAudioCodec;
        t["getAudioData"] = &trussc::VideoPlayer::getAudioData;
        t["getAudioSampleRate"] = &trussc::VideoPlayer::getAudioSampleRate;
        t["getAutoPoster"] = &trussc::VideoPlayer::getAutoPoster;
        t["getCurrentFrame"] = &trussc::VideoPlayer::getCurrentFrame;
        t["getCurrentTime"] = &trussc::VideoPlayer::getCurrentTime;
        t["getDecodeThreads"] = &trussc::VideoPlayer::getDecodeThreads;
        t["getDuration"] = &trussc::VideoPlayer::getDuration;
        t["getErrorMessage"] = &trussc::VideoPlayer::getErrorMessage;
        t["getFrameRate"] = &trussc::VideoPlayer::getFrameRate;
        t["getGammaCorrection"] = &trussc::VideoPlayer::getGammaCorrection;
        t["getHeight"] = &trussc::VideoPlayer::getHeight;
        t["getHwAccelName"] = &trussc::VideoPlayer::getHwAccelName;
        t["getMagFilter"] = &trussc::VideoPlayer::getMagFilter;
        t["getMinFilter"] = &trussc::VideoPlayer::getMinFilter;
        t["getPan"] = &trussc::VideoPlayer::getPan;
        t["getPath"] = &trussc::VideoPlayer::getPath;
        t["getPixelsUV"] = &trussc::VideoPlayer::getPixelsUV;
        t["getPixelsY"] = &trussc::VideoPlayer::getPixelsY;
        t["getPos"] = &trussc::VideoPlayer::getPos;
        t["getPosition"] = &trussc::VideoPlayer::getPosition;
        t["getResyncThreshold"] = &trussc::VideoPlayer::getResyncThreshold;
        t["getRotation"] = &trussc::VideoPlayer::getRotation;
        t["getRotationDeg"] = &trussc::VideoPlayer::getRotationDeg;
        t["getSpeed"] = &trussc::VideoPlayer::getSpeed;
        t["getTexture"] = [](trussc::VideoPlayer& self) -> decltype(auto) { return self.getTexture(); };
        t["getTotalFrames"] = &trussc::VideoPlayer::getTotalFrames;
        t["getUseHwAccel"] = &trussc::VideoPlayer::getUseHwAccel;
        t["getVolume"] = &trussc::VideoPlayer::getVolume;
        t["getWidth"] = &trussc::VideoPlayer::getWidth;
        t["getWrapU"] = &trussc::VideoPlayer::getWrapU;
        t["getWrapV"] = &trussc::VideoPlayer::getWrapV;
        t["hasAudio"] = &trussc::VideoPlayer::hasAudio;
        t["hasError"] = &trussc::VideoPlayer::hasError;
        t["hasTexture"] = &trussc::VideoPlayer::hasTexture;
        t["isAudioStreaming"] = &trussc::VideoPlayer::isAudioStreaming;
        t["isDone"] = &trussc::VideoPlayer::isDone;
        t["isFrameNew"] = &trussc::VideoPlayer::isFrameNew;
        t["isLoaded"] = &trussc::VideoPlayer::isLoaded;
        t["isLoading"] = &trussc::VideoPlayer::isLoading;
        t["isLoop"] = &trussc::VideoPlayer::isLoop;
        t["isPaused"] = &trussc::VideoPlayer::isPaused;
        t["isPlaying"] = &trussc::VideoPlayer::isPlaying;
        t["isReady"] = &trussc::VideoPlayer::isReady;
        t["isUsingHwAccel"] = &trussc::VideoPlayer::isUsingHwAccel;
        t["load"] = &trussc::VideoPlayer::load;
        t["loadAsync"] = &trussc::VideoPlayer::loadAsync;
        t["nextFrame"] = &trussc::VideoPlayer::nextFrame;
        t["play"] = &trussc::VideoPlayer::play;
        t["previousFrame"] = &trussc::VideoPlayer::previousFrame;
        t["save"] = &trussc::VideoPlayer::save;
        t["setAudioStreaming"] = &trussc::VideoPlayer::setAudioStreaming;
        t["setAutoPoster"] = &trussc::VideoPlayer::setAutoPoster;
        t["setCurrentTime"] = &trussc::VideoPlayer::setCurrentTime;
        t["setDecodeThreads"] = &trussc::VideoPlayer::setDecodeThreads;
        t["setFilter"] = &trussc::VideoPlayer::setFilter;
        t["setFrame"] = &trussc::VideoPlayer::setFrame;
        t["setGammaCorrection"] = &trussc::VideoPlayer::setGammaCorrection;
        t["setLoop"] = &trussc::VideoPlayer::setLoop;
        t["setMagFilter"] = &trussc::VideoPlayer::setMagFilter;
        t["setMinFilter"] = &trussc::VideoPlayer::setMinFilter;
        t["setPan"] = &trussc::VideoPlayer::setPan;
        t["setPaused"] = &trussc::VideoPlayer::setPaused;
        t["setPos"] = &trussc::VideoPlayer::setPos;
        t["setPosition"] = &trussc::VideoPlayer::setPosition;
        t["setResyncThreshold"] = &trussc::VideoPlayer::setResyncThreshold;
        t["setSpeed"] = &trussc::VideoPlayer::setSpeed;
        t["setUseHwAccel"] = &trussc::VideoPlayer::setUseHwAccel;
        t["setVolume"] = &trussc::VideoPlayer::setVolume;
        t["setWrap"] = &trussc::VideoPlayer::setWrap;
        t["setWrapU"] = &trussc::VideoPlayer::setWrapU;
        t["setWrapV"] = &trussc::VideoPlayer::setWrapV;
        t["stop"] = &trussc::VideoPlayer::stop;
        t["togglePause"] = &trussc::VideoPlayer::togglePause;
        t["update"] = &trussc::VideoPlayer::update;
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
