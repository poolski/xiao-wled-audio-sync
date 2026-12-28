#!/usr/bin/env python3
"""Store Wi-Fi credentials on the XIAO over USB serial.

  provision_serial.py PORT SSID

Asks for the password without echo, sends "wifi\\t<ssid>\\t<password>\\n", and prints the device log
for 20 s so you can see it connect.
"""
import getpass
import sys
import time

import serial


def main() -> None:
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    port, ssid = sys.argv[1], sys.argv[2]
    password = getpass.getpass(f"Password for {ssid}: ")
    if "\t" in ssid + password or "\n" in ssid + password:
        sys.exit("tabs and newlines are not supported")
    with serial.Serial(port, 115200, timeout=0.5) as s:
        time.sleep(0.5)
        s.reset_input_buffer()
        s.write(f"wifi\t{ssid}\t{password}\n".encode())
        end = time.time() + 20
        while time.time() < end:
            line = s.readline().decode(errors="replace").rstrip()
            if line:
                print(line)
                if line.startswith("wifi: connected"):
                    break


if __name__ == "__main__":
    main()
