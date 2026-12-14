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
void tcxLuaGenShard_13(const std::shared_ptr<sol::state>& lua) {
    {
        sol::usertype<trussc::CameraNode> t = lua->new_usertype<trussc::CameraNode>("CameraNode");
        t["localMatrixChanged"] = tcx_lua_detail::eventProperty<trussc::CameraNode>(&trussc::CameraNode::localMatrixChanged);
        t["addChild"] = sol::overload([](trussc::CameraNode& self, trussc::CameraNode::Ptr child) { return self.addChild(child); }, [](trussc::CameraNode& self, trussc::CameraNode::Ptr child, bool keepGlobalPosition) { return self.addChild(child, keepGlobalPosition); });
        t["callAfter"] = &trussc::CameraNode::callAfter;
        t["callEvery"] = &trussc::CameraNode::callEvery;
        t["callEveryCatchUp"] = &trussc::CameraNode::callEveryCatchUp;
        t["cancelAllTimers"] = &trussc::CameraNode::cancelAllTimers;
        t["cancelTimer"] = &trussc::CameraNode::cancelTimer;
        t["cleanup"] = &trussc::CameraNode::cleanup;
        t["destroy"] = &trussc::CameraNode::destroy;
        t["disableClear"] = &trussc::CameraNode::disableClear;
        t["disableEvents"] = &trussc::CameraNode::disableEvents;
        t["draw"] = &trussc::CameraNode::draw;
        t["enableClear"] = &trussc::CameraNode::enableClear;
        t["enableEvents"] = &trussc::CameraNode::enableEvents;
        t["findByInstanceId"] = &trussc::CameraNode::findByInstanceId;
        t["findHitNode"] = &trussc::CameraNode::findHitNode;
        t["findHitNodeFromScreen"] = &trussc::CameraNode::findHitNodeFromScreen;
        t["getActive"] = &trussc::CameraNode::getActive;
        t["getCameraContext"] = &trussc::CameraNode::getCameraContext;
        t["getChildCount"] = &trussc::CameraNode::getChildCount;
        t["getChildIndex"] = &trussc::CameraNode::getChildIndex;
        t["getChildren"] = &trussc::CameraNode::getChildren;
        t["getDisplayName"] = &trussc::CameraNode::getDisplayName;
        t["getEuler"] = &trussc::CameraNode::getEuler;
        t["getEulerDeg"] = &trussc::CameraNode::getEulerDeg;
        t["getGlobalMatrix"] = &trussc::CameraNode::getGlobalMatrix;
        t["getGlobalMatrixInverse"] = &trussc::CameraNode::getGlobalMatrixInverse;
        t["getGlobalPos"] = &trussc::CameraNode::getGlobalPos;
        t["getInstanceId"] = &trussc::CameraNode::getInstanceId;
        t["getLocalMatrix"] = &trussc::CameraNode::getLocalMatrix;
        t["getModByTypeName"] = &trussc::CameraNode::getModByTypeName;
        t["getModTypeNames"] = &trussc::CameraNode::getModTypeNames;
        t["getMods"] = &trussc::CameraNode::getMods;
        t["getMouseX"] = &trussc::CameraNode::getMouseX;
        t["getMouseY"] = &trussc::CameraNode::getMouseY;
        t["getName"] = &trussc::CameraNode::getName;
        t["getPMouseX"] = &trussc::CameraNode::getPMouseX;
        t["getPMouseY"] = &trussc::CameraNode::getPMouseY;
        t["getParent"] = &trussc::CameraNode::getParent;
        t["getPos"] = &trussc::CameraNode::getPos;
        t["getQuaternion"] = &trussc::CameraNode::getQuaternion;
        t["getRot"] = &trussc::CameraNode::getRot;
        t["getRotDeg"] = &trussc::CameraNode::getRotDeg;
        t["getScale"] = &trussc::CameraNode::getScale;
        t["getScaleX"] = &trussc::CameraNode::getScaleX;
        t["getScaleY"] = &trussc::CameraNode::getScaleY;
        t["getScaleZ"] = &trussc::CameraNode::getScaleZ;
        t["getTypeName"] = &trussc::CameraNode::getTypeName;
        t["getVisible"] = &trussc::CameraNode::getVisible;
        t["getX"] = &trussc::CameraNode::getX;
        t["getY"] = &trussc::CameraNode::getY;
        t["getZ"] = &trussc::CameraNode::getZ;
        t["globalToLocal"] = [](trussc::CameraNode& self, const trussc::Vec3 & global) { return self.globalToLocal(global); };
        t["hasName"] = &trussc::CameraNode::hasName;
        t["insertChild"] = sol::overload([](trussc::CameraNode& self, size_t index, trussc::CameraNode::Ptr child) { return self.insertChild(index, child); }, [](trussc::CameraNode& self, size_t index, trussc::CameraNode::Ptr child, bool keepGlobalPosition) { return self.insertChild(index, child, keepGlobalPosition); });
        t["isActive"] = &trussc::CameraNode::isActive;
        t["isDead"] = &trussc::CameraNode::isDead;
        t["isEventsEnabled"] = &trussc::CameraNode::isEventsEnabled;
        t["isMouseOver"] = &trussc::CameraNode::isMouseOver;
        t["isVisible"] = &trussc::CameraNode::isVisible;
        t["localToGlobal"] = [](trussc::CameraNode& self, const trussc::Vec3 & local) { return self.localToGlobal(local); };
        t["moveToBack"] = &trussc::CameraNode::moveToBack;
        t["moveToFront"] = &trussc::CameraNode::moveToFront;
        t["onChildAdded"] = &trussc::CameraNode::onChildAdded;
        t["onChildRemoved"] = &trussc::CameraNode::onChildRemoved;
        t["removeAllChildren"] = &trussc::CameraNode::removeAllChildren;
        t["removeChild"] = &trussc::CameraNode::removeChild;
        t["resetFbo"] = &trussc::CameraNode::resetFbo;
        t["setActive"] = &trussc::CameraNode::setActive;
        t["setCameraContext"] = &trussc::CameraNode::setCameraContext;
        t["setClearColor"] = &trussc::CameraNode::setClearColor;
        t["setEuler"] = sol::overload([](trussc::CameraNode& self, const trussc::Vec3 & euler) { return self.setEuler(euler); }, [](trussc::CameraNode& self, float pitch, float yaw, float roll) { return self.setEuler(pitch, yaw, roll); });
        t["setEulerDeg"] = &trussc::CameraNode::setEulerDeg;
        t["setFarClip"] = &trussc::CameraNode::setFarClip;
        t["setFbo"] = &trussc::CameraNode::setFbo;
        t["setFov"] = &trussc::CameraNode::setFov;
        t["setFovDeg"] = &trussc::CameraNode::setFovDeg;
        t["setGlobalPos"] = sol::overload([](trussc::CameraNode& self, const trussc::Vec3 & global) { return self.setGlobalPos(global); }, [](trussc::CameraNode& self, float x, float y) { return self.setGlobalPos(x, y); }, [](trussc::CameraNode& self, float x, float y, float z) { return self.setGlobalPos(x, y, z); });
        t["setIsActive"] = &trussc::CameraNode::setIsActive;
        t["setIsVisible"] = &trussc::CameraNode::setIsVisible;
        t["setMatrices"] = &trussc::CameraNode::setMatrices;
        t["setName"] = &trussc::CameraNode::setName;
        t["setNearClip"] = &trussc::CameraNode::setNearClip;
        t["setOrtho"] = &trussc::CameraNode::setOrtho;
        t["setPerspective"] = &trussc::CameraNode::setPerspective;
        t["setPos"] = sol::overload([](trussc::CameraNode& self, const trussc::Vec3 & pos) { return self.setPos(pos); }, [](trussc::CameraNode& self, float x, float y) { return self.setPos(x, y); }, [](trussc::CameraNode& self, float x, float y, float z) { return self.setPos(x, y, z); });
        t["setQuaternion"] = &trussc::CameraNode::setQuaternion;
        t["setRot"] = &trussc::CameraNode::setRot;
        t["setRotDeg"] = &trussc::CameraNode::setRotDeg;
        t["setScale"] = sol::overload([](trussc::CameraNode& self, const trussc::Vec3 & s) { return self.setScale(s); }, [](trussc::CameraNode& self, float uniform) { return self.setScale(uniform); }, [](trussc::CameraNode& self, float sx, float sy) { return self.setScale(sx, sy); }, [](trussc::CameraNode& self, float sx, float sy, float sz) { return self.setScale(sx, sy, sz); });
        t["setScaleX"] = &trussc::CameraNode::setScaleX;
        t["setScaleY"] = &trussc::CameraNode::setScaleY;
        t["setScaleZ"] = &trussc::CameraNode::setScaleZ;
        t["setViewport"] = &trussc::CameraNode::setViewport;
        t["setVisible"] = &trussc::CameraNode::setVisible;
        t["setX"] = &trussc::CameraNode::setX;
        t["setY"] = &trussc::CameraNode::setY;
        t["setZ"] = &trussc::CameraNode::setZ;
        t["setup"] = &trussc::CameraNode::setup;
        t["update"] = &trussc::CameraNode::update;
        t["useNodePose"] = &trussc::CameraNode::useNodePose;
    }
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
    {
        auto constructors = tcxLuaConstructors<trussc::Serial
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
            , trussc::Serial()
#endif
        >();
        sol::usertype<trussc::Serial> t = lua->new_usertype<trussc::Serial>("Serial", constructors, sol::call_constructor, constructors);
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["onDisconnect"] = tcx_lua_detail::eventProperty<trussc::Serial>(&trussc::Serial::onDisconnect);
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["available"] = &trussc::Serial::available;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["close"] = &trussc::Serial::close;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["drain"] = &trussc::Serial::drain;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["flush"] = &trussc::Serial::flush;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["flushInput"] = &trussc::Serial::flushInput;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["flushOutput"] = &trussc::Serial::flushOutput;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["getDeviceList"] = &trussc::Serial::getDeviceList;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["getDevicePath"] = &trussc::Serial::getDevicePath;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["getDroppedByteCount"] = &trussc::Serial::getDroppedByteCount;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["isConnected"] = &trussc::Serial::isConnected;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["isInitialized"] = &trussc::Serial::isInitialized;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["readByte"] = &trussc::Serial::readByte;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["setup"] = sol::overload([](trussc::Serial& self, const std::string & portName, int baudRate) { return self.setup(portName, baudRate); }, [](trussc::Serial& self) { return self.setup(); }, [](trussc::Serial& self, int deviceIndex, int baudRate) { return self.setup(deviceIndex, baudRate); });
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["writeByte"] = &trussc::Serial::writeByte;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["writeBytes"] = [](trussc::Serial& self, const std::string & buffer) { return self.writeBytes(buffer); };
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["listDevices"] = &trussc::Serial::listDevices;
#endif
#if (defined(__APPLE__) && (!defined(TARGET_OS_IPHONE) || !TARGET_OS_IPHONE)) || defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__ANDROID__)
        t["printDevices"] = &trussc::Serial::printDevices;
#endif
    }
#endif
    lua->new_usertype<trussc::Cursor>("Cursor",
        sol::meta_function::equal_to, [](trussc::Cursor a, trussc::Cursor b){ return a == b; },
        "Default", sol::var(trussc::Cursor::Default),
        "Arrow", sol::var(trussc::Cursor::Arrow),
        "IBeam", sol::var(trussc::Cursor::IBeam),
        "Crosshair", sol::var(trussc::Cursor::Crosshair),
        "Hand", sol::var(trussc::Cursor::Hand),
        "ResizeEW", sol::var(trussc::Cursor::ResizeEW),
        "ResizeNS", sol::var(trussc::Cursor::ResizeNS),
        "ResizeNWSE", sol::var(trussc::Cursor::ResizeNWSE),
        "ResizeNESW", sol::var(trussc::Cursor::ResizeNESW),
        "ResizeAll", sol::var(trussc::Cursor::ResizeAll),
        "NotAllowed", sol::var(trussc::Cursor::NotAllowed),
        "Custom0", sol::var(trussc::Cursor::Custom0),
        "Custom1", sol::var(trussc::Cursor::Custom1),
        "Custom2", sol::var(trussc::Cursor::Custom2),
        "Custom3", sol::var(trussc::Cursor::Custom3),
        "Custom4", sol::var(trussc::Cursor::Custom4),
        "Custom5", sol::var(trussc::Cursor::Custom5),
        "Custom6", sol::var(trussc::Cursor::Custom6),
        "Custom7", sol::var(trussc::Cursor::Custom7),
        "Custom8", sol::var(trussc::Cursor::Custom8),
        "Custom9", sol::var(trussc::Cursor::Custom9),
        "Custom10", sol::var(trussc::Cursor::Custom10),
        "Custom11", sol::var(trussc::Cursor::Custom11),
        "Custom12", sol::var(trussc::Cursor::Custom12),
        "Custom13", sol::var(trussc::Cursor::Custom13),
        "Custom14", sol::var(trussc::Cursor::Custom14),
        "Custom15", sol::var(trussc::Cursor::Custom15));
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
        sol::usertype<trussc::RuntimeEvents> t = lua->new_usertype<trussc::RuntimeEvents>("RuntimeEvents");
        t["appearanceChanged"] = tcx_lua_detail::eventProperty<trussc::RuntimeEvents>(&trussc::RuntimeEvents::appearanceChanged);
        t["console"] = tcx_lua_detail::eventProperty<trussc::RuntimeEvents>(&trussc::RuntimeEvents::console);
        t["deviceLost"] = tcx_lua_detail::eventProperty<trussc::RuntimeEvents>(&trussc::RuntimeEvents::deviceLost);
        t["exitRequested"] = tcx_lua_detail::eventProperty<trussc::RuntimeEvents>(&trussc::RuntimeEvents::exitRequested);
        t["filesOpened"] = tcx_lua_detail::eventProperty<trussc::RuntimeEvents>(&trussc::RuntimeEvents::filesOpened);
        t["hotReloadUnload"] = tcx_lua_detail::eventProperty<trussc::RuntimeEvents>(&trussc::RuntimeEvents::hotReloadUnload);
    }
    {
        sol::usertype<trussc::AudioDeviceChangedArgs> t = lua->new_usertype<trussc::AudioDeviceChangedArgs>("AudioDeviceChangedArgs");
        t["bufferSize"] = &trussc::AudioDeviceChangedArgs::bufferSize;
        t["channels"] = &trussc::AudioDeviceChangedArgs::channels;
        t["deviceName"] = &trussc::AudioDeviceChangedArgs::deviceName;
        t["isDefaultDevice"] = &trussc::AudioDeviceChangedArgs::isDefaultDevice;
        t["maxPolyphony"] = &trussc::AudioDeviceChangedArgs::maxPolyphony;
        t["sampleRate"] = &trussc::AudioDeviceChangedArgs::sampleRate;
    }
    {
        sol::usertype<trussc::SaveResult> t = lua->new_usertype<trussc::SaveResult>("SaveResult");
        t["error"] = &trussc::SaveResult::error;
        t["message"] = &trussc::SaveResult::message;
        t["ok"] = &trussc::SaveResult::ok;
        t["fail"] = sol::overload([](trussc::SaveError error) { return trussc::SaveResult::fail(error); }, [](trussc::SaveError error, std::string message) { return trussc::SaveResult::fail(error, message); });
        t["success"] = &trussc::SaveResult::success;
    }
    lua->new_usertype<trussc::ThermalState>("ThermalState",
        sol::meta_function::equal_to, [](trussc::ThermalState a, trussc::ThermalState b){ return a == b; },
        "Nominal", sol::var(trussc::ThermalState::Nominal),
        "Fair", sol::var(trussc::ThermalState::Fair),
        "Serious", sol::var(trussc::ThermalState::Serious),
        "Critical", sol::var(trussc::ThermalState::Critical));
    {
        sol::usertype<trussc::AudioOutBuffer> t = lua->new_usertype<trussc::AudioOutBuffer>("AudioOutBuffer");
        t["channels"] = &trussc::AudioOutBuffer::channels;
        t["frameCount"] = &trussc::AudioOutBuffer::frameCount;
        t["framePosition"] = &trussc::AudioOutBuffer::framePosition;
        t["sampleRate"] = &trussc::AudioOutBuffer::sampleRate;
    }
    lua->new_usertype<trussc::StrokeCap>("StrokeCap",
        sol::meta_function::equal_to, [](trussc::StrokeCap a, trussc::StrokeCap b){ return a == b; },
        "Butt", sol::var(trussc::StrokeCap::Butt),
        "Round", sol::var(trussc::StrokeCap::Round),
        "Square", sol::var(trussc::StrokeCap::Square));
    {
        sol::usertype<trussc::ImeCompositionEventArgs::Range> t = lua->new_usertype<trussc::ImeCompositionEventArgs::Range>("ImeCompositionEventArgsRange");
        t["end"] = &trussc::ImeCompositionEventArgs::Range::end;
        t["start"] = &trussc::ImeCompositionEventArgs::Range::start;
    }
    {
        sol::usertype<trussc::DeviceLostEventArgs> t = lua->new_usertype<trussc::DeviceLostEventArgs>("DeviceLostEventArgs");
        t["cancel"] = &trussc::DeviceLostEventArgs::cancel;
        t["reason"] = &trussc::DeviceLostEventArgs::reason;
    }
    {
        sol::usertype<trussc::FilesOpenedEventArgs> t = lua->new_usertype<trussc::FilesOpenedEventArgs>("FilesOpenedEventArgs");
        t["files"] = &trussc::FilesOpenedEventArgs::files;
    }
    {
        sol::usertype<trussc::Mod> t = lua->new_usertype<trussc::Mod>("Mod");
        t["getOwner"] = [](trussc::Mod& self) { return self.getOwner(); };
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
