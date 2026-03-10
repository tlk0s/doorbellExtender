// ============================================================
// ESP32 + CC1101 — Test 433 MHz Transmitter
// Sends a hardcoded EV1527-style signal every 30 seconds
// Uses the proven SmartRC-CC1101 library TX method
//
// Upload to a SECOND ESP32+CC1101 with: make tx-test
//
// WITHOUT CC1101: Falls back to raw GPIO on GDO0 pin.
//   To test: connect TX ESP32 GPIO4 → RX ESP32 CC1101 GDO0 (GPIO4)
//   Also connect GND of both ESP32s together!
//   This injects the signal directly into the receiver's interrupt pin.
// ============================================================

#include <Arduino.h>
#include <SPI.h>
#include <ELECHOUSE_CC1101_SRC_DRV.h>

// ----- CC1101 Pin Configuration -----
#define CC1101_CS_PIN    5
#define CC1101_GDO0_PIN  4
#define CC1101_GDO2_PIN  15
#define CC1101_SCK_PIN   18
#define CC1101_MISO_PIN  19
#define CC1101_MOSI_PIN  23

// ----- TX Output Pin -----
// With CC1101: uses GDO0 (GPIO4) to control the PA
// Without CC1101: uses this pin for raw GPIO output
// Connect TX_OUT_PIN → receiver ESP32 GPIO4 (the CC1101 GDO0 input)
// ⚠️ Disconnect the CC1101 GDO0 wire from receiver GPIO4 first!
#define TX_OUT_PIN       2     // GPIO2 = onboard LED on most ESP32 boards

// ----- TX Power -----
#define TX_POWER         10    // dBm (max for CC1101 at 433 MHz)

// ----- Timing -----
#define TX_INTERVAL_MS   30000  // Send every 30 seconds

// ----- EV1527 Protocol Parameters -----
// Short pulse ~350us, Long pulse ~1050us (ratio 1:3)
// Sync: 1 short HIGH + 31 short LOW
#define EV1527_SHORT     350    // Short pulse duration (us)
#define EV1527_LONG      1050   // Long pulse = 3 * short
#define EV1527_SYNC_LOW  10850  // Sync low = 31 * short

// ----- Test code: 24-bit EV1527 -----
// Full 24-bit code: 0xA5A5A5
#define TEST_CODE        0xA5A5A5
#define CODE_BITS        24
#define REPEAT_COUNT     6      // Real doorbells send 4-8 repeats

unsigned long lastTxTime = 0;
int txCount = 0;
bool cc1101Ready = false;

// Returns the active TX output pin
int txPin() {
    return cc1101Ready ? CC1101_GDO0_PIN : TX_OUT_PIN;
}

// Transmit a single EV1527 frame using direct OOK modulation
// CC1101 in TX+async mode: GDO0 HIGH = carrier ON, LOW = carrier OFF
void sendEV1527Frame(uint32_t code, int bits) {
    int pin = txPin();

    // Sync pulse: short HIGH + long LOW
    digitalWrite(pin, HIGH);
    delayMicroseconds(EV1527_SHORT);
    digitalWrite(pin, LOW);
    delayMicroseconds(EV1527_SYNC_LOW);

    // Data bits, MSB first
    for (int i = bits - 1; i >= 0; i--) {
        if (code & (1UL << i)) {
            // Bit 1: long HIGH + short LOW
            digitalWrite(pin, HIGH);
            delayMicroseconds(EV1527_LONG);
            digitalWrite(pin, LOW);
            delayMicroseconds(EV1527_SHORT);
        } else {
            // Bit 0: short HIGH + long LOW
            digitalWrite(pin, HIGH);
            delayMicroseconds(EV1527_SHORT);
            digitalWrite(pin, LOW);
            delayMicroseconds(EV1527_LONG);
        }
    }

    // Ensure carrier off at end
    digitalWrite(pin, LOW);
}

void transmit() {
    Serial.printf("[TX] Sending 0x%06X (%d bits x %d)...", TEST_CODE, CODE_BITS, REPEAT_COUNT);
    Serial.flush();

    int pin = txPin();

    if (cc1101Ready) {
        ELECHOUSE_cc1101.SetTx();
        delay(1);  // Let PA settle
    }

    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);

    for (int r = 0; r < REPEAT_COUNT; r++) {
        sendEV1527Frame(TEST_CODE, CODE_BITS);
    }

    digitalWrite(pin, LOW);

    if (cc1101Ready) {
        ELECHOUSE_cc1101.setSidle();
    }

    Serial.println(" SENT");
    Serial.flush();
}

