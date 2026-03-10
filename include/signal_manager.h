#pragma once

#include <Arduino.h>
#include <vector>
#include <deque>
#include <map>
#include <ELECHOUSE_CC1101_SRC_DRV.h>
#include "config.h"

// Represents a captured 433MHz signal
struct CapturedSignal {
    String id;                              // Unique identifier (derived from binary code)
    String binaryCode;                      // Decoded binary string ("10100101...")
    String protocol;                        // Detected protocol ("EV1527", "PT2262", "Unknown")
    int codeBits;                           // Number of decoded bits
    std::vector<int> rawPulses;             // Raw pulse timings (microseconds)
    unsigned long firstSeen;                // Timestamp first captured
    unsigned long lastSeen;                 // Timestamp last seen
    int rssi;                               // Signal strength
    uint32_t hitCount;                      // How many times seen
    int shortPulse;                         // Detected short pulse width (us)
    int longPulse;                          // Detected long pulse width (us)
    int syncPulse;                          // Detected sync pulse width (us)
};

class SignalManager {
public:
    SignalManager();

    // Initialize CC1101
    bool begin();

    // Start listening for signals
    void startListening();

    // Stop listening (before transmitting)
    void stopListening();

    // Check for incoming signal (call in loop)
    // Returns true if a new signal was captured
    bool checkForSignal();

    // Transmit a signal by ID
    bool transmitSignal(const String& id);

    // Get all captured signals
    const std::map<String, CapturedSignal>& getCapturedSignals() const;

    // Mark/unmark an ID for Telegram notification
    void markForRepeating(const String& id);
    void unmarkForRepeating(const String& id);
    bool isMarkedForRepeating(const String& id) const;

    // Get all marked IDs
    const std::vector<String>& getMarkedIds() const;

    // Set marked IDs (for loading from storage)
    void setMarkedIds(const std::vector<String>& ids);

    // Clear all unmarked captured signals
    void clearCaptured();

    // Get last captured signal ID
    String getLastCapturedId() const;

    // Get a captured signal by ID (returns nullptr if not found)
    const CapturedSignal* getSignalById(const String& id) const;

    // Check if a signal was recently received (any signal, for retransmit)
    bool hasRecentSignal() const;
    String getRecentSignalId() const;
    void clearRecentSignal();

    // Check if the recent signal is marked (for Telegram notification)
    bool isRecentSignalMarked() const;

private:
    std::map<String, CapturedSignal> _capturedSignals;  // All signals (marked + FIFO)
    std::deque<String> _fifoOrder;                       // FIFO order for unmarked signals
    std::vector<String> _markedIds;
    String _lastCapturedId;
    String _recentSignalId;
    unsigned long _recentSignalTime;
    bool _listening;

    // Evict oldest unmarked signal from FIFO when full
    void evictOldestUnmarked();

    // Generate unique ID from raw pulse data
    String generateSignalId(const std::vector<int>& pulses);

    // Decode raw pulses into binary string
    // Returns: binary string like "101001010101..." or "" if can't decode
    struct DecodeResult {
        String binary;          // "10100101..."
        String protocol;        // "EV1527", "PT2262", "Unknown"
        int shortPulse;         // Detected short pulse (us)
        int longPulse;          // Detected long pulse (us)
        int syncPulse;          // Detected sync pulse (us), 0 if none
        int bitsDecoded;        // Number of bits
        int framesFound;        // Number of repeated frames
    };
    DecodeResult decodeBinary(const std::vector<int>& pulses);

    // Generate ID from binary code (hex representation)
    String binaryToId(const String& binary);

    // Capture raw signal from CC1101
    bool captureRawSignal(std::vector<int>& pulses, int& rssi);

    // Transmit raw signal via CC1101
    void transmitRawSignal(const std::vector<int>& pulses);
};


