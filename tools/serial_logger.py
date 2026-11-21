#!/usr/bin/env python3
"""Serial logger for the Sticky that does not reset it on open.

Opens the port with DTR/RTS held low (no auto-reset), then — unless --no-reset — pulses RTS (EN) once for a normal boot
(DTR low keeps GPIO0 high), so the whole boot log is captured. Appends raw bytes to the log file until the time is up.

    python tools/serial_logger.py /dev/cu.usbmodemXXXX boot.log 45   # needs pyserial (the ESP-IDF venv has it)
"""
import argparse
import time

import serial

ap = argparse.ArgumentParser()
ap.add_argument("port")
ap.add_argument("log")
ap.add_argument("minutes", type=float)
ap.add_argument("--no-reset", action="store_true", help="attach without resetting the board")
a = ap.parse_args()

s = serial.Serial()
s.port, s.baudrate, s.timeout = a.port, 115200, 0.2
s.dtr = False
s.rts = False
s.open()
if not a.no_reset:
    time.sleep(0.1)
    s.rts = True  # EN low
    time.sleep(0.15)
    s.rts = False  # EN high -> boot the app
end = time.time() + a.minutes * 60
with open(a.log, "ab", buffering=0) as f:
    f.write(b"\n=== logger start %s ===\n" % time.strftime("%Y-%m-%d %H:%M:%S").encode())
    while time.time() < end:
        d = s.read(4096)
        if d:
            f.write(d)
s.close()
