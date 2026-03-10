# 🎮 Wokwi Simulation — Doorbell Extender

Simulate the entire ESP32 Doorbell Extender project in [Wokwi](https://wokwi.com) without real hardware.

---

## What's Simulated

Since Wokwi doesn't have a CC1101 component, the 433 MHz radio link is replaced by a **GPIO wire** between two ESP32 dev boards:

```
┌─────────────────────┐          GPIO4 wire          ┌─────────────────────┐
│  TX ESP32            ├─────────────────────────────►│  RX ESP32            │
│  "Doorbell Button"   │                              │  "Doorbell Extender" │
│                      │          GND wire            │                      │
│  🔴 Button (GPIO12)  ├─────────────────────────────►│  🟢 RX LED (GPIO2)   │
│  🔴 TX LED (GPIO2)   │                              │  🔵 Retransmit (15)  │
└─────────────────────┘                              └─────────────────────┘
```

| Feature | Real Hardware | Wokwi Simulation |
|---------|--------------|------------------|
| 433 MHz TX/RX | CC1101 module | GPIO wire between ESP32s |
| Doorbell button | Physical doorbell | Push button on GPIO12 |
| Signal encoding | EV1527 over RF | EV1527 over GPIO wire |
| Binary decoding | ✅ Same algorithm | ✅ Same algorithm |
| Web UI | ✅ Full web interface | ✅ Full web interface |
| NVS storage | ✅ Persistent | ✅ Persistent (in sim) |
| Telegram | ✅ Real notifications | ❌ No internet in sim |
| RSSI | Real signal strength | Simulated (-50 dBm) |

---

## Circuit Diagram

### Components

| ID | Component | Purpose |
|----|-----------|---------|
| `rx` | ESP32 DevKit C V4 | Receiver / Doorbell Extender |
| `tx` | ESP32 DevKit C V4 | Transmitter / Doorbell Button |
| `doorbell-btn` | Push Button (red) | Triggers doorbell signal |
| `rx-led` | Green LED + 220Ω | RX status indicator |
| `tx-led` | Red LED + 220Ω | TX active indicator |
| `retransmit-led` | Blue LED + 220Ω | Retransmit indicator |

### Wiring

| From | To | Color | Purpose |
|------|----|-------|---------|
| TX GPIO4 | RX GPIO4 | Purple | Signal data (simulates 433 MHz link) |
| TX GND | RX GND | Black | Common ground |
| Button pin 1 | TX GPIO12 | Orange | Doorbell trigger |
| Button pin 2 | TX GND | Black | Button ground |
| TX GPIO2 | Red LED | Red | TX activity |
| RX GPIO2 | Green LED | Green | RX signal received |
| RX GPIO15 | Blue LED | Blue | Retransmit activity |

---

## How to Run

### Option 1: VS Code + Wokwi Extension (Recommended)

1. Install the [Wokwi for VS Code](https://marketplace.visualstudio.com/items?itemName=Wokwi.wokwi-vscode) extension
2. Build the firmware:
   ```bash
   make wokwi
   ```
3. Open `diagram.json` in VS Code
4. Click the **▶ Play** button
5. Press the red button to send a doorbell signal
6. Open the RX ESP32's serial monitor to see decoded signals
7. Access the web UI via the simulated WiFi

### Option 2: Wokwi CLI

```bash
# Install Wokwi CLI
npm install -g @wokwi/wokwi-cli

# Build firmware
make wokwi

# Run simulation
wokwi-cli --diagram diagram.json
```

### Option 3: Wokwi Web (wokwi.com)

1. Go to [wokwi.com](https://wokwi.com)
2. Create a new ESP32 project
3. Copy the contents of `diagram.json` into the diagram editor
4. Copy `wokwi_sim.cpp` into the code editor
5. Click ▶ Start Simulation

---

## How It Works

### Role Detection

Both ESP32s run the same firmware (`wokwi_sim.cpp`). They detect their role using the **MAC address last byte**:
- Even → **RX** (Receiver / Extender)
- Odd → **TX** (Transmitter / Doorbell)

### Signal Flow

1. **Button press** → TX ESP32 generates EV1527 pulses on GPIO4
2. **GPIO wire** carries the signal to RX ESP32 GPIO4
3. **ISR** on RX captures pulse timings into a ring buffer
4. **Binary decoder** converts pulses to `0`s and `1`s
5. **ID generation** → hex of the decoded binary (e.g., `A5A5A5`)
6. **Web UI** shows the signal with full binary decode info
7. **Retransmit** → RX replays the signal on GPIO15 (blue LED blinks)

### EV1527 Signal

The TX sends code `0xA5A5A5` (24 bits) with standard EV1527 timing:

```
Short: 350µs  |  Long: 1050µs  |  Sync: 10850µs  |  Gap: 16800µs
Binary: 101001011010010101100101
```

---

## Files

| File | Description |
|------|-------------|
| `wokwi_sim.cpp` | Combined TX+RX simulation firmware |
| `diagram.json` | Wokwi circuit diagram (components + wiring) |
| `wokwi.toml` | Wokwi project configuration |
| `platformio.ini` | `[env:wokwi-sim]` build environment |
| `Makefile` | `make wokwi` target |

---

## Expected Behavior

### TX ESP32 Serial Output
```
[SIM] MAC: XX:XX:XX:XX:XX:XX → Role: TRANSMITTER

╔══════════════════════════════════════╗
║  🔔 DOORBELL TRANSMITTER (Wokwi)    ║
╚══════════════════════════════════════╝

Button: GPIO12  |  Signal out: GPIO4
Code: 0xA5A5A5 (EV1527, 24 bits)
Press button to send doorbell signal!

[🔔] DOORBELL PRESSED! (#1)
[TX] Sending 0xA5A5A5 (24 bits x 4)... SENT!
```

### RX ESP32 Serial Output
```
[SIM] MAC: XX:XX:XX:XX:XX:XX → Role: RECEIVER

╔══════════════════════════════════════╗
║  📡 DOORBELL EXTENDER (Wokwi Sim)   ║
╚══════════════════════════════════════╝

[WiFi] AP IP: 192.168.4.1
[Web] Server started: http://192.168.4.1
[Ready] Listening on GPIO4 for signals...

════════════════════════════════════════════════════
  📡 SIGNAL RECEIVED  |  ID: A5A5A5
────────────────────────────────────────────────────
  Protocol:   EV1527
  Binary:     101001011010010101100101 (24 bits)
  Short:      350 us  |  Long: 1050 us  |  Ratio: 3.0:1
  Sync:       10850 us
  Frames:     4
════════════════════════════════════════════════════
[!] Retransmitting signal A5A5A5...
```

---

## Limitations

- **No RF** — The 433 MHz radio link is simulated by a GPIO wire
- **No Telegram** — Wokwi doesn't have real internet access
- **RSSI is fake** — Always shows -50 dBm
- **Single firmware** — Both ESP32s run the same code, role detected by MAC
- **No CC1101 SPI** — The CC1101 library is not used in simulation

