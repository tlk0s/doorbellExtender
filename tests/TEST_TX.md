# 📡 433 MHz Test Transmitter — ESP-WROOM-32 + CC1101

Test sketch that sends a hardcoded EV1527-style 433 MHz signal every 30 seconds.  
Used to verify the [Doorbell Extender](README.md) receiver is working correctly.

---

## Hardware

| Component | Model | Notes |
|-----------|-------|-------|
| MCU | **ESP-WROOM-32** | Any ESP32 dev board works |
| Radio | **CC1101 433 MHz** | Must be the 433 MHz variant |
| Antenna | 17.3 cm wire | Solder to CC1101 ANT pad |
| USB Cable | Micro-USB | For upload + serial monitor |

---

## Wiring: CC1101 → ESP-WROOM-32

```
CC1101 Pin    ESP32 GPIO    VSPI Function    Wire Color (suggested)
──────────────────────────────────────────────────────────────────
VCC           3.3V          Power            🔴 Red
GND           GND           Ground           ⚫ Black
CSN (CS)      GPIO 5        SS               🟡 Yellow
SCK           GPIO 18       SCLK             🟠 Orange
MOSI (SI)     GPIO 23       MOSI             🔵 Blue
MISO (SO)     GPIO 19       MISO             🟢 Green
GDO0          GPIO 4        Data/IRQ         ⚪ White
GDO2          GPIO 15       (optional)       🟤 Brown
```

### Wiring Diagram (ASCII)

```
    ESP-WROOM-32                    CC1101 Module
    ┌──────────────────┐            ┌─────────────┐
    │                  │            │             │
    │  3.3V ──────────────────────► VCC           │
    │  GND  ──────────────────────► GND           │
    │                  │            │             │
    │  GPIO 5  (SS)  ─────────────► CSN           │
    │  GPIO 18 (SCLK)─────────────► SCK           │
    │  GPIO 23 (MOSI)─────────────► MOSI (SI)     │
    │  GPIO 19 (MISO)◄────────────  MISO (SO)     │
    │                  │            │             │
    │  GPIO 4  (DATA)─────────────► GDO0          │
    │  GPIO 15 (opt) ─────────────► GDO2          │
    │                  │            │             │
    │  USB ◄── Serial Monitor      │  ANT ~~~    │
    └──────────────────┘            └─────────────┘
                                         │
                                    17.3cm wire
                                    (433 MHz antenna)
```

### ⚠️ Important Wiring Notes

1. **3.3V ONLY** — CC1101 is **not** 5V tolerant. Use the 3.3V pin, **never** VIN/5V.
2. **VSPI Bus** — ESP-WROOM-32 has two SPI buses. We use VSPI (GPIO 18/19/23/5). Do **not** use HSPI (GPIO 14/12/13/15) — GPIO 12 is a boot-strapping pin.
3. **GPIO 4 for GDO0** — Avoid GPIO 2 (boot-sensitive, onboard LED). GPIO 4 is safe.
4. **Antenna** — Solder a straight 17.3 cm wire to the CC1101 ANT pad. Without it, TX range is ~10 cm.
5. **Upload issue** — If upload fails with `MD5 mismatch`, disconnect the CC1101 CS wire (GPIO 5) during upload, then reconnect.

---

## Signal Transmitted

The test sends a hardcoded **EV1527** encoded signal:

| Parameter | Value |
|-----------|-------|
| Frequency | 433.92 MHz |
| Modulation | ASK/OOK |
| Protocol | EV1527 (24-bit) |
| Address | `0xA5A5A` (20 bits) |
| Data | `0x5` (4 bits) |
| Short pulse | 420 µs |
| Long pulse | 840 µs |
| Sync pulse | 4220 µs |
| Frame gap | 16800 µs |
| Repeats | 3 per transmission |
| Interval | Every 30 seconds |

### EV1527 Frame Structure

```
┌─────────────────┬───────────────────────────────┬──────────┐
│    Preamble     │         24-bit Code            │  Sync    │
│  12×420µs+sync  │  20-bit Address + 4-bit Data   │  16800µs │
└─────────────────┴───────────────────────────────┴──────────┘

Bit encoding:
  "0" = short(420µs) + long(840µs)
  "1" = long(840µs) + short(420µs)

One frame = 61 pulses, ~28ms
Full TX   = 3 frames + gaps ≈ 100ms
```

---

## Build & Upload

### Prerequisites

