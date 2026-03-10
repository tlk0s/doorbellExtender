// ============================================================
// Wokwi Simulation — ESP32 Doorbell Extender
// Simulates 433 MHz link via GPIO wire between two ESP32s
//
// TWO ESP32s in simulation:
//   TX (Doorbell Button): Push button on GPIO12 triggers
//      EV1527 signal on GPIO4 → wire → RX GPIO4
//   RX (Extender): Captures pulses on GPIO4 via ISR,
//      decodes binary, shows web UI, retransmits on GPIO15
//
// Since Wokwi runs same firmware on both, we detect role
// by checking if GPIO12 has a pull-down (button wired).
// ============================================================

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>

// ---- Pin Definitions ----
#define SIGNAL_PIN      4     // GPIO4: TX output / RX input (wired between boards)
#define BUTTON_PIN      12    // GPIO12: Doorbell button (TX only)
#define LED_PIN         2     // GPIO2: Onboard LED (status)
#define RETRANSMIT_PIN  15    // GPIO15: Retransmit output LED (RX only)

// ---- EV1527 Protocol ----
#define EV1527_SHORT    350   // us
#define EV1527_LONG     1050  // us (3x short)
#define EV1527_SYNC     10850 // us (31x short)
#define EV1527_GAP      16800 // us

// ---- Test codes (24-bit EV1527) ----
#define DOORBELL_CODE_1 0xA5A5A5  // "Front door"
#define DOORBELL_CODE_2 0xB3B3B3  // "Back door"
#define CODE_BITS       24
#define REPEAT_COUNT    4

// ---- Signal capture ----
#define SIGNAL_BUFFER_SIZE 512
#define PULSE_MIN_US     100
#define PULSE_MAX_US     25000
#define MIN_PULSES       48
#define FIFO_SIZE        10

// ---- Role detection ----
enum Role { ROLE_TX, ROLE_RX };
Role myRole = ROLE_RX;

// ---- ISR capture buffer ----
volatile int rawBuffer[SIGNAL_BUFFER_SIZE];
volatile int rawBufferIdx = 0;
volatile unsigned long lastEdgeTime = 0;
volatile unsigned long isrEdgeCount = 0;

void IRAM_ATTR signalISR() {
    unsigned long now = micros();
    isrEdgeCount++;
    if (lastEdgeTime > 0 && rawBufferIdx < SIGNAL_BUFFER_SIZE) {
        int duration = (int)(now - lastEdgeTime);
        if (duration >= PULSE_MIN_US && duration <= PULSE_MAX_US) {
            rawBuffer[rawBufferIdx++] = duration;
        }
    }
    lastEdgeTime = now;
}

// ---- Signal structures ----
struct CapturedSignal {
    String id;
    String binaryCode;
    String protocol;
    int codeBits;
    int rssi;
    int pulseCount;
    int shortPulse;
    int longPulse;
    int syncPulse;
    uint32_t hitCount;
    unsigned long lastSeen;
    bool marked;
    std::vector<int> rawPulses;
};

std::vector<CapturedSignal> signals;
std::vector<String> markedIds;
Preferences prefs;
WebServer server(80);

// ============================================================
// BINARY DECODER (same algorithm as real firmware)
// ============================================================
struct DecodeResult {
    String binary;
    String protocol;
    int shortPulse, longPulse, syncPulse;
    int bitsDecoded, framesFound;
};

