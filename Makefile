# ESP32 + CC1101 Doorbell Extender
# Makefile for PlatformIO build, deploy, monitor

PLATFORMIO = platformio
PORT ?= /dev/cu.usbserial*
ENV ?= esp32
LOG_DIR = logs

.PHONY: all build upload monitor clean init fs-build fs-upload ota help log decode decode-json decode-csv decode-brief analyze wifi-test tx-test cc1101-diag wokwi

help: ## Show this help
	@echo "╔══════════════════════════════════════════════════════════════╗"
	@echo "║          ESP32 Doorbell Extender - Build System            ║"
	@echo "╠══════════════════════════════════════════════════════════════╣"
	@echo "║  make build        - Compile firmware                      ║"
	@echo "║  make upload       - Upload firmware to ESP32              ║"
	@echo "║  make monitor      - Open serial monitor                   ║"
	@echo "║  make log          - Monitor + save to logs/ with timestamp║"
	@echo "║  make decode       - Decode & analyze all signal logs      ║"
	@echo "║  make decode-json  - Decode logs -> JSON output            ║"
	@echo "║  make decode-csv   - Decode logs -> CSV output             ║"
	@echo "║  make decode-brief - Decode summary only (no raw pulses)   ║"
	@echo "║  make analyze      - Signal repeat & noise analysis        ║"
	@echo "║  make deploy       - Build + Upload + Monitor              ║"
	@echo "║  make fs-build     - Build SPIFFS filesystem image         ║"
	@echo "║  make fs-upload    - Upload SPIFFS filesystem              ║"
	@echo "║  make fs-deploy    - Build + Upload SPIFFS                 ║"
	@echo "║  make decode  - Build all + Upload all + Monitor      ║"
	@echo "║  make clean        - Clean build files                     ║"
	@echo "║  make init         - Initialize PlatformIO project         ║"
	@echo "║  make devices      - List connected devices                ║"
	@echo "║  make erase        - Erase ESP32 flash                     ║"
	@echo "║  make lib-update   - Update libraries                      ║"
	@echo "║  make test         - Run unit tests                        ║"
	@echo "╚══════════════════════════════════════════════════════════════╝"

all: deploy ## Default: build + upload + monitor

kill-monitor: ## Kill any process using the serial port
	@-lsof -t /dev/cu.usbserial-0001 2>/dev/null | xargs kill 2>/dev/null; sleep 1; echo "Serial port released"

build: ## Compile firmware
	$(PLATFORMIO) run -e $(ENV)

upload: kill-monitor ## Upload firmware to ESP32
	@echo ""
	@echo "╔══════════════════════════════════════════════════════════╗"
	@echo "║  ⚠️  UPLOAD: Hold BOOT button on ESP32 NOW              ║"
	@echo "║  Release when you see 'Connecting...' or progress       ║"
	@echo "║  (Also disconnect CC1101 from SPI if upload fails)      ║"
	@echo "╚══════════════════════════════════════════════════════════╝"
	@echo ""
	@read -p "Press Enter when ready..." _
	$(PLATFORMIO) run -e $(ENV) --target upload

erase-upload: kill-monitor ## Erase flash then upload (for recovery)
	@echo ""
	@echo "╔══════════════════════════════════════════════════════════╗"
	@echo "║  ⚠️  ERASE+UPLOAD: Hold BOOT button on ESP32 NOW        ║"
	@echo "║  Disconnect CC1101 from SPI pins first!                 ║"
	@echo "╚══════════════════════════════════════════════════════════╝"
	@echo ""
	@read -p "Press Enter when ready..." _
	$(PLATFORMIO) run -e $(ENV) --target erase
	@echo "Erased. Hold BOOT button again for upload..."
	@read -p "Press Enter when ready..." _
	$(PLATFORMIO) run -e $(ENV) --target upload

monitor: ## Open serial monitor
	$(PLATFORMIO) device monitor -b 115200

log: ## Monitor + write all output to timestamped log file
	@mkdir -p $(LOG_DIR)
	@LOGFILE=$(LOG_DIR)/doorbell_$$(date +%Y%m%d_%H%M%S).log; \
	echo "📝 Logging to $$LOGFILE (Ctrl+C to stop)"; \
	$(PLATFORMIO) device monitor -b 115200 2>&1 | tee "$$LOGFILE"

deploy: build upload monitor ## Build + Upload + Monitor

fs-build: ## Build SPIFFS filesystem image
	$(PLATFORMIO) run -e $(ENV) --target buildfs

fs-upload: kill-monitor ## Upload SPIFFS filesystem
	$(PLATFORMIO) run -e $(ENV) --target uploadfs

