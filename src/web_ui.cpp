#include "web_ui.h"
#include <ArduinoJson.h>
#include <WiFi.h>

WebUI::WebUI(SignalManager& signalMgr, StorageManager& storageMgr)
    : _server(WEB_SERVER_PORT)
    , _signalMgr(signalMgr)
    , _storageMgr(storageMgr) {
}

void WebUI::begin() {
    _server.on("/", HTTP_GET, [this]() { handleRoot(); });
    _server.on("/api/signals", HTTP_GET, [this]() { handleGetSignals(); });
    _server.on("/api/mark", HTTP_POST, [this]() { handleMarkSignal(); });
    _server.on("/api/unmark", HTTP_POST, [this]() { handleUnmarkSignal(); });
    _server.on("/api/clear", HTTP_POST, [this]() { handleClearSignals(); });
    _server.on("/api/status", HTTP_GET, [this]() { handleGetStatus(); });
    _server.on("/api/config", HTTP_POST, [this]() { handleSetConfig(); });
    _server.on("/api/config", HTTP_GET, [this]() { handleGetConfig(); });

    // Captive portal detection endpoints — triggers "Sign in to network" popup
    // Android
    _server.on("/generate_204", HTTP_GET, [this]() { _server.sendHeader("Location", "/"); _server.send(302); });
    _server.on("/gen_204", HTTP_GET, [this]() { _server.sendHeader("Location", "/"); _server.send(302); });
    _server.on("/connecttest.txt", HTTP_GET, [this]() { _server.sendHeader("Location", "/"); _server.send(302); });
    // Apple iOS / macOS
    _server.on("/hotspot-detect.html", HTTP_GET, [this]() { _server.sendHeader("Location", "/"); _server.send(302); });
    _server.on("/library/test/success.html", HTTP_GET, [this]() { _server.sendHeader("Location", "/"); _server.send(302); });
    // Windows
    _server.on("/ncsi.txt", HTTP_GET, [this]() { _server.sendHeader("Location", "/"); _server.send(302); });
    _server.on("/redirect", HTTP_GET, [this]() { _server.sendHeader("Location", "/"); _server.send(302); });
    // Firefox
    _server.on("/canonical.html", HTTP_GET, [this]() { _server.sendHeader("Location", "/"); _server.send(302); });
    _server.on("/success.txt", HTTP_GET, [this]() { _server.sendHeader("Location", "/"); _server.send(302); });

    // All other unknown URLs redirect to root (captive portal catch-all)
    _server.onNotFound([this]() { handleNotFound(); });

    _server.begin();
    Serial.printf("[Web] Server started on port %d\n", WEB_SERVER_PORT);
}

void WebUI::handleClient() {
    _server.handleClient();
}

void WebUI::handleRoot() {
    _server.send(200, "text/html", getHtmlPage());
}

void WebUI::handleGetSignals() {
    JsonDocument doc;
    JsonArray arr = doc["signals"].to<JsonArray>();

    for (const auto& pair : _signalMgr.getCapturedSignals()) {
        const CapturedSignal& sig = pair.second;
        JsonObject obj = arr.add<JsonObject>();
        obj["id"] = sig.id;
        obj["binaryCode"] = sig.binaryCode;
        obj["protocol"] = sig.protocol;
        obj["codeBits"] = sig.codeBits;
        obj["firstSeen"] = sig.firstSeen;
        obj["lastSeen"] = sig.lastSeen;
        obj["rssi"] = sig.rssi;
        obj["hitCount"] = sig.hitCount;
        obj["pulseCount"] = sig.rawPulses.size();
        obj["marked"] = _signalMgr.isMarkedForRepeating(sig.id);
        obj["shortPulse"] = sig.shortPulse;
        obj["longPulse"] = sig.longPulse;
        obj["syncPulse"] = sig.syncPulse;

        // Compute pulse statistics
        if (!sig.rawPulses.empty()) {
            int minP = sig.rawPulses[0], maxP = sig.rawPulses[0];
            long total = 0;
            for (size_t i = 0; i < sig.rawPulses.size(); i++) {
                if (sig.rawPulses[i] < minP) minP = sig.rawPulses[i];
                if (sig.rawPulses[i] > maxP) maxP = sig.rawPulses[i];
                total += sig.rawPulses[i];
            }
            obj["pulseMin"] = minP;
            obj["pulseMax"] = maxP;
            obj["pulseAvg"] = (int)(total / sig.rawPulses.size());
            obj["durationMs"] = (int)(total / 1000);

            // Include first 32 raw pulse values for preview
            JsonArray rawArr = obj["rawPreview"].to<JsonArray>();
            size_t previewCount = sig.rawPulses.size() < 32 ? sig.rawPulses.size() : 32;
            for (size_t i = 0; i < previewCount; i++) {
                rawArr.add(sig.rawPulses[i]);
            }
        }
    }

    doc["markedIds"] = JsonArray();
    JsonArray markedArr = doc["markedIds"].to<JsonArray>();
    for (const auto& id : _signalMgr.getMarkedIds()) {
        markedArr.add(id);
    }

    String response;
    serializeJson(doc, response);
    _server.send(200, "application/json", response);
}

