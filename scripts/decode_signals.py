#!/usr/bin/env python3
"""
433 MHz Signal Log Decoder & Analyzer
=====================================
Parses ESP32 + CC1101 doorbell extender log files, decodes raw pulse data,
identifies protocols/manufacturers, and classifies signals.

Supported protocol detection:
  - EV1527 (common doorbell/remote encoder IC)
  - PT2262 / PT2272 (Princeton Technology remote encoder/decoder)
  - HT6P20 (Holtek encoder for remotes/doorbells)
  - SC5262 / SC5272 (Silan Microelectronics)
  - HS2303 (Hyundai)
  - Generic OOK/ASK fixed-code remotes
  - Weather station sensors (Oregon Scientific, LaCrosse, etc.)

Usage:
  python3 decode_signals.py logs/doorbell_*.log
  python3 decode_signals.py logs/doorbell_*.log --json
  python3 decode_signals.py logs/doorbell_*.log --csv
  python3 decode_signals.py logs/doorbell_*.log --signal-id 5FB2A3ED
"""

import re
import sys
import json
import csv
import io
import os
import glob
import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from typing import List, Optional, Dict, Tuple

# ============================================================
# Data Structures
# ============================================================

@dataclass
class SignalCapture:
    """Parsed signal from log file."""
    signal_id: str
    rssi: int
    pulse_count: int
    duration_ms: int
    pulse_min_us: int
    pulse_max_us: int
    pulse_avg_us: int
    marked: bool
    raw_pulses: List[int]
    line_number: int

@dataclass
class ProtocolMatch:
    """Result of protocol detection."""
    protocol: str
    confidence: float          # 0.0 - 1.0
    manufacturer: str
    description: str
    data_bits: Optional[str]   # Decoded binary data
    address: Optional[str]     # Device address / ID
    command: Optional[str]     # Button / command code
    extra: Dict = field(default_factory=dict)

@dataclass
class SignalAnalysis:
    """Full analysis result for one signal."""
    capture: SignalCapture
    protocols: List[ProtocolMatch]
    classification: str        # "doorbell", "remote", "sensor", "noise", "unknown"
    pulse_histogram: Dict
    timing_clusters: List[Tuple[int, int]]  # (center_us, count)
    is_structured: bool        # True if pulse timings form clear clusters
    occurrence_count: int = 1

# ============================================================
# Log Parser
# ============================================================

def parse_log_file(filepath: str) -> List[SignalCapture]:
    """Parse the ESP32 serial log and extract all signal captures."""
    signals = []

    with open(filepath, 'r', errors='replace') as f:
        content = f.read()

    # Match signal blocks
    pattern = re.compile(
        r'SIGNAL RECEIVED\s*\|\s*ID:\s*(\w+).*?'
        r'RSSI:\s*(-?\d+)\s*dBm.*?'
        r'Pulses:\s*(\d+).*?'
        r'Duration:\s*(\d+)\s*ms.*?'
        r'Pulse min:\s*(\d+)\s*us.*?'
        r'Pulse max:\s*(\d+)\s*us.*?'
        r'Pulse avg:\s*(\d+)\s*us.*?'
        r'Marked:\s*(\S+).*?'
        r'Raw pulses:\s*\[([^]]+)]',
        re.DOTALL
    )

    for i, m in enumerate(pattern.finditer(content)):
        try:
            raw_str = m.group(9)
            raw_pulses = [int(x.strip()) for x in raw_str.split(',') if x.strip()]

            sig = SignalCapture(
                signal_id=m.group(1),
                rssi=int(m.group(2)),
                pulse_count=int(m.group(3)),
                duration_ms=int(m.group(4)),
                pulse_min_us=int(m.group(5)),
                pulse_max_us=int(m.group(6)),
                pulse_avg_us=int(m.group(7)),
                marked=m.group(8).lower() in ('yes', 'true', 'yes ✔'),
                raw_pulses=raw_pulses,
                line_number=content[:m.start()].count('\n') + 1
            )
            signals.append(sig)
        except (ValueError, IndexError) as e:
            print(f"  [WARN] Failed to parse signal block {i}: {e}", file=sys.stderr)

    return signals

# ============================================================
# Timing Analysis Utilities
# ============================================================

def cluster_timings(pulses: List[int], tolerance: float = 0.35) -> List[Tuple[int, int]]:
    """
    Cluster pulse timings into groups.
    Returns list of (center_us, count) sorted by center.
    """
    if not pulses:
        return []

    sorted_p = sorted(pulses)
    clusters = []
    current = [sorted_p[0]]

    for p in sorted_p[1:]:
        center = sum(current) / len(current)
        if abs(p - center) / max(center, 1) <= tolerance:
            current.append(p)
        else:
            clusters.append(current)
            current = [p]
    clusters.append(current)

    return [(int(sum(c) / len(c)), len(c)) for c in clusters]


