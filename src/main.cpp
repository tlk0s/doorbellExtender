// ============================================================
// ESP32 + CC1101 Doorbell Extender
// 433 MHz Signal Capture, Repeat & Telegram Notification
// ============================================================

#include <Arduino.h>
#include <WiFi.h>
#include <DNSServer.h>

#include "config.h"
#include "signal_manager.h"
#include "storage_manager.h"
#include "web_ui.h"
#include "telegram_notifier.h"

// ---- Global objects ----
SignalManager signalMgr;
StorageManager storageMgr;
WebUI* webUI = nullptr;
TelegramNotifier telegram;
DNSServer* dnsServer = nullptr;

// ---- WiFi event handler ----
void onWiFiEvent(WiFiEvent_t event) {
    switch (event) {
        case ARDUINO_EVENT_WIFI_AP_START:
            Serial.println("[WiFi-Event] AP started");
            break;
        case ARDUINO_EVENT_WIFI_AP_STOP:
            Serial.println("[WiFi-Event] AP stopped");
            break;
        case ARDUINO_EVENT_WIFI_AP_STACONNECTED:
            Serial.println("[WiFi-Event] Client CONNECTED to AP");
            break;
        case ARDUINO_EVENT_WIFI_AP_STADISCONNECTED:
            Serial.println("[WiFi-Event] Client DISCONNECTED from AP");
            break;
        case ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED:
            Serial.println("[WiFi-Event] Client got IP from AP DHCP");
            break;
        default:
            Serial.printf("[WiFi-Event] event=%d\n", event);
            break;
    }
}

// ---- WiFi setup ----
void startAP() {
    // Exact same sequence as test_wifi_ap.cpp which works
    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_OFF);
    delay(500);

    WiFi.onEvent(onWiFiEvent);
    WiFi.mode(WIFI_AP);
    delay(500);

    bool apOK = WiFi.softAP("DoorbellExtender");
    delay(1000);

    Serial.printf("[WiFi] softAP result: %s\n", apOK ? "OK" : "FAILED");
    Serial.printf("[WiFi] AP IP: %s\n", WiFi.softAPIP().toString().c_str());
    Serial.printf("[WiFi] AP SSID: DoorbellExtender (OPEN - no password)\n");

    // DNS captive portal — redirect all domains to AP IP
    IPAddress apIP = WiFi.softAPIP();
    dnsServer = new DNSServer();
    dnsServer->setErrorReplyCode(DNSReplyCode::NoError);
    dnsServer->start(53, "*", apIP);
    Serial.println("[WiFi] DNS captive portal started");
    Serial.printf("[WiFi] Web UI: http://%s\n", apIP.toString().c_str());
}

void setupWiFi() {
    String ssid, password;

    WiFi.onEvent(onWiFiEvent);

    // Try to load saved credentials first
    if (storageMgr.loadWiFiCredentials(ssid, password)) {
        Serial.printf("[WiFi] Using saved credentials for: %s\n", ssid.c_str());
    } else {
        // Fallback to compiled-in credentials
        ssid = WIFI_SSID;
        password = WIFI_PASSWORD;
        Serial.printf("[WiFi] Using default credentials for: %s\n", ssid.c_str());
    }

    if (ssid.isEmpty() || ssid == "YOUR_WIFI_SSID") {
        Serial.println("[WiFi] No valid WiFi credentials. Starting AP mode...");
        startAP();
        return;
    }

    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), password.c_str());
    Serial.printf("[WiFi] Connecting to %s", ssid.c_str());

    unsigned long startMs = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startMs < WIFI_TIMEOUT_MS) {
        delay(500);
        Serial.print(".");
    }

    if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("\n[WiFi] Connected! IP: %s\n", WiFi.localIP().toString().c_str());
        Serial.printf("[WiFi] Signal: %d dBm\n", WiFi.RSSI());
    } else {
        Serial.println("\n[WiFi] Connection failed! Starting AP mode...");
        startAP();
    }
}

// ---- Telegram setup ----
void setupTelegram() {
    String botToken, chatId;

    if (storageMgr.loadTelegramConfig(botToken, chatId)) {
        telegram.configure(botToken, chatId);
        Serial.println("[Telegram] Configured from saved settings");
    } else if (TELEGRAM_ENABLED &&
               String(TELEGRAM_BOT_TOKEN) != "YOUR_BOT_TOKEN") {
        telegram.configure(TELEGRAM_BOT_TOKEN, TELEGRAM_CHAT_ID);
        Serial.println("[Telegram] Configured from defaults");
    } else {
        Serial.println("[Telegram] Not configured");
    }

    // Send startup notification
    if (telegram.isConfigured() && WiFi.status() == WL_CONNECTED) {
        telegram.sendMessage("🟢 Doorbell Extender started!\\nIP: " + WiFi.localIP().toString());
    }
}

