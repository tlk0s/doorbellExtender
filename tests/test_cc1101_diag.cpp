// ============================================================
// CC1101 SPI Diagnostic Tool
// Tests every aspect of CC1101 connection on ESP32
// Upload with: make cc1101-diag
// ============================================================

#include <Arduino.h>
#include <SPI.h>

// ----- Pin Configuration -----
// Change these to match YOUR wiring!
#define CC1101_CS_PIN    5
#define CC1101_SCK_PIN   18
#define CC1101_MISO_PIN  19
#define CC1101_MOSI_PIN  23
#define CC1101_GDO0_PIN  4
#define CC1101_GDO2_PIN  15

// CC1101 Register addresses
#define CC1101_PARTNUM   0x30  // Should return 0x00
#define CC1101_VERSION   0x31  // Should return 0x14 or 0x04
#define CC1101_STATUS    0x35  // Chip status byte
#define CC1101_SRES      0x30  // Strobe: reset

void printBinary(uint8_t val) {
    for (int i = 7; i >= 0; i--) {
        Serial.print((val >> i) & 1);
    }
}

uint8_t spiRead(uint8_t addr) {
    digitalWrite(CC1101_CS_PIN, LOW);
    delayMicroseconds(5);
    uint8_t status = SPI.transfer(addr | 0xC0);  // Read single, burst
    uint8_t val = SPI.transfer(0x00);
    digitalWrite(CC1101_CS_PIN, HIGH);
    return val;
}

uint8_t spiStrobe(uint8_t addr) {
    digitalWrite(CC1101_CS_PIN, LOW);
    delayMicroseconds(5);
    uint8_t status = SPI.transfer(addr);
    digitalWrite(CC1101_CS_PIN, HIGH);
    return status;
}

void spiWrite(uint8_t addr, uint8_t val) {
    digitalWrite(CC1101_CS_PIN, LOW);
    delayMicroseconds(5);
    SPI.transfer(addr);
    SPI.transfer(val);
    digitalWrite(CC1101_CS_PIN, HIGH);
}

