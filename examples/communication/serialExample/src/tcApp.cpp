// =============================================================================
// serialExample - View serial port connection status and sent and received text.
//
// Lists local ports and reconnects after disconnection. A serial device is
// needed to exchange data; select its path and baud rate in the app.
// =============================================================================

#include "tcApp.h"
#include "TrussC.h"

// =============================================================================
// setup - Initialization
// =============================================================================
void tcApp::setup() {
    setFps(VSYNC);

    // Print available devices to the log, and grab the list to connect with.
    serial.printDevices();
    deviceList = serial.listDevices();

    // Set target device path (e.g., Arduino)
    // serialDevicePath = "/dev/tty.usbserial-A10172HG";

    int baud = 9600;

    // Connect to specified device if available, otherwise connect to first device
    if (!serialDevicePath.empty()) {
        serial.setup(serialDevicePath, baud);
    } else if (!deviceList.empty()) {
        serial.setup(0, baud);
    }

    timeLastTryConnect = getElapsedTime();
    readTime = 0;
}

// =============================================================================
// update - Update Processing
// =============================================================================
void tcApp::update() {
    // isConnected() also turns false when the device is unplugged: the
    // read/write calls below notice it and close the port (serial.onDisconnect
    // fires once then), and the else branch reconnects once the device is back.
    if (serial.isConnected()) {
        // Send message
        if (bSendSerialMessage && !messageToSend.empty()) {
            serial.writeBytes(messageToSend);
            messageToSend.clear();
            bSendSerialMessage = false;
        }

        // Receive data
        int numBytesToRead = serial.available();
        if (numBytesToRead > 512) {
            numBytesToRead = 512;
        }

        std::string buffer;
        int numBytesRead = 0;
        if (numBytesToRead > 0) {
            // -1: the device was lost and the port is closed now
            numBytesRead = serial.readBytes(buffer, numBytesToRead);
        }

        if (numBytesRead > 0) {
            // Process received data (split by newline, otherwise add to buffer)
            for (char c : buffer) {
                if (c == '\n' || c == '\r') {
                    if (!serialReadBuffer.empty()) {
                        receivedMessages.push_back(serialReadBuffer);
                        serialReadBuffer.clear();
                    }
                } else {
                    serialReadBuffer += c;
                }
            }

            // Display data even without newline (for Arduino sending without newlines)
            if (!serialReadBuffer.empty() && serialReadBuffer.length() >= 3) {
                receivedMessages.push_back(serialReadBuffer);
                serialReadBuffer.clear();
            }

            readTime = getElapsedTime();
        }
    } else {
        // Not connected (never was, or the device was lost): retry every 10
        // seconds. Reconnecting re-asserts DTR, which resets auto-reset
        // boards such as most Arduinos.
        float now = getElapsedTime();
        if (now - timeLastTryConnect > 10.0f) {
            timeLastTryConnect = now;

            if (!serial.getDevicePath().empty()) {
                // It was connected once: reopen the same port with the same
                // baud rate. Same as `if (!serial.isConnected() && timer) serial.setup();`
                logNotice("tcApp") << "Attempting to reconnect to " << serial.getDevicePath();
                serial.setup();
            } else {
                // Never connected (no device at startup): look for one
                int baud = 9600;
                deviceList = serial.listDevices();
                if (!serialDevicePath.empty()) {
                    logNotice("tcApp") << "Attempting to connect to serial device: " << serialDevicePath;
                    serial.setup(serialDevicePath, baud);
                } else if (!deviceList.empty()) {
                    logNotice("tcApp") << "Attempting to connect to serial device: 0";
                    serial.setup(0, baud);
                }
            }
        }
    }

    // Remove old messages (keep max 10)
    while (receivedMessages.size() > 10) {
        receivedMessages.erase(receivedMessages.begin());
    }
}

// =============================================================================
// draw - Drawing
// =============================================================================
void tcApp::draw() {
    clear(1.0f);
    setColor(0.16f);

    // Connection status
    std::string connStr = "Serial connected: ";
    connStr += serial.isConnected() ? "true" : "false";
    if (serial.isConnected()) {
        connStr += " (" + serial.getDevicePath() + ")";
    }
    drawBitmapString(connStr, 50, 40);

    // Device list
    std::string deviceStr = "Devices:\n";
    for (const auto& dev : deviceList) {
        deviceStr += std::to_string(dev.getDeviceID()) + ": " + dev.getDevicePath() + "\n";
    }
    drawBitmapString(deviceStr, 50, 60);

    // Message to send
    std::string msgStr = "Type to send message (or click/tap to send \"hello\")\n";
    if (!messageToSend.empty()) {
        msgStr += messageToSend;
    }
    drawBitmapString(msgStr, 50, 400, 2.0f);

    // Received messages
    float posY = 60;
    drawBitmapString("Received messages", 550, posY, 2.0f);
    posY += 42;

    for (int i = (int)receivedMessages.size() - 1; i >= 0; i--) {
        // Highlight latest message
        if (i == (int)receivedMessages.size() - 1 && (getElapsedTime() - readTime) < 0.5f) {
            setColor(0.16f);
        } else {
            setColor(0.47f);
        }
        drawBitmapString(receivedMessages[i], 550, posY, 2.0f);
        posY += 42;
    }
}

// =============================================================================
// mousePressed - click/tap sends a test message
// (mainly for Android and other targets without a hardware keyboard)
// =============================================================================
void tcApp::mousePressed(const MouseEventArgs&) {
    messageToSend = "hello";
    bSendSerialMessage = true;
}

// =============================================================================
// keyPressed - Key Input
// =============================================================================
void tcApp::keyPressed(int key) {
    // Enter: Send message
    if (key == KEY_ENTER) {
        if (!messageToSend.empty()) {
            bSendSerialMessage = true;
        }
    }
    // Backspace/Delete: Delete one character
    else if (key == KEY_BACKSPACE || key == KEY_DELETE || key == 27) {
        if (!messageToSend.empty()) {
            messageToSend.pop_back();
        }
    }
    // Escape: Clear message
    else if (key == KEY_ESCAPE) {
        messageToSend.clear();
    }
    // Regular characters (sokol_app key codes are same as uppercase ASCII, so convert to lowercase)
    else if (key >= 32 && key < 127) {
        char c = static_cast<char>(key);
        // Convert A-Z (65-90) to lowercase
        if (c >= 'A' && c <= 'Z') {
            c = c + 32;  // 'a' - 'A' = 32
        }
        messageToSend += c;
    }
}
