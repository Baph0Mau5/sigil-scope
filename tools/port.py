#!/usr/bin/env python3
# Resolve a board to its serial port by something that doesn't move: /dev/ttyACM numbers change as boards come and
# go (a flash once went to the wrong board). Accepts a port path, a MAC (any case, with or without colons), or a
# name from boards.txt next to this file ("xiao AA:BB:CC:DD:EE:FF"). Prints the /dev/serial/by-id path.
import os, re, sys

def resolve(arg):
    if arg.startswith('/dev/'):
        return arg
    names = {}
    f = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'boards.txt')
    if os.path.exists(f):
        for line in open(f):
            p = line.split('#')[0].split()
            if len(p) >= 2: names[p[0].lower()] = p[1]
    mac = names.get(arg.lower(), arg)
    want = re.sub(r'[^0-9a-f]', '', mac.lower())
    if len(want) != 12:
        sys.exit(f"port.py: '{arg}' is not a port, a MAC or a name in boards.txt")
    d = '/dev/serial/by-id'
    for n in sorted(os.listdir(d)) if os.path.isdir(d) else []:
        if want in re.sub(r'[^0-9a-f]', '', n.lower()):
            return os.path.join(d, n)
    sys.exit(f"port.py: no board with MAC {mac} is plugged in")

if __name__ == '__main__':
    print(resolve(sys.argv[1]))
