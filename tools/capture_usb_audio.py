#!/usr/bin/env python3
"""Record the raw mic stream of spikes/i2s22k (frames: A5 5A, uint16 count, int16 samples) to a file.

Usage: capture_usb_audio.py PORT SECONDS OUT.raw   (OUT.raw = little-endian int16, 22050 Hz mono)
Needs pyserial (e.g. esptool's Python).
"""
import struct
import sys
import time

import serial


def main() -> None:
    port, seconds, out = sys.argv[1], float(sys.argv[2]), sys.argv[3]
    s = serial.Serial(port, 115200, timeout=0.2)
    s.reset_input_buffer()
    buf = b""
    samples = []
    resyncs = 0
    t_end = time.time() + 1.0  # discard the first second (backlog)
    while time.time() < t_end:
        s.read(16384)
    t_end = time.time() + seconds
    while time.time() < t_end:
        buf += s.read(16384)
        while len(buf) >= 4:
            if buf[0] != 0xA5 or buf[1] != 0x5A:
                buf = buf[1:]
                resyncs += 1
                continue
            n = buf[2] | buf[3] << 8
            if len(buf) < 4 + 2 * n:
                break
            samples.extend(struct.unpack("<%dh" % n, buf[4 : 4 + 2 * n]))
            buf = buf[4 + 2 * n :]
    with open(out, "wb") as f:
        f.write(struct.pack("<%dh" % len(samples), *samples))
    print(f"{len(samples)} samples ({len(samples) / 22050:.1f} s), resyncs={resyncs} -> {out}")


if __name__ == "__main__":
    main()
