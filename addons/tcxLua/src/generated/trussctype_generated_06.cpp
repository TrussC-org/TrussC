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
        sol::usertype<trussc::CoreEvents> t = lua->new_usertype<trussc::CoreEvents>("CoreEvents");
        t["afterFrame"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::afterFrame);
        t["backPressed"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::backPressed);
        t["charInput"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::charInput);
        t["clipboardPasted"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::clipboardPasted);
        t["closeRequested"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::closeRequested);
        t["deviceLost"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::deviceLost);
        t["draw"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::draw);
        t["exit"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::exit);
        t["exitRequested"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::exitRequested);
        t["filesDropped"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::filesDropped);
        t["focusChanged"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::focusChanged);
        t["hotReloadUnload"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::hotReloadUnload);
        t["imeComposition"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::imeComposition);
        t["keyPressed"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::keyPressed);
        t["keyReleased"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::keyReleased);
        t["mouseDragged"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::mouseDragged);
        t["mouseMoved"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::mouseMoved);
        t["mousePressed"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::mousePressed);
        t["mouseReleased"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::mouseReleased);
        t["mouseScrolled"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::mouseScrolled);
        t["occludedChanged"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::occludedChanged);
        t["onRender"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::onRender);
        t["rawEvent"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::rawEvent);
        t["touchMoved"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::touchMoved);
        t["touchPressed"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::touchPressed);
        t["touchReleased"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::touchReleased);
        t["update"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::update);
        t["windowResized"] = tcx_lua_detail::eventProperty<trussc::CoreEvents>(&trussc::CoreEvents::windowResized);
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
        sol::usertype<trussc::MouseMoveEventArgs> t = lua->new_usertype<trussc::MouseMoveEventArgs>("MouseMoveEventArgs");
        t["alt"] = &trussc::MouseMoveEventArgs::alt;
        t["consumed"] = &trussc::MouseMoveEventArgs::consumed;
        t["ctrl"] = &trussc::MouseMoveEventArgs::ctrl;
        t["delta"] = &trussc::MouseMoveEventArgs::delta;
        t["deltaX"] = &trussc::MouseMoveEventArgs::deltaX;
        t["deltaY"] = &trussc::MouseMoveEventArgs::deltaY;
        t["globalDelta"] = &trussc::MouseMoveEventArgs::globalDelta;
        t["globalPos"] = &trussc::MouseMoveEventArgs::globalPos;
        t["injected"] = &trussc::MouseMoveEventArgs::injected;
        t["pos"] = &trussc::MouseMoveEventArgs::pos;
        t["shift"] = &trussc::MouseMoveEventArgs::shift;
        t["sourceTag"] = &trussc::MouseMoveEventArgs::sourceTag;
        t["super"] = &trussc::MouseMoveEventArgs::super;
        t["x"] = &trussc::MouseMoveEventArgs::x;
        t["y"] = &trussc::MouseMoveEventArgs::y;
        t["syncLegacy"] = &trussc::MouseMoveEventArgs::syncLegacy;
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
    lua->new_usertype<trussc::ChipSoundNote::Wave>("ChipSoundNoteWave",
        sol::meta_function::equal_to, [](trussc::ChipSoundNote::Wave a, trussc::ChipSoundNote::Wave b){ return a == b; },
        "Sin", sol::var(trussc::ChipSoundNote::Wave::Sin),
        "Square", sol::var(trussc::ChipSoundNote::Wave::Square),
        "Triangle", sol::var(trussc::ChipSoundNote::Wave::Triangle),
        "Sawtooth", sol::var(trussc::ChipSoundNote::Wave::Sawtooth),
        "Noise", sol::var(trussc::ChipSoundNote::Wave::Noise),
        "PinkNoise", sol::var(trussc::ChipSoundNote::Wave::PinkNoise),
        "Silent", sol::var(trussc::ChipSoundNote::Wave::Silent));
    lua->new_usertype<trussc::EasyCam::Modifier>("EasyCamModifier",
        sol::meta_function::equal_to, [](trussc::EasyCam::Modifier a, trussc::EasyCam::Modifier b){ return a == b; },
        "None", sol::var(trussc::EasyCam::Modifier::None),
        "Shift", sol::var(trussc::EasyCam::Modifier::Shift),
        "Ctrl", sol::var(trussc::EasyCam::Modifier::Ctrl),
        "Alt", sol::var(trussc::EasyCam::Modifier::Alt),
        "Super", sol::var(trussc::EasyCam::Modifier::Super));
    {
        auto constructors = tcxLuaConstructors<trussc::EventListener
            , trussc::EventListener()
        >();
        sol::usertype<trussc::EventListener> t = lua->new_usertype<trussc::EventListener>("EventListener", constructors, sol::call_constructor, constructors);
        t["disconnect"] = &trussc::EventListener::disconnect;
        t["isConnected"] = &trussc::EventListener::isConnected;
    }
    lua->new_usertype<trussc::TextureWrap>("TextureWrap",
        sol::meta_function::equal_to, [](trussc::TextureWrap a, trussc::TextureWrap b){ return a == b; },
        "Repeat", sol::var(trussc::TextureWrap::Repeat),
        "ClampToEdge", sol::var(trussc::TextureWrap::ClampToEdge),
        "MirroredRepeat", sol::var(trussc::TextureWrap::MirroredRepeat));
    {
        sol::usertype<trussc::InputModifiers> t = lua->new_usertype<trussc::InputModifiers>("InputModifiers");
        t["alt"] = &trussc::InputModifiers::alt;
        t["ctrl"] = &trussc::InputModifiers::ctrl;
        t["shift"] = &trussc::InputModifiers::shift;
        t["super"] = &trussc::InputModifiers::super;
    }
    lua->new_usertype<trussc::ImePresentation>("ImePresentation",
        sol::meta_function::equal_to, [](trussc::ImePresentation a, trussc::ImePresentation b){ return a == b; },
        "System", sol::var(trussc::ImePresentation::System),
        "Inline", sol::var(trussc::ImePresentation::Inline));
    {
        sol::usertype<trussc::UdpErrorEventArgs> t = lua->new_usertype<trussc::UdpErrorEventArgs>("UdpErrorEventArgs");
        t["errorCode"] = &trussc::UdpErrorEventArgs::errorCode;
        t["message"] = &trussc::UdpErrorEventArgs::message;
    }
    lua->new_usertype<trussc::Codec>("Codec",
        sol::meta_function::equal_to, [](trussc::Codec a, trussc::Codec b){ return a == b; },
        "None", sol::var(trussc::Codec::None),
        "LZ4", sol::var(trussc::Codec::LZ4));
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
