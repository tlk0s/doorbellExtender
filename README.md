# 🔔 ESP32 Doorbell Extender

A 433 MHz doorbell signal repeater/extender using **ESP32** and **CC1101** module. Captures doorbell signals, decodes them to binary, allows you to select which ones to repeat, and sends Telegram notifications when the doorbell is pressed.

## Features

- 📡 **Signal Capture** — Listens for 433 MHz signals and displays them in a web UI
- 🔢 **Binary Decoding** — Decodes raw pulses to binary (EV1527, PT2262, generic OOK)
- 🔁 **Auto Retransmit** — Automatically replays all received signals (extends range)
- 🌐 **Web Interface** — Real-time UI to view captured signals with binary decode info
- 💾 **Persistent Storage** — Marked IDs survive restarts (NVS flash)
- 📱 **Telegram Bot** — Get notified on your phone when a marked doorbell signal is detected
- 📶 **WiFi Connected** — Access the web UI from your network
- 🔧 **AP Mode Fallback** — Auto-creates hotspot if WiFi not configured

## Project Structure

```
doorBellExtender/
├── src/                    # Main firmware source
│   ├── main.cpp
│   ├── signal_manager.cpp
│   ├── storage_manager.cpp
│   ├── telegram_notifier.cpp
│   └── web_ui.cpp
├── include/                # Headers & configuration
│   ├── config.h
│   ├── signal_manager.h
│   ├── storage_manager.h
│   ├── telegram_notifier.h
│   └── web_ui.h
├── scripts/                # Python analysis tools
│   ├── decode_signals.py
│   ├── analyze_repeats.py
│   └── signalsCheck.py
├── tests/                  # Test sketches & docs
│   ├── test_tx.cpp         # 433 MHz test transmitter
│   ├── test_cc1101_diag.cpp# CC1101 SPI diagnostic
│   ├── test_wifi_ap.cpp    # WiFi AP connectivity test
│   └── TEST_TX.md
├── wokwi/                  # Wokwi simulation
│   ├── wokwi_sim.cpp
│   ├── diagram.json
│   ├── wokwi.toml
│   └── WOKWI_SIM.md
├── logs/                   # Serial monitor logs
├── data/                   # SPIFFS filesystem data
├── platformio.ini          # PlatformIO configuration
├── Makefile                # Build system
└── README.md
```

## Hardware Required

| Component | Description |
|-----------|-------------|
| ESP32 Dev Board | Any ESP32 development board |
| CC1101 Module | 433 MHz transceiver module |
| Jumper Wires | For connections |
| Breadboard | Optional, for prototyping |

## Wiring Diagram

### CC1101 → ESP32 (SPI)

```
CC1101 Pin    ESP32 Pin    Description
─────────────────────────────────────────
VCC           3.3V         Power (3.3V ONLY!)
GND           GND          Ground
CSN           GPIO 5       Chip Select
SCK           GPIO 18      SPI Clock
MOSI          GPIO 23      SPI MOSI
MISO          GPIO 19      SPI MISO
GDO0          GPIO 4       Data pin
GDO2          GPIO 15      Optional
```

```
                    ┌──────────────┐
                    │    ESP32     │
                    │              │
    CC1101          │  GPIO 5  ◄──┤── CSN
    ┌─────┐         │  GPIO 18 ◄──┤── SCK
    │     │──VCC───►│  3.3V       │
    │     │──GND───►│  GND        │
    │     │──CSN───►│  GPIO 5     │
    │     │──SCK───►│  GPIO 18    │
    │     │──MOSI──►│  GPIO 23    │
    │     │──MISO──►│  GPIO 19    │
    │     │──GDO0──►│  GPIO 4     │
    └─────┘         │             │
                    └──────────────┘
```

> ⚠️ **Important:** CC1101 operates at **3.3V only**. Do NOT connect to 5V!

## Quick Start

