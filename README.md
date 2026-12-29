# Xiao Audio Sync

Xiao Audio Sync is firmware for a Seeed XIAO ESP32-C5 with an INMP441 I2S microphone. The device listens
to the room and sends WLED "Sound Sync" V2 packets on the local network. WLED controllers that receive
these packets show audio-reactive effects. They do not need their own microphones.

The device has a web UI for Wi-Fi setup, levels, calibration, EQ, bar shape and Home Assistant (MQTT).
You do not need to change the firmware to change a setting.

## What you need

- A Seeed XIAO ESP32-C5 with an external U.FL antenna.
- An INMP441 I2S microphone breakout.
- One or more WLED controllers with the AudioReactive usermod (tested with WLED 16.0.1 on QuinLED
  Dig-Octa Brainboards).
- A Wi-Fi network. The XIAO and the WLED controllers must be on the same subnet, because multicast
  does not cross subnets.
- A USB-C cable for the first flash.

## 1. Connect the microphone

| INMP441 | XIAO ESP32-C5 |
| ------- | ------------- |
| VDD     | 3V3           |
| GND     | GND           |
| L/R     | GND           |
| SCK     | D1 (GPIO0)    |
| WS      | D0 (GPIO1)    |
| SD      | D2 (GPIO25)   |

Connect L/R to GND. This puts the microphone on the left channel, which the firmware reads.

## 2. Install the firmware

You do not have to build the firmware. Use one of these methods:

- **In the browser (easiest).** Open the [web installer](https://poolski.github.io/xiao-wled-audio-sync/)
  in Chrome or Edge on a computer, connect the XIAO with a USB-C cable and click **Connect**.
- **With esptool.** Download `xiao-audio-sync-<version>-full.bin` from the
  [latest release](https://github.com/poolski/xiao-wled-audio-sync/releases/latest) and write it at
  address 0:

  ```sh
  esptool --chip esp32c5 write-flash 0x0 xiao-audio-sync-<version>-full.bin
  ```

The full image erases all settings on the device. To update a device that already works, see
[Update the firmware](#update-the-firmware).

To build the firmware yourself, see [Build from source](#build-from-source).

## 3. Connect the device to Wi-Fi

1. Power the device. With no Wi-Fi settings, it starts an open setup network "Xiao Audio Sync".
2. Connect a phone or laptop to "Xiao Audio Sync". The setup page opens. If it does not open, go to
   <http://192.168.4.1>.
3. Select your Wi-Fi network, enter the password and save.
4. The device connects to your network. The setup network closes 60 seconds after the connection.
5. Open <http://xiao-audio-sync.local>. If the name does not work, find the IP address of the device in
   your router.

If the device cannot connect for 30 seconds, it starts the setup network again. It tries your network
again every 30 seconds.

## 4. Set up the WLED controllers

On each WLED controller, open **Config > Usermods > AudioReactive** and set the sync mode to
**Receive**. Keep the default UDP port 11988.

The Xiao Audio Sync page shows the controllers that it finds, and if they receive the packets.

## 5. Adjust the sound

Open the device page. The **Home** card has the main controls:

- **Send sound to the lights**: pause or start the packets.
- **Response**: calm, normal or lively.
- **Even out the bars**: makes quiet frequency bands fire more often.

For more control, open **Advanced setup** and do the steps in order:

1. **Connect**: Wi-Fi and the device name.
2. **Set the level**: gain and squelch (noise gate).
3. **Calibrate**: play pink noise and let the device measure the microphone, speaker and room.
4. **Shape (EQ)**: change the frequency curve.
5. **Balance the bars**: trim each bar.
6. **Finish (AGC)**: automatic gain.

Each step has an explanation next to it. The device saves changes 2 seconds after the last change.

## Update the firmware

After the first install, you can update over Wi-Fi. The update keeps the settings.

1. Download `xiao-audio-sync-<version>-ota.bin` from the
   [latest release](https://github.com/poolski/xiao-wled-audio-sync/releases/latest).
2. Open the device page, go to **Advanced setup > Firmware** and upload the file.

You can also upload from the command line, for example a file that you built yourself:

```sh
curl -4 -F "file=@build/xiao_audiosync.ino.bin" http://xiao-audio-sync.local/api/update
```

If the new firmware crashes or loses power in the first 60 seconds, the device starts the previous
firmware again.

## Home Assistant

The device can connect to an MQTT broker, for example the Mosquitto add-on. Home Assistant then finds
the device automatically. Set the broker in **Advanced setup > Home Assistant**. The device gives
switches and controls for sending, response, gain, squelch, AGC and restart, and sensors for music,
level, receivers and Wi-Fi signal.

## Build from source

### Install the tools

1. Install [arduino-cli](https://arduino.github.io/arduino-cli/).
2. Install the ESP32 core, version 4.0.0:

   ```sh
   arduino-cli config add board_manager.additional_urls \
     https://espressif.github.io/arduino-esp32/package_esp32_index.json
   arduino-cli core update-index
   arduino-cli core install esp32:esp32@4.0.0
   ```

3. Install the libraries:

   ```sh
   arduino-cli lib install "ESP Async WebServer" "Async TCP" ArduinoJson
   ```

   Tested versions: ESP Async WebServer 3.12.1, Async TCP 3.6.1, ArduinoJson 7.4.3.

### Build and flash

Run these commands from the repository root.

```sh
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32C5 --build-path build \
  --build-property "compiler.cpp.extra_flags=-DXAS_VERSION=\"$(git describe --always --dirty)\"" \
  xiao_audiosync
P=$(ls /dev/cu.usbmodem* | head -1)
arduino-cli upload --fqbn esp32:esp32:XIAO_ESP32C5 --input-dir build -p $P xiao_audiosync
```

The `XAS_VERSION` flag sets the version that the web UI shows. Without the flag, the version is "dev".

If the upload fails with "No serial data received":

1. Hold the BOOT button and connect the USB cable.
2. Flash again.
3. Disconnect the cable and connect it again without the BOOT button.

## Develop

Run the host tests:

```sh
make -C tests
```

Each test file must print "0 failures". A failed check does not always change the exit code, so read
the output.

To make a release, push a tag such as `v1.0.0`. The `firmware` GitHub workflow runs the tests, builds
the firmware, creates a GitHub release with the `-ota.bin` and `-full.bin` files, and updates the web
installer. Each push to `main` also builds the firmware and keeps the files as workflow artifacts.

After a change to `web/index.html`, generate `xiao_audiosync/web_assets.h` again:

```sh
python3 tools/embed_web.py
```

`tools/virtual_brainboard.py` is a WLED receiver for tests. It decodes the packets and serves a WLED
`/json/info`, so you can test without a real controller.

## Enclosure

`enclosure/xiao_audio_sync_case.scad` is a parametric 3D-printable case with a base, a front panel for
the microphone and a lid. Export each part with OpenSCAD:

```sh
openscad --backend=manifold -o enclosure/out/xiao_audio_sync_base.stl \
  -D 'part="base"' enclosure/xiao_audio_sync_case.scad
```

Use `part="panel"` and `part="lid"` for the other parts. The case uses M2 heat-set inserts.

## More information

`CLAUDE.md` has the design decisions, the HTTP API, the settings keys and the open work.
