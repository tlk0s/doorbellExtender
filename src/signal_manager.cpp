#include "signal_manager.h"
#include <algorithm>

// Volatile buffer for ISR-based capture
static volatile int rawBuffer[SIGNAL_BUFFER_SIZE];
static volatile int rawBufferIdx = 0;
static volatile unsigned long lastEdgeTime = 0;
static volatile bool captureComplete = false;
volatile unsigned long isrEdgeCount = 0;   // Total ISR triggers
volatile unsigned long isrAcceptCount = 0;  // Pulses that passed ISR filter

// ISR for GDO0 pin - captures pulse timings
void IRAM_ATTR signalISR() {
    unsigned long now = micros();
    isrEdgeCount++;
    if (lastEdgeTime > 0 && rawBufferIdx < SIGNAL_BUFFER_SIZE) {
        int duration = (int)(now - lastEdgeTime);
        // Filter at ISR level — only accept pulses in valid range
        if (duration >= PULSE_MIN_US && duration <= PULSE_MAX_US) {
            rawBuffer[rawBufferIdx++] = duration;
            isrAcceptCount++;
        }
    }
    lastEdgeTime = now;
}

SignalManager::SignalManager()
    : _lastCapturedId("")
    , _recentSignalId("")
    , _recentSignalTime(0)
    , _listening(false) {
}

bool SignalManager::begin() {
    Serial.println("[CC1101] Initializing...");
    Serial.printf("[CC1101] SPI Pins - SCK:%d MISO:%d MOSI:%d CS:%d\n",
                   CC1101_SCK_PIN, CC1101_MISO_PIN, CC1101_MOSI_PIN, CC1101_CS_PIN);
    Serial.printf("[CC1101] GDO0:%d  GDO2:%d\n", CC1101_GDO0_PIN, CC1101_GDO2_PIN);

    // MUST set SPI pins and GDO pins BEFORE calling Init()
    ELECHOUSE_cc1101.setSpiPin(CC1101_SCK_PIN, CC1101_MISO_PIN, CC1101_MOSI_PIN, CC1101_CS_PIN);
    ELECHOUSE_cc1101.setGDO(CC1101_GDO0_PIN, CC1101_GDO2_PIN);

    // Check CC1101 connection (SPI communication test)
    if (ELECHOUSE_cc1101.getCC1101()) {
        Serial.println("[CC1101] SPI connection OK");
    } else {
        Serial.println("[CC1101] Connection FAILED!");
        Serial.println("[CC1101] Check wiring: VCC=3.3V, GND, and all SPI lines");
        return false;
    }

    // Now initialize the CC1101 registers
    ELECHOUSE_cc1101.Init();
    ELECHOUSE_cc1101.setMHZ(SIGNAL_FREQUENCY);
    ELECHOUSE_cc1101.setModulation(SIGNAL_MODULATION);  // ASK/OOK
    ELECHOUSE_cc1101.setDeviation(0);
    ELECHOUSE_cc1101.setDRate(SIGNAL_DATA_RATE);
    ELECHOUSE_cc1101.setRxBW(SIGNAL_BANDWIDTH);
    ELECHOUSE_cc1101.setSyncMode(0);    // No sync word
    ELECHOUSE_cc1101.setPktFormat(3);   // Async serial mode
    ELECHOUSE_cc1101.setLengthConfig(2); // Infinite packet length
    ELECHOUSE_cc1101.setCCMode(false);  // Disable CC1101 packet mode for raw capture

    Serial.printf("[CC1101] Configured: %.2f MHz, ASK/OOK\n", SIGNAL_FREQUENCY);
    return true;
}

void SignalManager::startListening() {
    if (_listening) return;

    ELECHOUSE_cc1101.SetRx();
    // Reset capture buffer
    rawBufferIdx = 0;
    lastEdgeTime = 0;
    captureComplete = false;
    // Attach interrupt on GDO0
    pinMode(CC1101_GDO0_PIN, INPUT);
    attachInterrupt(digitalPinToInterrupt(CC1101_GDO0_PIN), signalISR, CHANGE);
    _listening = true;
    Serial.println("[CC1101] Listening started");
}

