#!/usr/bin/env python3
"""Send console commands to a Pharos board and print what it says.

    python3 tools/bench/con.py --port /dev/cu.usbmodemNNNN "diag@3" "tower@2"

Each argument is `command@seconds`: the command is sent, then the console is
read for that long. `@4` alone just listens. ANSI colour is stripped.

ALWAYS PASS --port. More than one board is often on this bench, sometimes
driven by another session, and every nav word sent to the wrong one scrambles
somebody else's test. Confirm who answers with `diag`: Pharos prints
`lens : ... (21 registered)` and `fence : clean - receive-only`.
"""
import re
import sys
import time

import serial

args = sys.argv[1:]
if len(args) < 2 or args[0] != '--port':
    sys.exit(__doc__)
port, args = args[1], args[2:]
s = serial.Serial(port, 115200, timeout=0.2)
s.setDTR(True)   # the board stays silent without DTR
s.setRTS(False)


def drain(t):
    end = time.time() + t
    out = b''
    while time.time() < end:
        out += s.read(4096)
    sys.stdout.write(re.sub(r'\x1b\[[0-9;]*m', '', out.decode('utf-8', 'replace')))
    sys.stdout.flush()


drain(0.3)
for a in args:
    c, _, t = a.rpartition('@')
    print('\n>>> ' + c)
    if c:
        s.write(c.encode() + b'\r\n')
    drain(float(t))
