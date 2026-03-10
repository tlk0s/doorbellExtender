#include "storage_manager.h"

StorageManager::StorageManager() {
}

bool StorageManager::begin() {
    Serial.println("[Storage] Initializing NVS...");
    bool ok = _prefs.begin(PREFS_NAMESPACE, false);
    if (ok) {
        Serial.println("[Storage] NVS initialized OK");
    } else {
        Serial.println("[Storage] NVS initialization FAILED");
    }
    return ok;
}

bool StorageManager::saveMarkedIds(const std::vector<String>& ids) {
    JsonDocument doc;
    JsonArray arr = doc["ids"].to<JsonArray>();
    for (const auto& id : ids) {
        arr.add(id);
    }

    String json;
    serializeJson(doc, json);

    _prefs.putString(PREFS_KEY_IDS, json);
    Serial.printf("[Storage] Saved %d marked IDs\n", ids.size());
    return true;
}

std::vector<String> StorageManager::loadMarkedIds() {
    std::vector<String> ids;

    String json = _prefs.getString(PREFS_KEY_IDS, "");
    if (json.isEmpty()) {
        Serial.println("[Storage] No saved marked IDs found");
        return ids;
    }

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, json);
    if (err) {
        Serial.printf("[Storage] JSON parse error: %s\n", err.c_str());
        return ids;
    }

    JsonArray arr = doc["ids"].as<JsonArray>();
    for (JsonVariant v : arr) {
        ids.push_back(v.as<String>());
    }

    Serial.printf("[Storage] Loaded %d marked IDs\n", ids.size());
    return ids;
}

bool StorageManager::saveWiFiCredentials(const String& ssid, const String& password) {
    _prefs.putString("wifi_ssid", ssid);
    _prefs.putString("wifi_pass", password);
    Serial.println("[Storage] WiFi credentials saved");
    return true;
}

bool StorageManager::loadWiFiCredentials(String& ssid, String& password) {
    ssid = _prefs.getString("wifi_ssid", "");
    password = _prefs.getString("wifi_pass", "");
    return !ssid.isEmpty();
}

bool StorageManager::saveTelegramConfig(const String& botToken, const String& chatId) {
    _prefs.putString("tg_token", botToken);
    _prefs.putString("tg_chatid", chatId);
    Serial.println("[Storage] Telegram config saved");
    return true;
}

bool StorageManager::loadTelegramConfig(String& botToken, String& chatId) {
    botToken = _prefs.getString("tg_token", "");
    chatId = _prefs.getString("tg_chatid", "");
    return !botToken.isEmpty() && !chatId.isEmpty();
}

void StorageManager::clearAll() {
    _prefs.clear();
    Serial.println("[Storage] All data cleared");
}