```bash
# 1. Clone/download the project
cd doorBellExtender

# 2. Build the firmware
make build

# 3. Upload to ESP32 (hold BOOT button when prompted)
make upload

# 4. Monitor serial output
make monitor

# 5. Or do all at once
make deploy
```

## Make Commands

### Core

| Command | Description |
|---------|-------------|
| `make build` | Compile firmware |
| `make upload` | Upload firmware to ESP32 |
| `make monitor` | Open serial monitor |
| `make log` | Monitor + save output to `logs/` with timestamp |
| `make deploy` | Build + Upload + Monitor |
| `make clean` | Clean build files |

### Filesystem & Recovery

| Command | Description |
|---------|-------------|
| `make fs-build` | Build SPIFFS filesystem image |
| `make fs-upload` | Upload SPIFFS filesystem |
| `make full-deploy` | Firmware + filesystem + monitor |
| `make erase` | Erase ESP32 flash completely |
| `make erase-upload` | Erase flash then upload (recovery) |

### Signal Analysis (Python)

| Command | Description |
|---------|-------------|
| `make decode` | Decode & analyze all signal logs |
| `make decode-json` | Decode logs → JSON output |
| `make decode-csv` | Decode logs → CSV output |
| `make decode-brief` | Summary only, no raw pulses |
| `make analyze` | Signal repetition & noise analysis |

### Test Sketches

| Command | Description |
|---------|-------------|
| `make wifi-test` | Minimal WiFi AP test (no CC1101) |
| `make tx-test` | 433 MHz test transmitter (second ESP32) |
| `make cc1101-diag` | CC1101 SPI diagnostic tool |
| `make wokwi` | Build Wokwi simulation firmware |

## Configuration

### Option 1: Edit `include/config.h` (before flashing)

```cpp
#define WIFI_SSID       "YourWiFiName"
#define WIFI_PASSWORD   "YourWiFiPassword"
#define TELEGRAM_BOT_TOKEN  "123456:ABC-DEF..."
#define TELEGRAM_CHAT_ID    "123456789"
```

### Option 2: Web UI (after flashing)

1. Connect to the `DoorbellExtender` WiFi AP (open network, no password)
2. Open `http://192.168.4.1` in your browser
3. Enter WiFi and Telegram credentials in the Configuration section
4. Save and restart

## Usage

### Signal Capture & Binary Decoding

1. Power up the ESP32 — starts listening immediately
2. Press your doorbell near the device
3. The signal appears in the Web UI with:
   - **Hex ID** derived from decoded binary
   - **Binary code** (e.g., `101001011010010101100101`)
   - **Protocol** detection (EV1527, PT2262, generic OOK)
   - **Pulse timing** (short, long, sync, ratio)
4. Same doorbell button always produces the **same binary code and ID**

### Telegram Notifications

1. Find your doorbell signal in the "Captured Signals" list
2. Click **📱 Notify** to enable Telegram notifications for that signal
3. When that signal is detected, you receive a Telegram message with full details

### How Retransmission Works

- **All** received signals are automatically retransmitted (extends range)
- **Marked** signals also trigger a Telegram notification
- Marked IDs are saved to NVS flash and survive restarts

### Telegram Setup

1. Message [@BotFather](https://t.me/botfather) on Telegram → `/newbot`
2. Copy the bot token
3. Send a message to your new bot
4. Visit `https://api.telegram.org/bot<TOKEN>/getUpdates` → find your `chat_id`
5. Enter both in the Web UI or `config.h`

## Troubleshooting

| Issue | Solution |
|-------|----------|
| Upload fails / MD5 mismatch | Disconnect CC1101 from ESP32 during upload |
| CC1101 not detected | Run `make cc1101-diag` to test SPI wiring |
| No signals captured | Check antenna on CC1101, move closer to doorbell |
| WiFi won't connect | Run `make wifi-test` to verify WiFi independently |
| Binary: (could not decode) | Signal may be non-standard OOK; raw pulses still captured |
| Telegram not working | Verify bot token and chat ID, check WiFi connection |

## License

MIT
