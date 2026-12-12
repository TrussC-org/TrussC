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
void tcxLuaGenShard_08(const std::shared_ptr<sol::state>& lua) {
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
    lua->new_usertype<trussc::TextureFormat>("TextureFormat",
        sol::meta_function::equal_to, [](trussc::TextureFormat a, trussc::TextureFormat b){ return a == b; },
        "RGBA8", sol::var(trussc::TextureFormat::RGBA8),
        "RGBA16F", sol::var(trussc::TextureFormat::RGBA16F),
        "RGBA32F", sol::var(trussc::TextureFormat::RGBA32F),
        "R8", sol::var(trussc::TextureFormat::R8),
        "R16F", sol::var(trussc::TextureFormat::R16F),
        "R32F", sol::var(trussc::TextureFormat::R32F),
        "RG8", sol::var(trussc::TextureFormat::RG8),
        "RG16F", sol::var(trussc::TextureFormat::RG16F),
        "RG32F", sol::var(trussc::TextureFormat::RG32F),
        "BGRA8", sol::var(trussc::TextureFormat::BGRA8),
        "RGBA16", sol::var(trussc::TextureFormat::RGBA16));
    lua->new_usertype<trussc::StencilTest>("StencilTest",
        sol::meta_function::equal_to, [](trussc::StencilTest a, trussc::StencilTest b){ return a == b; },
        "Always", sol::var(trussc::StencilTest::Always),
        "Never", sol::var(trussc::StencilTest::Never),
        "Less", sol::var(trussc::StencilTest::Less),
        "Equal", sol::var(trussc::StencilTest::Equal),
        "LessEqual", sol::var(trussc::StencilTest::LessEqual),
        "Greater", sol::var(trussc::StencilTest::Greater),
        "NotEqual", sol::var(trussc::StencilTest::NotEqual),
        "GreaterEqual", sol::var(trussc::StencilTest::GreaterEqual));
    {
        sol::usertype<trussc::VideoDeviceInfo> t = lua->new_usertype<trussc::VideoDeviceInfo>("VideoDeviceInfo");
        t["deviceId"] = &trussc::VideoDeviceInfo::deviceId;
        t["deviceName"] = &trussc::VideoDeviceInfo::deviceName;
        t["uniqueId"] = &trussc::VideoDeviceInfo::uniqueId;
        t["getDeviceID"] = &trussc::VideoDeviceInfo::getDeviceID;
        t["getDeviceName"] = &trussc::VideoDeviceInfo::getDeviceName;
        t["getUniqueId"] = &trussc::VideoDeviceInfo::getUniqueId;
    }
    lua->new_usertype<trussc::AudioInitFailure>("AudioInitFailure",
        sol::meta_function::equal_to, [](trussc::AudioInitFailure a, trussc::AudioInitFailure b){ return a == b; },
        "None", sol::var(trussc::AudioInitFailure::None),
        "NoBackend", sol::var(trussc::AudioInitFailure::NoBackend),
        "DeviceOpen", sol::var(trussc::AudioInitFailure::DeviceOpen),
        "DeviceStart", sol::var(trussc::AudioInitFailure::DeviceStart));
    {
        sol::usertype<trussc::AudioInBuffer> t = lua->new_usertype<trussc::AudioInBuffer>("AudioInBuffer");
        t["channels"] = &trussc::AudioInBuffer::channels;
        t["frameCount"] = &trussc::AudioInBuffer::frameCount;
        t["framePosition"] = &trussc::AudioInBuffer::framePosition;
        t["sampleRate"] = &trussc::AudioInBuffer::sampleRate;
    }
    {
        sol::usertype<trussc::Location> t = lua->new_usertype<trussc::Location>("Location");
        t["accuracy"] = &trussc::Location::accuracy;
        t["altitude"] = &trussc::Location::altitude;
        t["latitude"] = &trussc::Location::latitude;
        t["longitude"] = &trussc::Location::longitude;
    }
    {
        sol::usertype<trussc::TcpServerClient> t = lua->new_usertype<trussc::TcpServerClient>("TcpServerClient");
        t["getHost"] = &trussc::TcpServerClient::getHost;
        t["getId"] = &trussc::TcpServerClient::getId;
        t["getPort"] = &trussc::TcpServerClient::getPort;
    }
    {
        sol::usertype<trussc::SendResult> t = lua->new_usertype<trussc::SendResult>("SendResult");
        t["error"] = &trussc::SendResult::error;
        t["id"] = &trussc::SendResult::id;
        t["ok"] = &trussc::SendResult::ok;
    }
    {
        sol::usertype<trussc::GrabberFrame> t = lua->new_usertype<trussc::GrabberFrame>("GrabberFrame");
        t["pixels"] = &trussc::GrabberFrame::pixels;
        t["timestampUs"] = &trussc::GrabberFrame::timestampUs;
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
