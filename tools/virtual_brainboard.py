#!/usr/bin/env python3
"""A virtual WLED receiver for the XIAO audio-sync sender.

Joins 239.0.0.1:PORT, accepts a packet only as WLED 16.0.1 does (exactly 44 bytes, header "00002"),
and shows the 16 bands, volume, peak and major peak as terminal bars.

  virtual_brainboard.py [--port 11988] [--once N]

--once N prints N decoded packets as JSON lines, then a summary line, and exits (for scripted checks).
"""
import argparse
import json
import socket
import struct
import sys
import time

FMT = "<6s2xffBx16sHff"  # WLED audioSyncPacket V2, 44 bytes
assert struct.calcsize(FMT) == 44


def open_socket(port: int) -> socket.socket:
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if hasattr(socket, "SO_REUSEPORT"):
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
    s.bind(("", port))
    mreq = struct.pack("4s4s", socket.inet_aton("239.0.0.1"), socket.inet_aton("0.0.0.0"))
    s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
    s.settimeout(1.0)
    return s


def decode(data: bytes):
    if len(data) != 44 or data[:6] != b"00002\x00":
        return None
    header, raw, smth, peak, bands, _, mag, major = struct.unpack(FMT, data)
    return {"sampleRaw": raw, "sampleSmth": smth, "peak": peak > 0, "bands": list(bands),
            "magnitude": mag, "majorPeak": major}


def bar(v: float, width: int) -> str:
    n = int(max(0.0, min(1.0, v)) * width)
    return "#" * n + "." * (width - n)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=11988)
    ap.add_argument("--once", type=int, default=0)
    args = ap.parse_args()
    s = open_socket(args.port)
    ok = rejected = 0
    t0 = time.time()
    rate_t, rate_n, rate = time.time(), 0, 0.0
    while True:
        try:
            data, addr = s.recvfrom(256)
        except socket.timeout:
            if args.once:
                break
            continue
        p = decode(data)
        if p is None:
            rejected += 1
            continue
        ok += 1
        rate_n += 1
        if time.time() - rate_t >= 1.0:
            rate = rate_n / (time.time() - rate_t)
            rate_t, rate_n = time.time(), 0
        if args.once:
            p["from"] = addr[0]
            print(json.dumps(p))
            if ok >= args.once:
                break
            continue
        lines = [f"from {addr[0]}  {rate:5.1f} pkt/s  ok {ok}  rejected {rejected}",
                 f"vol  {bar(p['sampleSmth'] / 255, 40)} {p['sampleSmth']:6.1f}   peak {'*' if p['peak'] else ' '}",
                 f"major peak {p['majorPeak']:7.0f} Hz   magnitude {p['magnitude']:9.1f}"]
        for i, v in enumerate(p["bands"]):
            lines.append(f"b{i:02d} {bar(v / 255, 40)} {v:3d}")
        sys.stdout.write("\x1b[H\x1b[2J" + "\n".join(lines) + "\n")
        sys.stdout.flush()
    elapsed = time.time() - t0
    print(json.dumps({"summary": True, "ok": ok, "rejected": rejected, "seconds": round(elapsed, 2),
                      "rate": round(ok / elapsed, 1) if elapsed else 0}))


if __name__ == "__main__":
    main()
