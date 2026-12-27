#!/usr/bin/env python3
# Talk to sigil-scope over USB serial: print what it says, send commands, wait.
#   python tools/console.py <port | MAC | name in tools/boards.txt> [--boot SECONDS] [CMD[@WAIT_S] ...]
# e.g. tools/console.py /dev/ttyACM0 --boot 8 status xtal selftest@40
import os, sys, time, serial
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from port import resolve

def main():
    a = sys.argv[1:]
    port, boot, cmds = resolve(a[0]), 6.0, []
    i = 1
    while i < len(a):
        if a[i] == "--boot": boot = float(a[i + 1]); i += 2; continue
        cmds.append(a[i]); i += 1
    s = serial.Serial(port, 115200, timeout=0.1)
    def pump(sec):
        end = time.time() + sec
        while time.time() < end:
            d = s.read(4096)
            if d: sys.stdout.write(d.decode("utf-8", "replace")); sys.stdout.flush()
    pump(boot)
    for c in cmds:
        cmd, _, wait = c.partition("@")
        sys.stdout.write(f"\n>>> {cmd}\n"); s.write((cmd + "\n").encode()); pump(float(wait) if wait else 3.0)
    s.close()

main()