void SignalManager::stopListening() {
    if (!_listening) return;

    detachInterrupt(digitalPinToInterrupt(CC1101_GDO0_PIN));
    ELECHOUSE_cc1101.setSidle();
    _listening = false;
    Serial.println("[CC1101] Listening stopped");
}

bool SignalManager::checkForSignal() {
    if (!_listening) return false;

    // Check if we have enough pulses captured
    int currentIdx = rawBufferIdx;

    if (currentIdx < MIN_SIGNAL_LENGTH) return false;

    // Wait for signal to complete (gap in transmission)
    static unsigned long lastCheckTime = 0;
    static int lastCheckIdx = 0;

    if (currentIdx != lastCheckIdx) {
        lastCheckTime = millis();
        lastCheckIdx = currentIdx;
        return false;
    }

    // If buffer hasn't changed for 100ms, signal is complete
    // Legrand/EV1527 doorbells repeat the code burst — we want the full burst
    if (millis() - lastCheckTime < 100) return false;

    // Capture the signal
    std::vector<int> pulses;
    int rssi = 0;

    // Copy from volatile buffer
    noInterrupts();
    for (int i = 0; i < currentIdx && i < SIGNAL_BUFFER_SIZE; i++) {
        int val = (int)rawBuffer[i];
        pulses.push_back(val);
    }
    rawBufferIdx = 0;
    lastEdgeTime = 0;
    lastCheckIdx = 0;
    interrupts();

    rssi = ELECHOUSE_cc1101.getRssi();

    // ---- RSSI filter: reject weak signals (likely noise) ----
    if (rssi < MIN_RSSI) {
#if DEBUG_SIGNALS
        Serial.printf("[DBG] Rejected: RSSI %d dBm < %d dBm threshold, %d pulses\n",
                       rssi, MIN_RSSI, (int)pulses.size());
#endif
        return false;
    }

    if (pulses.size() < (size_t)MIN_SIGNAL_LENGTH) {
#if DEBUG_SIGNALS
        Serial.printf("[DBG] Rejected: %d pulses < %d min, RSSI %d dBm\n",
                       (int)pulses.size(), MIN_SIGNAL_LENGTH, rssi);
#endif
        return false;
    }

    // ---- Compute signal statistics ----
    int minPulse = pulses[0], maxPulse = pulses[0];
    long totalPulse = 0;
    for (size_t i = 0; i < pulses.size(); i++) {
        if (pulses[i] < minPulse) minPulse = pulses[i];
        if (pulses[i] > maxPulse) maxPulse = pulses[i];
        totalPulse += pulses[i];
    }
    int avgPulse = totalPulse / pulses.size();
    int durationMs = totalPulse / 1000;

    // ---- Noise rejection: check for structured timing clusters ----
    // Real signals (EV1527, PT2262, etc.) have 2-4 distinct pulse widths.
    // Random noise has scattered timings that don't cluster.
    {
        // Sort a copy and find clusters
        std::vector<int> sorted = pulses;
        std::sort(sorted.begin(), sorted.end());

        int clusterCount = 1;
        long clusterSum = sorted[0];
        int clusterN = 1;
        int pulsesInClusters = 0;
        int totalClusters = 0;

        for (size_t i = 1; i < sorted.size(); i++) {
            int mean = (int)(clusterSum / clusterN);
            if (sorted[i] > mean * 1.6) {
                // End current cluster
                if (clusterN >= 3) {
                    pulsesInClusters += clusterN;
                    totalClusters++;
                }
                clusterSum = sorted[i];
                clusterN = 1;
            } else {
                clusterSum += sorted[i];
                clusterN++;
            }
        }
        // Last cluster
        if (clusterN >= 3) {
            pulsesInClusters += clusterN;
            totalClusters++;
        }

        float coverage = (float)pulsesInClusters / pulses.size();

        if (totalClusters < 2 || coverage < MIN_CLUSTER_COVERAGE) {
#if DEBUG_SIGNALS
            Serial.printf("[DBG] Rejected: %d pulses, RSSI %d, %d clusters, %.0f%% coverage",
                           (int)pulses.size(), rssi, totalClusters, coverage * 100);
            // Print first 10 pulse values for identification
            Serial.print(" first10=[");
            for (size_t i = 0; i < pulses.size() && i < 10; i++) {
                if (i > 0) Serial.print(",");
                Serial.print(pulses[i]);
            }
            Serial.println("]");
#else
            Serial.print(".");
#endif
            return false;
        }
    }

    // Decode to binary for display, comparison, and ID generation
    DecodeResult decoded = decodeBinary(pulses);

    // Generate ID from binary (or fallback hash)
    String id;
    if (!decoded.binary.isEmpty() && decoded.bitsDecoded >= 8) {
        id = binaryToId(decoded.binary);
    } else {
        id = generateSignalId(pulses);
    }

    // ---- Verbose serial monitor output ----
    Serial.println("════════════════════════════════════════════════════");
    Serial.printf("  📡 SIGNAL RECEIVED  |  ID: %s\n", id.c_str());
    Serial.println("────────────────────────────────────────────────────");
    Serial.printf("  RSSI:       %d dBm\n", rssi);
    Serial.printf("  Pulses:     %d\n", pulses.size());
    Serial.printf("  Duration:   %d ms\n", durationMs);
    Serial.printf("  Pulse min:  %d us\n", minPulse);
    Serial.printf("  Pulse max:  %d us\n", maxPulse);
    Serial.printf("  Pulse avg:  %d us\n", avgPulse);
    Serial.printf("  Marked:     %s\n", isMarkedForRepeating(id) ? "YES ✔" : "no");

    // Show decoded binary
    if (!decoded.binary.isEmpty()) {
        Serial.printf("  Protocol:   %s\n", decoded.protocol.c_str());
        Serial.printf("  Binary:     %s (%d bits)\n", decoded.binary.c_str(), decoded.bitsDecoded);
        Serial.printf("  Hex code:   %s\n", binaryToId(decoded.binary).c_str());
        Serial.printf("  Short:      %d us  |  Long: %d us  |  Ratio: %.1f:1\n",
                       decoded.shortPulse, decoded.longPulse,
                       decoded.longPulse > 0 ? (float)decoded.longPulse / decoded.shortPulse : 0);
        if (decoded.syncPulse > 0) {
            Serial.printf("  Sync:       %d us (%.0fx short)\n",
                           decoded.syncPulse, (float)decoded.syncPulse / decoded.shortPulse);
        }
        Serial.printf("  Frames:     %d repeat(s)\n", decoded.framesFound);
    } else {
        Serial.println("  Binary:     (could not decode)");
        // Debug: show what the decoder found
        if (decoded.shortPulse > 0) {
            Serial.printf("  [decode-dbg] short=%d long=%d ratio=%.1f sync=%d\n",
                           decoded.shortPulse, decoded.longPulse,
                           decoded.shortPulse > 0 ? (float)decoded.longPulse / decoded.shortPulse : 0,
                           decoded.syncPulse);
        } else {
            Serial.printf("  [decode-dbg] Could not find short/long clusters in %d pulses\n", (int)pulses.size());
        }
    }

    // Print ALL raw pulse timings
    Serial.print("  Raw pulses: [");
    for (size_t i = 0; i < pulses.size(); i++) {
        if (i > 0) Serial.print(",");
        Serial.print(pulses[i]);
    }
    Serial.println("]");
    Serial.println("════════════════════════════════════════════════════");

    // Check if we already have this signal
    auto it = _capturedSignals.find(id);
    if (it != _capturedSignals.end()) {
        // Update existing
        it->second.lastSeen = millis();
        it->second.hitCount++;
        it->second.rssi = rssi;
        // Fill in binary if it was missing (e.g., captured with old firmware)
        if (it->second.binaryCode.isEmpty() && !decoded.binary.isEmpty()) {
            it->second.binaryCode = decoded.binary;
            it->second.protocol = decoded.protocol;
            it->second.codeBits = decoded.bitsDecoded;
            it->second.shortPulse = decoded.shortPulse;
            it->second.longPulse = decoded.longPulse;
            it->second.syncPulse = decoded.syncPulse;
        }
        Serial.printf("  → Known signal, total hits: %d\n", it->second.hitCount);
    } else {
        // New signal — add to store
        CapturedSignal sig;
        sig.id = id;
        sig.binaryCode = decoded.binary;
        sig.protocol = decoded.protocol;
        sig.codeBits = decoded.bitsDecoded;
        sig.shortPulse = decoded.shortPulse;
        sig.longPulse = decoded.longPulse;
        sig.syncPulse = decoded.syncPulse;
        sig.rawPulses = pulses;
        sig.firstSeen = millis();
        sig.lastSeen = millis();
        sig.rssi = rssi;
        sig.hitCount = 1;

        // If not marked, it goes into the FIFO
        if (!isMarkedForRepeating(id)) {
            // Evict oldest unmarked if FIFO is full
            if (_fifoOrder.size() >= FIFO_SIZE) {
                evictOldestUnmarked();
            }
            _fifoOrder.push_back(id);
        }

        _capturedSignals[id] = sig;
        Serial.printf("  → ★ NEW signal stored (fifo: %d/%d, marked: %d, total: %d)\n",
                       _fifoOrder.size(), FIFO_SIZE,
                       _markedIds.size(), _capturedSignals.size());
    }

    _lastCapturedId = id;

    // Every received signal triggers retransmit
    _recentSignalId = id;
    _recentSignalTime = millis();

    if (isMarkedForRepeating(id)) {
        Serial.printf("  → MARKED signal (Telegram notify): %s\n", id.c_str());
    }

    return true;
}

