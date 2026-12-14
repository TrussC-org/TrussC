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
        auto constructors = tcxLuaConstructors<trussc::JsonReadReflector
            , trussc::JsonReadReflector(trussc::Json)
        >();
        sol::usertype<trussc::JsonReadReflector> t = lua->new_usertype<trussc::JsonReadReflector>("JsonReadReflector", constructors, sol::call_constructor, constructors);
        t["applied"] = &trussc::JsonReadReflector::applied;
        t["readOnly"] = &trussc::JsonReadReflector::readOnly;
        t["skipped"] = &trussc::JsonReadReflector::skipped;
        t["endGroup"] = &trussc::JsonReadReflector::endGroup;
        t["isDerived"] = &trussc::JsonReadReflector::isDerived;
        t["isReadOnly"] = &trussc::JsonReadReflector::isReadOnly;
        t["popDerived"] = &trussc::JsonReadReflector::popDerived;
        t["popReadOnly"] = &trussc::JsonReadReflector::popReadOnly;
        t["pushDerived"] = &trussc::JsonReadReflector::pushDerived;
        t["pushReadOnly"] = &trussc::JsonReadReflector::pushReadOnly;
        t["unknownKeys"] = &trussc::JsonReadReflector::unknownKeys;
    }
    {
        sol::usertype<trussc::VideoRecordSettings> t = lua->new_usertype<trussc::VideoRecordSettings>("VideoRecordSettings");
        t["audio"] = &trussc::VideoRecordSettings::audio;
        t["audioBitrate"] = &trussc::VideoRecordSettings::audioBitrate;
        t["audioChannels"] = &trussc::VideoRecordSettings::audioChannels;
        t["audioSampleRate"] = &trussc::VideoRecordSettings::audioSampleRate;
        t["bitrate"] = &trussc::VideoRecordSettings::bitrate;
        t["codec"] = &trussc::VideoRecordSettings::codec;
        t["duration"] = &trussc::VideoRecordSettings::duration;
        t["fps"] = &trussc::VideoRecordSettings::fps;
        t["keyframeInterval"] = &trussc::VideoRecordSettings::keyframeInterval;
    }
    lua->new_usertype<trussc::ImeCompositionEventArgs::Style>("ImeCompositionEventArgsStyle",
        sol::meta_function::equal_to, [](trussc::ImeCompositionEventArgs::Style a, trussc::ImeCompositionEventArgs::Style b){ return a == b; },
        "Unspecified", sol::var(trussc::ImeCompositionEventArgs::Style::Unspecified),
        "Input", sol::var(trussc::ImeCompositionEventArgs::Style::Input),
        "Converted", sol::var(trussc::ImeCompositionEventArgs::Style::Converted),
        "Target", sol::var(trussc::ImeCompositionEventArgs::Style::Target),
        "Error", sol::var(trussc::ImeCompositionEventArgs::Style::Error));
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
        sol::usertype<trussc::ImeCompositionEventArgs> t = lua->new_usertype<trussc::ImeCompositionEventArgs>("ImeCompositionEventArgs");
        t["caret"] = &trussc::ImeCompositionEventArgs::caret;
        t["consumed"] = &trussc::ImeCompositionEventArgs::consumed;
        t["segments"] = &trussc::ImeCompositionEventArgs::segments;
        t["selection"] = &trussc::ImeCompositionEventArgs::selection;
        t["text"] = &trussc::ImeCompositionEventArgs::text;
    }
    {
        sol::usertype<trussc::FpsSettings> t = lua->new_usertype<trussc::FpsSettings>("FpsSettings");
        t["actualVsyncFps"] = &trussc::FpsSettings::actualVsyncFps;
        t["drawFps"] = &trussc::FpsSettings::drawFps;
        t["synced"] = &trussc::FpsSettings::synced;
        t["updateFps"] = &trussc::FpsSettings::updateFps;
    }
    lua->new_usertype<trussc::SoundStream::Kind>("SoundStreamKind",
        sol::meta_function::equal_to, [](trussc::SoundStream::Kind a, trussc::SoundStream::Kind b){ return a == b; },
        "Eager", sol::var(trussc::SoundStream::Kind::Eager),
        "Stream", sol::var(trussc::SoundStream::Kind::Stream));
    {
        sol::usertype<trussc::TcpDisconnectEventArgs> t = lua->new_usertype<trussc::TcpDisconnectEventArgs>("TcpDisconnectEventArgs");
        t["reason"] = &trussc::TcpDisconnectEventArgs::reason;
        t["wasClean"] = &trussc::TcpDisconnectEventArgs::wasClean;
    }
    lua->new_usertype<trussc::ImageType>("ImageType",
        sol::meta_function::equal_to, [](trussc::ImageType a, trussc::ImageType b){ return a == b; },
        "Color", sol::var(trussc::ImageType::Color),
        "Grayscale", sol::var(trussc::ImageType::Grayscale));
    {
        sol::usertype<trussc::ConsoleEventArgs> t = lua->new_usertype<trussc::ConsoleEventArgs>("ConsoleEventArgs");
        t["args"] = &trussc::ConsoleEventArgs::args;
        t["raw"] = &trussc::ConsoleEventArgs::raw;
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
