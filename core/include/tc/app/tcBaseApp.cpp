#include <TrussC.h>

// Cold App lifecycle and audio-listener registration. Notification stays inline.
namespace trussc {
App::App() {
    internal::requireAppConstruction(this);
    // The audio hooks are not subscribed here: the audio thread could
    // then call audioOut() before setup() has prepared its state, even
    // before the derived constructor has finished. They are subscribed
    // right after the first setup() returns (onSetupDone()), so an App
    // that is never run gets no audio callbacks (#426).

    // Not registered as a window's scene-graph root here: the root is
    // held weakly (getRootNode()), and weak_from_this() is empty until
    // the constructor returns. Whoever creates the App through a
    // shared_ptr registers it: Window attachment for windowed Apps
    // (runApp, hot reload and secondary windows), runHeadlessApp for
    // the headless root.
}

App::~App() { internal::retireAppOwner(constructorTicket_.owner); }

void App::onSetupDone() {
    // Only a Window's root can end synchronously here. A descendant's
    // setup must return through the live tree before the outer turn ends it.
    if (getRootNode() == this && internal::processPendingQuit()) return;
    internal::attachAppAudio(*this);
    // The main App's setup() has now made its code grant (windowed or
    // headless: both runners register this root before setup). Secondary apps
    // and hot reload guests must not repeat process startup.
    internal::AppOwnerScope process({});
    mcp::internal::initializeMcp();
    internal::finishFilesOpenedSetup(*this);
}

void App::onCleanupStart() {
    Node::onCleanupStart();
    internal::detachAppAudio(*this);
}

void App::onSetupStart() { internal::resolveDataPathRootOnce(); }

void internal::attachAppAudio(App& app) {
    if (app.cleanupCalled_) return;
    if (app.constructorTicket_.hasAppAudioOverride && !AudioEngine::getInstance().isInitialized()) {
        logWarning("App") << "audioOut()/audioIn() override detected, but AudioEngine is not initialized "
            "after setup(). Call AudioEngine::getInstance().init() in setup(); "
            "calling init() later (for example after choosing a device) is also fine. "
            "This warning is emitted once per App at startup.";
    }
    if (!app.audioOutListener_.isConnected()) {
        app.audioOutListener_ = AudioEngine::getInstance().audioOut.listen(
            [&app](AudioOutBuffer& b) { app.audioOut(b); }, appAudioPriority);
    }
    if (!app.audioInListener_.isConnected()) {
        app.audioInListener_ = AudioEngine::getInstance().audioIn.listen(
            [&app](AudioInBuffer& b) { app.audioIn(b); }, appAudioPriority);
    }
}

void internal::detachAppAudio(App& app) {
    app.cleanupCalled_ = true;
    app.audioOutListener_.disconnect();
    app.audioInListener_.disconnect();
    waitForAudioCallbacksNoTimeout();
}
}