// ============================================================
// SETUP
// ============================================================
void setup() {
    Serial.begin(115200);
    delay(1000);

    Serial.println();
    Serial.println("╔══════════════════════════════════════╗");
    Serial.println("║   ESP32 Doorbell Extender v1.0      ║");
    Serial.println("║   433 MHz CC1101 Signal Repeater    ║");
    Serial.println("╚══════════════════════════════════════╝");
    Serial.println();

    // Initialize storage
    if (!storageMgr.begin()) {
        Serial.println("[FATAL] Storage init failed!");
    }

    // Load saved marked IDs
    std::vector<String> savedIds = storageMgr.loadMarkedIds();
    if (!savedIds.empty()) {
        signalMgr.setMarkedIds(savedIds);
        Serial.printf("[Init] Restored %d marked IDs from storage\n", savedIds.size());
        for (const auto& id : savedIds) {
            Serial.printf("  - %s\n", id.c_str());
        }
    }

    // LED indicator
    if (LED_ENABLED && LED_PIN >= 0) {
        pinMode(LED_PIN, OUTPUT);
        digitalWrite(LED_PIN, LOW);
    }

    // ---- WiFi + Web FIRST (before CC1101 ISR starts) ----
    setupWiFi();
    setupTelegram();

    webUI = new WebUI(signalMgr, storageMgr);
    webUI->begin();

    // Verify WiFi is serving before starting CC1101
    Serial.println();
    if (WiFi.getMode() & WIFI_AP) {
        Serial.println("[Ready] Web UI available at: http://" + WiFi.softAPIP().toString());
    } else {
        Serial.println("[Ready] Web UI available at: http://" + WiFi.localIP().toString());
    }

    // ---- CC1101 LAST (ISR will start firing after this) ----
    if (!signalMgr.begin()) {
        Serial.println("[FATAL] CC1101 init failed! Check wiring:");
        Serial.printf("  CS=%d, GDO0=%d, SCK=%d, MISO=%d, MOSI=%d\n",
                       CC1101_CS_PIN, CC1101_GDO0_PIN,
                       CC1101_SCK_PIN, CC1101_MISO_PIN, CC1101_MOSI_PIN);
    }

    signalMgr.startListening();

    Serial.println("[Ready] Listening for 433 MHz signals...");
    Serial.println("[Ready] Marked signals will be automatically retransmitted");
    Serial.println();
}

// ISR counters from signal_manager.cpp
extern volatile unsigned long isrEdgeCount;
extern volatile unsigned long isrAcceptCount;

// ============================================================
// LOOP
// ============================================================
static unsigned long lastAPStatusLog = 0;
static unsigned long lastSignalCheck = 0;

void loop() {
    // 1. Handle DNS (captive portal in AP mode) — do this FIRST
    if (dnsServer) {
        dnsServer->processNextRequest();
    }

    // 2. Handle web server — high priority
    if (webUI) {
        webUI->handleClient();
    }

    // 3. Yield to WiFi stack
    yield();

    // 4. Check for 433 MHz signals — rate limited to avoid starving WiFi
    if (millis() - lastSignalCheck >= 10) {
        lastSignalCheck = millis();
        signalMgr.checkForSignal();
    }

    // 5. If ANY signal was received, retransmit it
    if (signalMgr.hasRecentSignal()) {
        String sigId = signalMgr.getRecentSignalId();
        Serial.printf("[!] Signal received: %s — retransmitting...\n", sigId.c_str());

        // Repeat the signal
        signalMgr.transmitSignal(sigId);

        // Send Telegram notification with full signal details
        if (telegram.isConfigured()) {
            const CapturedSignal* sig = signalMgr.getSignalById(sigId);
            if (sig) {
                // Compute pulse stats
                int minP = 0, maxP = 0, avgP = 0, durMs = 0;
                if (!sig->rawPulses.empty()) {
                    minP = sig->rawPulses[0];
                    maxP = sig->rawPulses[0];
                    long total = 0;
                    for (size_t i = 0; i < sig->rawPulses.size(); i++) {
                        if (sig->rawPulses[i] < minP) minP = sig->rawPulses[i];
                        if (sig->rawPulses[i] > maxP) maxP = sig->rawPulses[i];
                        total += sig->rawPulses[i];
                    }
                    avgP = (int)(total / sig->rawPulses.size());
                    durMs = (int)(total / 1000);
                }

                SignalInfo info;
                info.id = sig->id;
                info.binaryCode = sig->binaryCode;
                info.protocol = sig->protocol;
                info.codeBits = sig->codeBits;
                info.rssi = sig->rssi;
                info.pulseCount = sig->rawPulses.size();
                info.durationMs = durMs;
                info.pulseMin = minP;
                info.pulseMax = maxP;
                info.pulseAvg = avgP;
                info.shortPulse = sig->shortPulse;
                info.longPulse = sig->longPulse;
                info.syncPulse = sig->syncPulse;
                info.marked = signalMgr.isMarkedForRepeating(sigId);
                info.rawPulses = sig->rawPulses;
                telegram.sendSignalAlert(info);
            }
        }

        // LED flash
        if (LED_ENABLED && LED_PIN >= 0) {
            for (int i = 0; i < 3; i++) {
                digitalWrite(LED_PIN, HIGH);
                delay(100);
                digitalWrite(LED_PIN, LOW);
                delay(100);
            }
        }

        signalMgr.clearRecentSignal();
    }

    // 6. Periodic status log (every 30s)
    if (millis() - lastAPStatusLog > 30000) {
        lastAPStatusLog = millis();
        Serial.println("────────── STATUS ──────────");
        Serial.printf("  Uptime: %lus  |  Heap: %u bytes\n", millis() / 1000, ESP.getFreeHeap());
        Serial.printf("  ISR edges: %lu  |  ISR accepted: %lu\n", isrEdgeCount, isrAcceptCount);
        Serial.printf("  Signals stored: %d  |  Marked: %d\n",
                       (int)signalMgr.getCapturedSignals().size(),
                       (int)signalMgr.getMarkedIds().size());
        if (dnsServer) {
            Serial.printf("  AP clients: %d\n", WiFi.softAPgetStationNum());
        }
        Serial.println("────────────────────────────");
    }

    // 7. Brief yield
    delay(1);
}