bool SignalManager::transmitSignal(const String& id) {
    auto it = _capturedSignals.find(id);
    if (it == _capturedSignals.end()) {
        Serial.printf("[TX] Signal ID not found: %s\n", id.c_str());
        return false;
    }

    bool wasListening = _listening;
    if (_listening) stopListening();

    Serial.printf("[TX] Transmitting signal: %s (%d repeats)\n", id.c_str(), REPEAT_COUNT);

    for (int r = 0; r < REPEAT_COUNT; r++) {
        transmitRawSignal(it->second.rawPulses);
        if (r < REPEAT_COUNT - 1) delay(REPEAT_DELAY_MS);
    }

    Serial.println("[TX] Transmission complete");

    if (wasListening) startListening();
    return true;
}

const std::map<String, CapturedSignal>& SignalManager::getCapturedSignals() const {
    return _capturedSignals;
}

void SignalManager::markForRepeating(const String& id) {
    if (_markedIds.size() >= MAX_MARKED_IDS) {
        Serial.println("[Signal] Max marked IDs reached");
        return;
    }
    if (!isMarkedForRepeating(id)) {
        _markedIds.push_back(id);
        // Remove from FIFO — marked signals are permanent, not subject to eviction
        for (auto it = _fifoOrder.begin(); it != _fifoOrder.end(); ++it) {
            if (*it == id) {
                _fifoOrder.erase(it);
                break;
            }
        }
        Serial.printf("[Signal] Marked for repeating: %s (removed from FIFO)\n", id.c_str());
    }
}