fs-deploy: fs-build fs-upload ## Build + Upload SPIFFS

full-deploy: build fs-build upload fs-upload monitor ## Full deploy: firmware + filesystem + monitor

clean: ## Clean build artifacts
	$(PLATFORMIO) run -e $(ENV) --target clean
	rm -rf .pio/build

init: ## Initialize PlatformIO project
	$(PLATFORMIO) project init --board esp32dev
	@echo "Project initialized successfully"

devices: ## List connected serial devices
	$(PLATFORMIO) device list

erase: ## Erase ESP32 flash completely
	$(PLATFORMIO) run -e $(ENV) --target erase

lib-update: ## Update all libraries
	$(PLATFORMIO) pkg update

test: ## Run unit tests
	$(PLATFORMIO) test -e $(ENV)

decode: ## Decode & analyze all signal logs (full output)
	python3 scripts/decode_signals.py

decode-json: ## Decode logs and output as JSON
	python3 scripts/decode_signals.py --json -o $(LOG_DIR)/decoded.json

decode-csv: ## Decode logs and output as CSV
	python3 scripts/decode_signals.py --csv -o $(LOG_DIR)/decoded.csv

decode-brief: ## Decode logs - summary only, no raw pulses
	python3 scripts/decode_signals.py --brief --no-noise

analyze: ## Analyze signal repetition and noise in logs
	python3 scripts/analyze_repeats.py

wifi-test: kill-monitor ## Build+upload+monitor minimal WiFi AP test (no CC1101)
	@echo ""
	@echo "╔══════════════════════════════════════════════════════════╗"
	@echo "║  WiFi AP TEST — minimal, no CC1101, no libraries       ║"
	@echo "║  Hold BOOT button on ESP32 for upload                  ║"
	@echo "╚══════════════════════════════════════════════════════════╝"
	@echo ""
	@read -p "Press Enter when ready..." _
	$(PLATFORMIO) run -e wifi-test --target upload
	$(PLATFORMIO) device monitor -b 115200

tx-test: kill-monitor ## Build+upload+monitor 433MHz test transmitter
	@echo ""
	@echo "╔══════════════════════════════════════════════════════════╗"
	@echo "║  433 MHz TEST TRANSMITTER — EV1527 signal every 30s    ║"
	@echo "║  Upload to a SECOND ESP32+CC1101                       ║"
	@echo "║  ⚠️  Disconnect CC1101 SPI wires if upload fails!       ║"
	@echo "║  Hold BOOT button on ESP32 for upload                  ║"
	@echo "╚══════════════════════════════════════════════════════════╝"
	@echo ""
	@read -p "Press Enter when ready (hold BOOT)..." _
	$(PLATFORMIO) run -e tx-test --target erase || true
	@echo ""
	@echo ">>> Hold BOOT again for firmware upload..."
	@read -p "Press Enter when ready..." _
	$(PLATFORMIO) run -e tx-test --target upload
	$(PLATFORMIO) device monitor -b 115200

cc1101-diag: kill-monitor ## CC1101 SPI diagnostic tool — tests all wiring
	@echo ""
	@echo "╔══════════════════════════════════════════════════════════╗"
	@echo "║  CC1101 SPI DIAGNOSTIC — tests all pins and registers   ║"
	@echo "║  Hold BOOT button on ESP32 for upload                   ║"
	@echo "╚══════════════════════════════════════════════════════════╝"
	@echo ""
	@read -p "Press Enter when ready (hold BOOT)..." _
	$(PLATFORMIO) run -e cc1101-diag --target upload
	$(PLATFORMIO) device monitor -b 115200

wokwi: ## Build firmware for Wokwi simulation
	@echo ""
	@echo "╔══════════════════════════════════════════════════════════╗"
	@echo "║  WOKWI SIMULATION BUILD                                 ║"
	@echo "║  Open wokwi/diagram.json in VS Code with Wokwi extension  ║"
	@echo "║  Or upload to https://wokwi.com                         ║"
	@echo "╚══════════════════════════════════════════════════════════╝"
	@echo ""
	$(PLATFORMIO) run -e wokwi-sim
	@echo ""
	@echo "✅ Firmware built: .pio/build/wokwi-sim/firmware.bin"
	@echo ""
	@echo "To run in Wokwi:"
	@echo "  1. Install 'Wokwi for VS Code' extension"
	@echo "  2. Open wokwi/diagram.json"
	@echo "  3. Click ▶ Play"
	@echo ""
	@echo "Or: wokwi-cli --diagram diagram.json"

