#pragma once

#include <Arduino.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <vector>
#include "config.h"

class StorageManager {
public:
    StorageManager();

    // Initialize storage
    bool begin();

    // Save marked IDs to NVS (Non-Volatile Storage)
    bool saveMarkedIds(const std::vector<String>& ids);

    // Load marked IDs from NVS
    std::vector<String> loadMarkedIds();

    // Save WiFi credentials
    bool saveWiFiCredentials(const String& ssid, const String& password);

    // Load WiFi credentials
    bool loadWiFiCredentials(String& ssid, String& password);

    // Save Telegram config
    bool saveTelegramConfig(const String& botToken, const String& chatId);

    // Load Telegram config
    bool loadTelegramConfig(String& botToken, String& chatId);

    // Clear all stored data
    void clearAll();

private:
    Preferences _prefs;
};