void WebUI::handleMarkSignal() {
    if (!_server.hasArg("plain")) {
        _server.send(400, "application/json", "{\"error\":\"No body\"}");
        return;
    }

    JsonDocument doc;
    deserializeJson(doc, _server.arg("plain"));
    String id = doc["id"].as<String>();

    if (id.isEmpty()) {
        _server.send(400, "application/json", "{\"error\":\"No id\"}");
        return;
    }

    _signalMgr.markForRepeating(id);
    _storageMgr.saveMarkedIds(_signalMgr.getMarkedIds());

    _server.send(200, "application/json", "{\"ok\":true,\"action\":\"marked\",\"id\":\"" + id + "\"}");
}

void WebUI::handleUnmarkSignal() {
    if (!_server.hasArg("plain")) {
        _server.send(400, "application/json", "{\"error\":\"No body\"}");
        return;
    }

    JsonDocument doc;
    deserializeJson(doc, _server.arg("plain"));
    String id = doc["id"].as<String>();

    if (id.isEmpty()) {
        _server.send(400, "application/json", "{\"error\":\"No id\"}");
        return;
    }

    _signalMgr.unmarkForRepeating(id);
    _storageMgr.saveMarkedIds(_signalMgr.getMarkedIds());

    _server.send(200, "application/json", "{\"ok\":true,\"action\":\"unmarked\",\"id\":\"" + id + "\"}");
}

void WebUI::handleClearSignals() {
    _signalMgr.clearCaptured();
    _server.send(200, "application/json", "{\"ok\":true,\"action\":\"cleared\"}");
}

void WebUI::handleGetStatus() {
    JsonDocument doc;
    doc["uptime"] = millis() / 1000;
    doc["freeHeap"] = ESP.getFreeHeap();
    doc["wifiRssi"] = WiFi.RSSI();
    doc["wifiSsid"] = WiFi.SSID();
    doc["ip"] = WiFi.localIP().toString();
    doc["capturedCount"] = _signalMgr.getCapturedSignals().size();
    doc["markedCount"] = _signalMgr.getMarkedIds().size();
    doc["lastSignal"] = _signalMgr.getLastCapturedId();

    String response;
    serializeJson(doc, response);
    _server.send(200, "application/json", response);
}

void WebUI::handleSetConfig() {
    if (!_server.hasArg("plain")) {
        _server.send(400, "application/json", "{\"error\":\"No body\"}");
        return;
    }

    JsonDocument doc;
    deserializeJson(doc, _server.arg("plain"));

    if (doc["wifi_ssid"].is<const char*>() && doc["wifi_pass"].is<const char*>()) {
        _storageMgr.saveWiFiCredentials(
            doc["wifi_ssid"].as<String>(),
            doc["wifi_pass"].as<String>()
        );
    }

    if (doc["tg_token"].is<const char*>() && doc["tg_chatid"].is<const char*>()) {
        _storageMgr.saveTelegramConfig(
            doc["tg_token"].as<String>(),
            doc["tg_chatid"].as<String>()
        );
    }

    _server.send(200, "application/json", "{\"ok\":true,\"action\":\"config_saved\",\"note\":\"Restart to apply\"}");
}

void WebUI::handleGetConfig() {
    JsonDocument doc;
    String ssid, pass, tgToken, tgChat;

    if (_storageMgr.loadWiFiCredentials(ssid, pass)) {
        doc["wifi_ssid"] = ssid;
        doc["wifi_pass"] = "****";  // Don't expose password
    }
    if (_storageMgr.loadTelegramConfig(tgToken, tgChat)) {
        doc["tg_token"] = tgToken.substring(0, 8) + "...";  // Partial token
        doc["tg_chatid"] = tgChat;
    }

    String response;
    serializeJson(doc, response);
    _server.send(200, "application/json", response);
}

