#!/usr/bin/env python3
"""Record a Pharos console with host timestamps, for timing a bench test.

    python3 tools/bench/record.py --port /dev/cu.usbmodemNNNN 420 run1.log

Every console line is written as `<seconds since start> <line>`, appended to
the file, flushed per line - so the log survives a crash of either end and a
second process can read it while the test runs. The device's own tick is in
each line too; the host stamp is what lets a stopwatch event ("I pressed the
button at 12:03:10") be laid against the device's timeline.

This is how the 45-second alert delay of 2026-12-01 was found: the Watch
lens had logged its verdict long before the alert line appeared.
"""
import re
import sys
import time

import serial

if len(sys.argv) != 5 or sys.argv[1] != '--port':
    sys.exit(__doc__)
port, secs, path = sys.argv[2], float(sys.argv[3]), sys.argv[4]
out = open(path, 'a')
s = serial.Serial(port, 115200, timeout=0.2)
s.setDTR(True)
s.setRTS(False)
t0 = time.time()
buf = b''
while time.time() - t0 < secs:
    d = s.read(4096)
    if not d:
        continue
    buf += d
    while b'\n' in buf:
        line, buf = buf.split(b'\n', 1)
        txt = re.sub(r'\x1b\[[0-9;]*m', '', line.decode('utf-8', 'replace')).rstrip()
        out.write('%7.1f %s\n' % (time.time() - t0, txt))
        out.flush()
