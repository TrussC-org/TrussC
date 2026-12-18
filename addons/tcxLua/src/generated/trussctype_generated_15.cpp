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
void tcxLuaGenShard_15(const std::shared_ptr<sol::state>& lua) {
    {
        sol::usertype<trussc::Scene3D> t = lua->new_usertype<trussc::Scene3D>("Scene3D");
        t["localMatrixChanged"] = tcx_lua_detail::eventProperty<trussc::Scene3D>(&trussc::Scene3D::localMatrixChanged);
        t["addCamera"] = &trussc::Scene3D::addCamera;
        t["addChild"] = sol::overload([](trussc::Scene3D& self, trussc::Scene3D::Ptr child) { return self.addChild(child); }, [](trussc::Scene3D& self, trussc::Scene3D::Ptr child, bool keepGlobalPosition) { return self.addChild(child, keepGlobalPosition); });
        t["callAfter"] = &trussc::Scene3D::callAfter;
        t["callEvery"] = &trussc::Scene3D::callEvery;
        t["callEveryCatchUp"] = &trussc::Scene3D::callEveryCatchUp;
        t["cancelAllTimers"] = &trussc::Scene3D::cancelAllTimers;
        t["cancelTimer"] = &trussc::Scene3D::cancelTimer;
        t["cleanup"] = &trussc::Scene3D::cleanup;
        t["destroy"] = &trussc::Scene3D::destroy;
        t["disableEvents"] = &trussc::Scene3D::disableEvents;
        t["draw"] = &trussc::Scene3D::draw;
        t["enableEvents"] = &trussc::Scene3D::enableEvents;
        t["findByInstanceId"] = &trussc::Scene3D::findByInstanceId;
        t["findHitNode"] = &trussc::Scene3D::findHitNode;
        t["findHitNodeFromScreen"] = &trussc::Scene3D::findHitNodeFromScreen;
        t["getActive"] = &trussc::Scene3D::getActive;
        t["getCameraContext"] = &trussc::Scene3D::getCameraContext;
        t["getChildCount"] = &trussc::Scene3D::getChildCount;
        t["getChildIndex"] = &trussc::Scene3D::getChildIndex;
        t["getChildren"] = &trussc::Scene3D::getChildren;
        t["getDisplayName"] = &trussc::Scene3D::getDisplayName;
        t["getEuler"] = &trussc::Scene3D::getEuler;
        t["getEulerDeg"] = &trussc::Scene3D::getEulerDeg;
        t["getGlobalMatrix"] = &trussc::Scene3D::getGlobalMatrix;
        t["getGlobalMatrixInverse"] = &trussc::Scene3D::getGlobalMatrixInverse;
        t["getGlobalPos"] = &trussc::Scene3D::getGlobalPos;
        t["getInstanceId"] = &trussc::Scene3D::getInstanceId;
        t["getLocalMatrix"] = &trussc::Scene3D::getLocalMatrix;
        t["getModByTypeName"] = &trussc::Scene3D::getModByTypeName;
        t["getModTypeNames"] = &trussc::Scene3D::getModTypeNames;
        t["getMods"] = &trussc::Scene3D::getMods;
        t["getMouseX"] = &trussc::Scene3D::getMouseX;
        t["getMouseY"] = &trussc::Scene3D::getMouseY;
        t["getName"] = &trussc::Scene3D::getName;
        t["getPMouseX"] = &trussc::Scene3D::getPMouseX;
        t["getPMouseY"] = &trussc::Scene3D::getPMouseY;
        t["getParent"] = &trussc::Scene3D::getParent;
        t["getPos"] = &trussc::Scene3D::getPos;
        t["getQuaternion"] = &trussc::Scene3D::getQuaternion;
        t["getRot"] = &trussc::Scene3D::getRot;
        t["getRotDeg"] = &trussc::Scene3D::getRotDeg;
        t["getScale"] = &trussc::Scene3D::getScale;
        t["getScaleX"] = &trussc::Scene3D::getScaleX;
        t["getScaleY"] = &trussc::Scene3D::getScaleY;
        t["getScaleZ"] = &trussc::Scene3D::getScaleZ;
        t["getTypeName"] = &trussc::Scene3D::getTypeName;
        t["getVisible"] = &trussc::Scene3D::getVisible;
        t["getX"] = &trussc::Scene3D::getX;
        t["getY"] = &trussc::Scene3D::getY;
        t["getZ"] = &trussc::Scene3D::getZ;
        t["globalToLocal"] = [](trussc::Scene3D& self, const trussc::Vec3 & global) { return self.globalToLocal(global); };
        t["hasName"] = &trussc::Scene3D::hasName;
        t["insertChild"] = sol::overload([](trussc::Scene3D& self, size_t index, trussc::Scene3D::Ptr child) { return self.insertChild(index, child); }, [](trussc::Scene3D& self, size_t index, trussc::Scene3D::Ptr child, bool keepGlobalPosition) { return self.insertChild(index, child, keepGlobalPosition); });
        t["isActive"] = &trussc::Scene3D::isActive;
        t["isDead"] = &trussc::Scene3D::isDead;
        t["isEventsEnabled"] = &trussc::Scene3D::isEventsEnabled;
        t["isMouseOver"] = &trussc::Scene3D::isMouseOver;
        t["isVisible"] = &trussc::Scene3D::isVisible;
        t["localToGlobal"] = [](trussc::Scene3D& self, const trussc::Vec3 & local) { return self.localToGlobal(local); };
        t["moveToBack"] = &trussc::Scene3D::moveToBack;
        t["moveToFront"] = &trussc::Scene3D::moveToFront;
        t["onChildAdded"] = &trussc::Scene3D::onChildAdded;
        t["onChildRemoved"] = &trussc::Scene3D::onChildRemoved;
        t["removeAllChildren"] = &trussc::Scene3D::removeAllChildren;
        t["removeCamera"] = &trussc::Scene3D::removeCamera;
        t["removeChild"] = &trussc::Scene3D::removeChild;
        t["setActive"] = &trussc::Scene3D::setActive;
        t["setCameraContext"] = &trussc::Scene3D::setCameraContext;
        t["setEuler"] = sol::overload([](trussc::Scene3D& self, const trussc::Vec3 & euler) { return self.setEuler(euler); }, [](trussc::Scene3D& self, float pitch, float yaw, float roll) { return self.setEuler(pitch, yaw, roll); });
        t["setEulerDeg"] = &trussc::Scene3D::setEulerDeg;
        t["setGlobalPos"] = sol::overload([](trussc::Scene3D& self, const trussc::Vec3 & global) { return self.setGlobalPos(global); }, [](trussc::Scene3D& self, float x, float y) { return self.setGlobalPos(x, y); }, [](trussc::Scene3D& self, float x, float y, float z) { return self.setGlobalPos(x, y, z); });
        t["setIsActive"] = &trussc::Scene3D::setIsActive;
        t["setIsVisible"] = &trussc::Scene3D::setIsVisible;
        t["setName"] = &trussc::Scene3D::setName;
        t["setPos"] = sol::overload([](trussc::Scene3D& self, const trussc::Vec3 & pos) { return self.setPos(pos); }, [](trussc::Scene3D& self, float x, float y) { return self.setPos(x, y); }, [](trussc::Scene3D& self, float x, float y, float z) { return self.setPos(x, y, z); });
        t["setQuaternion"] = &trussc::Scene3D::setQuaternion;
        t["setRot"] = &trussc::Scene3D::setRot;
        t["setRotDeg"] = &trussc::Scene3D::setRotDeg;
        t["setScale"] = sol::overload([](trussc::Scene3D& self, const trussc::Vec3 & s) { return self.setScale(s); }, [](trussc::Scene3D& self, float uniform) { return self.setScale(uniform); }, [](trussc::Scene3D& self, float sx, float sy) { return self.setScale(sx, sy); }, [](trussc::Scene3D& self, float sx, float sy, float sz) { return self.setScale(sx, sy, sz); });
        t["setScaleX"] = &trussc::Scene3D::setScaleX;
        t["setScaleY"] = &trussc::Scene3D::setScaleY;
        t["setScaleZ"] = &trussc::Scene3D::setScaleZ;
        t["setVisible"] = &trussc::Scene3D::setVisible;
        t["setX"] = &trussc::Scene3D::setX;
        t["setY"] = &trussc::Scene3D::setY;
        t["setZ"] = &trussc::Scene3D::setZ;
        t["setup"] = &trussc::Scene3D::setup;
        t["update"] = &trussc::Scene3D::update;
    }
    {
        auto constructors = tcxLuaConstructors<trussc::Node
            , trussc::Node()
        >();
        sol::usertype<trussc::Node> t = lua->new_usertype<trussc::Node>("Node", constructors, sol::call_constructor, constructors);
        t["localMatrixChanged"] = tcx_lua_detail::eventProperty<trussc::Node>(&trussc::Node::localMatrixChanged);
        t["addChild"] = sol::overload([](trussc::Node& self, trussc::Node::Ptr child) { return self.addChild(child); }, [](trussc::Node& self, trussc::Node::Ptr child, bool keepGlobalPosition) { return self.addChild(child, keepGlobalPosition); });
        t["callAfter"] = &trussc::Node::callAfter;
        t["callEvery"] = &trussc::Node::callEvery;
        t["callEveryCatchUp"] = &trussc::Node::callEveryCatchUp;
        t["cancelAllTimers"] = &trussc::Node::cancelAllTimers;
        t["cancelTimer"] = &trussc::Node::cancelTimer;
        t["cleanup"] = &trussc::Node::cleanup;
        t["destroy"] = &trussc::Node::destroy;
        t["disableEvents"] = &trussc::Node::disableEvents;
        t["draw"] = &trussc::Node::draw;
        t["enableEvents"] = &trussc::Node::enableEvents;
        t["findByInstanceId"] = &trussc::Node::findByInstanceId;
        t["findHitNode"] = &trussc::Node::findHitNode;
        t["findHitNodeFromScreen"] = &trussc::Node::findHitNodeFromScreen;
        t["getActive"] = &trussc::Node::getActive;
        t["getCameraContext"] = &trussc::Node::getCameraContext;
        t["getChildCount"] = &trussc::Node::getChildCount;
        t["getChildIndex"] = &trussc::Node::getChildIndex;
        t["getChildren"] = &trussc::Node::getChildren;
        t["getDisplayName"] = &trussc::Node::getDisplayName;
        t["getEuler"] = &trussc::Node::getEuler;
        t["getEulerDeg"] = &trussc::Node::getEulerDeg;
        t["getGlobalMatrix"] = &trussc::Node::getGlobalMatrix;
        t["getGlobalMatrixInverse"] = &trussc::Node::getGlobalMatrixInverse;
        t["getGlobalPos"] = &trussc::Node::getGlobalPos;
        t["getInstanceId"] = &trussc::Node::getInstanceId;
        t["getLocalMatrix"] = &trussc::Node::getLocalMatrix;
        t["getModByTypeName"] = &trussc::Node::getModByTypeName;
        t["getModTypeNames"] = &trussc::Node::getModTypeNames;
        t["getMods"] = &trussc::Node::getMods;
        t["getMouseX"] = &trussc::Node::getMouseX;
        t["getMouseY"] = &trussc::Node::getMouseY;
        t["getName"] = &trussc::Node::getName;
        t["getPMouseX"] = &trussc::Node::getPMouseX;
        t["getPMouseY"] = &trussc::Node::getPMouseY;
        t["getParent"] = &trussc::Node::getParent;
        t["getPos"] = &trussc::Node::getPos;
        t["getQuaternion"] = &trussc::Node::getQuaternion;
        t["getRot"] = &trussc::Node::getRot;
        t["getRotDeg"] = &trussc::Node::getRotDeg;
        t["getScale"] = &trussc::Node::getScale;
        t["getScaleX"] = &trussc::Node::getScaleX;
        t["getScaleY"] = &trussc::Node::getScaleY;
        t["getScaleZ"] = &trussc::Node::getScaleZ;
        t["getTypeName"] = &trussc::Node::getTypeName;
        t["getVisible"] = &trussc::Node::getVisible;
        t["getX"] = &trussc::Node::getX;
        t["getY"] = &trussc::Node::getY;
        t["getZ"] = &trussc::Node::getZ;
        t["globalToLocal"] = [](trussc::Node& self, const trussc::Vec3 & global) { return self.globalToLocal(global); };
        t["hasName"] = &trussc::Node::hasName;
        t["insertChild"] = sol::overload([](trussc::Node& self, size_t index, trussc::Node::Ptr child) { return self.insertChild(index, child); }, [](trussc::Node& self, size_t index, trussc::Node::Ptr child, bool keepGlobalPosition) { return self.insertChild(index, child, keepGlobalPosition); });
        t["isActive"] = &trussc::Node::isActive;
        t["isDead"] = &trussc::Node::isDead;
        t["isEventsEnabled"] = &trussc::Node::isEventsEnabled;
        t["isMouseOver"] = &trussc::Node::isMouseOver;
        t["isVisible"] = &trussc::Node::isVisible;
        t["localToGlobal"] = [](trussc::Node& self, const trussc::Vec3 & local) { return self.localToGlobal(local); };
        t["moveToBack"] = &trussc::Node::moveToBack;
        t["moveToFront"] = &trussc::Node::moveToFront;
        t["onChildAdded"] = &trussc::Node::onChildAdded;
        t["onChildRemoved"] = &trussc::Node::onChildRemoved;
        t["removeAllChildren"] = &trussc::Node::removeAllChildren;
        t["removeChild"] = &trussc::Node::removeChild;
        t["setActive"] = &trussc::Node::setActive;
        t["setCameraContext"] = &trussc::Node::setCameraContext;
        t["setEuler"] = sol::overload([](trussc::Node& self, const trussc::Vec3 & euler) { return self.setEuler(euler); }, [](trussc::Node& self, float pitch, float yaw, float roll) { return self.setEuler(pitch, yaw, roll); });
        t["setEulerDeg"] = &trussc::Node::setEulerDeg;
        t["setGlobalPos"] = sol::overload([](trussc::Node& self, const trussc::Vec3 & global) { return self.setGlobalPos(global); }, [](trussc::Node& self, float x, float y) { return self.setGlobalPos(x, y); }, [](trussc::Node& self, float x, float y, float z) { return self.setGlobalPos(x, y, z); });
        t["setIsActive"] = &trussc::Node::setIsActive;
        t["setIsVisible"] = &trussc::Node::setIsVisible;
        t["setName"] = &trussc::Node::setName;
        t["setPos"] = sol::overload([](trussc::Node& self, const trussc::Vec3 & pos) { return self.setPos(pos); }, [](trussc::Node& self, float x, float y) { return self.setPos(x, y); }, [](trussc::Node& self, float x, float y, float z) { return self.setPos(x, y, z); });
        t["setQuaternion"] = &trussc::Node::setQuaternion;
        t["setRot"] = &trussc::Node::setRot;
        t["setRotDeg"] = &trussc::Node::setRotDeg;
        t["setScale"] = sol::overload([](trussc::Node& self, const trussc::Vec3 & s) { return self.setScale(s); }, [](trussc::Node& self, float uniform) { return self.setScale(uniform); }, [](trussc::Node& self, float sx, float sy) { return self.setScale(sx, sy); }, [](trussc::Node& self, float sx, float sy, float sz) { return self.setScale(sx, sy, sz); });
        t["setScaleX"] = &trussc::Node::setScaleX;
        t["setScaleY"] = &trussc::Node::setScaleY;
        t["setScaleZ"] = &trussc::Node::setScaleZ;
        t["setVisible"] = &trussc::Node::setVisible;
        t["setX"] = &trussc::Node::setX;
        t["setY"] = &trussc::Node::setY;
        t["setZ"] = &trussc::Node::setZ;
        t["setup"] = &trussc::Node::setup;
        t["update"] = &trussc::Node::update;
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
    lua->new_usertype<trussc::AudioBackend>("AudioBackend",
        sol::meta_function::equal_to, [](trussc::AudioBackend a, trussc::AudioBackend b){ return a == b; },
        "Default", sol::var(trussc::AudioBackend::Default),
        "Null", sol::var(trussc::AudioBackend::Null),
        "WASAPI", sol::var(trussc::AudioBackend::WASAPI),
        "DirectSound", sol::var(trussc::AudioBackend::DirectSound),
        "WinMM", sol::var(trussc::AudioBackend::WinMM),
        "CoreAudio", sol::var(trussc::AudioBackend::CoreAudio),
        "PulseAudio", sol::var(trussc::AudioBackend::PulseAudio),
        "ALSA", sol::var(trussc::AudioBackend::ALSA),
        "JACK", sol::var(trussc::AudioBackend::JACK),
        "AAudio", sol::var(trussc::AudioBackend::AAudio),
        "OpenSLES", sol::var(trussc::AudioBackend::OpenSLES),
        "WebAudio", sol::var(trussc::AudioBackend::WebAudio));
    lua->new_usertype<trussc::ProfilePhase>("ProfilePhase",
        sol::meta_function::equal_to, [](trussc::ProfilePhase a, trussc::ProfilePhase b){ return a == b; },
        "Setup", sol::var(trussc::ProfilePhase::Setup),
        "Prelude", sol::var(trussc::ProfilePhase::Prelude),
        "Event", sol::var(trussc::ProfilePhase::Event),
        "Update", sol::var(trussc::ProfilePhase::Update),
        "Draw", sol::var(trussc::ProfilePhase::Draw),
        "Submit", sol::var(trussc::ProfilePhase::Submit),
        "Present", sol::var(trussc::ProfilePhase::Present),
        "Idle", sol::var(trussc::ProfilePhase::Idle),
        "Cleanup", sol::var(trussc::ProfilePhase::Cleanup),
        "Count", sol::var(trussc::ProfilePhase::Count));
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
    {
        sol::usertype<trussc::LoadResult> t = lua->new_usertype<trussc::LoadResult>("LoadResult");
        t["error"] = &trussc::LoadResult::error;
        t["message"] = &trussc::LoadResult::message;
        t["ok"] = &trussc::LoadResult::ok;
        t["fail"] = sol::overload([](trussc::LoadError e) { return trussc::LoadResult::fail(e); }, [](trussc::LoadError e, std::string msg) { return trussc::LoadResult::fail(e, msg); });
        t["success"] = &trussc::LoadResult::success;
    }
    lua->new_usertype<trussc::AudioRecordSettings::SampleFormat>("AudioRecordSettingsSampleFormat",
        sol::meta_function::equal_to, [](trussc::AudioRecordSettings::SampleFormat a, trussc::AudioRecordSettings::SampleFormat b){ return a == b; },
        "S16", sol::var(trussc::AudioRecordSettings::SampleFormat::S16),
        "F32", sol::var(trussc::AudioRecordSettings::SampleFormat::F32));
    lua->new_usertype<trussc::KinsokuLevel>("KinsokuLevel",
        sol::meta_function::equal_to, [](trussc::KinsokuLevel a, trussc::KinsokuLevel b){ return a == b; },
        "Off", sol::var(trussc::KinsokuLevel::Off),
        "PunctuationOnly", sol::var(trussc::KinsokuLevel::PunctuationOnly),
        "Standard", sol::var(trussc::KinsokuLevel::Standard));
    lua->new_usertype<trussc::AlphaMode>("AlphaMode",
        sol::meta_function::equal_to, [](trussc::AlphaMode a, trussc::AlphaMode b){ return a == b; },
        "Opaque", sol::var(trussc::AlphaMode::Opaque),
        "Cutout", sol::var(trussc::AlphaMode::Cutout),
        "Blend", sol::var(trussc::AlphaMode::Blend));
    {
        sol::usertype<trussc::TcpServerClient> t = lua->new_usertype<trussc::TcpServerClient>("TcpServerClient");
        t["getHost"] = &trussc::TcpServerClient::getHost;
        t["getId"] = &trussc::TcpServerClient::getId;
        t["getPort"] = &trussc::TcpServerClient::getPort;
    }
    {
        sol::usertype<trussc::TcpConnectEventArgs> t = lua->new_usertype<trussc::TcpConnectEventArgs>("TcpConnectEventArgs");
        t["message"] = &trussc::TcpConnectEventArgs::message;
        t["success"] = &trussc::TcpConnectEventArgs::success;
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
