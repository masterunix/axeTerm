#!/usr/bin/env python3
"""Draws like an AI agent at work: whole frames inside "hold the picture" marks,
again and again, and what is typed shows up in the next one. For measuring how
long a key takes. Usage: busy-agent.py frames-per-second rows writes-per-frame"""
import os, select, sys, time, tty
rate, rows, parts = float(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3])
tty.setraw(0)
if len(sys.argv) > 5:  # a long history first: this many lines, with this many prompts in them
    lines, prompts = int(sys.argv[4]), int(sys.argv[5])
    for i in range(lines):
        mark = "\x1b]133;A\x07$ \x1b]133;B\x07cmd\r\n\x1b]133;C\x07" if i % (lines // prompts) == 0 else ""
        sys.stdout.write(mark + f"line {i} of some earlier output\r\n" + ("\x1b]133;D;0\x07" if mark else ""))
    sys.stdout.flush()
keys, n, due = 0, 0, time.monotonic()
os.write(1, b"\x1b[2J" if "scroll" in sys.argv else b"\x1b[?1049h\x1b[2J")
while True:
    wait = max(0, due - time.monotonic()) if rate else 1
    if select.select([0], [], [], wait)[0]:
        got = os.read(0, 1024)
        if b"\x03" in got:
            break
        keys += len(got)
    elif rate:
        due = max(due + 1 / rate, time.monotonic())
    n += 1
    body = "".join(f"\x1b[{r + 2};1H\x1b[38;5;{(n + r) % 200 + 20}mstep {n} row {r} \x1b[1mworking on it\x1b[0m and some more text to fill the row\x1b[K" for r in range(rows))
    frame = f"\x1b[?2026h\x1b[?25l\x1b[1;1Hkeys={keys}.\x1b[K{body}\x1b[3;5H\x1b[?25h\x1b[?2026l".encode()
    size = max(1, len(frame) // parts + 1)
    for i in range(0, len(frame), size):
        os.write(1, frame[i:i + size])
        if parts > 1:
            time.sleep(0.001)
