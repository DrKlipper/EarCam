#!/usr/bin/env python3
"""EarCam: record the camera's UART log (DP pad -> GPIO20 of the ESP32-C3) to a file and show it live.

  tools/caplog [SECONDS] [FILE]     default: 60 s into lokal/logs/boot-<date>-<time>.log
  tools/camlog                      the same without a time limit (0 seconds), Ctrl+C ends

Releases the debug lines first, so a camera halted by tools/poke can boot normally once it is
power-cycled. The log can contain the camera's MAC and nearby Wi-Fi names: keep the files local.
"""
import argparse, os, sys, time
import serial

ap = argparse.ArgumentParser()
ap.add_argument("--port", required=True)
ap.add_argument("secs", nargs="?", type=float, default=60)
ap.add_argument("file", nargs="?")
a = ap.parse_args()
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
out = a.file or os.path.join(root, "lokal", "logs", time.strftime("boot-%Y%m%d-%H%M%S.log"))
os.makedirs(os.path.dirname(out), exist_ok=True)

p = serial.Serial(a.port, 115200, timeout=0.05)
p.rts = False          # RTS before DTR, otherwise the C3 resets into its download mode (see tools/txwprog.py)
p.dtr = False
time.sleep(0.3)
p.read(1 << 16)
for c in (b"!jrel\n", b"!log 1\n"):
    p.write(c)
    time.sleep(0.2)
p.read(1 << 16)
if a.secs > 0:
    print(f"recording {a.secs:.0f} s to {out}: restart the camera now (Ctrl+C stops early)", flush=True)
else:
    print(f"recording to {out} until Ctrl+C", flush=True)
n = 0
end = time.time() + a.secs if a.secs > 0 else float("inf")
try:
    with open(out, "wb") as f:
        while time.time() < end:
            d = p.read(8192)
            if d:
                f.write(d)
                f.flush()
                n += len(d)
                sys.stdout.write(d.decode("utf-8", "replace"))
                sys.stdout.flush()
except KeyboardInterrupt:
    pass
p.write(b"!log 0\n")
time.sleep(0.2)
p.close()
print(f"\n{n} bytes recorded in {out}")
