#pragma once

#include <TrussC.h>
#include <mutex>
#include "tcxTls.h"
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void update() override;
    void draw() override;
    void keyPressed(int key) override;
    void cleanup() override;

private:
    tcx::tls::Client client;

    // Event listeners
    EventListener connectListener;
    EventListener receiveListener;
    EventListener disconnectListener;
    EventListener errorListener;

    // Send log (left side)
    std::vector<std::string> sentMessages;
    std::mutex sentMutex;

    // Receive log (right side)
    std::vector<std::string> receivedMessages;
    std::mutex receivedMutex;

    // State
    bool isConnected = false;
    std::string statusMessage = "Press C to connect to httpbin.org";

    void addSent(const std::string& msg);
    void addReceived(const std::string& msg);
    void sendHttpRequest();
};
