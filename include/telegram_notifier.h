#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <vector>
#include "config.h"

// Signal info for Telegram messages
struct SignalInfo {
    String id;
    String binaryCode;
    String protocol;
    int codeBits;
    int rssi;
    int pulseCount;
    int durationMs;
    int pulseMin;
    int pulseMax;
    int pulseAvg;
    int shortPulse;
    int longPulse;
    int syncPulse;
    bool marked;
    std::vector<int> rawPulses;
};

class TelegramNotifier {
public:
    TelegramNotifier();

    // Configure bot
    void configure(const String& botToken, const String& chatId);

    // Send detailed signal alert (for every retransmitted signal)
    bool sendSignalAlert(const SignalInfo& info);

    // Send generic message
    bool sendMessage(const String& message);

    // Check if configured
    bool isConfigured() const;

private:
    String _botToken;
    String _chatId;
    unsigned long _lastSendTime;

    bool sendTelegramMessage(const String& text);
};

