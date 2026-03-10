#pragma once

#include <Arduino.h>
#include <WebServer.h>
#include "signal_manager.h"
#include "storage_manager.h"

class WebUI {
public:
    WebUI(SignalManager& signalMgr, StorageManager& storageMgr);

    // Start web server
    void begin();

    // Handle client requests (call in loop)
    void handleClient();

private:
    WebServer _server;
    SignalManager& _signalMgr;
    StorageManager& _storageMgr;

    // Route handlers
    void handleRoot();
    void handleGetSignals();
    void handleMarkSignal();
    void handleUnmarkSignal();
    void handleClearSignals();
    void handleGetStatus();
    void handleSetConfig();
    void handleGetConfig();
    void handleNotFound();

    // Generate HTML page
    String getHtmlPage();
};