DecodeResult decodeBinary(const std::vector<int>& pulses) {
    DecodeResult result = {"", "Unknown", 0, 0, 0, 0, 0};
    if (pulses.size() < 10) return result;

    // Sort and cluster
    std::vector<int> sorted = pulses;
    std::sort(sorted.begin(), sorted.end());

    struct Cluster { long sum; int count; int center; };
    std::vector<Cluster> clusters;
    clusters.push_back({sorted[0], 1, sorted[0]});

    for (size_t i = 1; i < sorted.size(); i++) {
        Cluster& cur = clusters.back();
        int mean = (int)(cur.sum / cur.count);
        if (sorted[i] > mean * 1.8) {
            clusters.push_back({(long)sorted[i], 1, sorted[i]});
        } else {
            cur.sum += sorted[i];
            cur.count++;
        }
    }
    for (auto& c : clusters) c.center = (int)(c.sum / c.count);

    if (clusters.size() < 2) return result;

    // Two biggest clusters by population = short & long
    std::vector<size_t> order;
    for (size_t i = 0; i < clusters.size(); i++) order.push_back(i);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return clusters[a].count > clusters[b].count;
    });

    size_t si = order[0], li = order[1];
    if (clusters[si].center > clusters[li].center) std::swap(si, li);

    int shortAvg = clusters[si].center;
    int longAvg = clusters[li].center;
    float ratio = (float)longAvg / shortAvg;
    if (ratio < 1.5 || ratio > 5.0) return result;

    result.shortPulse = shortAvg;
    result.longPulse = longAvg;

    int syncThreshold = shortAvg * 4;
    long syncSum = 0; int syncCount = 0;
    for (auto& c : clusters) {
        if (c.center > syncThreshold) { syncSum += c.sum; syncCount += c.count; }
    }
    result.syncPulse = syncCount > 0 ? (int)(syncSum / syncCount) : 0;

    int threshold = (shortAvg + longAvg) / 2;

    // Find frame starts
    std::vector<int> frameStarts;
    for (size_t i = 0; i < pulses.size(); i++) {
        if (pulses[i] > syncThreshold && i + 1 < pulses.size()) {
            frameStarts.push_back(i + 1);
        }
    }
    if (frameStarts.empty()) {
        int ds = 0;
        for (size_t i = 0; i + 1 < pulses.size(); i += 2) {
            if ((pulses[i] <= threshold) != (pulses[i+1] <= threshold)) { ds = i; break; }
        }
        frameStarts.push_back(ds);
    }

    // Decode frames
    std::vector<String> frames;
    for (size_t f = 0; f < frameStarts.size(); f++) {
        int start = frameStarts[f];
        int end = (f + 1 < frameStarts.size()) ? frameStarts[f+1] - 1 : pulses.size();
        if (end > start && pulses[end > 0 ? end - 1 : 0] > syncThreshold) end--;

        String bits = "";
        for (int i = start; i + 1 < end; i += 2) {
            if (pulses[i] > syncThreshold || pulses[i+1] > syncThreshold) continue;
            bool fs = (pulses[i] <= threshold), ss = (pulses[i+1] <= threshold);
            if (fs && !ss) bits += "0";
            else if (!fs && ss) bits += "1";
            else bits += "?";
        }
        int q = 0; for (size_t i = 0; i < bits.length(); i++) if (bits[i] == '?') q++;
        if (bits.length() >= 8 && q <= (int)bits.length() / 4) {
            bits.replace("?", "0");
            frames.push_back(bits);
        }
    }

    if (frames.empty()) return result;
    result.framesFound = frames.size();

    // Majority vote
    String best = frames[0]; int bestC = 1;
    for (size_t i = 0; i < frames.size(); i++) {
        int c = 0;
        for (size_t j = 0; j < frames.size(); j++) if (frames[i] == frames[j]) c++;
        if (c > bestC) { bestC = c; best = frames[i]; }
    }

    result.binary = best;
    result.bitsDecoded = best.length();

    if (result.bitsDecoded == 24 && ratio > 1.8 && ratio < 3.5 && syncCount > 0)
        result.protocol = "EV1527";
    else if (result.bitsDecoded == 24 && ratio > 1.8 && ratio < 3.5)
        result.protocol = "PT2262";
    else if (result.bitsDecoded >= 8)
        result.protocol = "OOK-" + String(result.bitsDecoded) + "bit";

    return result;
}

String binaryToHex(const String& bin) {
    if (bin.isEmpty()) return "00000000";
    uint32_t val = 0;
    int bits = min((int)bin.length(), 32);
    for (int i = 0; i < bits; i++) val = (val << 1) | (bin[i] == '1' ? 1 : 0);
    int hexD = (bits + 3) / 4;
    char fmt[16], hex[16];
    snprintf(fmt, sizeof(fmt), "%%0%dX", hexD);
    snprintf(hex, sizeof(hex), fmt, val);
    return String(hex);
}

// ============================================================
// TX: Send EV1527 signal
// ============================================================
void sendEV1527Frame(uint32_t code, int bits, int pin) {
    // Sync
    digitalWrite(pin, HIGH); delayMicroseconds(EV1527_SHORT);
    digitalWrite(pin, LOW);  delayMicroseconds(EV1527_SYNC);

    // Data bits MSB first
    for (int i = bits - 1; i >= 0; i--) {
        if (code & (1UL << i)) {
            digitalWrite(pin, HIGH); delayMicroseconds(EV1527_LONG);
            digitalWrite(pin, LOW);  delayMicroseconds(EV1527_SHORT);
        } else {
            digitalWrite(pin, HIGH); delayMicroseconds(EV1527_SHORT);
            digitalWrite(pin, LOW);  delayMicroseconds(EV1527_LONG);
        }
    }
    digitalWrite(pin, LOW);
}

