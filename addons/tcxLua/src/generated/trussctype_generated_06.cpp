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
        auto constructors = tcxLuaConstructors<trussc::Vec3
            , trussc::Vec3()
            , trussc::Vec3(float, float, float)
            , trussc::Vec3(float)
            , trussc::Vec3(const trussc::Vec2 &)
            , trussc::Vec3(const trussc::Vec2 &, float)
        >();
        sol::usertype<trussc::Vec3> t = lua->new_usertype<trussc::Vec3>("Vec3", constructors, sol::call_constructor, constructors);
        t[sol::meta_function::multiplication] = sol::overload([](const trussc::Vec3& a, float b){ return a * b; }, [](const trussc::Vec3& a, const trussc::Vec3 & b){ return a * b; });
        t[sol::meta_function::addition] = [](const trussc::Vec3& a, const trussc::Vec3 & b){ return a + b; };
        t[sol::meta_function::subtraction] = [](const trussc::Vec3& a, const trussc::Vec3 & b){ return a - b; };
        t[sol::meta_function::unary_minus] = [](const trussc::Vec3& a){ return -a; };
        t[sol::meta_function::division] = sol::overload([](const trussc::Vec3& a, float b){ return a / b; }, [](const trussc::Vec3& a, const trussc::Vec3 & b){ return a / b; });
        t[sol::meta_function::equal_to] = [](const trussc::Vec3& a, const trussc::Vec3 & b){ return a == b; };
        t[sol::meta_function::index] = [](const trussc::Vec3& a, int b){ return a[b]; };
        t["x"] = &trussc::Vec3::x;
        t["y"] = &trussc::Vec3::y;
        t["z"] = &trussc::Vec3::z;
        t["cross"] = &trussc::Vec3::cross;
        t["distance"] = &trussc::Vec3::distance;
        t["distanceSquared"] = &trussc::Vec3::distanceSquared;
        t["dot"] = &trussc::Vec3::dot;
        t["length"] = &trussc::Vec3::length;
        t["lengthSquared"] = &trussc::Vec3::lengthSquared;
        t["lerp"] = &trussc::Vec3::lerp;
        t["limit"] = &trussc::Vec3::limit;
        t["normalize"] = &trussc::Vec3::normalize;
        t["normalized"] = &trussc::Vec3::normalized;
        t["reflected"] = &trussc::Vec3::reflected;
        t["set"] = sol::overload([](trussc::Vec3& self, float x_, float y_, float z_) -> decltype(auto) { return self.set(x_, y_, z_); }, [](trussc::Vec3& self, const trussc::Vec3 & v) -> decltype(auto) { return self.set(v); });
        t["xy"] = &trussc::Vec3::xy;
    }
    {
        sol::usertype<trussc::NetworkInterface> t = lua->new_usertype<trussc::NetworkInterface>("NetworkInterface");
        t["address"] = &trussc::NetworkInterface::address;
        t["isIPv4"] = &trussc::NetworkInterface::isIPv4;
        t["isLoopback"] = &trussc::NetworkInterface::isLoopback;
        t["isUp"] = &trussc::NetworkInterface::isUp;
        t["mac"] = &trussc::NetworkInterface::mac;
        t["name"] = &trussc::NetworkInterface::name;
        t["netmask"] = &trussc::NetworkInterface::netmask;
        t["getAddress"] = &trussc::NetworkInterface::getAddress;
        t["getIsIPv4"] = &trussc::NetworkInterface::getIsIPv4;
        t["getIsLoopback"] = &trussc::NetworkInterface::getIsLoopback;
        t["getIsUp"] = &trussc::NetworkInterface::getIsUp;
        t["getMac"] = &trussc::NetworkInterface::getMac;
        t["getName"] = &trussc::NetworkInterface::getName;
        t["getNetmask"] = &trussc::NetworkInterface::getNetmask;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::FileReader
            , trussc::FileReader()
        >();
        sol::usertype<trussc::FileReader> t = lua->new_usertype<trussc::FileReader>("FileReader", constructors, sol::call_constructor, constructors);
        t["close"] = &trussc::FileReader::close;
        t["eof"] = &trussc::FileReader::eof;
        t["isOpen"] = &trussc::FileReader::isOpen;
        t["open"] = &trussc::FileReader::open;
        t["readChar"] = &trussc::FileReader::readChar;
        t["readLine"] = [](trussc::FileReader& self) { return self.readLine(); };
        t["remaining"] = &trussc::FileReader::remaining;
        t["seek"] = &trussc::FileReader::seek;
        t["tell"] = &trussc::FileReader::tell;
    }
    lua->new_usertype<trussc::LoadError>("LoadError",
        sol::meta_function::equal_to, [](trussc::LoadError a, trussc::LoadError b){ return a == b; },
        "None", sol::var(trussc::LoadError::None),
        "FileNotFound", sol::var(trussc::LoadError::FileNotFound),
        "UnsupportedFormat", sol::var(trussc::LoadError::UnsupportedFormat),
        "DecodeFailed", sol::var(trussc::LoadError::DecodeFailed),
        "Unknown", sol::var(trussc::LoadError::Unknown),
        "TooLarge", sol::var(trussc::LoadError::TooLarge),
        "Cancelled", sol::var(trussc::LoadError::Cancelled));
    {
        sol::usertype<trussc::LoadResult> t = lua->new_usertype<trussc::LoadResult>("LoadResult");
        t["error"] = &trussc::LoadResult::error;
        t["message"] = &trussc::LoadResult::message;
        t["ok"] = &trussc::LoadResult::ok;
        t["fail"] = sol::overload([](trussc::LoadError e) { return trussc::LoadResult::fail(e); }, [](trussc::LoadError e, std::string msg) { return trussc::LoadResult::fail(e, msg); });
        t["success"] = &trussc::LoadResult::success;
    }
    {
        sol::usertype<trussc::TcpSendCompleteEventArgs> t = lua->new_usertype<trussc::TcpSendCompleteEventArgs>("TcpSendCompleteEventArgs");
        t["bytesSent"] = &trussc::TcpSendCompleteEventArgs::bytesSent;
        t["clientId"] = &trussc::TcpSendCompleteEventArgs::clientId;
        t["error"] = &trussc::TcpSendCompleteEventArgs::error;
        t["sendId"] = &trussc::TcpSendCompleteEventArgs::sendId;
    }
    lua->new_usertype<trussc::AudioPerformanceProfile>("AudioPerformanceProfile",
        sol::meta_function::equal_to, [](trussc::AudioPerformanceProfile a, trussc::AudioPerformanceProfile b){ return a == b; },
        "LowLatency", sol::var(trussc::AudioPerformanceProfile::LowLatency),
        "Conservative", sol::var(trussc::AudioPerformanceProfile::Conservative));
    lua->new_usertype<trussc::PointStyle>("PointStyle",
        sol::meta_function::equal_to, [](trussc::PointStyle a, trussc::PointStyle b){ return a == b; },
        "Square", sol::var(trussc::PointStyle::Square),
        "Round", sol::var(trussc::PointStyle::Round),
        "Pixel", sol::var(trussc::PointStyle::Pixel));
    {
        sol::usertype<trussc::FileDialogResult> t = lua->new_usertype<trussc::FileDialogResult>("FileDialogResult");
        t["fileName"] = &trussc::FileDialogResult::fileName;
        t["filePath"] = &trussc::FileDialogResult::filePath;
        t["success"] = &trussc::FileDialogResult::success;
    }
    {
        sol::usertype<trussc::TcpErrorEventArgs> t = lua->new_usertype<trussc::TcpErrorEventArgs>("TcpErrorEventArgs");
        t["errorCode"] = &trussc::TcpErrorEventArgs::errorCode;
        t["message"] = &trussc::TcpErrorEventArgs::message;
    }
    {
        sol::usertype<trussc::SendResult> t = lua->new_usertype<trussc::SendResult>("SendResult");
        t["error"] = &trussc::SendResult::error;
        t["id"] = &trussc::SendResult::id;
        t["ok"] = &trussc::SendResult::ok;
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
