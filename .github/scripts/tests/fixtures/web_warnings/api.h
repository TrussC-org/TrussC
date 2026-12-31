#pragma once
#include "tc/utils/tcAnnotations.h"

TC_PLATFORMS("macos, windows, linux") void desktopFunction();
TC_PLATFORMS("webgl2") void wholeToken();
TC_PLATFORMS(" web , linux ") void webFunction();
TC_PLATFORMS("linux", "use WebSocket") void hintedFunction();
struct TC_PLATFORMS("linux") NativeType {
    TC_PLATFORMS("linux") NativeType();
    TC_PLATFORMS("linux") void member();
    TC_PLATFORMS("linux") virtual void baseCall();
    TC_PLATFORMS("linux") int field;
};
struct Derived : NativeType {
    TC_PLATFORMS("linux") void baseCall() override;
};
enum class TC_PLATFORMS("linux") MetadataEnum { Value };
TC_PLATFORMS("web") TC_BACKENDS("webgl2, opengl", "use asynchronous readback") void backendFunction();
TC_PLATFORMS("web") TC_BACKENDS("webgpu") void gpuFunction();
// Stand-in for an annotated external addon API, not a new framework annotation.
TC_PLATFORMS("linux") void addonFunction();
