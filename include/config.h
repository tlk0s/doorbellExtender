#pragma once

// ============================================================
// ESP32 + CC1101 Doorbell Extender - Configuration
// ============================================================

// ----- WiFi Configuration -----
#define WIFI_SSID       "YOUR_WIFI_SSID"
#define WIFI_PASSWORD   "YOUR_WIFI_PASSWORD"
#define WIFI_TIMEOUT_MS 15000

// ----- Telegram Bot Configuration -----
#define TELEGRAM_ENABLED      true
#define TELEGRAM_BOT_TOKEN    "YOUR_BOT_TOKEN"
#define TELEGRAM_CHAT_ID      "YOUR_CHAT_ID"
// How often to send telegram (avoid spam), in ms
#define TELEGRAM_COOLDOWN_MS  10000

// ----- CC1101 Pin Configuration (SPI) -----
// ESP32 default VSPI pins
#define CC1101_CS_PIN    5    // Chip Select (CSN)
#define CC1101_GDO0_PIN  4    // GDO0 - Data pin (avoid GPIO2 - it's boot-sensitive!)
#define CC1101_GDO2_PIN  15   // GDO2 - Optional
#define CC1101_SCK_PIN   18   // SPI Clock
#define CC1101_MISO_PIN  19   // SPI MISO
#define CC1101_MOSI_PIN  23   // SPI MOSI

// ----- 433 MHz Signal Configuration -----
// Tuned for Legrand 094250 doorbell (433.92 MHz, ASK/OOK, EV1527-style)
#define SIGNAL_FREQUENCY 433.92  // MHz
#define SIGNAL_MODULATION 2       // ASK/OOK
#define SIGNAL_BANDWIDTH  325.00  // kHz — wide enough for oscillator drift
#define SIGNAL_DATA_RATE  6.0     // kBaud — must be > 1/(shortest_pulse/2)
                                  // 350us short pulse → min ~5.7 kBaud
                                  // Too high (100+) floods ISR and kills WiFi

// ----- Signal Capture Settings -----
#define FIFO_SIZE            20    // FIFO size for unmarked signals (oldest evicted first)
#define MAX_MARKED_IDS       20    // Max IDs that can be marked for repeating (never evicted)
#define SIGNAL_BUFFER_SIZE   512   // Raw signal buffer size
#define CAPTURE_TIMEOUT_MS   5000  // Timeout for signal capture
#define MIN_SIGNAL_LENGTH    48    // Min pulses (24 bits * 2 for EV1527 encoding)
#define MIN_CLUSTER_COVERAGE 0.6   // At least 60% of pulses must fit timing clusters
#define MIN_RSSI             -85   // dBm — Legrand TX is battery powered, can be weak
#define REPEAT_COUNT         5     // How many times to repeat signal
#define REPEAT_DELAY_MS      100   // Delay between repeats

// ----- ISR Pulse Timing Filter -----
// EV1527: short=~350us, long=~1050us, sync=~10850us, gap=~16800us
// Allow generous range: 150us to 25000us
#define PULSE_MIN_US         150   // Shortest valid pulse
#define PULSE_MAX_US         25000 // Longest valid pulse (sync/gap pulses up to ~17ms)

// ----- Debug -----
// Set to 1 to log every rejected signal with details (noisy but useful for debugging)
#define DEBUG_SIGNALS        1

// ----- Web Server -----
#define WEB_SERVER_PORT  80

// ----- LED Indicator (built-in) -----
#define LED_PIN          2    // Most ESP32 boards have LED on GPIO2
#define LED_ENABLED      false

// ----- Preferences namespace -----
#define PREFS_NAMESPACE  "doorbell"
#define PREFS_KEY_IDS    "marked_ids"