void WebUI::handleNotFound() {
    // Redirect everything to root — captive portal catch-all
    _server.sendHeader("Location", "/");
    _server.send(302);
}

String WebUI::getHtmlPage() {
    return R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>🔔 Doorbell Extender</title>
<style>
    * { margin: 0; padding: 0; box-sizing: border-box; }
    body {
        font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif;
        background: #0f0f23;
        color: #e0e0e0;
        min-height: 100vh;
    }
    .header {
        background: linear-gradient(135deg, #1a1a3e, #2d2d6e);
        padding: 20px;
        text-align: center;
        border-bottom: 2px solid #4a4aff;
    }
    .header h1 { font-size: 1.5em; color: #7b7bff; }
    .header .subtitle { font-size: 0.85em; color: #888; margin-top: 4px; }
    .status-bar {
        display: flex;
        justify-content: space-around;
        padding: 10px 20px;
        background: #1a1a2e;
        border-bottom: 1px solid #333;
        flex-wrap: wrap;
        gap: 8px;
    }
    .status-item {
        text-align: center;
        font-size: 0.75em;
    }
    .status-item .value {
        color: #4aff4a;
        font-weight: bold;
        font-size: 1.2em;
    }
    .container { padding: 15px; max-width: 800px; margin: 0 auto; }
    .section {
        background: #1a1a2e;
        border-radius: 10px;
        padding: 15px;
        margin-bottom: 15px;
        border: 1px solid #2a2a4e;
    }
    .section h2 {
        font-size: 1.1em;
        color: #7b7bff;
        margin-bottom: 12px;
        display: flex;
        align-items: center;
        gap: 8px;
    }
    .signal-card {
        background: #0f0f23;
        border: 1px solid #2a2a4e;
        border-radius: 8px;
        padding: 12px;
        margin-bottom: 8px;
        display: flex;
        justify-content: space-between;
        align-items: center;
        transition: all 0.3s;
    }
    .signal-card:hover { border-color: #4a4aff; }
    .signal-card.marked {
        border-color: #4aff4a;
        background: #0f1f0f;
    }
    .signal-card.new-signal {
        animation: fadeIn 0.5s ease;
    }
    @keyframes fadeIn {
        from { opacity: 0; transform: translateY(-10px); }
        to { opacity: 1; transform: translateY(0); }
    }
    .signal-info { flex: 1; }
    .signal-id {
        font-family: 'Courier New', monospace;
        font-size: 1.1em;
        color: #ffaa4a;
        font-weight: bold;
    }
    .signal-meta {
        font-size: 0.75em;
        color: #888;
        margin-top: 4px;
    }
    .signal-meta span { margin-right: 12px; }
    .btn {
        padding: 8px 16px;
        border: none;
        border-radius: 6px;
        cursor: pointer;
        font-size: 0.85em;
        font-weight: bold;
        transition: all 0.2s;
    }
    .btn-mark {
        background: #2a4a2a;
        color: #4aff4a;
        border: 1px solid #4aff4a;
    }
    .btn-mark:hover { background: #3a6a3a; }
    .btn-unmark {
        background: #4a2a2a;
        color: #ff4a4a;
        border: 1px solid #ff4a4a;
    }
    .btn-unmark:hover { background: #6a3a3a; }
    .btn-clear {
        background: #4a3a2a;
        color: #ffaa4a;
        border: 1px solid #ffaa4a;
        width: 100%;
        margin-top: 10px;
    }
    .btn-clear:hover { background: #6a4a2a; }
    .btn-save {
        background: #2a2a6a;
        color: #7b7bff;
        border: 1px solid #7b7bff;
        width: 100%;
        margin-top: 10px;
    }
    .btn-save:hover { background: #3a3a8a; }
    .empty-state {
        text-align: center;
        color: #666;
        padding: 30px;
        font-style: italic;
    }
    .config-grid {
        display: grid;
        gap: 10px;
    }
    .config-row {
        display: flex;
        gap: 10px;
        align-items: center;
    }
    .config-row label {
        min-width: 100px;
        font-size: 0.85em;
        color: #aaa;
    }
    .config-row input {
        flex: 1;
        padding: 8px;
        background: #0f0f23;
        border: 1px solid #2a2a4e;
        border-radius: 6px;
        color: #e0e0e0;
        font-size: 0.85em;
    }
    .config-row input:focus {
        outline: none;
        border-color: #4a4aff;
    }
    .pulse { animation: pulse 1s ease infinite; }
    @keyframes pulse {
        0%, 100% { opacity: 1; }
        50% { opacity: 0.5; }
    }
    .toast {
        position: fixed;
        bottom: 20px;
        right: 20px;
        background: #2a6a2a;
        color: #fff;
        padding: 12px 20px;
        border-radius: 8px;
        display: none;
        z-index: 1000;
        animation: slideIn 0.3s ease;
    }
    @keyframes slideIn {
        from { transform: translateX(100%); opacity: 0; }
        to { transform: translateX(0); opacity: 1; }
    }
    .badge {
        display: inline-block;
        background: #4aff4a;
        color: #000;
        font-size: 0.7em;
        padding: 2px 6px;
        border-radius: 10px;
        font-weight: bold;
    }
    .listening-indicator {
        display: inline-block;
        width: 10px;
        height: 10px;
        background: #4aff4a;
        border-radius: 50%;
        animation: pulse 1.5s ease infinite;
    }
</style>
</head>
<body>

<div class="header">
    <h1>🔔 Doorbell Extender</h1>
    <div class="subtitle">ESP32 + CC1101 | 433 MHz Signal Manager</div>
</div>

<div class="status-bar" id="statusBar">
    <div class="status-item">
        <div>Status</div>
        <div class="value"><span class="listening-indicator"></span> Listening</div>
    </div>
    <div class="status-item">
        <div>Captured</div>
        <div class="value" id="capturedCount">0</div>
    </div>
    <div class="status-item">
        <div>Marked</div>
        <div class="value" id="markedCount">0</div>
    </div>
    <div class="status-item">
        <div>Uptime</div>
        <div class="value" id="uptime">0s</div>
    </div>
    <div class="status-item">
        <div>WiFi</div>
        <div class="value" id="wifiRssi">--</div>
    </div>
</div>

<div class="container">
    <!-- Captured Signals -->
    <div class="section">
        <h2>📡 Captured Signals <span class="pulse" style="color:#4aff4a;font-size:0.7em;">● LIVE</span></h2>
        <div id="signalList">
            <div class="empty-state">Waiting for 433 MHz signals... Press your doorbell!</div>
        </div>
        <button class="btn btn-clear" onclick="clearSignals()">🗑️ Clear Unmarked Signals</button>
    </div>

    <!-- Marked for Telegram Notification -->
    <div class="section">
        <h2>📱 Marked for Telegram Notification</h2>
        <div id="markedList">
            <div class="empty-state">No signals marked yet. Capture a signal and mark it above.</div>
        </div>
        <p style="font-size:0.75em;color:#888;margin-top:8px;">
            &#x1F4A1; All signals are retransmitted automatically. Marked signals also send a Telegram notification.
        </p>
    </div>

    <!-- Configuration -->
    <div class="section">
        <h2>⚙️ Configuration</h2>
        <div class="config-grid">
            <div class="config-row">
                <label>WiFi SSID:</label>
                <input type="text" id="cfgSsid" placeholder="Your WiFi network">
            </div>
            <div class="config-row">
                <label>WiFi Pass:</label>
                <input type="password" id="cfgPass" placeholder="WiFi password">
            </div>
            <div class="config-row">
                <label>TG Bot Token:</label>
                <input type="text" id="cfgTgToken" placeholder="123456:ABC-DEF...">
            </div>
            <div class="config-row">
                <label>TG Chat ID:</label>
                <input type="text" id="cfgTgChat" placeholder="123456789">
            </div>
        </div>
        <button class="btn btn-save" onclick="saveConfig()">💾 Save Configuration (requires restart)</button>
    </div>
</div>

<div class="toast" id="toast"></div>

<script>
    let pollInterval = 2000;
    let knownSignals = {};

    function formatTime(ms) {
        let s = Math.floor(ms / 1000);
        if (s < 60) return s + 's';
        if (s < 3600) return Math.floor(s/60) + 'm ' + (s%60) + 's';
        return Math.floor(s/3600) + 'h ' + Math.floor((s%3600)/60) + 'm';
    }

    function showToast(msg, color) {
        const t = document.getElementById('toast');
        t.textContent = msg;
        t.style.background = color || '#2a6a2a';
        t.style.display = 'block';
        setTimeout(() => t.style.display = 'none', 3000);
    }

    async function fetchSignals() {
        try {
            const res = await fetch('/api/signals');
            const data = await res.json();
            renderSignals(data.signals, data.markedIds);
        } catch(e) {
            console.error('Fetch error:', e);
        }
    }

    async function fetchStatus() {
        try {
            const res = await fetch('/api/status');
            const data = await res.json();
            document.getElementById('capturedCount').textContent = data.capturedCount;
            document.getElementById('markedCount').textContent = data.markedCount;
            document.getElementById('uptime').textContent = formatTime(data.uptime * 1000);
            document.getElementById('wifiRssi').textContent = data.wifiRssi + 'dB';
        } catch(e) {}
    }

    function renderSignals(signals, markedIds) {
        const list = document.getElementById('signalList');
        const markedList = document.getElementById('markedList');

        if (!signals || signals.length === 0) {
            list.innerHTML = '<div class="empty-state">Waiting for 433 MHz signals... Press your doorbell!</div>';
        } else {
            let html = '';
            signals.sort((a, b) => b.lastSeen - a.lastSeen);
            signals.forEach(sig => {
                const isNew = !knownSignals[sig.id];
                knownSignals[sig.id] = true;
                const rawStr = sig.rawPreview ? sig.rawPreview.join(', ') : '';
                const moreCount = sig.pulseCount - (sig.rawPreview ? sig.rawPreview.length : 0);
                const hasBinary = sig.binaryCode && sig.binaryCode.length > 0;
                const ratio = sig.shortPulse > 0 ? (sig.longPulse / sig.shortPulse).toFixed(1) : '?';
                html += `
                    <div class="signal-card ${sig.marked ? 'marked' : ''} ${isNew ? 'new-signal' : ''}">
                        <div class="signal-info" style="width:100%">
                            <div style="display:flex;justify-content:space-between;align-items:center;">
                                <div class="signal-id">${sig.id} ${sig.marked ? '<span class="badge">📱 TELEGRAM</span>' : ''}</div>
                                <div>
                                    ${sig.marked
                                        ? `<button class="btn btn-unmark" onclick="unmarkSignal('${sig.id}')">&#x2716; Unnotify</button>`
                                        : `<button class="btn btn-mark" onclick="markSignal('${sig.id}')">&#x1F4F1; Notify</button>`
                                    }
                                    <button class="btn" style="background:#2a2a4e;color:#aaa;border:1px solid #444;margin-left:4px;" onclick="toggleDetail('${sig.id}')">&#x1F50D; Detail</button>
                                </div>
                            </div>
                            ${hasBinary ? `
                            <div style="margin-top:6px;padding:6px 8px;background:#0a1a0a;border:1px solid #2a4a2a;border-radius:6px;">
                                <div style="font-size:0.7em;color:#4aff4a;margin-bottom:2px;">&#x1F4BB; ${sig.protocol || 'Unknown'} (${sig.codeBits} bits)</div>
                                <div style="font-family:monospace;font-size:0.85em;color:#ffdd57;word-break:break-all;letter-spacing:1px;">${sig.binaryCode}</div>
                                <div style="font-size:0.65em;color:#888;margin-top:3px;">Short: ${sig.shortPulse}us | Long: ${sig.longPulse}us | Ratio: ${ratio}:1${sig.syncPulse > 0 ? ' | Sync: ' + sig.syncPulse + 'us' : ''}</div>
                            </div>
                            ` : `
                            <div style="margin-top:6px;font-size:0.7em;color:#666;font-style:italic;">Binary: (could not decode)</div>
                            `}
                            <div class="signal-meta">
                                <span>&#x1F4CA; Hits: ${sig.hitCount}</span>
                                <span>&#x1F4F6; RSSI: ${sig.rssi}dBm</span>
                                <span>&#x26A1; Pulses: ${sig.pulseCount}</span>
                                <span>&#x23F1; Duration: ${sig.durationMs || '?'}ms</span>
                                <span>&#x1F552; Last: ${formatTime(sig.lastSeen)} ago</span>
                            </div>
                            <div id="detail-${sig.id}" style="display:none;margin-top:8px;padding:8px;background:#0a0a1a;border-radius:6px;border:1px solid #2a2a4e;">
                                <div style="font-size:0.7em;color:#888;margin-bottom:4px;">Raw pulse timings (us) — first ${sig.rawPreview ? sig.rawPreview.length : 0} of ${sig.pulseCount}:</div>
                                <div style="font-family:monospace;font-size:0.7em;color:#ffaa4a;word-break:break-all;">${rawStr}${moreCount > 0 ? ', ...+' + moreCount + ' more' : ''}</div>
                            </div>
                        </div>
                    </div>`;
            });
            list.innerHTML = html;
        }

        // Render marked list
        if (!markedIds || markedIds.length === 0) {
            markedList.innerHTML = '<div class="empty-state">No signals marked yet.</div>';
        } else {
            let mhtml = '';
            markedIds.forEach(id => {
                const sig = signals ? signals.find(s => s.id === id) : null;
                const hasBin = sig && sig.binaryCode && sig.binaryCode.length > 0;
                mhtml += `
                    <div class="signal-card marked">
                        <div class="signal-info">
                            <span class="signal-id">${id}</span>
                            <span class="badge">📱 TELEGRAM</span>
                            ${hasBin ? `<div style="font-family:monospace;font-size:0.7em;color:#ffdd57;margin-top:3px;">${sig.binaryCode} (${sig.protocol})</div>` : ''}
                        </div>
                        <button class="btn btn-unmark" onclick="unmarkSignal('${id}')">✖ Remove</button>
                    </div>`;
            });
            markedList.innerHTML = mhtml;
        }
    }

    async function markSignal(id) {
        try {
            await fetch('/api/mark', {
                method: 'POST',
                headers: {'Content-Type': 'application/json'},
                body: JSON.stringify({id: id})
            });
            showToast('📱 Signal ' + id + ' marked for Telegram notification!', '#2a6a2a');
            fetchSignals();
        } catch(e) {
            showToast('✖ Error marking signal', '#6a2a2a');
        }
    }

    async function unmarkSignal(id) {
        try {
            await fetch('/api/unmark', {
                method: 'POST',
                headers: {'Content-Type': 'application/json'},
                body: JSON.stringify({id: id})
            });
            showToast('✖ Signal ' + id + ' unmarked', '#4a3a2a');
            fetchSignals();
        } catch(e) {
            showToast('✖ Error unmarking signal', '#6a2a2a');
        }
    }

    async function clearSignals() {
        if (!confirm('Clear all unmarked signals? Marked signals will be kept.')) return;
        try {
            await fetch('/api/clear', { method: 'POST' });
            knownSignals = {};
            showToast('🗑️ Unmarked signals cleared', '#4a3a2a');
            fetchSignals();
        } catch(e) {}
    }

    function toggleDetail(id) {
        const el = document.getElementById('detail-' + id);
        if (el) el.style.display = el.style.display === 'none' ? 'block' : 'none';
    }

    async function saveConfig() {
        const cfg = {
            wifi_ssid: document.getElementById('cfgSsid').value,
            wifi_pass: document.getElementById('cfgPass').value,
            tg_token: document.getElementById('cfgTgToken').value,
            tg_chatid: document.getElementById('cfgTgChat').value
        };
        try {
            const res = await fetch('/api/config', {
                method: 'POST',
                headers: {'Content-Type': 'application/json'},
                body: JSON.stringify(cfg)
            });
            showToast('💾 Configuration saved! Restart ESP32 to apply.', '#2a2a6a');
        } catch(e) {
            showToast('✖ Error saving config', '#6a2a2a');
        }
    }

    async function loadConfig() {
        try {
            const res = await fetch('/api/config');
            const data = await res.json();
            if (data.wifi_ssid) document.getElementById('cfgSsid').value = data.wifi_ssid;
            if (data.tg_chatid) document.getElementById('cfgTgChat').value = data.tg_chatid;
        } catch(e) {}
    }

    // Poll for updates
    setInterval(() => {
        fetchSignals();
        fetchStatus();
    }, pollInterval);

    // Initial load
    fetchSignals();
    fetchStatus();
    loadConfig();
</script>
</body>
</html>
)rawliteral";
}



