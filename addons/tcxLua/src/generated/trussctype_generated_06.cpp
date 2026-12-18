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
        auto constructors = tcxLuaConstructors<trussc::Window
            , trussc::Window()
        >();
        sol::usertype<trussc::Window> t = lua->new_usertype<trussc::Window>("Window", constructors, sol::call_constructor, constructors);
        t["bringToFront"] = &trussc::Window::bringToFront;
        t["close"] = &trussc::Window::close;
        t["destroyApp"] = &trussc::Window::destroyApp;
        t["events"] = &trussc::Window::events;
        t["getApp"] = &trussc::Window::getApp;
        t["getAppearance"] = &trussc::Window::getAppearance;
        t["getFps"] = &trussc::Window::getFps;
        t["getHeight"] = &trussc::Window::getHeight;
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
        t["getPos"] = &trussc::Window::getPos;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
        t["getPosition"] = &trussc::Window::getPosition;
#endif
        t["getTargetFps"] = &trussc::Window::getTargetFps;
        t["getTitle"] = &trussc::Window::getTitle;
        t["getWidth"] = &trussc::Window::getWidth;
        t["injectInput"] = sol::overload([](trussc::Window& self, const trussc::InputEvent & event) { return self.injectInput(event); }, [](trussc::Window& self, const trussc::InputEvent & event, const std::string & tag) { return self.injectInput(event, tag); });
        t["isFocused"] = &trussc::Window::isFocused;
        t["isFullscreen"] = &trussc::Window::isFullscreen;
        t["isOccluded"] = &trussc::Window::isOccluded;
        t["isOpen"] = &trussc::Window::isOpen;
        t["isVisible"] = &trussc::Window::isVisible;
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
        t["setAppearance"] = &trussc::Window::setAppearance;
#endif
        t["setClearColor"] = &trussc::Window::setClearColor;
        t["setDrawWhileHidden"] = &trussc::Window::setDrawWhileHidden;
        t["setFps"] = &trussc::Window::setFps;
        t["setFullscreen"] = &trussc::Window::setFullscreen;
        t["setImeCaretRect"] = &trussc::Window::setImeCaretRect;
        t["setImeEnabled"] = &trussc::Window::setImeEnabled;
        t["setImePresentation"] = &trussc::Window::setImePresentation;
        t["setIndependentFps"] = &trussc::Window::setIndependentFps;
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
        t["setPos"] = &trussc::Window::setPos;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
        t["setPosition"] = &trussc::Window::setPosition;