void transmitCode(uint32_t code, int pin) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
    for (int r = 0; r < REPEAT_COUNT; r++) {
        sendEV1527Frame(code, CODE_BITS, pin);
        delayMicroseconds(EV1527_GAP);
    }
    digitalWrite(pin, LOW);
}

// ============================================================
// RX: Check for captured signal
// ============================================================
bool checkForSignal() {
    int currentIdx = rawBufferIdx;
    static unsigned long lastCheckTime = 0;
    static int lastCheckIdx = 0;

    if (currentIdx < MIN_PULSES) return false;

    if (currentIdx != lastCheckIdx) {
        lastCheckTime = millis();
        lastCheckIdx = currentIdx;
        return false;
    }
    if (millis() - lastCheckTime < 100) return false;

    // Copy buffer
    std::vector<int> pulses;
    noInterrupts();
    for (int i = 0; i < currentIdx && i < SIGNAL_BUFFER_SIZE; i++) {
        pulses.push_back((int)rawBuffer[i]);
    }
    rawBufferIdx = 0;
    lastEdgeTime = 0;
    lastCheckIdx = 0;
    interrupts();

    if (pulses.size() < MIN_PULSES) return false;

    // Decode
    DecodeResult decoded = decodeBinary(pulses);
    String id = decoded.binary.isEmpty() ? "UNKNOWN" : binaryToHex(decoded.binary);

    // Stats
    int minP = pulses[0], maxP = pulses[0];
    long total = 0;
    for (auto p : pulses) {
        if (p < minP) minP = p;
        if (p > maxP) maxP = p;
        total += p;
    }

    // Print
    Serial.println("════════════════════════════════════════════════════");
    Serial.printf("  📡 SIGNAL RECEIVED  |  ID: %s\n", id.c_str());
    Serial.println("────────────────────────────────────────────────────");
    Serial.printf("  Pulses:     %d\n", (int)pulses.size());
    Serial.printf("  Duration:   %d ms\n", (int)(total / 1000));
    Serial.printf("  Pulse min:  %d us  |  max: %d us\n", minP, maxP);

    if (!decoded.binary.isEmpty()) {
        Serial.printf("  Protocol:   %s\n", decoded.protocol.c_str());
        Serial.printf("  Binary:     %s (%d bits)\n", decoded.binary.c_str(), decoded.bitsDecoded);
        Serial.printf("  Short:      %d us  |  Long: %d us  |  Ratio: %.1f:1\n",
                       decoded.shortPulse, decoded.longPulse,
                       (float)decoded.longPulse / decoded.shortPulse);
        if (decoded.syncPulse > 0)
            Serial.printf("  Sync:       %d us\n", decoded.syncPulse);
        Serial.printf("  Frames:     %d\n", decoded.framesFound);
    } else {
        Serial.println("  Binary:     (could not decode)");
    }

    // Store
    bool found = false;
    for (auto& s : signals) {
        if (s.id == id) {
            s.hitCount++;
            s.lastSeen = millis();
            s.rawPulses = pulses;
            found = true;
            Serial.printf("  → Known signal, hits: %d\n", s.hitCount);
            break;
        }
    }
    if (!found) {
        if (signals.size() >= FIFO_SIZE) {
            // Remove oldest unmarked
            for (auto it = signals.begin(); it != signals.end(); ++it) {
                if (!it->marked) { signals.erase(it); break; }
            }
        }
        CapturedSignal sig;
        sig.id = id;
        sig.binaryCode = decoded.binary;
        sig.protocol = decoded.protocol;
        sig.codeBits = decoded.bitsDecoded;
        sig.shortPulse = decoded.shortPulse;
        sig.longPulse = decoded.longPulse;
        sig.syncPulse = decoded.syncPulse;
        sig.rssi = -50;  // Simulated
        sig.pulseCount = pulses.size();
        sig.hitCount = 1;
        sig.lastSeen = millis();
        sig.marked = false;
        sig.rawPulses = pulses;

        // Check if marked
        for (auto& mid : markedIds) {
            if (mid == id) { sig.marked = true; break; }
        }
        signals.push_back(sig);
        Serial.printf("  → ★ NEW signal stored (%d total)\n", (int)signals.size());
    }

    Serial.println("════════════════════════════════════════════════════");

    // Retransmit
    Serial.printf("[!] Retransmitting signal %s...\n", id.c_str());
    detachInterrupt(SIGNAL_PIN);
    transmitCode(strtoul(id.c_str(), NULL, 16), RETRANSMIT_PIN);
    attachInterrupt(SIGNAL_PIN, signalISR, CHANGE);

    // Flash LED
    for (int i = 0; i < 3; i++) {
        digitalWrite(LED_PIN, HIGH); delay(80);
        digitalWrite(LED_PIN, LOW);  delay(80);
    }

    return true;
}