def find_short_long(pulses: List[int], tolerance: float = 0.35) -> Optional[Tuple[int, int, int]]:
    """
    Try to identify short, long, and sync pulse lengths.
    Returns (short_us, long_us, sync_us) or None.
    """
    clusters = cluster_timings(pulses, tolerance)
    if len(clusters) < 2:
        return None

    # Sort by center timing
    clusters.sort(key=lambda x: x[0])

    # Filter out very low-count outliers (noise)
    total = sum(c[1] for c in clusters)
    significant = [(c, n) for c, n in clusters if n >= max(2, total * 0.05)]

    if len(significant) < 2:
        return None

    short_us = significant[0][0]
    long_us = significant[1][0]

    # Look for a sync pulse (much longer, typically 10-31x short)
    sync_us = 0
    for c, n in significant[2:]:
        if c > long_us * 3:
            sync_us = c
            break

    # Also check the largest cluster center as potential sync
    if sync_us == 0:
        for c, n in clusters:
            if c > long_us * 5 and n >= 1:
                sync_us = c
                break

    return (short_us, long_us, sync_us)


def pulses_to_bits_ev1527(pulses: List[int], short_us: int, long_us: int,
                           tolerance: float = 0.4) -> Optional[str]:
    """
    Decode EV1527-style encoding.
    Short-Long = 0, Long-Short = 1 (pulse pairs).
    """
    bits = []
    i = 0
    while i + 1 < len(pulses):
        p1 = pulses[i]
        p2 = pulses[i + 1]

        is_p1_short = abs(p1 - short_us) / max(short_us, 1) <= tolerance
        is_p1_long = abs(p1 - long_us) / max(long_us, 1) <= tolerance
        is_p2_short = abs(p2 - short_us) / max(short_us, 1) <= tolerance
        is_p2_long = abs(p2 - long_us) / max(long_us, 1) <= tolerance

        if is_p1_short and is_p2_long:
            bits.append('0')
        elif is_p1_long and is_p2_short:
            bits.append('1')
        else:
            # Could be sync pulse or noise — skip
            if p1 > long_us * 3 or p2 > long_us * 3:
                i += 1
                continue
            else:
                # Too much mismatch — stop
                break
        i += 2

    if len(bits) >= 8:
        return ''.join(bits)
    return None


def pulses_to_bits_pt2262(pulses: List[int], short_us: int, long_us: int,
                           tolerance: float = 0.4) -> Optional[str]:
    """
    Decode PT2262-style tri-state encoding.
    Pairs: short-short='F' (floating), short-long='0', long-short='1'
    PT2262 uses 4 pulses per tri-state bit.
    """
    bits = []
    i = 0
    while i + 3 < len(pulses):
        p1, p2, p3, p4 = pulses[i], pulses[i+1], pulses[i+2], pulses[i+3]

        def is_short(v):
            return abs(v - short_us) / max(short_us, 1) <= tolerance
        def is_long(v):
            return abs(v - long_us) / max(long_us, 1) <= tolerance

        if is_short(p1) and is_long(p2) and is_short(p3) and is_long(p4):
            bits.append('0')
        elif is_long(p1) and is_short(p2) and is_long(p3) and is_short(p4):
            bits.append('1')
        elif is_short(p1) and is_long(p2) and is_long(p3) and is_short(p4):
            bits.append('F')  # Floating
        else:
            if any(v > long_us * 5 for v in [p1, p2, p3, p4]):
                i += 1
                continue
            break
        i += 4

    if len(bits) >= 4:
        return ''.join(bits)
    return None


# ============================================================
# Protocol Detectors
# ============================================================