#endif
        t["setQuitOnClose"] = &trussc::Window::setQuitOnClose;
        t["setSize"] = &trussc::Window::setSize;
        t["setTitle"] = &trussc::Window::setTitle;
        t["setUpdateWhileHidden"] = &trussc::Window::setUpdateWhileHidden;
        t["setVisible"] = &trussc::Window::setVisible;
        t["toggleFullscreen"] = &trussc::Window::toggleFullscreen;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::GlyphBatch
            , trussc::GlyphBatch()
        >();
        sol::usertype<trussc::GlyphBatch> t = lua->new_usertype<trussc::GlyphBatch>("GlyphBatch", constructors, sol::call_constructor, constructors);
        t["add"] = sol::overload([](trussc::GlyphBatch& self, uint32_t codepoint) { return self.add(codepoint); }, [](trussc::GlyphBatch& self, uint32_t codepoint, const trussc::Mat4 & matrix) { return self.add(codepoint, matrix); }, [](trussc::GlyphBatch& self, uint32_t codepoint, const trussc::Color & color) { return self.add(codepoint, color); }, [](trussc::GlyphBatch& self, uint32_t codepoint, const trussc::Mat4 & matrix, const trussc::Color & color) { return self.add(codepoint, matrix, color); }, [](trussc::GlyphBatch& self, const std::string & text) { return self.add(text); }, [](trussc::GlyphBatch& self, const std::string & text, const trussc::Color & color) { return self.add(text, color); }, [](trussc::GlyphBatch& self, const std::string & text, float x, float y) { return self.add(text, x, y); }, [](trussc::GlyphBatch& self, const std::string & text, float x, float y, const trussc::Color & color) { return self.add(text, x, y, color); }, [](trussc::GlyphBatch& self, const std::string & text, const trussc::Mat4 & matrix, const trussc::Color & color) { return self.add(text, matrix, color); });
        t["clear"] = &trussc::GlyphBatch::clear;
        t["draw"] = sol::overload([](trussc::GlyphBatch& self) { return self.draw(); }, [](trussc::GlyphBatch& self, const trussc::Mat4 & transform) { return self.draw(transform); });
        t["getColor"] = &trussc::GlyphBatch::getColor;
        t["getTransform"] = &trussc::GlyphBatch::getTransform;
        t["resetColor"] = &trussc::GlyphBatch::resetColor;
        t["resetTransform"] = &trussc::GlyphBatch::resetTransform;
        t["setAlign"] = &trussc::GlyphBatch::setAlign;
        t["setAlignToInk"] = &trussc::GlyphBatch::setAlignToInk;
        t["setColor"] = &trussc::GlyphBatch::setColor;
        t["setFont"] = &trussc::GlyphBatch::setFont;
        t["setTransform"] = &trussc::GlyphBatch::setTransform;
        t["setWritingMode"] = &trussc::GlyphBatch::setWritingMode;
    }
    {
        sol::usertype<trussc::AudioStats> t = lua->new_usertype<trussc::AudioStats>("AudioStats");
        t["clippedSamples"] = &trussc::AudioStats::clippedSamples;
        t["cpuUsage"] = &trussc::AudioStats::cpuUsage;
        t["cpuUsagePeak"] = &trussc::AudioStats::cpuUsagePeak;
        t["droppedDecoderError"] = &trussc::AudioStats::droppedDecoderError;
        t["droppedNotRunning"] = &trussc::AudioStats::droppedNotRunning;
        t["droppedPlays"] = &trussc::AudioStats::droppedPlays;
        t["droppedPolyphonyLimit"] = &trussc::AudioStats::droppedPolyphonyLimit;
        t["droppedStreamLimit"] = &trussc::AudioStats::droppedStreamLimit;
        t["initFailure"] = &trussc::AudioStats::initFailure;
        t["initFailureResult"] = &trussc::AudioStats::initFailureResult;
        t["peak"] = &trussc::AudioStats::peak;
        t["rms"] = &trussc::AudioStats::rms;
        t["stalled"] = &trussc::AudioStats::stalled;
        t["underrunFrames"] = &trussc::AudioStats::underrunFrames;
        t["voicesStoppedByReinit"] = &trussc::AudioStats::voicesStoppedByReinit;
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
    lua->new_usertype<trussc::Orientation>("Orientation",
        sol::meta_function::equal_to, [](trussc::Orientation a, trussc::Orientation b){ return a == b; },
        "Portrait", sol::var(trussc::Orientation::Portrait),
        "PortraitUpsideDown", sol::var(trussc::Orientation::PortraitUpsideDown),
        "LandscapeLeft", sol::var(trussc::Orientation::LandscapeLeft),
        "LandscapeRight", sol::var(trussc::Orientation::LandscapeRight),
        "Landscape", sol::var(trussc::Orientation::Landscape),
        "All", sol::var(trussc::Orientation::All),
        "AllButUpsideDown", sol::var(trussc::Orientation::AllButUpsideDown));
    lua->new_usertype<trussc::BlendMode>("BlendMode",
        sol::meta_function::equal_to, [](trussc::BlendMode a, trussc::BlendMode b){ return a == b; },
        "Alpha", sol::var(trussc::BlendMode::Alpha),
        "Add", sol::var(trussc::BlendMode::Add),
        "Multiply", sol::var(trussc::BlendMode::Multiply),
        "Screen", sol::var(trussc::BlendMode::Screen),
        "Subtract", sol::var(trussc::BlendMode::Subtract),
        "Disabled", sol::var(trussc::BlendMode::Disabled),
        "Custom", sol::var(trussc::BlendMode::Custom));
    {
        sol::usertype<trussc::ImeCompositionEventArgs> t = lua->new_usertype<trussc::ImeCompositionEventArgs>("ImeCompositionEventArgs");
        t["caret"] = &trussc::ImeCompositionEventArgs::caret;
        t["consumed"] = &trussc::ImeCompositionEventArgs::consumed;
        t["segments"] = &trussc::ImeCompositionEventArgs::segments;
        t["selection"] = &trussc::ImeCompositionEventArgs::selection;
        t["text"] = &trussc::ImeCompositionEventArgs::text;
    }
    lua->new_usertype<trussc::AudioPerformanceProfile>("AudioPerformanceProfile",
        sol::meta_function::equal_to, [](trussc::AudioPerformanceProfile a, trussc::AudioPerformanceProfile b){ return a == b; },
        "LowLatency", sol::var(trussc::AudioPerformanceProfile::LowLatency),
        "Conservative", sol::var(trussc::AudioPerformanceProfile::Conservative));
    {
        sol::usertype<trussc::InputModifiers> t = lua->new_usertype<trussc::InputModifiers>("InputModifiers");
        t["alt"] = &trussc::InputModifiers::alt;
        t["ctrl"] = &trussc::InputModifiers::ctrl;
        t["shift"] = &trussc::InputModifiers::shift;
        t["super"] = &trussc::InputModifiers::super;
    }
    lua->new_usertype<trussc::SoundSource::Kind>("SoundSourceKind",
        sol::meta_function::equal_to, [](trussc::SoundSource::Kind a, trussc::SoundSource::Kind b){ return a == b; },
        "Eager", sol::var(trussc::SoundSource::Kind::Eager),
        "Stream", sol::var(trussc::SoundSource::Kind::Stream));
    lua->new_usertype<trussc::ImageType>("ImageType",
        sol::meta_function::equal_to, [](trussc::ImageType a, trussc::ImageType b){ return a == b; },
        "Color", sol::var(trussc::ImageType::Color),
        "Grayscale", sol::var(trussc::ImageType::Grayscale));
    {
        sol::usertype<trussc::Runtime> t = lua->new_usertype<trussc::Runtime>("Runtime");
        t["events"] = &trussc::Runtime::events;
        t["setLogoutTimeout"] = &trussc::Runtime::setLogoutTimeout;
    }
    {
        sol::usertype<trussc::EnumLabelSpan> t = lua->new_usertype<trussc::EnumLabelSpan>("EnumLabelSpan");
        t["count"] = &trussc::EnumLabelSpan::count;
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