void SignalManager::unmarkForRepeating(const String& id) {
    for (auto it = _markedIds.begin(); it != _markedIds.end(); ++it) {
        if (*it == id) {
            _markedIds.erase(it);
            // Put it back into FIFO if the signal still exists
            if (_capturedSignals.count(id)) {
                if (_fifoOrder.size() >= FIFO_SIZE) {
                    evictOldestUnmarked();
                }
                _fifoOrder.push_back(id);
            }
            Serial.printf("[Signal] Unmarked: %s (returned to FIFO)\n", id.c_str());
            return;
        }
    }
}

bool SignalManager::isMarkedForRepeating(const String& id) const {
    for (const auto& mid : _markedIds) {
        if (mid == id) return true;
    }
    return false;
}

const std::vector<String>& SignalManager::getMarkedIds() const {
    return _markedIds;
}

void SignalManager::setMarkedIds(const std::vector<String>& ids) {
    _markedIds = ids;
}

void SignalManager::clearCaptured() {
    // Remove all unmarked signals (FIFO entries) but keep marked ones
    for (const auto& id : _fifoOrder) {
        _capturedSignals.erase(id);
    }
    int removed = _fifoOrder.size();
    _fifoOrder.clear();
    _lastCapturedId = "";
    Serial.printf("[Signal] Cleared %d unmarked signals, kept %d marked\n",
                   removed, _markedIds.size());
}

