#include "telegram_notifier.h"

TelegramNotifier::TelegramNotifier()
    : _botToken("")
    , _chatId("")
    , _lastSendTime(0) {
}

void TelegramNotifier::configure(const String& botToken, const String& chatId) {
    _botToken = botToken;
    _chatId = chatId;
    Serial.printf("[Telegram] Configured with chat ID: %s\n", chatId.c_str());
}

bool TelegramNotifier::isConfigured() const {
    return !_botToken.isEmpty() && !_chatId.isEmpty();
}

bool TelegramNotifier::sendSignalAlert(const SignalInfo& info) {
    if (!isConfigured()) return false;

    // Cooldown to prevent spam
    if (millis() - _lastSendTime < TELEGRAM_COOLDOWN_MS) {
        Serial.println("[Telegram] Cooldown active, skipping");
        return false;
    }

    String message = "📡 *Signal Retransmitted*\\n\\n";
    message += "ID: `" + info.id + "`\\n";
    if (!info.binaryCode.isEmpty()) {
        message += "Binary: `" + info.binaryCode + "` (" + String(info.codeBits) + " bits)\\n";
        message += "Protocol: " + info.protocol + "\\n";
        message += "Short: " + String(info.shortPulse) + "us | Long: " + String(info.longPulse) + "us\\n";
        if (info.syncPulse > 0) {
            message += "Sync: " + String(info.syncPulse) + "us\\n";
        }
    }
    message += "RSSI: " + String(info.rssi) + " dBm\\n";
    message += "Pulses: " + String(info.pulseCount) + "\\n";
    message += "Duration: " + String(info.durationMs) + " ms\\n";
    message += "Marked: " + String(info.marked ? "YES ✔" : "no") + "\\n";

    // Raw pulses — build string, respect Telegram 4096 char limit
    if (!info.rawPulses.empty()) {
        message += "\\nRaw pulses:\\n`[";
        String pulseStr = "";
        bool truncated = false;
        for (size_t i = 0; i < info.rawPulses.size(); i++) {
            String val = String(info.rawPulses[i]);
            if (i > 0) val = "," + val;
            // Leave room for closing bracket + footer (~60 chars)
            if (message.length() + pulseStr.length() + val.length() > 3900) {
                truncated = true;
                break;
            }
            pulseStr += val;
        }
        message += pulseStr;
        if (truncated) {
            message += "...]`\\n_(truncated)_";
        } else {
            message += "]`";
        }
    }

    message += "\\n\\n_ESP32 Doorbell Extender_";

    return sendTelegramMessage(message);
}

bool TelegramNotifier::sendMessage(const String& message) {
    if (!isConfigured()) return false;
    return sendTelegramMessage(message);
}

bool TelegramNotifier::sendTelegramMessage(const String& text) {
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("[Telegram] WiFi not connected, can't send");
        return false;
    }

    HTTPClient http;
    String url = "https://api.telegram.org/bot" + _botToken + "/sendMessage";

    http.begin(url);
    http.addHeader("Content-Type", "application/json");

    String payload = "{\"chat_id\":\"" + _chatId + "\","
                     "\"text\":\"" + text + "\","
                     "\"parse_mode\":\"Markdown\"}";

    int httpCode = http.POST(payload);

    if (httpCode == 200) {
        Serial.println("[Telegram] Message sent OK");
        _lastSendTime = millis();
        http.end();
        return true;
    } else {
        Serial.printf("[Telegram] Send failed, HTTP code: %d\n", httpCode);
        String response = http.getString();
        Serial.printf("[Telegram] Response: %s\n", response.c_str());
        http.end();
        return false;
    }
}