void setup() {
    Serial.begin(115200);
    delay(3000);

    Serial.println();
    Serial.println("╔══════════════════════════════════════════╗");
    Serial.println("║  CC1101 SPI DIAGNOSTIC TOOL              ║");
    Serial.println("╚══════════════════════════════════════════╝");
    Serial.println();

    // ---- TEST 1: Pin configuration ----
    Serial.println("═══ TEST 1: Pin Configuration ═══");
    Serial.printf("  CS   (CSN):  GPIO %d\n", CC1101_CS_PIN);
    Serial.printf("  SCK  (CLK):  GPIO %d\n", CC1101_SCK_PIN);
    Serial.printf("  MISO (SO):   GPIO %d\n", CC1101_MISO_PIN);
    Serial.printf("  MOSI (SI):   GPIO %d\n", CC1101_MOSI_PIN);
    Serial.printf("  GDO0:        GPIO %d\n", CC1101_GDO0_PIN);
    Serial.printf("  GDO2:        GPIO %d\n", CC1101_GDO2_PIN);
    Serial.println();

    // ---- TEST 2: Check pin states before SPI init ----
    Serial.println("═══ TEST 2: Raw Pin States (before SPI) ═══");
    pinMode(CC1101_CS_PIN, INPUT);
    pinMode(CC1101_SCK_PIN, INPUT);
    pinMode(CC1101_MISO_PIN, INPUT);
    pinMode(CC1101_MOSI_PIN, INPUT);
    pinMode(CC1101_GDO0_PIN, INPUT);
    pinMode(CC1101_GDO2_PIN, INPUT);
    delay(10);

    Serial.printf("  CS   = %d  (expect: floating/HIGH)\n", digitalRead(CC1101_CS_PIN));
    Serial.printf("  SCK  = %d  (expect: floating/LOW)\n", digitalRead(CC1101_SCK_PIN));
    Serial.printf("  MISO = %d  (expect: floating or driven by CC1101)\n", digitalRead(CC1101_MISO_PIN));
    Serial.printf("  MOSI = %d  (expect: floating)\n", digitalRead(CC1101_MOSI_PIN));
    Serial.printf("  GDO0 = %d  (expect: driven by CC1101)\n", digitalRead(CC1101_GDO0_PIN));
    Serial.printf("  GDO2 = %d  (expect: driven by CC1101)\n", digitalRead(CC1101_GDO2_PIN));
    Serial.println();

    // ---- TEST 3: SPI bus initialization ----
    Serial.println("═══ TEST 3: SPI Bus Init ═══");
    pinMode(CC1101_CS_PIN, OUTPUT);
    digitalWrite(CC1101_CS_PIN, HIGH);  // Deselect
    delay(10);

    SPI.begin(CC1101_SCK_PIN, CC1101_MISO_PIN, CC1101_MOSI_PIN, CC1101_CS_PIN);
    SPI.setFrequency(1000000);  // 1 MHz — slow for reliability
    SPI.setBitOrder(MSBFIRST);
    SPI.setDataMode(SPI_MODE0);
    Serial.println("  SPI started at 1 MHz, MODE0, MSBFIRST");
    Serial.println();

    // ---- TEST 4: CS line toggle ----
    Serial.println("═══ TEST 4: CS Line Toggle ═══");
    Serial.printf("  CS HIGH: MISO = %d\n", digitalRead(CC1101_MISO_PIN));
    digitalWrite(CC1101_CS_PIN, LOW);
    delayMicroseconds(100);
    Serial.printf("  CS LOW:  MISO = %d  (CC1101 should pull MISO low when ready)\n", digitalRead(CC1101_MISO_PIN));
    digitalWrite(CC1101_CS_PIN, HIGH);
    delay(1);
    Serial.println();

    // ---- TEST 5: Manual reset strobe ----
    Serial.println("═══ TEST 5: Reset CC1101 (SRES strobe) ═══");
    // Full reset sequence per CC1101 datasheet
    digitalWrite(CC1101_CS_PIN, HIGH);
    delayMicroseconds(10);
    digitalWrite(CC1101_CS_PIN, LOW);
    delayMicroseconds(10);
    digitalWrite(CC1101_CS_PIN, HIGH);
    delayMicroseconds(50);

    // Now do SRES
    digitalWrite(CC1101_CS_PIN, LOW);
    // Wait for MISO to go low (chip ready)
    unsigned long waitStart = millis();
    while (digitalRead(CC1101_MISO_PIN) == HIGH && millis() - waitStart < 100) {
        delayMicroseconds(10);
    }
    if (digitalRead(CC1101_MISO_PIN) == HIGH) {
        Serial.println("  ⚠️  MISO did not go LOW — CC1101 may not be responding");
        Serial.println("     (MISO stuck HIGH = not connected or wrong pin)");
    } else {
        Serial.println("  ✅ MISO went LOW — CC1101 is responding to CS");
    }

    uint8_t resetStatus = SPI.transfer(0x30);  // SRES strobe
    digitalWrite(CC1101_CS_PIN, HIGH);
    delay(10);  // Wait for reset
    Serial.printf("  Reset status byte: 0x%02X (", resetStatus);
    printBinary(resetStatus);
    Serial.println(")");
    Serial.println();

    // ---- TEST 6: Read version and partnum registers ----
    Serial.println("═══ TEST 6: Read Identification Registers ═══");

    uint8_t partnum = spiRead(CC1101_PARTNUM);
    uint8_t version = spiRead(CC1101_VERSION);

    Serial.printf("  PARTNUM (0x30): 0x%02X  (expect: 0x00)\n", partnum);
    Serial.printf("  VERSION (0x31): 0x%02X  (expect: 0x14 or 0x04)\n", version);

    if (version == 0x14) {
        Serial.println("  ✅ CC1101 detected! (version 0x14)");
    } else if (version == 0x04) {
        Serial.println("  ✅ CC1101 detected! (version 0x04)");
    } else if (version == 0xFF) {
        Serial.println("  ❌ Got 0xFF — MISO not connected or wrong pin");
    } else if (version == 0x00) {
        Serial.println("  ❌ Got 0x00 — CS or SCK not connected");
    } else {
        Serial.printf("  ❓ Unexpected version 0x%02X — wrong chip or bad SPI\n", version);
    }
    Serial.println();

    // ---- TEST 7: Read multiple registers for consistency ----
    Serial.println("═══ TEST 7: Register Consistency (read 5 times) ═══");
    bool consistent = true;
    for (int i = 0; i < 5; i++) {
        uint8_t v = spiRead(CC1101_VERSION);
        uint8_t p = spiRead(CC1101_PARTNUM);
        Serial.printf("  Read %d: PARTNUM=0x%02X VERSION=0x%02X\n", i + 1, p, v);
        if (v != version || p != partnum) consistent = false;
        delay(10);
    }
    if (consistent) {
        Serial.println("  ✅ Consistent reads");
    } else {
        Serial.println("  ⚠️  Inconsistent reads — loose connection or noise");
    }
    Serial.println();

    // ---- TEST 8: Write and readback test ----
    Serial.println("═══ TEST 8: Write/Read Test (CHANNR register) ═══");
    uint8_t origVal = spiRead(0x0A);  // CHANNR register
    Serial.printf("  Original CHANNR: 0x%02X\n", origVal);

    spiWrite(0x0A, 0xAB);
    delay(1);
    uint8_t readBack = spiRead(0x0A);
    Serial.printf("  Wrote 0xAB, read back: 0x%02X\n", readBack);

    if (readBack == 0xAB) {
        Serial.println("  ✅ Write/read OK — full SPI communication works!");
    } else if (readBack == 0xFF) {
        Serial.println("  ❌ Read 0xFF — MISO not connected");
    } else if (readBack == 0x00) {
        Serial.println("  ❌ Read 0x00 — SPI not working");
    } else {
        Serial.printf("  ⚠️  Read 0x%02X instead of 0xAB — partial SPI issue\n", readBack);
    }

    // Restore original value
    spiWrite(0x0A, origVal);
    Serial.println();

    // ---- TEST 9: GDO0/GDO2 pin state ----
    Serial.println("═══ TEST 9: GDO Pin States ═══");
    pinMode(CC1101_GDO0_PIN, INPUT);
    pinMode(CC1101_GDO2_PIN, INPUT);
    delay(10);

    int gdo0 = digitalRead(CC1101_GDO0_PIN);
    int gdo2 = digitalRead(CC1101_GDO2_PIN);
    Serial.printf("  GDO0 (GPIO%d): %d\n", CC1101_GDO0_PIN, gdo0);
    Serial.printf("  GDO2 (GPIO%d): %d\n", CC1101_GDO2_PIN, gdo2);

    // Toggle GDO0 config to verify it changes
    // Write IOCFG0 register (0x02) to 0x2E = high impedance
    spiWrite(0x02, 0x2E);
    delay(10);
    int gdo0_hiz = digitalRead(CC1101_GDO0_PIN);
    // Write IOCFG0 to 0x06 = sync word match (default)
    spiWrite(0x02, 0x06);
    delay(10);
    int gdo0_sync = digitalRead(CC1101_GDO0_PIN);
    Serial.printf("  GDO0 in Hi-Z mode: %d, in Sync mode: %d\n", gdo0_hiz, gdo0_sync);
    if (gdo0_hiz != gdo0_sync) {
        Serial.println("  ✅ GDO0 responds to config changes");
    } else {
        Serial.println("  ⚠️  GDO0 didn't change — may not be connected");
    }
    Serial.println();

    // ---- SUMMARY ----
    Serial.println("═══════════════════════════════════════════");
    Serial.println("  SUMMARY");
    Serial.println("═══════════════════════════════════════════");

    if (version == 0x14 || version == 0x04) {
        if (readBack == 0xAB) {
            Serial.println("  ✅ CC1101 is FULLY WORKING");
            Serial.println("     SPI communication OK, registers readable/writable");
        } else {
            Serial.println("  ⚠️  CC1101 detected but SPI writes fail");
            Serial.println("     Check MOSI connection");
        }
    } else if (version == 0xFF) {
        Serial.println("  ❌ CC1101 NOT DETECTED — MISO issue");
        Serial.println("");
        Serial.println("  Possible causes:");
        Serial.println("  1. MISO wire not connected to GPIO 19");
        Serial.println("  2. MISO connected to wrong ESP32 pin");
        Serial.println("  3. CC1101 module not powered (check 3.3V and GND)");
        Serial.println("  4. CC1101 module damaged");
        Serial.println("");
        Serial.println("  Try:");
        Serial.println("  - Measure 3.3V on CC1101 VCC pin with multimeter");
        Serial.println("  - Check continuity of MISO wire");
        Serial.println("  - Try swapping MISO and MOSI wires");
    } else if (version == 0x00) {
        Serial.println("  ❌ CC1101 NOT DETECTED — CS/SCK issue");
        Serial.println("");
        Serial.println("  Possible causes:");
        Serial.println("  1. CS (CSN) wire not connected to GPIO 5");
        Serial.println("  2. SCK wire not connected to GPIO 18");
        Serial.println("  3. CC1101 module not powered");
    } else {
        Serial.printf("  ❓ Unknown version 0x%02X — possible wrong chip\n", version);
    }

    Serial.println("═══════════════════════════════════════════");
    Serial.println();
    Serial.println("Looping — will re-read version every 5s...");
    Serial.println("(wiggle wires to find bad connections)\n");
}

void loop() {
    static unsigned long lastCheck = 0;
    if (millis() - lastCheck > 5000) {
        lastCheck = millis();
        uint8_t v = spiRead(CC1101_VERSION);
        uint8_t p = spiRead(CC1101_PARTNUM);
        int miso = digitalRead(CC1101_MISO_PIN);
        Serial.printf("[%lus] VERSION=0x%02X  PARTNUM=0x%02X  MISO=%d  %s\n",
                       millis() / 1000, v, p, miso,
                       (v == 0x14 || v == 0x04) ? "✅" : "❌");
    }
    delay(100);
}

