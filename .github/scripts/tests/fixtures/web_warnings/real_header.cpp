#include "TrussC.h"
#include "tcxOsc.h"
inline void appHeaderHelper() { tc::getSystemVolume(); }
void app(tc::Fbo& fbo, tc::Pixels& pixels) {
    tcx::osc::Sender sender;
    tcx::osc::Receiver receiver;
    fbo.readPixels(pixels);
}

class Worker : public tc::Thread {
public:
    Worker() : tc::Thread() {}
    explicit Worker(const std::string& name) : tc::Thread(name) {}
protected:
    void threadedFunction() override {}
};
void correctedApis(tc::Node& node, tc::Fbo& fbo, tc::Image& image, tc::Sound& sound) {
    tc::saveDialogAsync("", "", {}, {}, [](const tc::FileDialogResult&) {});
    tc::saveDialogAsync("", "", {}, {}, {"txt"}, [](const tc::FileDialogResult&) {});
    fbo.copyTo(image);
    fbo.save("x.png");
    const auto once = node.callAfterAsync(1, [] {});
    node.callEveryAsync(1, [] {});
    node.cancelAsyncTimer(once);
    sound.loadStream("x.wav");
}
