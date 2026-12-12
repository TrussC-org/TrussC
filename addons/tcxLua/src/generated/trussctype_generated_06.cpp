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
void tcxLuaGenShard_06(const std::shared_ptr<sol::state>& lua) {
    {
        auto constructors = tcxLuaConstructors<trussc::TextureNode
            , trussc::TextureNode(const trussc::HasTexture &)
            , trussc::TextureNode(const trussc::Texture &)
        >();
        sol::usertype<trussc::TextureNode> t = lua->new_usertype<trussc::TextureNode>("TextureNode", constructors, sol::call_constructor, constructors);
        t["localMatrixChanged"] = tcx_lua_detail::eventProperty<trussc::TextureNode>(&trussc::TextureNode::localMatrixChanged);
        t["mouseDragged"] = tcx_lua_detail::eventProperty<trussc::TextureNode>(&trussc::TextureNode::mouseDragged);
        t["mousePressed"] = tcx_lua_detail::eventProperty<trussc::TextureNode>(&trussc::TextureNode::mousePressed);
        t["mouseReleased"] = tcx_lua_detail::eventProperty<trussc::TextureNode>(&trussc::TextureNode::mouseReleased);
        t["mouseScrolled"] = tcx_lua_detail::eventProperty<trussc::TextureNode>(&trussc::TextureNode::mouseScrolled);
        t["addChild"] = sol::overload([](trussc::TextureNode& self, trussc::TextureNode::Ptr child) { return self.addChild(child); }, [](trussc::TextureNode& self, trussc::TextureNode::Ptr child, bool keepGlobalPosition) { return self.addChild(child, keepGlobalPosition); });
        t["callAfter"] = &trussc::TextureNode::callAfter;
        t["callEvery"] = &trussc::TextureNode::callEvery;
        t["callEveryCatchUp"] = &trussc::TextureNode::callEveryCatchUp;
        t["cancelAllTimers"] = &trussc::TextureNode::cancelAllTimers;
        t["cancelTimer"] = &trussc::TextureNode::cancelTimer;
        t["cleanup"] = &trussc::TextureNode::cleanup;
        t["destroy"] = &trussc::TextureNode::destroy;
        t["disableEvents"] = &trussc::TextureNode::disableEvents;
        t["draw"] = &trussc::TextureNode::draw;
        t["enableEvents"] = &trussc::TextureNode::enableEvents;
        t["findByInstanceId"] = &trussc::TextureNode::findByInstanceId;
        t["findHitNode"] = &trussc::TextureNode::findHitNode;
        t["findHitNodeFromScreen"] = &trussc::TextureNode::findHitNodeFromScreen;
        t["getActive"] = &trussc::TextureNode::getActive;
        t["getBottom"] = &trussc::TextureNode::getBottom;
        t["getCameraContext"] = &trussc::TextureNode::getCameraContext;
        t["getChildCount"] = &trussc::TextureNode::getChildCount;
        t["getChildIndex"] = &trussc::TextureNode::getChildIndex;
        t["getChildren"] = &trussc::TextureNode::getChildren;
        t["getDisplayName"] = &trussc::TextureNode::getDisplayName;
        t["getEuler"] = &trussc::TextureNode::getEuler;
        t["getEulerDeg"] = &trussc::TextureNode::getEulerDeg;
        t["getFitMode"] = &trussc::TextureNode::getFitMode;
        t["getGlobalMatrix"] = &trussc::TextureNode::getGlobalMatrix;
        t["getGlobalMatrixInverse"] = &trussc::TextureNode::getGlobalMatrixInverse;
        t["getGlobalPos"] = &trussc::TextureNode::getGlobalPos;
        t["getHeight"] = &trussc::TextureNode::getHeight;
        t["getInstanceId"] = &trussc::TextureNode::getInstanceId;
        t["getLeft"] = &trussc::TextureNode::getLeft;
        t["getLocalMatrix"] = &trussc::TextureNode::getLocalMatrix;
        t["getModByTypeName"] = &trussc::TextureNode::getModByTypeName;
        t["getModTypeNames"] = &trussc::TextureNode::getModTypeNames;
        t["getMods"] = &trussc::TextureNode::getMods;
        t["getMouseX"] = &trussc::TextureNode::getMouseX;
        t["getMouseY"] = &trussc::TextureNode::getMouseY;
        t["getName"] = &trussc::TextureNode::getName;
        t["getPMouseX"] = &trussc::TextureNode::getPMouseX;
        t["getPMouseY"] = &trussc::TextureNode::getPMouseY;
        t["getParent"] = &trussc::TextureNode::getParent;
        t["getPos"] = &trussc::TextureNode::getPos;
        t["getQuaternion"] = &trussc::TextureNode::getQuaternion;
        t["getRight"] = &trussc::TextureNode::getRight;
        t["getRot"] = &trussc::TextureNode::getRot;
        t["getRotDeg"] = &trussc::TextureNode::getRotDeg;
        t["getScale"] = &trussc::TextureNode::getScale;
        t["getScaleX"] = &trussc::TextureNode::getScaleX;
        t["getScaleY"] = &trussc::TextureNode::getScaleY;
        t["getScaleZ"] = &trussc::TextureNode::getScaleZ;
        t["getSize"] = &trussc::TextureNode::getSize;
        t["getTop"] = &trussc::TextureNode::getTop;
        t["getTypeName"] = &trussc::TextureNode::getTypeName;
        t["getVisible"] = &trussc::TextureNode::getVisible;
        t["getWidth"] = &trussc::TextureNode::getWidth;
        t["getX"] = &trussc::TextureNode::getX;
        t["getY"] = &trussc::TextureNode::getY;
        t["getZ"] = &trussc::TextureNode::getZ;
        t["globalToLocal"] = [](trussc::TextureNode& self, const trussc::Vec3 & global) { return self.globalToLocal(global); };
        t["hasName"] = &trussc::TextureNode::hasName;
        t["hitTest"] = [](trussc::TextureNode& self, trussc::Vec2 local) { return self.hitTest(local); };
        t["insertChild"] = sol::overload([](trussc::TextureNode& self, size_t index, trussc::TextureNode::Ptr child) { return self.insertChild(index, child); }, [](trussc::TextureNode& self, size_t index, trussc::TextureNode::Ptr child, bool keepGlobalPosition) { return self.insertChild(index, child, keepGlobalPosition); });
        t["isActive"] = &trussc::TextureNode::isActive;
        t["isClipping"] = &trussc::TextureNode::isClipping;
        t["isDead"] = &trussc::TextureNode::isDead;
        t["isEventsEnabled"] = &trussc::TextureNode::isEventsEnabled;
        t["isMouseOver"] = &trussc::TextureNode::isMouseOver;
        t["isVisible"] = &trussc::TextureNode::isVisible;
        t["localToGlobal"] = [](trussc::TextureNode& self, const trussc::Vec3 & local) { return self.localToGlobal(local); };
        t["localToTexture"] = &trussc::TextureNode::localToTexture;
        t["moveToBack"] = &trussc::TextureNode::moveToBack;
        t["moveToFront"] = &trussc::TextureNode::moveToFront;
        t["onChildAdded"] = &trussc::TextureNode::onChildAdded;
        t["onChildRemoved"] = &trussc::TextureNode::onChildRemoved;
        t["removeAllChildren"] = &trussc::TextureNode::removeAllChildren;
        t["removeChild"] = &trussc::TextureNode::removeChild;
        t["resetSubsection"] = &trussc::TextureNode::resetSubsection;
        t["setActive"] = &trussc::TextureNode::setActive;
        t["setCameraContext"] = &trussc::TextureNode::setCameraContext;
        t["setClipping"] = &trussc::TextureNode::setClipping;
        t["setEuler"] = sol::overload([](trussc::TextureNode& self, const trussc::Vec3 & euler) { return self.setEuler(euler); }, [](trussc::TextureNode& self, float pitch, float yaw, float roll) { return self.setEuler(pitch, yaw, roll); });
        t["setEulerDeg"] = &trussc::TextureNode::setEulerDeg;
        t["setFitMode"] = &trussc::TextureNode::setFitMode;
        t["setGlobalPos"] = sol::overload([](trussc::TextureNode& self, const trussc::Vec3 & global) { return self.setGlobalPos(global); }, [](trussc::TextureNode& self, float x, float y) { return self.setGlobalPos(x, y); }, [](trussc::TextureNode& self, float x, float y, float z) { return self.setGlobalPos(x, y, z); });
        t["setHeight"] = &trussc::TextureNode::setHeight;
        t["setIsActive"] = &trussc::TextureNode::setIsActive;
        t["setIsVisible"] = &trussc::TextureNode::setIsVisible;
        t["setName"] = &trussc::TextureNode::setName;
        t["setPos"] = sol::overload([](trussc::TextureNode& self, const trussc::Vec3 & pos) { return self.setPos(pos); }, [](trussc::TextureNode& self, float x, float y) { return self.setPos(x, y); }, [](trussc::TextureNode& self, float x, float y, float z) { return self.setPos(x, y, z); });
        t["setQuaternion"] = &trussc::TextureNode::setQuaternion;
        t["setRect"] = &trussc::TextureNode::setRect;
        t["setRot"] = &trussc::TextureNode::setRot;
        t["setRotDeg"] = &trussc::TextureNode::setRotDeg;
        t["setScale"] = sol::overload([](trussc::TextureNode& self, const trussc::Vec3 & s) { return self.setScale(s); }, [](trussc::TextureNode& self, float uniform) { return self.setScale(uniform); }, [](trussc::TextureNode& self, float sx, float sy) { return self.setScale(sx, sy); }, [](trussc::TextureNode& self, float sx, float sy, float sz) { return self.setScale(sx, sy, sz); });
        t["setScaleX"] = &trussc::TextureNode::setScaleX;
        t["setScaleY"] = &trussc::TextureNode::setScaleY;
        t["setScaleZ"] = &trussc::TextureNode::setScaleZ;
        t["setSize"] = sol::overload([](trussc::TextureNode& self, float w, float h) { return self.setSize(w, h); }, [](trussc::TextureNode& self, float size) { return self.setSize(size); }, [](trussc::TextureNode& self, const trussc::Vec2 & s) { return self.setSize(s); });
        t["setSource"] = sol::overload([](trussc::TextureNode& self, const trussc::HasTexture & source) { return self.setSource(source); }, [](trussc::TextureNode& self, const trussc::Texture & source) { return self.setSource(source); });
        t["setSubsection"] = &trussc::TextureNode::setSubsection;
        t["setVisible"] = &trussc::TextureNode::setVisible;
        t["setWidth"] = &trussc::TextureNode::setWidth;
        t["setX"] = &trussc::TextureNode::setX;
        t["setY"] = &trussc::TextureNode::setY;
        t["setZ"] = &trussc::TextureNode::setZ;
        t["setup"] = &trussc::TextureNode::setup;
        t["update"] = &trussc::TextureNode::update;
    }
    {
        sol::usertype<trussc::WindowSettings> t = lua->new_usertype<trussc::WindowSettings>("WindowSettings");
        t["decorated"] = &trussc::WindowSettings::decorated;
        t["fullscreen"] = &trussc::WindowSettings::fullscreen;
        t["height"] = &trussc::WindowSettings::height;
        t["highDpi"] = &trussc::WindowSettings::highDpi;
        t["maxFrameLatency"] = &trussc::WindowSettings::maxFrameLatency;
        t["pipelinePoolSize"] = &trussc::WindowSettings::pipelinePoolSize;
        t["pixelPerfect"] = &trussc::WindowSettings::pixelPerfect;
        t["quitOnClose"] = &trussc::WindowSettings::quitOnClose;
        t["resourcePoolSize"] = &trussc::WindowSettings::resourcePoolSize;
        t["sampleCount"] = &trussc::WindowSettings::sampleCount;
        t["shaderPoolSize"] = &trussc::WindowSettings::shaderPoolSize;
        t["swapInterval"] = &trussc::WindowSettings::swapInterval;
        t["title"] = &trussc::WindowSettings::title;
        t["transparent"] = &trussc::WindowSettings::transparent;
        t["visible"] = &trussc::WindowSettings::visible;
        t["vulkanUploadSize"] = &trussc::WindowSettings::vulkanUploadSize;
        t["width"] = &trussc::WindowSettings::width;
        t["setDecorated"] = &trussc::WindowSettings::setDecorated;
        t["setFullscreen"] = &trussc::WindowSettings::setFullscreen;
        t["setHighDpi"] = &trussc::WindowSettings::setHighDpi;
        t["setMaxFrameLatency"] = &trussc::WindowSettings::setMaxFrameLatency;
        t["setParentWindow"] = sol::overload([](trussc::WindowSettings& self, const std::shared_ptr<trussc::Window> & parent) -> decltype(auto) { return self.setParentWindow(parent); }, [](trussc::WindowSettings& self, trussc::Window & parent) -> decltype(auto) { return self.setParentWindow(parent); });
        t["setPipelinePoolSize"] = &trussc::WindowSettings::setPipelinePoolSize;
        t["setPixelPerfect"] = &trussc::WindowSettings::setPixelPerfect;
        t["setQuitOnClose"] = &trussc::WindowSettings::setQuitOnClose;
        t["setResourcePoolSize"] = &trussc::WindowSettings::setResourcePoolSize;
        t["setSampleCount"] = &trussc::WindowSettings::setSampleCount;
        t["setShaderPoolSize"] = &trussc::WindowSettings::setShaderPoolSize;
        t["setSize"] = &trussc::WindowSettings::setSize;
        t["setSwapInterval"] = &trussc::WindowSettings::setSwapInterval;
        t["setTitle"] = &trussc::WindowSettings::setTitle;
        t["setTransparent"] = &trussc::WindowSettings::setTransparent;
        t["setVisible"] = &trussc::WindowSettings::setVisible;
        t["setVulkanUploadSize"] = &trussc::WindowSettings::setVulkanUploadSize;
    }
    {
        sol::usertype<trussc::StencilDesc> t = lua->new_usertype<trussc::StencilDesc>("StencilDesc");
        t["colorWrite"] = &trussc::StencilDesc::colorWrite;
        t["mask"] = &trussc::StencilDesc::mask;
        t["test"] = &trussc::StencilDesc::test;
        t["value"] = &trussc::StencilDesc::value;
        t["write"] = &trussc::StencilDesc::write;
        t["drawOnce"] = &trussc::StencilDesc::drawOnce;
        t["inside"] = sol::overload([]() { return trussc::StencilDesc::inside(); }, [](uint8_t value) { return trussc::StencilDesc::inside(value); }, [](uint8_t value, uint8_t mask) { return trussc::StencilDesc::inside(value, mask); });
        t["outside"] = sol::overload([]() { return trussc::StencilDesc::outside(); }, [](uint8_t value) { return trussc::StencilDesc::outside(value); }, [](uint8_t value, uint8_t mask) { return trussc::StencilDesc::outside(value, mask); });
        t["shape"] = sol::overload([]() { return trussc::StencilDesc::shape(); }, [](uint8_t value) { return trussc::StencilDesc::shape(value); }, [](uint8_t value, uint8_t mask) { return trussc::StencilDesc::shape(value, mask); });
    }
    {
        auto constructors = tcxLuaConstructors<trussc::AudioRecorder
            , trussc::AudioRecorder()
        >();
        sol::usertype<trussc::AudioRecorder> t = lua->new_usertype<trussc::AudioRecorder>("AudioRecorder", constructors, sol::call_constructor, constructors);
        t["getDroppedFrames"] = &trussc::AudioRecorder::getDroppedFrames;
        t["getPath"] = &trussc::AudioRecorder::getPath;
        t["getRecordedSeconds"] = &trussc::AudioRecorder::getRecordedSeconds;
        t["isRecording"] = &trussc::AudioRecorder::isRecording;
        t["start"] = sol::overload([](trussc::AudioRecorder& self, const fs::path & path) { return self.start(path); }, [](trussc::AudioRecorder& self, const fs::path & path, const trussc::AudioRecordSettings & settings) { return self.start(path, settings); });
        t["stop"] = &trussc::AudioRecorder::stop;
    }
    {
        sol::usertype<trussc::PlayingSound> t = lua->new_usertype<trussc::PlayingSound>("PlayingSound");
        t["buffer"] = &trussc::PlayingSound::buffer;
        t["level"] = &trussc::PlayingSound::level;
        t["loop"] = &trussc::PlayingSound::loop;
        t["mixMode"] = &trussc::PlayingSound::mixMode;
        t["pan"] = &trussc::PlayingSound::pan;
        t["paused"] = &trussc::PlayingSound::paused;
        t["playing"] = &trussc::PlayingSound::playing;
        t["positionF"] = &trussc::PlayingSound::positionF;
        t["rateRatio"] = &trussc::PlayingSound::rateRatio;
        t["speed"] = &trussc::PlayingSound::speed;
        t["volume"] = &trussc::PlayingSound::volume;
    }
    {
        sol::usertype<trussc::BuildInfo> t = lua->new_usertype<trussc::BuildInfo>("BuildInfo");
        t["date"] = &trussc::BuildInfo::date;
        t["dateTime"] = &trussc::BuildInfo::dateTime;
        t["day"] = &trussc::BuildInfo::day;
        t["hour"] = &trussc::BuildInfo::hour;
        t["minute"] = &trussc::BuildInfo::minute;
        t["month"] = &trussc::BuildInfo::month;
        t["second"] = &trussc::BuildInfo::second;
        t["time"] = &trussc::BuildInfo::time;
        t["timestamp"] = &trussc::BuildInfo::timestamp;
        t["year"] = &trussc::BuildInfo::year;
    }
    lua->new_usertype<trussc::EasyCam::Modifier>("EasyCamModifier",
        sol::meta_function::equal_to, [](trussc::EasyCam::Modifier a, trussc::EasyCam::Modifier b){ return a == b; },
        "None", sol::var(trussc::EasyCam::Modifier::None),
        "Shift", sol::var(trussc::EasyCam::Modifier::Shift),
        "Ctrl", sol::var(trussc::EasyCam::Modifier::Ctrl),
        "Alt", sol::var(trussc::EasyCam::Modifier::Alt),
        "Super", sol::var(trussc::EasyCam::Modifier::Super));
    lua->new_usertype<trussc::AudioRecordSettings::SampleFormat>("AudioRecordSettingsSampleFormat",
        sol::meta_function::equal_to, [](trussc::AudioRecordSettings::SampleFormat a, trussc::AudioRecordSettings::SampleFormat b){ return a == b; },
        "S16", sol::var(trussc::AudioRecordSettings::SampleFormat::S16),
        "F32", sol::var(trussc::AudioRecordSettings::SampleFormat::F32));
    {
        sol::usertype<trussc::FpsSettings> t = lua->new_usertype<trussc::FpsSettings>("FpsSettings");
        t["actualVsyncFps"] = &trussc::FpsSettings::actualVsyncFps;
        t["drawFps"] = &trussc::FpsSettings::drawFps;
        t["synced"] = &trussc::FpsSettings::synced;
        t["updateFps"] = &trussc::FpsSettings::updateFps;
    }
    lua->new_usertype<trussc::Appearance>("Appearance",
        sol::meta_function::equal_to, [](trussc::Appearance a, trussc::Appearance b){ return a == b; },
        "Auto", sol::var(trussc::Appearance::Auto),
        "Light", sol::var(trussc::Appearance::Light),
        "Dark", sol::var(trussc::Appearance::Dark));
    {
        sol::usertype<trussc::CurveStyle> t = lua->new_usertype<trussc::CurveStyle>("CurveStyle");
        t["mode"] = &trussc::CurveStyle::mode;
        t["resolution"] = &trussc::CurveStyle::resolution;
        t["tolerance"] = &trussc::CurveStyle::tolerance;
    }
    lua->new_usertype<trussc::MixMode>("MixMode",
        sol::meta_function::equal_to, [](trussc::MixMode a, trussc::MixMode b){ return a == b; },
        "Auto", sol::var(trussc::MixMode::Auto),
        "DownmixMono", sol::var(trussc::MixMode::DownmixMono));
    {
        sol::usertype<trussc::AppearanceEventArgs> t = lua->new_usertype<trussc::AppearanceEventArgs>("AppearanceEventArgs");
        t["appearance"] = &trussc::AppearanceEventArgs::appearance;
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
