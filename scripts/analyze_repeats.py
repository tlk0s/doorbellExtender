#!/usr/bin/env python3
"""Quick analysis of signal ID repetition in log files."""
import re
import sys
from collections import Counter

def analyze(logfile):
    with open(logfile, 'r', errors='replace') as f:
        content = f.read()

    # Extract all signal IDs from SIGNAL RECEIVED lines
    ids = re.findall(r'SIGNAL RECEIVED\s+\|\s+ID:\s+([A-F0-9]{8})', content)

    # Also count "Known signal" hits (same ID received again while in FIFO)
    known_hits = re.findall(r'Known signal, total hits:\s+(\d+)', content)

    # Count noise rejections
    noise_rejections = len(re.findall(r'\[Noise] Rejected:', content))

    counter = Counter(ids)
    total = len(ids)
    unique = len(counter)
    repeated = {sid: cnt for sid, cnt in counter.items() if cnt > 1}
    one_time = unique - len(repeated)

    print(f"{'='*60}")
    print(f"  LOG FILE SIGNAL ANALYSIS")
    print(f"  {logfile}")
    print(f"{'='*60}")
    print(f"  Total signals received:     {total}")
    print(f"  Unique signal IDs:          {unique}")
    print(f"  IDs seen only once:         {one_time} ({one_time/max(unique,1)*100:.1f}%)")
    print(f"  IDs seen more than once:    {len(repeated)} ({len(repeated)/max(unique,1)*100:.1f}%)")
    if known_hits:
        total_known = len(known_hits)
        max_hit = max(int(h) for h in known_hits)
        print(f"  'Known signal' re-detections: {total_known} (max hits: {max_hit})")
    if noise_rejections:
        print(f"  Noise rejections:           {noise_rejections}")
    print(f"{'─'*60}")

    if repeated:
        print(f"\n  REPEATED SIGNALS ({len(repeated)} IDs):")
        print(f"  {'ID':<12} {'Count':>6}  {'% of total':>10}")
        print(f"  {'─'*32}")
        for sid, cnt in counter.most_common():
            if cnt > 1:
                print(f"  {sid:<12} {cnt:>6}x  {cnt/total*100:>9.1f}%")

        print(f"\n  ★ Repeated signals are likely REAL DEVICES (doorbells, remotes, sensors)")
        print(f"  Mark them in the Web UI for repeating!")
    else:
        print(f"\n  No repeated signal IDs found.")

    print(f"\n{'─'*60}")
    print(f"  SIGNAL QUALITY ANALYSIS:")

    # Analyze pulse patterns from the log
    pulse_counts = [int(x) for x in re.findall(r'Pulses:\s+(\d+)', content)]
    rssi_values = [int(x) for x in re.findall(r'RSSI:\s+(-?\d+)\s+dBm', content)]
    durations = [int(x) for x in re.findall(r'Duration:\s+(\d+)\s+ms', content)]

    if pulse_counts:
        avg_pulses = sum(pulse_counts) / len(pulse_counts)
        print(f"  Avg pulse count: {avg_pulses:.0f} (real doorbells typically 48-100)")
        low_pulse = sum(1 for p in pulse_counts if p < 40)
        print(f"  Signals with <40 pulses: {low_pulse}/{total} ({low_pulse/max(total,1)*100:.0f}%)")

    if rssi_values:
        avg_rssi = sum(rssi_values) / len(rssi_values)
        print(f"  Avg RSSI: {avg_rssi:.0f} dBm", end="")
        if avg_rssi < -82:
            print(f"  ← VERY WEAK (noise floor)")
        elif avg_rssi < -70:
            print(f"  ← weak")
        else:
            print(f"  ← good")
        strong = sum(1 for r in rssi_values if r > -70)
        print(f"  Signals with RSSI > -70 dBm: {strong}/{total}")

    if durations:
        short_signals = sum(1 for d in durations if d < 30)
        print(f"  Signals shorter than 30ms: {short_signals}/{total} ({short_signals/max(total,1)*100:.0f}%)")

    print(f"\n{'─'*60}")
    print(f"  CONCLUSION:")
    if len(repeated) == 0 and total > 20:
        print(f"  ⚠️  NO REPEATED SIGNALS in {total} captures.")
        print(f"  The CC1101 is capturing RF NOISE, not real device signals.")
        print(f"")
        print(f"  After firmware update (tighter bandwidth + noise filter),")
        print(f"  press your doorbell during capture. Real signals will:")
        print(f"    - Appear MULTIPLE times with the SAME ID")
        print(f"    - Have 48+ pulses with regular timing patterns")
        print(f"    - Have RSSI stronger than -75 dBm (close proximity)")
        print(f"")
        print(f"  If still no repeats after update, check:")
        print(f"  1. CC1101 antenna is connected (wire or PCB antenna)")
        print(f"  2. Doorbell frequency is 433.92 MHz (not 315/868 MHz)")
        print(f"  3. Move ESP32+CC1101 closer to the doorbell transmitter")
    elif len(repeated) == 0:
        print(f"  Too few signals ({total}) to draw conclusions.")
        print(f"  Run longer and press the doorbell multiple times.")
    elif len(repeated) < 5:
        print(f"  {len(repeated)} repeated signal(s) detected — likely real devices!")
        print(f"  Mark them in the Web UI for repeating.")
    else:
        print(f"  Good: {len(repeated)} repeated signals = {len(repeated)} devices detected.")
    print(f"{'='*60}")

if __name__ == "__main__":
    if len(sys.argv) < 2:
        import os, glob
        script_dir = os.path.dirname(os.path.abspath(__file__))
        project_dir = os.path.dirname(script_dir)  # Go up from scripts/ to project root
        logs_dir = os.path.join(project_dir, "logs")
        logs = sorted(glob.glob(os.path.join(logs_dir, "doorbell_*.log")))
        if logs:
            print(f"Auto-discovered {len(logs)} log file(s) in {logs_dir}/\n")
            for f in logs:
                analyze(f)
        else:
            print(f"No log files found in {logs_dir}/")
            print("Run 'make log' to capture signals first.")
    else:
        for f in sys.argv[1:]:
            analyze(f)

