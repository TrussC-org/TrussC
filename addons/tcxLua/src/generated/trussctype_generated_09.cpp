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
        auto constructors = tcxLuaConstructors<trussc::Color
            , trussc::Color()
            , trussc::Color(float, float, float)
            , trussc::Color(float, float, float, float)
            , trussc::Color(float)
            , trussc::Color(float, float)
        >();
        sol::usertype<trussc::Color> t = lua->new_usertype<trussc::Color>("Color", constructors, sol::call_constructor, constructors);
        t[sol::meta_function::multiplication] = [](const trussc::Color& a, float b){ return a * b; };
        t[sol::meta_function::addition] = [](const trussc::Color& a, const trussc::Color & b){ return a + b; };
        t[sol::meta_function::subtraction] = [](const trussc::Color& a, const trussc::Color & b){ return a - b; };
        t[sol::meta_function::division] = [](const trussc::Color& a, float b){ return a / b; };
        t[sol::meta_function::equal_to] = [](const trussc::Color& a, const trussc::Color & b){ return a == b; };
        t["a"] = &trussc::Color::a;
        t["b"] = &trussc::Color::b;
        t["g"] = &trussc::Color::g;
        t["r"] = &trussc::Color::r;
        t["clamped"] = &trussc::Color::clamped;
        t["lerp"] = &trussc::Color::lerp;
        t["lerpHSB"] = &trussc::Color::lerpHSB;
        t["lerpLinear"] = &trussc::Color::lerpLinear;
        t["lerpOKLCH"] = &trussc::Color::lerpOKLCH;
        t["lerpOKLab"] = &trussc::Color::lerpOKLab;
        t["lerpRGB"] = &trussc::Color::lerpRGB;
        t["set"] = sol::overload([](trussc::Color& self, float r_, float g_, float b_) -> decltype(auto) { return self.set(r_, g_, b_); }, [](trussc::Color& self, float r_, float g_, float b_, float a_) -> decltype(auto) { return self.set(r_, g_, b_, a_); }, [](trussc::Color& self, float gray) -> decltype(auto) { return self.set(gray); }, [](trussc::Color& self, float gray, float a_) -> decltype(auto) { return self.set(gray, a_); }, [](trussc::Color& self, const trussc::Color & c) -> decltype(auto) { return self.set(c); });
        t["toHSB"] = &trussc::Color::toHSB;
        t["toHex"] = sol::overload([](trussc::Color& self) { return self.toHex(); }, [](trussc::Color& self, bool includeAlpha) { return self.toHex(includeAlpha); });
        t["toLinear"] = &trussc::Color::toLinear;
        t["toOKLCH"] = &trussc::Color::toOKLCH;
        t["toOKLab"] = &trussc::Color::toOKLab;
        t["fromBytes"] = sol::overload([](int r, int g, int b) { return trussc::Color::fromBytes(r, g, b); }, [](int r, int g, int b, int a) { return trussc::Color::fromBytes(r, g, b, a); });
        t["fromHSB"] = sol::overload([](float h, float s, float b) { return trussc::Color::fromHSB(h, s, b); }, [](float h, float s, float b, float a) { return trussc::Color::fromHSB(h, s, b, a); });
        t["fromHex"] = sol::overload([](uint32_t hex) { return trussc::Color::fromHex(hex); }, [](uint32_t hex, bool hasAlpha) { return trussc::Color::fromHex(hex, hasAlpha); });
        t["fromLinear"] = sol::overload([](float r, float g, float b) { return trussc::Color::fromLinear(r, g, b); }, [](float r, float g, float b, float a) { return trussc::Color::fromLinear(r, g, b, a); });
        t["fromOKLCH"] = sol::overload([](float L, float C, float H) { return trussc::Color::fromOKLCH(L, C, H); }, [](float L, float C, float H, float a) { return trussc::Color::fromOKLCH(L, C, H, a); });
        t["fromOKLab"] = sol::overload([](float L, float a_lab, float b_lab) { return trussc::Color::fromOKLab(L, a_lab, b_lab); }, [](float L, float a_lab, float b_lab, float alpha) { return trussc::Color::fromOKLab(L, a_lab, b_lab, alpha); });
    }
    {
        auto constructors = tcxLuaConstructors<trussc::StrokeMesh
            , trussc::StrokeMesh()
            , trussc::StrokeMesh(const trussc::Path &)
        >();
        sol::usertype<trussc::StrokeMesh> t = lua->new_usertype<trussc::StrokeMesh>("StrokeMesh", constructors, sol::call_constructor, constructors);
        t["addVertex"] = sol::overload([](trussc::StrokeMesh& self, float x, float y) -> decltype(auto) { return self.addVertex(x, y); }, [](trussc::StrokeMesh& self, float x, float y, float z) -> decltype(auto) { return self.addVertex(x, y, z); }, [](trussc::StrokeMesh& self, const trussc::Vec3 & p) -> decltype(auto) { return self.addVertex(p); }, [](trussc::StrokeMesh& self, const trussc::Vec2 & p) -> decltype(auto) { return self.addVertex(p); });
        t["addVertexWithWidth"] = sol::overload([](trussc::StrokeMesh& self, float x, float y, float width) -> decltype(auto) { return self.addVertexWithWidth(x, y, width); }, [](trussc::StrokeMesh& self, const trussc::Vec3 & p, float width) -> decltype(auto) { return self.addVertexWithWidth(p, width); });
        t["clear"] = &trussc::StrokeMesh::clear;
        t["draw"] = &trussc::StrokeMesh::draw;
        t["getMesh"] = &trussc::StrokeMesh::getMesh;
        t["getPolylines"] = &trussc::StrokeMesh::getPolylines;
        t["setCapType"] = &trussc::StrokeMesh::setCapType;
        t["setClosed"] = &trussc::StrokeMesh::setClosed;
        t["setColor"] = &trussc::StrokeMesh::setColor;
        t["setJoinType"] = &trussc::StrokeMesh::setJoinType;
        t["setMiterLimit"] = &trussc::StrokeMesh::setMiterLimit;
        t["setShape"] = &trussc::StrokeMesh::setShape;
        t["setWidth"] = &trussc::StrokeMesh::setWidth;
        t["setWidths"] = &trussc::StrokeMesh::setWidths;
        t["update"] = &trussc::StrokeMesh::update;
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
    lua->new_usertype<trussc::EaseType>("EaseType",
        sol::meta_function::equal_to, [](trussc::EaseType a, trussc::EaseType b){ return a == b; },
        "Linear", sol::var(trussc::EaseType::Linear),
        "Quad", sol::var(trussc::EaseType::Quad),
        "Cubic", sol::var(trussc::EaseType::Cubic),
        "Quart", sol::var(trussc::EaseType::Quart),
        "Quint", sol::var(trussc::EaseType::Quint),
        "Sine", sol::var(trussc::EaseType::Sine),
        "Expo", sol::var(trussc::EaseType::Expo),
        "Circ", sol::var(trussc::EaseType::Circ),
        "Back", sol::var(trussc::EaseType::Back),
        "Elastic", sol::var(trussc::EaseType::Elastic),
        "Bounce", sol::var(trussc::EaseType::Bounce),
        "Custom", sol::var(trussc::EaseType::Custom));
    lua->new_usertype<trussc::SendError>("SendError",
        sol::meta_function::equal_to, [](trussc::SendError a, trussc::SendError b){ return a == b; },
        "None", sol::var(trussc::SendError::None),
        "ClientNotFound", sol::var(trussc::SendError::ClientNotFound),
        "Disconnected", sol::var(trussc::SendError::Disconnected),
        "Timeout", sol::var(trussc::SendError::Timeout),
        "QueueFull", sol::var(trussc::SendError::QueueFull),
        "NotRunning", sol::var(trussc::SendError::NotRunning),
        "AllocationFailed", sol::var(trussc::SendError::AllocationFailed));
    lua->new_usertype<trussc::EasyCam::Modifier>("EasyCamModifier",
        sol::meta_function::equal_to, [](trussc::EasyCam::Modifier a, trussc::EasyCam::Modifier b){ return a == b; },
        "None", sol::var(trussc::EasyCam::Modifier::None),
        "Shift", sol::var(trussc::EasyCam::Modifier::Shift),
        "Ctrl", sol::var(trussc::EasyCam::Modifier::Ctrl),
        "Alt", sol::var(trussc::EasyCam::Modifier::Alt),
        "Super", sol::var(trussc::EasyCam::Modifier::Super));
    {
        sol::usertype<trussc::TcpSendCompleteEventArgs> t = lua->new_usertype<trussc::TcpSendCompleteEventArgs>("TcpSendCompleteEventArgs");
        t["bytesSent"] = &trussc::TcpSendCompleteEventArgs::bytesSent;
        t["clientId"] = &trussc::TcpSendCompleteEventArgs::clientId;
        t["error"] = &trussc::TcpSendCompleteEventArgs::error;
        t["sendId"] = &trussc::TcpSendCompleteEventArgs::sendId;
    }
    {
        sol::usertype<trussc::FpsSettings> t = lua->new_usertype<trussc::FpsSettings>("FpsSettings");
        t["actualVsyncFps"] = &trussc::FpsSettings::actualVsyncFps;
        t["drawFps"] = &trussc::FpsSettings::drawFps;
        t["synced"] = &trussc::FpsSettings::synced;
        t["updateFps"] = &trussc::FpsSettings::updateFps;
    }
    lua->new_usertype<trussc::CurveStyle::Mode>("CurveStyleMode",
        sol::meta_function::equal_to, [](trussc::CurveStyle::Mode a, trussc::CurveStyle::Mode b){ return a == b; },
        "Tolerance", sol::var(trussc::CurveStyle::Mode::Tolerance),
        "Resolution", sol::var(trussc::CurveStyle::Mode::Resolution));
    lua->new_usertype<trussc::WritingMode>("WritingMode",
        sol::meta_function::equal_to, [](trussc::WritingMode a, trussc::WritingMode b){ return a == b; },
        "Horizontal", sol::var(trussc::WritingMode::Horizontal),
        "VerticalRL", sol::var(trussc::WritingMode::VerticalRL));
    {
        sol::usertype<trussc::DeviceLostEventArgs> t = lua->new_usertype<trussc::DeviceLostEventArgs>("DeviceLostEventArgs");
        t["cancel"] = &trussc::DeviceLostEventArgs::cancel;
        t["reason"] = &trussc::DeviceLostEventArgs::reason;
    }
    {
        sol::usertype<trussc::FilesOpenedEventArgs> t = lua->new_usertype<trussc::FilesOpenedEventArgs>("FilesOpenedEventArgs");
        t["files"] = &trussc::FilesOpenedEventArgs::files;
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