def detect_ev1527(capture: SignalCapture) -> Optional[ProtocolMatch]:
    """
    EV1527: 20-bit fixed code encoder.
    Used in most cheap 433MHz doorbells, remotes, and alarm sensors.
    Manufacturers: various Chinese IC fabs (original by Silvan Chip).

    Format: 20 bits address + 4 bits data = 24 bits total
    Encoding: Short pulse + Long pause = 0, Long pulse + Short pause = 1
    Typical: short ~350us, long ~1050us (1:3 ratio), sync ~10850us
    """
    pulses = capture.raw_pulses
    if len(pulses) < 48:  # Need at least 24 bit-pairs
        return None

    result = find_short_long(pulses)
    if not result:
        return None

    short_us, long_us, sync_us = result

    # EV1527: ratio should be approximately 1:3
    ratio = long_us / max(short_us, 1)
    if ratio < 2.0 or ratio > 5.0:
        return None

    # Try to find the data region (skip leading sync/noise)
    best_bits = None
    best_start = 0
    for start in range(min(10, len(pulses))):
        bits = pulses_to_bits_ev1527(pulses[start:], short_us, long_us)
        if bits and (best_bits is None or len(bits) > len(best_bits)):
            best_bits = bits
            best_start = start

    if not best_bits or len(best_bits) < 20:
        return None

    # EV1527 should have 24 bits (20 addr + 4 data)
    confidence = 0.0
    if len(best_bits) >= 24:
        confidence = 0.8
        if abs(ratio - 3.0) < 0.5:
            confidence += 0.1
        if sync_us > 0 and sync_us > long_us * 8:
            confidence += 0.1
    elif len(best_bits) >= 20:
        confidence = 0.6

    address = best_bits[:20]
    data = best_bits[20:24] if len(best_bits) >= 24 else "????"
    addr_int = int(address, 2)

    return ProtocolMatch(
        protocol="EV1527",
        confidence=min(confidence, 1.0),
        manufacturer="Silvan Chip / Generic Chinese IC",
        description="EV1527 20-bit fixed code encoder. Widely used in 433MHz doorbells, "
                    "wireless remotes, alarm door/window sensors, and garage door openers. "
                    "Common clones: HS2260A, HS2262, RT1527, FP1527, SC2260.",
        data_bits=best_bits,
        address=f"0x{addr_int:05X} ({address})",
        command=f"0x{int(data, 2):X} ({data})" if '?' not in data else None,
        extra={
            "short_us": short_us,
            "long_us": long_us,
            "sync_us": sync_us,
            "ratio": round(ratio, 2),
            "total_bits": len(best_bits),
            "address_decimal": addr_int,
        }
    )


def detect_pt2262(capture: SignalCapture) -> Optional[ProtocolMatch]:
    """
    PT2262: Tri-state remote encoder by Princeton Technology Corp.
    Used in older doorbells, garage openers, alarm remotes.

    Format: 8 address bits + 4 data bits = 12 tri-state bits
    Each tri-state bit: 0, 1, or F (floating)
    """
    pulses = capture.raw_pulses
    if len(pulses) < 48:  # 12 bits * 4 pulses each
        return None

    result = find_short_long(pulses)
    if not result:
        return None

    short_us, long_us, sync_us = result

    ratio = long_us / max(short_us, 1)
    if ratio < 2.0 or ratio > 5.0:
        return None

    best_bits = None
    for start in range(min(10, len(pulses))):
        bits = pulses_to_bits_pt2262(pulses[start:], short_us, long_us)
        if bits and (best_bits is None or len(bits) > len(best_bits)):
            best_bits = bits

    if not best_bits or len(best_bits) < 8:
        return None

    confidence = 0.5
    if len(best_bits) == 12:
        confidence = 0.75
    if 'F' in best_bits:
        confidence += 0.15  # Floating bits are very PT2262-specific

    address = best_bits[:8]
    data = best_bits[8:12] if len(best_bits) >= 12 else "????"

    return ProtocolMatch(
        protocol="PT2262",
        confidence=min(confidence, 1.0),
        manufacturer="Princeton Technology Corp. (Taiwan)",
        description="PT2262 tri-state remote encoder. Used in garage door openers, "
                    "doorbells, alarm systems, and lighting remotes. "
                    "Decoder counterpart: PT2272. Tri-state allows 3^12 = 531441 codes.",
        data_bits=best_bits,
        address=f"{address} (tri-state)",
        command=f"{data} (tri-state)" if '?' not in data else None,
        extra={
            "short_us": short_us,
            "long_us": long_us,
            "sync_us": sync_us,
            "ratio": round(ratio, 2),
            "has_floating": 'F' in best_bits,
        }
    )


