// Step 2: WiFi AP + Web UI test — no CC1101, no interrupts
// Tests if the web server breaks AP connectivity.

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>

WebServer server(80);
DNSServer dnsServer;

const char* HTML = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>DoorBell Test</title>
  <style>
    body { font-family: sans-serif; background: #1a1a2e; color: #eee; text-align: center; padding: 20px; }
    .box { background: #16213e; border-radius: 12px; padding: 20px; margin: 20px auto; max-width: 400px; }
    h1 { color: #4ecca3; }
    .ok { color: #4ecca3; font-size: 2em; }
  </style>
</head>
<body>
  <h1>DoorBell Extender</h1>
  <div class="box">
    <div class="ok">&#x2705; WiFi + Web UI OK</div>
    <p>If you see this, AP and web server work fine.</p>
    <p>Uptime: <span id="up">?</span>s</p>
    <p>Free heap: <span id="heap">?</span> bytes</p>
  </div>
  <script>
    fetch('/status').then(r=>r.json()).then(d=>{
      document.getElementById('up').textContent=d.uptime;
      document.getElementById('heap').textContent=d.heap;
    });
    setInterval(()=>{
      fetch('/status').then(r=>r.json()).then(d=>{
        document.getElementById('up').textContent=d.uptime;
        document.getElementById('heap').textContent=d.heap;
      });
    }, 3000);
  </script>
</body>
</html>
)rawliteral";

void handleRoot() {
    server.send(200, "text/html", HTML);
}

void handleStatus() {
    String json = "{\"uptime\":" + String(millis() / 1000) +
                  ",\"heap\":" + String(ESP.getFreeHeap()) + "}";
    server.send(200, "application/json", json);
}

void setup() {
    Serial.begin(115200);
    delay(2000);

    Serial.println();
    Serial.println("========================================");
    Serial.println("  WiFi AP + WEB UI TEST");
    Serial.println("========================================");

    // Clean slate
    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_OFF);
    delay(500);

    Serial.println("[1] Setting WIFI_AP mode...");
    WiFi.mode(WIFI_AP);
    delay(500);

    // Open AP
    Serial.println("[2] Starting OPEN AP...");
    bool ok = WiFi.softAP("DoorBellTest");
    delay(1000);

    Serial.printf("[3] softAP: %s\n", ok ? "OK" : "FAILED");
    Serial.printf("[4] AP IP: %s\n", WiFi.softAPIP().toString().c_str());

    // DNS captive portal
    dnsServer.setErrorReplyCode(DNSReplyCode::NoError);
    dnsServer.start(53, "*", WiFi.softAPIP());
    Serial.println("[5] DNS captive portal started");

    // Web server
    server.on("/", handleRoot);
    server.on("/status", handleStatus);
    server.onNotFound(handleRoot);  // Captive portal — all URLs go to root
    server.begin();
    Serial.println("[6] Web server started on port 80");

    Serial.println();
    Serial.println(">>> Connect to 'DoorBellTest' (no password)");
    Serial.println(">>> Open http://192.168.4.1");
    Serial.println();
}

void loop() {
    dnsServer.processNextRequest();
    server.handleClient();

    static unsigned long lastPrint = 0;
    static int lastCount = -1;

    int clients = WiFi.softAPgetStationNum();

    if (clients != lastCount) {
        Serial.printf("[AP] Clients: %d -> %d\n", lastCount, clients);
        lastCount = clients;
    }

    if (millis() - lastPrint > 10000) {
        lastPrint = millis();
        Serial.printf("[AP] %d client(s), uptime %lus, heap %u\n",
                       clients, millis() / 1000, ESP.getFreeHeap());
    }

    delay(1);
}


