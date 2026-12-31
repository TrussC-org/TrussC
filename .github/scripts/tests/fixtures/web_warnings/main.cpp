#include "helper.h"
void app(NativeType* base) {
    desktopFunction();
    wholeToken();
    webFunction();
    hintedFunction(); // warning: this source comment is not a diagnostic
    NativeType native;
    native.member();
    base->baseCall();
    backendFunction();
    gpuFunction();
    libraryHelper();
    addonHelper();
    addonFunction();
}