def detect_ht6p20(capture: SignalCapture) -> Optional[ProtocolMatch]:
    """
    HT6P20: Holtek encoder IC.
    Used in car alarms, gate remotes, Brazilian doorbells.

    Format: 22 address bits + 2 data bits + anti-code
    Encoding: Short-Long = 0, Long-Short = 1 (like EV1527 but 22+2 format)
    Typical: short ~500us, long ~1000us, pilot/sync ~11.5ms
    """
    pulses = capture.raw_pulses
    if len(pulses) < 48:
        return None

    result = find_short_long(pulses)
    if not result:
        return None

    short_us, long_us, sync_us = result

    ratio = long_us / max(short_us, 1)
    if ratio < 1.5 or ratio > 3.5:
        return None

    # HT6P20 has a tighter ratio around 1:2
    best_bits = None
    for start in range(min(10, len(pulses))):
        bits = pulses_to_bits_ev1527(pulses[start:], short_us, long_us, tolerance=0.45)
        if bits and (best_bits is None or len(bits) > len(best_bits)):
            best_bits = bits

    if not best_bits or len(best_bits) < 22:
        return None

    # HT6P20 specific: 22 addr + 2 data + sometimes anti-code
    confidence = 0.4
    if len(best_bits) >= 24 and len(best_bits) <= 28:
        confidence = 0.65
        if abs(ratio - 2.0) < 0.4:
            confidence += 0.15

    address = best_bits[:22]
    data = best_bits[22:24] if len(best_bits) >= 24 else "??"
    addr_int = int(address, 2)

    return ProtocolMatch(
        protocol="HT6P20",
        confidence=min(confidence, 1.0),
        manufacturer="Holtek Semiconductor (Taiwan)",
        description="HT6P20 22-bit encoder IC. Common in car alarm remotes, "
                    "gate/garage remotes, and doorbells (especially in South America). "
                    "Decoder: HT6D20.",
        data_bits=best_bits,
        address=f"0x{addr_int:06X} ({address})",
        command=f"{data}" if '?' not in data else None,
        extra={
            "short_us": short_us,
            "long_us": long_us,
            "ratio": round(ratio, 2),
            "total_bits": len(best_bits),
        }
    )


def detect_generic_ook(capture: SignalCapture) -> Optional[ProtocolMatch]:
    """
    Generic OOK/ASK fixed code detection.
    Catches signals that have structured pulse timing but don't match
    specific protocols. Many no-brand doorbells and remotes use custom
    encodings derived from common ICs.
    """
    pulses = capture.raw_pulses

    clusters = cluster_timings(pulses, tolerance=0.40)
    if len(clusters) < 2:
        return None

    # Check if pulse timings are structured (not random noise)
    significant = [(c, n) for c, n in clusters if n >= 3]
    if len(significant) < 2:
        return None

    total_in_clusters = sum(n for _, n in significant)
    coverage = total_in_clusters / len(pulses)
    if coverage < 0.5:
        return None

    result = find_short_long(pulses)
    if not result:
        return None

    short_us, long_us, sync_us = result

    # Try EV1527-style decoding as a fallback
    best_bits = None
    for start in range(min(10, len(pulses))):
        bits = pulses_to_bits_ev1527(pulses[start:], short_us, long_us, tolerance=0.5)
        if bits and (best_bits is None or len(bits) > len(best_bits)):
            best_bits = bits

    confidence = 0.3
    if best_bits and len(best_bits) >= 8:
        confidence = 0.5

    # Determine likely device type based on timing
    desc_parts = ["Generic 433 MHz OOK/ASK fixed-code signal."]

    if short_us < 200:
        desc_parts.append("Very short pulses suggest high data-rate sensor or weather station.")
    elif short_us < 500:
        desc_parts.append("Timing typical of doorbell/remote encoder (EV1527-family).")
    elif short_us < 1000:
        desc_parts.append("Timing typical of older remote encoder (PT2262-family).")

    if sync_us > 10000:
        desc_parts.append(f"Sync pulse detected ({sync_us}us) — typical of encoded remote transmitters.")

    return ProtocolMatch(
        protocol="Generic OOK/ASK",
        confidence=confidence,
        manufacturer="Unknown (generic 433 MHz transmitter)",
        description=" ".join(desc_parts),
        data_bits=best_bits,
        address=None,
        command=None,
        extra={
            "short_us": short_us,
            "long_us": long_us,
            "sync_us": sync_us,
            "cluster_count": len(significant),
            "cluster_coverage": round(coverage, 2),
            "clusters": [(c, n) for c, n in significant],
        }
    )