String SignalManager::getLastCapturedId() const {
    return _lastCapturedId;
}

const CapturedSignal* SignalManager::getSignalById(const String& id) const {
    auto it = _capturedSignals.find(id);
    if (it != _capturedSignals.end()) {
        return &it->second;
    }
    return nullptr;
}

bool SignalManager::hasRecentSignal() const {
    return !_recentSignalId.isEmpty() &&
           (millis() - _recentSignalTime) < 5000;
}

String SignalManager::getRecentSignalId() const {
    return _recentSignalId;
}

void SignalManager::clearRecentSignal() {
    _recentSignalId = "";
}

bool SignalManager::isRecentSignalMarked() const {
    return !_recentSignalId.isEmpty() && isMarkedForRepeating(_recentSignalId);
}

void SignalManager::evictOldestUnmarked() {
    // Remove the oldest entry from the FIFO
    while (!_fifoOrder.empty()) {
        String oldest = _fifoOrder.front();
        _fifoOrder.pop_front();
        // Double-check it's not marked (shouldn't be, but safety)
        if (!isMarkedForRepeating(oldest)) {
            _capturedSignals.erase(oldest);
            Serial.printf("[FIFO] Evicted oldest: %s\n", oldest.c_str());
            return;
        }
    }
}

// Generate a stable signal ID from pulse timings.
// First tries binary decoding — if successful, ID = hex of binary code.
// Falls back to cluster hash for undecodable signals.
String SignalManager::generateSignalId(const std::vector<int>& pulses) {
    if (pulses.empty()) return "00000000";

    // Try binary decoding first
    DecodeResult dr = decodeBinary(pulses);
    if (!dr.binary.isEmpty() && dr.bitsDecoded >= 8) {
        return binaryToId(dr.binary);
    }

    // Fallback: cluster-based hash for unknown protocols
    std::vector<int> sorted = pulses;
    std::sort(sorted.begin(), sorted.end());

    struct Cluster { long sum; int count; };
    std::vector<Cluster> clusters;
    clusters.push_back({sorted[0], 1});

    for (size_t i = 1; i < sorted.size(); i++) {
        Cluster& cur = clusters.back();
        int mean = (int)(cur.sum / cur.count);
        if (sorted[i] > mean * 1.6) {
            clusters.push_back({(long)sorted[i], 1});
        } else {
            cur.sum += sorted[i];
            cur.count++;
        }
    }

    std::vector<int> centers;
    for (const auto& c : clusters) {
        centers.push_back((int)(c.sum / c.count));
    }

    uint32_t hash = 5381;
    for (size_t i = 0; i < pulses.size(); i++) {
        int bestLabel = 0;
        int bestDist = abs(pulses[i] - centers[0]);
        for (size_t c = 1; c < centers.size(); c++) {
            int dist = abs(pulses[i] - centers[c]);
            if (dist < bestDist) {
                bestDist = dist;
                bestLabel = (int)c;
            }
        }
        hash = ((hash << 5) + hash) ^ (uint32_t)bestLabel;
    }
    hash = ((hash << 5) + hash) ^ pulses.size();
    hash = ((hash << 5) + hash) ^ clusters.size();

    char hexStr[9];
    snprintf(hexStr, sizeof(hexStr), "%08X", hash);
    return String(hexStr);
}