bool initCC1101() {
    Serial.println("[1] Setting SPI pins...");
    Serial.flush();
    ELECHOUSE_cc1101.setSpiPin(CC1101_SCK_PIN, CC1101_MISO_PIN, CC1101_MOSI_PIN, CC1101_CS_PIN);

    Serial.println("[2] Setting GDO pins...");
    Serial.flush();
    ELECHOUSE_cc1101.setGDO(CC1101_GDO0_PIN, CC1101_GDO2_PIN);

    // Manual SPI test first
    Serial.println("[3] Testing SPI...");
    Serial.flush();

    SPI.begin(CC1101_SCK_PIN, CC1101_MISO_PIN, CC1101_MOSI_PIN, CC1101_CS_PIN);
    pinMode(CC1101_CS_PIN, OUTPUT);
    digitalWrite(CC1101_CS_PIN, HIGH);
    delay(10);

    digitalWrite(CC1101_CS_PIN, LOW);
    delayMicroseconds(10);
    SPI.transfer(0x31 | 0xC0);
    uint8_t version = SPI.transfer(0x00);
    digitalWrite(CC1101_CS_PIN, HIGH);

    Serial.printf("[3] Version reg: 0x%02X", version);
    if (version == 0x14 || version == 0x04) {
        Serial.println(" — CC1101 found!");
    } else {
        Serial.println(" — NO CC1101");
        Serial.printf("    Wiring: CS=%d SCK=%d MISO=%d MOSI=%d GDO0=%d\n",
                       CC1101_CS_PIN, CC1101_SCK_PIN, CC1101_MISO_PIN, CC1101_MOSI_PIN, CC1101_GDO0_PIN);
        return false;
    }
    Serial.flush();

    Serial.println("[4] Library init...");
    Serial.flush();

    if (!ELECHOUSE_cc1101.getCC1101()) {
        Serial.println("    getCC1101() failed");
        return false;
    }

    ELECHOUSE_cc1101.Init();
    ELECHOUSE_cc1101.setMHZ(433.92);
    ELECHOUSE_cc1101.setModulation(2);       // ASK/OOK
    ELECHOUSE_cc1101.setDeviation(0);
    ELECHOUSE_cc1101.setDRate(512);          // High baud for raw OOK bitbanging
    ELECHOUSE_cc1101.setRxBW(812.5);        // Wide (irrelevant for TX)
    ELECHOUSE_cc1101.setSyncMode(0);         // No sync word
    ELECHOUSE_cc1101.setPktFormat(3);        // Async serial — GDO0 controls PA
    ELECHOUSE_cc1101.setLengthConfig(2);     // Infinite packet length
    ELECHOUSE_cc1101.setCCMode(false);       // Transparent mode
    ELECHOUSE_cc1101.setPA(TX_POWER);        // Max TX power

    Serial.printf("[5] Ready: 433.92 MHz, OOK, %d dBm\n", TX_POWER);
    Serial.flush();
    return true;
}

void setup() {
    Serial.begin(115200);
    delay(3000);
    Serial.flush();

    Serial.println();
    Serial.println("╔══════════════════════════════════════╗");
    Serial.println("║  433 MHz TEST TRANSMITTER            ║");
    Serial.println("║  EV1527 code: 0xA5A5A5               ║");
    Serial.println("║  Interval: every 30 seconds          ║");
    Serial.println("╚══════════════════════════════════════╝");
    Serial.println();
    Serial.flush();

    cc1101Ready = initCC1101();

    if (!cc1101Ready) {
        Serial.println("\n⚠️  CC1101 NOT FOUND — raw GPIO fallback");
        Serial.printf("   Output pin: GPIO%d (onboard LED will blink)\n", TX_OUT_PIN);
        Serial.println("");
        Serial.println("   WIRING FOR LOOPBACK TEST:");
        Serial.printf("   1. On RECEIVER ESP32: disconnect CC1101 GDO0 wire from GPIO4\n");
        Serial.printf("   2. Wire: TX ESP32 GPIO%d → RX ESP32 GPIO4\n", TX_OUT_PIN);
        Serial.println("   3. Wire: TX ESP32 GND   → RX ESP32 GND");
        Serial.println("   4. On receiver you should see the same signal ID every 30s");
    }

    Serial.printf("\nMode: %s\n", cc1101Ready ? "CC1101 (433.92 MHz)" : "RAW GPIO");
    Serial.printf("Output pin: GPIO%d\n", cc1101Ready ? CC1101_GDO0_PIN : TX_OUT_PIN);
    Serial.printf("Code: 0x%06X  |  EV1527 short=%dus long=%dus\n", TEST_CODE, EV1527_SHORT, EV1527_LONG);
    Serial.printf("Repeats: %d  |  Interval: %ds\n", REPEAT_COUNT, TX_INTERVAL_MS / 1000);

    // Print expected pulse pattern so user can match with receiver
    Serial.println("\nExpected receiver pulse pattern per frame:");
    Serial.printf("  Sync: %d(H) + %d(L)\n", EV1527_SHORT, EV1527_SYNC_LOW);
    Serial.print("  Bits (MSB first): ");
    for (int i = CODE_BITS - 1; i >= 0; i--) {
        Serial.print((TEST_CODE >> i) & 1);
    }
    Serial.println();
    Serial.printf("  Total pulses per frame: %d (1 sync + %d data = %d)\n",
                   1 + CODE_BITS * 2 + 1, CODE_BITS, 2 + CODE_BITS * 2);
    Serial.printf("  Total pulses per TX: %d (x%d repeats)\n",
                   (2 + CODE_BITS * 2) * REPEAT_COUNT, REPEAT_COUNT);
    Serial.println();
    Serial.flush();

    // First transmission immediately
    transmit();
    txCount = 1;
    lastTxTime = millis();
}

void loop() {
    if (millis() - lastTxTime >= TX_INTERVAL_MS) {
        txCount++;
        Serial.printf("[TX] #%d (uptime %lus) ", txCount, millis() / 1000);
        transmit();
        lastTxTime = millis();
    }
    delay(100);
}