def detect_weather_sensor(capture: SignalCapture) -> Optional[ProtocolMatch]:
    """
    Detect weather station sensor patterns.
    Oregon Scientific, LaCrosse TX, Acurite, and similar sensors
    transmit temperature/humidity on 433 MHz with specific patterns.
    """
    pulses = capture.raw_pulses

    # Oregon Scientific v2.1: ~500us short, ~1000us long, Manchester encoded
    # LaCrosse TX: ~550us short, ~1300us long
    # These sensors typically have 30-60 pulses and moderate duration

    if capture.pulse_count < 30 or capture.pulse_count > 200:
        return None

    clusters = cluster_timings(pulses, tolerance=0.30)
    significant = [(c, n) for c, n in clusters if n >= 5]

    if len(significant) < 2:
        return None

    sorted_sig = sorted(significant, key=lambda x: x[0])
    short_us = sorted_sig[0][0]
    long_us = sorted_sig[1][0] if len(sorted_sig) > 1 else short_us * 2

    # Oregon Scientific: ~500us base, Manchester encoding
    is_oregon = (350 < short_us < 650 and
                 abs(long_us / max(short_us, 1) - 2.0) < 0.5 and
                 capture.pulse_count >= 50)

    # LaCrosse: ~550us base
    is_lacrosse = (400 < short_us < 700 and
                   abs(long_us / max(short_us, 1) - 2.4) < 0.6 and
                   capture.pulse_count >= 40)

    if not (is_oregon or is_lacrosse):
        return None

    if is_oregon:
        proto = "Oregon Scientific v2.1"
        mfr = "Oregon Scientific (IDT/Ames, USA)"
        desc = ("Oregon Scientific weather sensor protocol. Transmits temperature, "
                "humidity, and other weather data. Manchester encoded, ~500us base. "
                "Common models: THN132N, THGR122N, WGR800.")
        confidence = 0.45
    else:
        proto = "LaCrosse TX"
        mfr = "La Crosse Technology (France/China)"
        desc = ("LaCrosse TX-series weather sensor protocol. Transmits temperature "
                "and humidity data. Common models: TX7U, TX29-IT, TX35.")
        confidence = 0.4

    return ProtocolMatch(
        protocol=proto,
        confidence=confidence,
        manufacturer=mfr,
        description=desc,
        data_bits=None,
        address=None,
        command=None,
        extra={
            "short_us": short_us,
            "long_us": long_us,
            "encoding": "Manchester" if is_oregon else "PWM",
        }
    )


# ============================================================
# Signal Classification
# ============================================================

def classify_signal(capture: SignalCapture, protocols: List[ProtocolMatch]) -> str:
    """Classify the signal into a category."""

    # Noise: very few pulses, very weak, no structure
    if capture.pulse_count < 25 and capture.rssi < -85:
        clusters = cluster_timings(capture.raw_pulses)
        significant = [(c, n) for c, n in clusters if n >= 3]
        if len(significant) < 2:
            return "noise"

    # Check protocol matches
    if protocols:
        best = max(protocols, key=lambda p: p.confidence)
        if best.confidence >= 0.6:
            proto_lower = best.protocol.lower()
            if any(k in proto_lower for k in ['oregon', 'lacrosse', 'weather']):
                return "weather_sensor"
            if best.data_bits and len(best.data_bits) >= 20:
                return "doorbell_or_remote"
            return "remote"
        elif best.confidence >= 0.3:
            return "possible_device"

    # Heuristic: signals with very regular structure are likely devices
    clusters = cluster_timings(capture.raw_pulses, 0.35)
    significant = [(c, n) for c, n in clusters if n >= 4]
    total_in = sum(n for _, n in significant)
    coverage = total_in / max(len(capture.raw_pulses), 1)

    if coverage > 0.7 and len(significant) >= 2:
        return "structured_unknown"
    elif coverage > 0.4:
        return "weak_structure"

    return "noise"


# ============================================================
# Main Analysis Engine
# ============================================================