// Convert binary string to hex ID
// "101001011010010101100101" → "A5A5A5" (binary to hex)
String SignalManager::binaryToId(const String& binary) {
    if (binary.isEmpty()) return "00000000";

    // Convert binary string to uint32 (up to 32 bits)
    uint32_t val = 0;
    int bits = binary.length();
    if (bits > 32) bits = 32;

    for (int i = 0; i < bits; i++) {
        val = (val << 1) | (binary.charAt(i) == '1' ? 1 : 0);
    }

    // Format as hex with leading zeros based on bit count
    int hexDigits = (bits + 3) / 4;  // Round up
    char fmt[16];
    snprintf(fmt, sizeof(fmt), "%%0%dX", hexDigits);
    char hexStr[16];
    snprintf(hexStr, sizeof(hexStr), fmt, val);
    return String(hexStr);
}

// Decode raw pulses into binary string.
// Supports EV1527, PT2262, and generic OOK protocols.
//
// Strategy:
// 1. Cluster all pulse durations into groups using adaptive gap detection
// 2. The two largest clusters are "short" and "long" data pulses
// 3. Everything much larger is sync/gap
// 4. Decode pulse pairs: short+long = "0", long+short = "1"
// 5. Extract repeated frames and vote for consistency
SignalManager::DecodeResult SignalManager::decodeBinary(const std::vector<int>& pulses) {
    DecodeResult result;
    result.binary = "";
    result.protocol = "Unknown";
    result.shortPulse = 0;
    result.longPulse = 0;
    result.syncPulse = 0;
    result.bitsDecoded = 0;
    result.framesFound = 0;

    if (pulses.size() < 10) return result;

    // Step 1: Sort and cluster using adaptive gap detection
    // Collect all pulses into a sorted list with their original indices
    std::vector<int> sorted = pulses;
    std::sort(sorted.begin(), sorted.end());

    // Build clusters: group consecutive sorted values where each is within 60% of cluster mean
    struct Cluster { long sum; int count; int center; };
    std::vector<Cluster> clusters;
    clusters.push_back({sorted[0], 1, sorted[0]});

    for (size_t i = 1; i < sorted.size(); i++) {
        Cluster& cur = clusters.back();
        int mean = (int)(cur.sum / cur.count);
        if (sorted[i] > mean * 1.8) {
            // New cluster
            clusters.push_back({(long)sorted[i], 1, sorted[i]});
        } else {
            cur.sum += sorted[i];
            cur.count++;
        }
    }

    // Recompute centers
    for (auto& c : clusters) {
        c.center = (int)(c.sum / c.count);
    }

    if (clusters.size() < 2) return result;  // Need at least short + long

    // Step 2: Sort clusters by population (most pulses first)
    // The two biggest clusters are the data short and data long
    std::vector<size_t> clusterOrder;
    for (size_t i = 0; i < clusters.size(); i++) clusterOrder.push_back(i);
    std::sort(clusterOrder.begin(), clusterOrder.end(), [&](size_t a, size_t b) {
        return clusters[a].count > clusters[b].count;
    });

    // The two most populated clusters are short and long data
    size_t shortIdx, longIdx;
    if (clusters[clusterOrder[0]].center < clusters[clusterOrder[1]].center) {
        shortIdx = clusterOrder[0];
        longIdx = clusterOrder[1];
    } else {
        shortIdx = clusterOrder[1];
        longIdx = clusterOrder[0];
    }

    int shortAvg = clusters[shortIdx].center;
    int longAvg = clusters[longIdx].center;

    // Ratio check: long should be 1.5x to 5x short for valid OOK
    float ratio = (float)longAvg / shortAvg;
    if (ratio < 1.5 || ratio > 5.0) return result;

    result.shortPulse = shortAvg;
    result.longPulse = longAvg;

    // Step 3: Identify sync pulses (any cluster with center > 4× short)
    int syncThreshold = shortAvg * 4;
    long syncSum = 0;
    int syncCount = 0;
    for (size_t i = 0; i < clusters.size(); i++) {
        if (clusters[i].center > syncThreshold) {
            syncSum += clusters[i].sum;
            syncCount += clusters[i].count;
        }
    }
    result.syncPulse = syncCount > 0 ? (int)(syncSum / syncCount) : 0;

    // Step 4: Threshold between short and long data
    int threshold = (shortAvg + longAvg) / 2;

    // Step 5: Find frames by looking for sync/gap pulses
    std::vector<int> frameStarts;
    for (size_t i = 0; i < pulses.size(); i++) {
        if (pulses[i] > syncThreshold) {
            if (i + 1 < pulses.size()) {
                frameStarts.push_back(i + 1);
            }
        }
    }

    // If no sync found, try treating entire signal as one frame
    if (frameStarts.empty()) {
        // Skip any leading preamble (pulses that are all similar = short)
        int dataStart = 0;
        for (size_t i = 0; i + 1 < pulses.size(); i += 2) {
            bool p1short = (pulses[i] <= threshold);
            bool p2short = (pulses[i + 1] <= threshold);
            if (p1short != p2short) {
                // Found first actual data pair (one short + one long)
                dataStart = i;
                break;
            }
        }
        frameStarts.push_back(dataStart);
    }

    // Step 6: Decode each frame
    std::vector<String> decodedFrames;
    for (size_t f = 0; f < frameStarts.size(); f++) {
        int start = frameStarts[f];
        int end;
        if (f + 1 < frameStarts.size()) {
            end = frameStarts[f + 1] - 1;
            // Skip sync pulse before next frame
            if (end > start && pulses[end] > syncThreshold) end--;
        } else {
            end = pulses.size();
        }

        String bits = "";
        for (int i = start; i + 1 < end; i += 2) {
            int first = pulses[i];
            int second = pulses[i + 1];

            // Skip sync/gap pulses
            if (first > syncThreshold || second > syncThreshold) continue;

            bool firstIsShort = (first <= threshold);
            bool secondIsShort = (second <= threshold);

            if (firstIsShort && !secondIsShort) {
                bits += "0";  // short + long = 0
            } else if (!firstIsShort && secondIsShort) {
                bits += "1";  // long + short = 1
            } else {
                bits += "?";  // ambiguous
            }
        }

        // Accept frames with >= 8 bits and <= 25% errors
        int questionMarks = 0;
        for (size_t i = 0; i < bits.length(); i++) {
            if (bits.charAt(i) == '?') questionMarks++;
        }

        if (bits.length() >= 8 && questionMarks <= (int)bits.length() / 4) {
            bits.replace("?", "0");
            decodedFrames.push_back(bits);
        }
    }

    if (decodedFrames.empty()) return result;

    result.framesFound = decodedFrames.size();

    // Step 7: Find the most common frame (majority vote across repeats)
    String bestFrame = decodedFrames[0];
    int bestCount = 1;

    for (size_t i = 0; i < decodedFrames.size(); i++) {
        int count = 0;
        for (size_t j = 0; j < decodedFrames.size(); j++) {
            if (decodedFrames[i] == decodedFrames[j]) count++;
        }
        if (count > bestCount) {
            bestCount = count;
            bestFrame = decodedFrames[i];
        }
    }

    result.binary = bestFrame;
    result.bitsDecoded = bestFrame.length();

    // Step 8: Detect protocol
    if (result.bitsDecoded == 24 && ratio > 1.8 && ratio < 3.5 && syncCount > 0) {
        result.protocol = "EV1527";
    } else if (result.bitsDecoded == 24 && ratio > 1.8 && ratio < 3.5) {
        result.protocol = "PT2262";
    } else if (result.bitsDecoded >= 8 && result.bitsDecoded <= 64) {
        result.protocol = "OOK-" + String(result.bitsDecoded) + "bit";
    }

    return result;
}

bool SignalManager::captureRawSignal(std::vector<int>& pulses, int& rssi) {
    // This is handled by the ISR + checkForSignal
    return false;
}

void SignalManager::transmitRawSignal(const std::vector<int>& pulses) {
    ELECHOUSE_cc1101.SetTx();
    pinMode(CC1101_GDO0_PIN, OUTPUT);

    bool pinState = false;
    for (size_t i = 0; i < pulses.size(); i++) {
        pinState = !pinState;
        digitalWrite(CC1101_GDO0_PIN, pinState ? HIGH : LOW);
        delayMicroseconds(pulses[i]);
    }

    digitalWrite(CC1101_GDO0_PIN, LOW);
    ELECHOUSE_cc1101.setSidle();
}