- [PlatformIO](https://platformio.org/) installed
- ESP-WROOM-32 connected via USB
- CC1101 wired as shown above (or GPIO-only fallback for short range)

### Commands

```bash
# Build + Upload + Monitor (all-in-one)
make tx-test

# Or step by step:
pio run -e tx-test                          # Build
pio run -e tx-test --target upload          # Upload (hold BOOT button!)
pio device monitor -b 115200                # Monitor
```

### Upload Troubleshooting

| Error | Fix |
|-------|-----|
| `Failed to connect to ESP32` | Hold **BOOT** button during upload |
| `MD5 of file does not match` | Disconnect CC1101 CS wire (GPIO 5), upload, reconnect |
| `Serial data stream stopped` | Try slower speed: `upload_speed = 115200` in `platformio.ini` |
| Hangs at `Connecting....` | Press **BOOT** → then press **EN** (reset) → release **BOOT** |

---

## Expected Serial Output

### Successful (CC1101 connected)

```
========================================
  433 MHz TEST TRANSMITTER
  EV1527-style signal every 30s
========================================

[1] Setting SPI pins...
[2] Setting GDO pins...
[3] Checking CC1101 SPI connection...
[CC1101] SPI connection OK
[4] Initializing CC1101 registers...
[5] Configuring radio...
[CC1101] Configured: 433.92 MHz, ASK/OOK

[TX] Mode: CC1101
[TX] Frame: 61 pulses x 3 repeats
[TX] Interval: every 30 seconds

[TX] Sending initial transmission...
[TX] #1 SENT at 4s

[TX] #2 — Transmitting... SENT (uptime 34s)
[TX] #3 — Transmitting... SENT (uptime 64s)
```

### Fallback (CC1101 NOT connected)

```
========================================
  433 MHz TEST TRANSMITTER
  EV1527-style signal every 30s
========================================

[1] Setting SPI pins...
[2] Setting GDO pins...
[3] Checking CC1101 SPI connection...
[CC1101] Connection FAILED!
[CC1101] Falling back to RAW GPIO mode
[CC1101] (will only work at very short range)
[CC1101] Check wiring if you need proper TX:
[CC1101]   CS=5 GDO0=4 SCK=18 MISO=19 MOSI=23

[TX] Mode: RAW GPIO
[TX] Frame: 61 pulses x 3 repeats
[TX] Interval: every 30 seconds

[TX] Sending initial transmission...
[TX] #1 SENT at 4s
```

---

## Verifying on the Receiver

On the **Doorbell Extender** ESP32 (running the main firmware), you should see:

1. **Serial monitor** — A signal with the same ID appearing every ~30 seconds:
   ```
   ════════════════════════════════════════════════════
     📡 SIGNAL RECEIVED  |  ID: XXXXXXXX
   ────────────────────────────────────────────────────
     RSSI:       -XX dBm
     Pulses:     ~183  (61 pulses × 3 repeats)
     Marked:     no
   ════════════════════════════════════════════════════
   ```

2. **Web UI** — The signal appears in the signal list at `http://192.168.4.1`

3. **Telegram** — If configured, you'll receive a message with full signal details

4. **Same ID every time** — The cluster-based hash should produce the **same ID** for every transmission. If you see different IDs each time, the CC1101 receiver settings need tuning.

---

## Customizing

### Change the transmitted code

Edit the `EV1527_FRAME[]` array in `test_tx.cpp`. The encoding is:
- Bit `0` = `420, 840` (short, long)
- Bit `1` = `840, 420` (long, short)

### Change the interval

```cpp
#define TX_INTERVAL_MS   30000  // Change to 10000 for every 10s
```

### Change the SPI pins

If your second ESP32 has different wiring:

```cpp
#define CC1101_CS_PIN    5    // Change these
#define CC1101_GDO0_PIN  4
#define CC1101_SCK_PIN   18
#define CC1101_MISO_PIN  19
#define CC1101_MOSI_PIN  23
```

---

## Files

| File | Description |
|------|-------------|
| `test_tx.cpp` | Test transmitter source code |
| `platformio.ini` | `[env:tx-test]` environment config |
| `Makefile` | `make tx-test` target |

---

## GPIO-Only Mode (No CC1101)

If the second ESP32 has no CC1101, the sketch falls back to **GPIO 2** (onboard LED). This generates the correct pulse timings but **without** the 433 MHz carrier — no RF signal is emitted.

### Loopback Test (Wire Connection)

You can inject the signal directly into the receiver's ISR pin:

```
    TX ESP32                           RX ESP32
    ┌──────────┐                       ┌──────────┐
    │  GPIO 2  ├──────────────────────►│  GPIO 4  │ (CC1101 GDO0)
    │  GND     ├──────────────────────►│  GND     │
    └──────────┘                       └──────────┘
```

**Steps:**
1. On the **receiver** ESP32: **disconnect** the CC1101's GDO0 wire from GPIO 4
2. Wire: TX ESP32 **GPIO 2** → RX ESP32 **GPIO 4**
3. Wire: TX ESP32 **GND** → RX ESP32 **GND**
4. Upload `make tx-test` to the TX ESP32
5. Run `make log` on the receiver

The TX toggles GPIO 2 with the exact EV1527 timing. The receiver's ISR on GPIO 4 captures the pulses as if the CC1101 demodulated them. You should see the same signal ID every 30 seconds.

**⚠️ Important:** The onboard LED on GPIO 2 will flash briefly during each transmission — this confirms the TX is working even without a serial monitor.