def analyze_signal(capture: SignalCapture) -> SignalAnalysis:
    """Run all detectors on a signal capture."""

    detectors = [
        detect_ev1527,
        detect_pt2262,
        detect_ht6p20,
        detect_weather_sensor,
        detect_generic_ook,
    ]

    protocols = []
    for detector in detectors:
        try:
            result = detector(capture)
            if result:
                protocols.append(result)
        except Exception as e:
            print(f"  [WARN] Detector {detector.__name__} failed: {e}", file=sys.stderr)

    # Sort by confidence
    protocols.sort(key=lambda p: p.confidence, reverse=True)

    clusters = cluster_timings(capture.raw_pulses)
    significant = [(c, n) for c, n in clusters if n >= 3]
    total_in = sum(n for _, n in significant)
    is_structured = (total_in / max(len(capture.raw_pulses), 1)) > 0.5

    # Pulse histogram (bucket to 50us)
    histogram = defaultdict(int)
    for p in capture.raw_pulses:
        bucket = (p // 50) * 50
        histogram[bucket] += 1

    classification = classify_signal(capture, protocols)

    return SignalAnalysis(
        capture=capture,
        protocols=protocols,
        classification=classification,
        pulse_histogram=dict(histogram),
        timing_clusters=clusters,
        is_structured=is_structured,
    )


# ============================================================
# Output Formatters
# ============================================================

def print_analysis(analysis: SignalAnalysis, verbose: bool = True):
    """Pretty-print a signal analysis."""
    cap = analysis.capture

    # Header
    print(f"\n{'='*72}")
    classification_emoji = {
        "doorbell_or_remote": "🔔",
        "remote": "📻",
        "weather_sensor": "🌡️",
        "possible_device": "❓",
        "structured_unknown": "📊",
        "weak_structure": "〰️",
        "noise": "📡",
    }
    emoji = classification_emoji.get(analysis.classification, "❓")
    print(f"  {emoji} Signal ID: {cap.signal_id}  |  Class: {analysis.classification.upper()}")
    print(f"{'─'*72}")

    # Basic info
    print(f"  RSSI:      {cap.rssi} dBm")
    print(f"  Pulses:    {cap.pulse_count}")
    print(f"  Duration:  {cap.duration_ms} ms")
    print(f"  Timing:    min={cap.pulse_min_us}us  max={cap.pulse_max_us}us  avg={cap.pulse_avg_us}us")
    print(f"  Marked:    {'YES ✔' if cap.marked else 'no'}")
    print(f"  Structured: {'YES' if analysis.is_structured else 'no'}")
    if analysis.occurrence_count > 1:
        print(f"  Seen:      {analysis.occurrence_count} times")

    # Timing clusters
    if analysis.timing_clusters:
        sig_clusters = [(c, n) for c, n in analysis.timing_clusters if n >= 2]
        if sig_clusters:
            cluster_str = ", ".join(f"{c}us(×{n})" for c, n in sig_clusters[:8])
            print(f"  Clusters:  {cluster_str}")

    # Protocol matches
    if analysis.protocols:
        print(f"\n  {'─'*68}")
        print(f"  PROTOCOL MATCHES:")
        for i, proto in enumerate(analysis.protocols):
            marker = "★" if i == 0 else "○"
            print(f"\n  {marker} {proto.protocol} (confidence: {proto.confidence:.0%})")
            print(f"    Manufacturer: {proto.manufacturer}")
            print(f"    Description:  {proto.description[:100]}")
            if len(proto.description) > 100:
                # Word-wrap remaining
                remaining = proto.description[100:]
                while remaining:
                    chunk = remaining[:68]
                    if len(remaining) > 68:
                        # Break at last space
                        sp = chunk.rfind(' ')
                        if sp > 20:
                            chunk = remaining[:sp]
                            remaining = remaining[sp+1:]
                        else:
                            remaining = remaining[68:]
                    else:
                        remaining = ""
                    print(f"                  {chunk}")

            if proto.data_bits:
                print(f"    Data bits:    {proto.data_bits}")
                hex_val = hex(int(proto.data_bits.replace('F', '0'), 2)) if all(c in '01F' for c in proto.data_bits) else "N/A"
                print(f"    Hex:          {hex_val}")
            if proto.address:
                print(f"    Address:      {proto.address}")
            if proto.command:
                print(f"    Command:      {proto.command}")
            if proto.extra:
                for k, v in proto.extra.items():
                    if k not in ('clusters',):
                        print(f"    {k}: {v}")
    else:
        if analysis.classification == "noise":
            print(f"\n  → Likely RF noise / interference (no protocol structure detected)")
        else:
            print(f"\n  → No known protocol matched")

    # Raw pulses
    if verbose:
        print(f"\n  Raw pulses ({len(cap.raw_pulses)}):")
        line = "    "
        for i, p in enumerate(cap.raw_pulses):
            chunk = f"{p}"
            if i < len(cap.raw_pulses) - 1:
                chunk += ", "
            if len(line) + len(chunk) > 72:
                print(line)
                line = "    "
            line += chunk
        if line.strip():
            print(line)

    print(f"{'='*72}")


def output_json(analyses: List[SignalAnalysis], filepath: str = None):
    """Output analyses as JSON."""
    data = []
    for a in analyses:
        entry = {
            "signal_id": a.capture.signal_id,
            "rssi": a.capture.rssi,
            "pulse_count": a.capture.pulse_count,
            "duration_ms": a.capture.duration_ms,
            "pulse_min_us": a.capture.pulse_min_us,
            "pulse_max_us": a.capture.pulse_max_us,
            "pulse_avg_us": a.capture.pulse_avg_us,
            "marked": a.capture.marked,
            "classification": a.classification,
            "is_structured": a.is_structured,
            "occurrence_count": a.occurrence_count,
            "raw_pulses": a.capture.raw_pulses,
            "timing_clusters": [{"center_us": c, "count": n} for c, n in a.timing_clusters],
            "protocols": [
                {
                    "protocol": p.protocol,
                    "confidence": p.confidence,
                    "manufacturer": p.manufacturer,
                    "description": p.description,
                    "data_bits": p.data_bits,
                    "address": p.address,
                    "command": p.command,
                    **p.extra,
                }
                for p in a.protocols
            ],
        }
        data.append(entry)

    output = json.dumps(data, indent=2)
    if filepath:
        with open(filepath, 'w') as f:
            f.write(output)
        print(f"JSON written to {filepath}")
    else:
        print(output)


def output_csv(analyses: List[SignalAnalysis], filepath: str = None):
    """Output analyses as CSV."""
    buf = io.StringIO() if not filepath else open(filepath, 'w', newline='')
    writer = csv.writer(buf)

    writer.writerow([
        "signal_id", "rssi", "pulse_count", "duration_ms",
        "pulse_min_us", "pulse_max_us", "pulse_avg_us",
        "classification", "is_structured", "occurrence_count",
        "best_protocol", "confidence", "manufacturer",
        "data_bits", "address", "command", "raw_pulses"
    ])

    for a in analyses:
        best_proto = a.protocols[0] if a.protocols else None
        writer.writerow([
            a.capture.signal_id,
            a.capture.rssi,
            a.capture.pulse_count,
            a.capture.duration_ms,
            a.capture.pulse_min_us,
            a.capture.pulse_max_us,
            a.capture.pulse_avg_us,
            a.classification,
            a.is_structured,
            a.occurrence_count,
            best_proto.protocol if best_proto else "",
            f"{best_proto.confidence:.2f}" if best_proto else "",
            best_proto.manufacturer if best_proto else "",
            best_proto.data_bits if best_proto else "",
            best_proto.address if best_proto else "",
            best_proto.command if best_proto else "",
            json.dumps(a.capture.raw_pulses),
        ])

    if filepath:
        buf.close()
        print(f"CSV written to {filepath}")
    else:
        print(buf.getvalue())
        buf.close()


def print_summary(analyses: List[SignalAnalysis]):
    """Print a summary overview of all analyzed signals."""
    print(f"\n{'='*72}")
    print(f"  SIGNAL ANALYSIS SUMMARY")
    print(f"{'='*72}")
    print(f"  Total signals captured: {sum(a.occurrence_count for a in analyses)}")
    print(f"  Unique signal IDs:      {len(analyses)}")

    # Classification breakdown
    class_counts = Counter(a.classification for a in analyses)
    print(f"\n  Classification breakdown:")
    for cls, cnt in class_counts.most_common():
        print(f"    {cls:25s}: {cnt}")

    # Protocol breakdown
    proto_counts = Counter()
    for a in analyses:
        if a.protocols:
            proto_counts[a.protocols[0].protocol] += 1

    if proto_counts:
        print(f"\n  Protocol detection:")
        for proto, cnt in proto_counts.most_common():
            print(f"    {proto:25s}: {cnt} signals")

    # Manufacturer breakdown
    mfr_counts = Counter()
    for a in analyses:
        if a.protocols:
            mfr_counts[a.protocols[0].manufacturer] += 1

    if mfr_counts:
        print(f"\n  Manufacturers detected:")
        for mfr, cnt in mfr_counts.most_common():
            print(f"    {mfr[:50]:50s}: {cnt}")

    # Most seen signals
    repeated = [(a.capture.signal_id, a.occurrence_count, a.classification,
                 a.protocols[0].protocol if a.protocols else "unknown")
                for a in analyses if a.occurrence_count > 1]
    repeated.sort(key=lambda x: x[1], reverse=True)

    if repeated:
        print(f"\n  Most repeated signals (potential doorbells/devices):")
        for sid, cnt, cls, proto in repeated[:15]:
            print(f"    {sid}: {cnt:3d} times  [{cls}]  ({proto})")

    # RSSI distribution
    rssi_values = [a.capture.rssi for a in analyses]
    if rssi_values:
        print(f"\n  RSSI range: {min(rssi_values)} to {max(rssi_values)} dBm")
        strong = sum(1 for r in rssi_values if r > -70)
        medium = sum(1 for r in rssi_values if -85 < r <= -70)
        weak = sum(1 for r in rssi_values if r <= -85)
        print(f"    Strong (> -70 dBm):  {strong}")
        print(f"    Medium (-85 to -70): {medium}")
        print(f"    Weak   (< -85 dBm):  {weak}")

    # Interesting signals (strong RSSI + protocol match)
    interesting = [a for a in analyses
                   if a.protocols and a.protocols[0].confidence >= 0.5
                   and a.capture.rssi > -80]
    if interesting:
        print(f"\n  ★ HIGH-INTEREST signals (strong + protocol match):")
        for a in interesting[:10]:
            p = a.protocols[0]
            print(f"    {a.capture.signal_id}: RSSI={a.capture.rssi}dBm "
                  f"{p.protocol}({p.confidence:.0%}) "
                  f"addr={p.address or 'N/A'}")

    print(f"\n{'='*72}")


# ============================================================
# Main Entry Point
# ============================================================

def main():
    parser = argparse.ArgumentParser(
        description="433 MHz Signal Log Decoder & Analyzer",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""
Examples:
  %(prog)s logs/doorbell_20260309_110732.log
  %(prog)s logs/*.log --json --output decoded.json
  %(prog)s logs/*.log --csv --output decoded.csv
  %(prog)s logs/*.log --signal-id 5FB2A3ED
  %(prog)s logs/*.log --min-confidence 0.6
  %(prog)s logs/*.log --class doorbell_or_remote
        """
    )
    parser.add_argument("logfiles", nargs="*", help="Log file(s) to analyze (default: all in logs/)")
    parser.add_argument("--json", action="store_true", help="Output as JSON")
    parser.add_argument("--csv", action="store_true", help="Output as CSV")
    parser.add_argument("--output", "-o", help="Output file path (default: stdout)")
    parser.add_argument("--signal-id", "-s", help="Analyze only this signal ID")
    parser.add_argument("--min-confidence", type=float, default=0.0,
                        help="Only show signals with protocol confidence >= this value")
    parser.add_argument("--class", dest="filter_class",
                        help="Only show signals of this classification")
    parser.add_argument("--no-noise", action="store_true",
                        help="Filter out noise signals")
    parser.add_argument("--summary-only", action="store_true",
                        help="Only print the summary, not individual signals")
    parser.add_argument("--verbose", "-v", action="store_true", default=True,
                        help="Show raw pulse data (default: on)")
    parser.add_argument("--brief", "-b", action="store_true",
                        help="Brief output (hide raw pulses)")

    args = parser.parse_args()

    # Auto-discover log files if none provided
    if not args.logfiles:
        script_dir = os.path.dirname(os.path.abspath(__file__))
        project_dir = os.path.dirname(script_dir)  # Go up from scripts/ to project root
        logs_dir = os.path.join(project_dir, "logs")
        args.logfiles = sorted(glob.glob(os.path.join(logs_dir, "doorbell_*.log")))
        if not args.logfiles:
            print(f"No log files found in {logs_dir}/", file=sys.stderr)
            print(f"Run 'make log' to capture signals first.", file=sys.stderr)
            sys.exit(1)
        print(f"📁 Auto-discovered {len(args.logfiles)} log file(s) in {logs_dir}/", file=sys.stderr)

    # Parse all log files
    all_signals = []
    for filepath in args.logfiles:
        try:
            print(f"📂 Parsing: {filepath}", file=sys.stderr)
            signals = parse_log_file(filepath)
            print(f"   Found {len(signals)} signal captures", file=sys.stderr)
            all_signals.extend(signals)
        except FileNotFoundError:
            print(f"   [ERROR] File not found: {filepath}", file=sys.stderr)
        except Exception as e:
            print(f"   [ERROR] Failed to parse {filepath}: {e}", file=sys.stderr)

    if not all_signals:
        print("No signals found in the provided log files.", file=sys.stderr)
        sys.exit(1)

    # Group by signal ID, keep first occurrence but count repeats
    id_groups = defaultdict(list)
    for sig in all_signals:
        id_groups[sig.signal_id].append(sig)

    # Filter
    if args.signal_id:
        if args.signal_id in id_groups:
            id_groups = {args.signal_id: id_groups[args.signal_id]}
        else:
            print(f"Signal ID {args.signal_id} not found in logs.", file=sys.stderr)
            sys.exit(1)

    # Analyze
    print(f"\n🔍 Analyzing {len(id_groups)} unique signals...\n", file=sys.stderr)
    analyses = []
    for sig_id, captures in id_groups.items():
        # Use the first capture (has the raw pulse data)
        analysis = analyze_signal(captures[0])
        analysis.occurrence_count = len(captures)
        analyses.append(analysis)

    # Apply filters
    if args.no_noise:
        analyses = [a for a in analyses if a.classification != "noise"]
    if args.min_confidence > 0:
        analyses = [a for a in analyses
                    if a.protocols and a.protocols[0].confidence >= args.min_confidence]
    if args.filter_class:
        analyses = [a for a in analyses if a.classification == args.filter_class]

    # Sort: most interesting first (high confidence, high occurrence, strong RSSI)
    analyses.sort(key=lambda a: (
        a.protocols[0].confidence if a.protocols else 0,
        a.occurrence_count,
        -abs(a.capture.rssi),
    ), reverse=True)

    # Output
    if args.json:
        output_json(analyses, args.output)
    elif args.csv:
        output_csv(analyses, args.output)
    else:
        if not args.summary_only:
            for analysis in analyses:
                print_analysis(analysis, verbose=not args.brief)

        print_summary(analyses)


if __name__ == "__main__":
    main()