// ============================================================
// WEB UI
// ============================================================
void handleRoot() {
    String html = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>🔔 Doorbell Extender (Wokwi Sim)</title>
<style>
    *{margin:0;padding:0;box-sizing:border-box;}
    body{font-family:-apple-system,sans-serif;background:#0f0f23;color:#e0e0e0;min-height:100vh;}
    .hdr{background:linear-gradient(135deg,#1a1a3e,#2d2d6e);padding:20px;text-align:center;border-bottom:2px solid #4a4aff;}
    .hdr h1{font-size:1.5em;color:#7b7bff;}
    .hdr .sub{font-size:0.85em;color:#888;margin-top:4px;}
    .cnt{padding:15px;max-width:800px;margin:0 auto;}
    .sec{background:#1a1a2e;border-radius:10px;padding:15px;margin-bottom:15px;border:1px solid #2a2a4e;}
    .sec h2{font-size:1.1em;color:#7b7bff;margin-bottom:12px;}
    .card{background:#0f0f23;border:1px solid #2a2a4e;border-radius:8px;padding:12px;margin-bottom:8px;}
    .card.m{border-color:#4aff4a;background:#0f1f0f;}
    .sid{font-family:monospace;font-size:1.1em;color:#ffaa4a;font-weight:bold;}
    .meta{font-size:0.75em;color:#888;margin-top:4px;}
    .meta span{margin-right:12px;}
    .bin{margin-top:6px;padding:6px 8px;background:#0a1a0a;border:1px solid #2a4a2a;border-radius:6px;}
    .bin .proto{font-size:0.7em;color:#4aff4a;margin-bottom:2px;}
    .bin .code{font-family:monospace;font-size:0.85em;color:#ffdd57;letter-spacing:1px;word-break:break-all;}
    .bin .info{font-size:0.65em;color:#888;margin-top:3px;}
    .btn{padding:8px 16px;border:none;border-radius:6px;cursor:pointer;font-size:0.85em;font-weight:bold;}
    .btn-n{background:#2a4a2a;color:#4aff4a;border:1px solid #4aff4a;}
    .btn-u{background:#4a2a2a;color:#ff4a4a;border:1px solid #ff4a4a;}
    .btn-c{background:#4a3a2a;color:#ffaa4a;border:1px solid #ffaa4a;width:100%;margin-top:10px;}
    .badge{display:inline-block;background:#4aff4a;color:#000;font-size:0.7em;padding:2px 6px;border-radius:10px;font-weight:bold;}
    .sim-info{background:#2a1a1a;border:1px solid #6a2a2a;border-radius:8px;padding:12px;margin-bottom:15px;}
    .sim-info h3{color:#ff6a6a;font-size:0.9em;margin-bottom:6px;}
    .sim-info p{font-size:0.75em;color:#cc8888;}
</style>
</head>
<body>
<div class="hdr">
    <h1>🔔 Doorbell Extender</h1>
    <div class="sub">ESP32 Wokwi Simulation | GPIO Wire = 433 MHz Link</div>
</div>
<div class="cnt">
    <div class="sim-info">
        <h3>⚡ Simulation Mode</h3>
        <p>CC1101 replaced by GPIO wire. TX ESP32 GPIO4 → RX ESP32 GPIO4.<br>
        Press the red button on TX ESP32 to send a doorbell signal.</p>
    </div>
    <div class="sec">
        <h2>📡 Captured Signals <span style="color:#4aff4a;font-size:0.7em;">● LIVE</span></h2>
        <div id="sl"><div style="text-align:center;color:#666;padding:30px;">Waiting for signals... Press the doorbell button!</div></div>
        <button class="btn btn-c" onclick="clearSig()">🗑️ Clear Unmarked</button>
    </div>
    <div class="sec">
        <h2>📱 Marked for Telegram Notification</h2>
        <div id="ml"><div style="text-align:center;color:#666;padding:20px;">No signals marked.</div></div>
        <p style="font-size:0.75em;color:#888;margin-top:8px;">
            💡 All signals retransmitted. Marked signals also send Telegram notification.
        </p>
    </div>
</div>
<script>
function fmt(ms){let s=Math.floor(ms/1000);return s<60?s+'s':s<3600?Math.floor(s/60)+'m '+(s%60)+'s':Math.floor(s/3600)+'h';}
async function load(){
    try{
        const r=await fetch('/api/signals');const d=await r.json();
        const sl=document.getElementById('sl');
        const ml=document.getElementById('ml');
        if(!d.signals||d.signals.length===0){
            sl.innerHTML='<div style="text-align:center;color:#666;padding:30px;">Waiting for signals...</div>';
        }else{
            let h='';
            d.signals.sort((a,b)=>b.lastSeen-a.lastSeen);
            d.signals.forEach(s=>{
                const hb=s.binaryCode&&s.binaryCode.length>0;
                const rat=s.shortPulse>0?(s.longPulse/s.shortPulse).toFixed(1):'?';
                h+=`<div class="card ${s.marked?'m':''}">
                    <div style="display:flex;justify-content:space-between;align-items:center;">
                        <div class="sid">${s.id} ${s.marked?'<span class="badge">📱 TELEGRAM</span>':''}</div>
                        <div>${s.marked
                            ?`<button class="btn btn-u" onclick="unmk('${s.id}')">✖ Unnotify</button>`
                            :`<button class="btn btn-n" onclick="mk('${s.id}')">📱 Notify</button>`}</div>
                    </div>
                    ${hb?`<div class="bin">
                        <div class="proto">💻 ${s.protocol} (${s.codeBits} bits)</div>
                        <div class="code">${s.binaryCode}</div>
                        <div class="info">Short: ${s.shortPulse}us | Long: ${s.longPulse}us | Ratio: ${rat}:1${s.syncPulse>0?' | Sync: '+s.syncPulse+'us':''}</div>
                    </div>`:`<div style="margin-top:6px;font-size:0.7em;color:#666;">Binary: (could not decode)</div>`}
                    <div class="meta">
                        <span>📊 Hits: ${s.hitCount}</span>
                        <span>⚡ Pulses: ${s.pulseCount}</span>
                        <span>🕒 ${fmt(s.lastSeen)} ago</span>
                    </div>
                </div>`;
            });
            sl.innerHTML=h;
        }
        if(d.markedIds&&d.markedIds.length>0){
            let mh='';
            d.markedIds.forEach(id=>{
                const s=d.signals?d.signals.find(x=>x.id===id):null;
                mh+=`<div class="card m"><span class="sid">${id}</span> <span class="badge">📱 TELEGRAM</span>
                    ${s&&s.binaryCode?`<div style="font-family:monospace;font-size:0.7em;color:#ffdd57;margin-top:3px;">${s.binaryCode} (${s.protocol})</div>`:''}
                    <button class="btn btn-u" style="float:right;margin-top:-20px;" onclick="unmk('${id}')">✖</button></div>`;
            });
            ml.innerHTML=mh;
        }else{ml.innerHTML='<div style="text-align:center;color:#666;padding:20px;">No signals marked.</div>';}
    }catch(e){console.error(e);}
}
async function mk(id){await fetch('/api/mark',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({id})});load();}
async function unmk(id){await fetch('/api/unmark',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({id})});load();}
async function clearSig(){await fetch('/api/clear',{method:'POST'});load();}
setInterval(load,2000);load();
</script>
</body>
</html>
)rawliteral";
    server.send(200, "text/html", html);
}

void handleGetSignals() {
    String json = "{\"signals\":[";
    for (size_t i = 0; i < signals.size(); i++) {
        auto& s = signals[i];
        if (i > 0) json += ",";
        json += "{\"id\":\"" + s.id + "\"";
        json += ",\"binaryCode\":\"" + s.binaryCode + "\"";
        json += ",\"protocol\":\"" + s.protocol + "\"";
        json += ",\"codeBits\":" + String(s.codeBits);
        json += ",\"rssi\":" + String(s.rssi);
        json += ",\"hitCount\":" + String(s.hitCount);
        json += ",\"pulseCount\":" + String(s.pulseCount);
        json += ",\"lastSeen\":" + String(millis() - s.lastSeen);
        json += ",\"shortPulse\":" + String(s.shortPulse);
        json += ",\"longPulse\":" + String(s.longPulse);
        json += ",\"syncPulse\":" + String(s.syncPulse);
        json += ",\"marked\":" + String(s.marked ? "true" : "false");
        json += "}";
    }
    json += "],\"markedIds\":[";
    for (size_t i = 0; i < markedIds.size(); i++) {
        if (i > 0) json += ",";
        json += "\"" + markedIds[i] + "\"";
    }
    json += "]}";
    server.send(200, "application/json", json);
}

void handleMark() {
    if (server.hasArg("plain")) {
        String body = server.arg("plain");
        int idx = body.indexOf("\"id\":\"");
        if (idx >= 0) {
            String id = body.substring(idx + 6);
            id = id.substring(0, id.indexOf("\""));
            markedIds.push_back(id);
            for (auto& s : signals) if (s.id == id) s.marked = true;
            // Save to NVS
            String csv = "";
            for (auto& mid : markedIds) { if (!csv.isEmpty()) csv += ","; csv += mid; }
            prefs.putString("marked", csv);
            Serial.printf("[📱] Marked for Telegram: %s\n", id.c_str());
        }
    }
    server.send(200, "application/json", "{\"ok\":true}");
}

void handleUnmark() {
    if (server.hasArg("plain")) {
        String body = server.arg("plain");
        int idx = body.indexOf("\"id\":\"");
        if (idx >= 0) {
            String id = body.substring(idx + 6);
            id = id.substring(0, id.indexOf("\""));
            markedIds.erase(std::remove(markedIds.begin(), markedIds.end(), id), markedIds.end());
            for (auto& s : signals) if (s.id == id) s.marked = false;
            String csv = "";
            for (auto& mid : markedIds) { if (!csv.isEmpty()) csv += ","; csv += mid; }
            prefs.putString("marked", csv);
            Serial.printf("[📱] Unmarked: %s\n", id.c_str());
        }
    }
    server.send(200, "application/json", "{\"ok\":true}");
}

void handleClear() {
    signals.erase(
        std::remove_if(signals.begin(), signals.end(), [](const CapturedSignal& s) { return !s.marked; }),
        signals.end()
    );
    Serial.println("[🗑️] Cleared unmarked signals");
    server.send(200, "application/json", "{\"ok\":true}");
}

// ============================================================
// TX ROLE
// ============================================================
bool lastButtonState = HIGH;
unsigned long lastTxTime = 0;
int txCount = 0;
uint32_t currentCode = DOORBELL_CODE_1;

void setupTX() {
    Serial.println("╔══════════════════════════════════════╗");
    Serial.println("║  🔔 DOORBELL TRANSMITTER (Wokwi)    ║");
    Serial.println("╚══════════════════════════════════════╝");
    Serial.println();

    pinMode(BUTTON_PIN, INPUT_PULLUP);
    pinMode(SIGNAL_PIN, OUTPUT);
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(SIGNAL_PIN, LOW);

    Serial.printf("Button: GPIO%d  |  Signal out: GPIO%d\n", BUTTON_PIN, SIGNAL_PIN);
    Serial.printf("Code: 0x%06X (EV1527, %d bits)\n", currentCode, CODE_BITS);
    Serial.println("Press button to send doorbell signal!");
    Serial.println();
}

void loopTX() {
    bool btn = digitalRead(BUTTON_PIN);

    // Button press (active LOW with pull-up)
    if (btn == LOW && lastButtonState == HIGH) {
        txCount++;
        Serial.printf("\n[🔔] DOORBELL PRESSED! (#%d)\n", txCount);
        Serial.printf("[TX] Sending 0x%06X (%d bits x %d)...", currentCode, CODE_BITS, REPEAT_COUNT);

        digitalWrite(LED_PIN, HIGH);
        transmitCode(currentCode, SIGNAL_PIN);
        digitalWrite(LED_PIN, LOW);

        Serial.println(" SENT!");
        Serial.printf("[TX] Next press in >1s (debounce)\n");
    }
    lastButtonState = btn;

    // Also send automatically every 30s for testing
    if (millis() - lastTxTime >= 30000) {
        lastTxTime = millis();
        txCount++;
        Serial.printf("\n[TX] Auto-send #%d (every 30s)...", txCount);
        digitalWrite(LED_PIN, HIGH);
        transmitCode(currentCode, SIGNAL_PIN);
        digitalWrite(LED_PIN, LOW);
        Serial.println(" SENT!");
    }

    delay(50);  // Debounce
}

// ============================================================
// RX ROLE
// ============================================================
void setupRX() {
    Serial.println("╔══════════════════════════════════════╗");
    Serial.println("║  📡 DOORBELL EXTENDER (Wokwi Sim)   ║");
    Serial.println("╚══════════════════════════════════════╝");
    Serial.println();

    pinMode(SIGNAL_PIN, INPUT);
    pinMode(LED_PIN, OUTPUT);
    pinMode(RETRANSMIT_PIN, OUTPUT);
    digitalWrite(LED_PIN, LOW);
    digitalWrite(RETRANSMIT_PIN, LOW);

    // NVS
    prefs.begin("doorbell", false);
    String csv = prefs.getString("marked", "");
    if (!csv.isEmpty()) {
        int start = 0;
        while (start < (int)csv.length()) {
            int comma = csv.indexOf(',', start);
            if (comma < 0) comma = csv.length();
            String id = csv.substring(start, comma);
            if (!id.isEmpty()) markedIds.push_back(id);
            start = comma + 1;
        }
        Serial.printf("[NVS] Restored %d marked IDs\n", (int)markedIds.size());
    }

    // WiFi AP
    WiFi.softAP("DoorbellExtender");
    delay(500);
    Serial.printf("[WiFi] AP IP: %s\n", WiFi.softAPIP().toString().c_str());

    // Web server
    server.on("/", handleRoot);
    server.on("/api/signals", HTTP_GET, handleGetSignals);
    server.on("/api/mark", HTTP_POST, handleMark);
    server.on("/api/unmark", HTTP_POST, handleUnmark);
    server.on("/api/clear", HTTP_POST, handleClear);
    server.onNotFound([]() { server.sendHeader("Location", "/"); server.send(302); });
    server.begin();
    Serial.printf("[Web] Server started: http://%s\n", WiFi.softAPIP().toString().c_str());

    // ISR
    attachInterrupt(digitalPinToInterrupt(SIGNAL_PIN), signalISR, CHANGE);
    Serial.println("[Ready] Listening on GPIO4 for signals...\n");
}

void loopRX() {
    server.handleClient();
    yield();

    static unsigned long lastCheck = 0;
    if (millis() - lastCheck >= 10) {
        lastCheck = millis();
        checkForSignal();
    }

    // Status every 30s
    static unsigned long lastStatus = 0;
    if (millis() - lastStatus > 30000) {
        lastStatus = millis();
        Serial.println("────────── STATUS ──────────");
        Serial.printf("  Uptime: %lus  |  Heap: %u\n", millis() / 1000, ESP.getFreeHeap());
        Serial.printf("  ISR edges: %lu  |  Signals: %d  |  Marked: %d\n",
                       isrEdgeCount, (int)signals.size(), (int)markedIds.size());
        Serial.println("────────────────────────────");
    }

    delay(1);
}

// ============================================================
// SETUP — Detect role
// ============================================================
void setup() {
    Serial.begin(115200);
    delay(1000);

    // Role detection: TX has a button on GPIO12 (pulled up).
    // In Wokwi, both ESP32s run the same firmware.
    // We detect TX by checking if GPIO12 is connected to a button.
    // Simple heuristic: TX board has the button, RX doesn't.
    // We use chip MAC address to differentiate:
    // Even MAC last byte = RX, Odd = TX
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    myRole = (mac[5] % 2 == 0) ? ROLE_RX : ROLE_TX;

    Serial.printf("\n[SIM] MAC: %02X:%02X:%02X:%02X:%02X:%02X → Role: %s\n",
                   mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                   myRole == ROLE_TX ? "TRANSMITTER" : "RECEIVER");

    if (myRole == ROLE_TX) {
        setupTX();
    } else {
        setupRX();
    }
}

void loop() {
    if (myRole == ROLE_TX) {
        loopTX();
    } else {
        loopRX();
    }
}

