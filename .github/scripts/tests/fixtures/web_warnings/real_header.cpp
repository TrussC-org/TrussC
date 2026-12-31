#include "TrussC.h"
#include "tcxOsc.h"
inline void appHeaderHelper() { tc::getSystemVolume(); }
void app(tc::Fbo& fbo, tc::Pixels& pixels) {
    tcx::osc::Sender sender;
    tcx::osc::Receiver receiver;
    fbo.readPixels(pixels);
}
