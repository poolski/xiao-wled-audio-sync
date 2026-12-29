# xiao-audio-sync

Firmware for a Seeed XIAO ESP32-C5 with an INMP441 I2S microphone. It listens to the room and sends
WLED "Sound Sync" V2 packets, so that WLED controllers (QuinLED Dig-Octa Brainboards with WLED 16.0.1)
show audio-reactive effects without their own microphones. The owner sets it up remotely through the
web UI, so every setting must be reachable from the UI. `README.md` has the user-facing setup guide.

## Hardware

- Board: Seeed XIAO ESP32-C5, FQBN `esp32:esp32:XIAO_ESP32C5`, arduino-esp32 core 4.0.0.
- **The ESP32-C5 has no FPU** (no `SOC_CPU_HAS_FPU` in its `soc_caps.h`). Float math is in software and
  is slow (about 88 cycles per operation). Keep per-sample and per-bin float work small.
- INMP441 wiring: VDD 3V3, GND, L/R to GND (left slot), SCK D1 (GPIO0), WS D0 (GPIO1), SD D2 (GPIO25).
  See `xiao_audiosync/audio_input.cpp`.
- I2S: 22050 Hz, 32-bit mono left; samples are divided by 65536 (WLED's 16-bit scale). One block is
  512 samples = 23.22 ms.

## Layout

- `xiao_audiosync/` (Arduino sketch)
  - `audio_dsp.*`: port of WLED v16.0.1 AudioReactive sender processing (mic filter, getSample/agcAvg,
    FFT, 16-band mapping, post-processing). Adds: EQ curve on FFT bins, bar trims, adaptive balance,
    calibration and noise-floor measurements. Pure C++, host-tested.
  - `fft_int.*`: Q15 radix-2 FFT (halves every stage, result = DFT/n) and integer sqrt.
  - `eq.*`: band table (WLED 22050 Hz mapping), RBJ biquads to a per-bin curve, pink reference,
    `compute_calibration`.
  - `calibrator.*`: state machine for the pink-noise run (1 s settle + 10 s) and silence run (1 s + 5 s).
  - `settings.*` (JSON model, clamping), `settings_store.*` (NVS, namespace `keniaudio`, key `json`; an
    old project name, kept so stored settings survive).
  - `net_policy.*` (pure Wi-Fi/AP decisions), `net.*` (WiFi, setup AP, DNS, mDNS `<hostname>.local`,
    default `xiao-audio-sync`).
  - `sync_packet.h` (44-byte V2 packet), `sync_sender.*` (multicast 239.0.0.1:11988 + optional unicast).
  - `app.*`: owns DSP, settings and calibrator; audio FreeRTOS task (prio 5) and the main loop (sends
    sync every 22 ms, live frames at 10 Hz, saves settings 2 s after the last change, logs `stat:` lines).
  - `web.*`: AsyncWebServer endpoints and `/ws` WebSocket. `web_assets.h` is GENERATED. A handler for
    `/x` also matches `/x/...`: register longer paths first.
  - `wled_info.*` (pure): receiver status from a WLED `/json/info`. `receivers.*`: FreeRTOS task (prio 1)
    that finds `_wled._tcp` boards by mDNS every 5 min (results merged; mDNS answers are unreliable) and
    reads `/json/info` of each board and unicast target every 30 s. Read-only.
  - `ha_mqtt.*` (pure): Home Assistant discovery configs, `<host>/<entity>/set` commands, `MusicDetector`.
    `mqtt.*`: esp-mqtt client from `Settings::mqtt`. The task "mqtt" (prio 1) owns the client: start, stop
    (publishes "offline" first), subscribe and publish with `esp_mqtt_client_publish()` (enqueued messages
    leave at only 1 per second). These calls block for up to 10 s on a bad broker, so the main loop only
    posts the wanted config and queues states. esp-mqtt's own task runs at prio 2 (below audio).
  - `version.h`: `XAS_VERSION` from the build flag, "dev" without it.
- `web/index.html`: the whole UI (one file). Home card (status, "Send sound to the lights" pause switch,
  Response preset, "Even out the bars", live bars), then a collapsed "Advanced setup" with six numbered
  steps (Connect, Set the level, Calibrate, Shape (EQ), Balance the bars (trims), Finish (AGC)) and the
  sections Bar response, Lights (receivers), Home Assistant, Firmware, Backup and reset, Network sync.
  UI text is in Simplified Technical English. Check JS with `node --check` on the extracted script.
- `tests/`: host tests (`check.h` mini framework). `tests/wled_ref/wled_decode.h` is WLED's receiver
  decode for conformance.
- `tools/`: `embed_web.py` (gzip page -> `web_assets.h`), `virtual_brainboard.py` (UDP receiver that
  decodes V2 packets; `--http 8090` (default) serves `/json/info` and advertises `_wled._tcp` with `dns-sd`;
  `--quiet` for background use), `gen_pink_reference.cpp`, `offline_calibrate.cpp`, `capture_usb_audio.py`.
- `flasher/`: ESP Web Tools install page with a version selector, and a manifest template.
  `build-site.sh OUTDIR` downloads the `-full.bin` of every release into `<tag>/` with its own manifest
  and writes `versions.json` (newest first). Published to GitHub Pages; the images must be on the same
  site, because release downloads have no CORS headers.
- `.github/workflows/firmware.yml`: on push/PR to `main`, host tests + compile + artifacts. On a `v*` tag,
  also a GitHub release (`-ota.bin`, `-full.bin`, `SHA256SUMS`) and the Pages flasher. A manual run
  (`gh workflow run firmware.yml`) rebuilds the flasher site without a release. The core and
  library versions are pinned there; change them together with the local setup.
- `enclosure/xiao_audio_sync_case.scad`: parametric 3D-printed case (base, front panel, lid).

## Commands

```sh
make -C tests                               # all host tests; every file must print "0 failures"
python3 tools/embed_web.py                  # after any change to web/index.html
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32C5 --build-path build \
  --build-property "compiler.cpp.extra_flags=-DXAS_VERSION=\"$(git describe --always --dirty)\"" xiao_audiosync
curl -4 -F "file=@build/xiao_audiosync.ino.bin" http://xiao-audio-sync.local/api/update  # OTA
P=$(ls /dev/cu.usbmodem* | head -1)
arduino-cli upload --fqbn esp32:esp32:XIAO_ESP32C5 --input-dir build -p $P xiao_audiosync
esptool --port $P --after hard-reset read-mac   # reset the board
```

- `make -C tests` can exit 0 while a check failed. Gate commits on
  `! grep -q "CHECK.*failed"` of its output, not on the exit code alone.
- Use `curl -4` for `.local` names: the IPv6 lookup is slow.
- Serial log: 115200 baud, lines `net: ...`, `cal: ...` and every 5 s
  `stat: blocks N, dsp avg A max M us (budget 23220), loop gap max G us, sent S (+D), heap H`.
  Healthy: blocks ~215 per 5 s, dsp avg ~5.6 ms, +~210 sent per 5 s (42-44 packets/s).
- If upload fails with "No serial data received": replug while holding BOOT, flash, then replug
  normally (a reset from esptool can leave it in the ROM bootloader).

## Enclosure

```sh
openscad --backend=manifold -o enclosure/out/xiao_audio_sync_base.stl -D 'part="base"' enclosure/xiao_audio_sync_case.scad
```

- `part`: `base`, `panel`, `lid` (panel and lid export outside face down), `assembly` (`show_boards`
  adds the board models; turn it off before an export).
- Collision checks `check_panel`, `check_mic`, `check_xiao`, `check_usb`, `check_cable`, `check_lid` must
  print "Current top level object is empty" with `-D press=-0.05`. Asserts cover wire room, USB-C
  alignment, antenna slot and post positions. STLs and `enclosure/out/` are git-ignored.
- Mic: plain side flat on the removable front panel, two pins in the U-notches (`press` = interference,
  default 0.15; tune by reprinting the panel). The panel slides into grooves behind 2 mm front lips and
  the lid holds it down. M2 heat-set inserts: holes 3.2 x 5 mm. USB-C and the antenna cable exit the rear
  wall.
- Not measured: mic PCB 1.6 mm, XIAO PCB 1.2 mm, XIAO parts 3 mm tall, U.FL side position (`ufl_xy`).
  Run `check_lid` with `-D 'ufl_xy=[8,y]'` for y in -4.9..4.9: all must be empty.

## HTTP API (device)

`GET /` (gzip page), `GET /api/status` (also `version`, `receivers{ok,total}`, `mqtt`: off, connecting,
connected or `error: ...`), `GET /api/scan`, `POST /api/wifi {ssid,password}`, `GET /api/info`
(sampleRate, pinkRef, bandBins), `GET|POST /api/settings` (POST merges keys; ignores wifi and hostname),
`POST /api/hostname {hostname}` (validates, saves, restarts after 1 s), `GET /api/calibrate`,
`POST /api/calibrate/start` (pink), `POST /api/calibrate/silence`, `POST /api/calibrate/reset` (clears
calibration and noise floor), `GET /api/settings/export` (backup file: no Wi-Fi block, no passwords),
`POST /api/settings/import` (same rules as POST settings), `POST /api/reset {keepNetwork}` (defaults;
keepNetwork keeps Wi-Fi and hostname; saves, restarts), `POST /api/update` (multipart field `file`: OTA
image; restarts), `GET /api/receivers` (`{ageMs, list[{name,ip,status}]}`, status
`receiving|no_packets|not_receive|no_audioreactive|unreachable`), `POST /api/receivers/scan`,
`POST /api/mqtt {enabled,host,port,user,password,prefix,musicOffDelayS}` (empty password keeps the stored
one if host and user are unchanged). JSON POSTs need `Content-Type: application/json`.
WebSocket `/ws`: text JSON `{b[16] bars, e[16] band energies, v volume, p peak, f major peak}`.

Settings JSON keys: `wifi{ssid}`, `hostname`, `syncPort`, `unicast[]`,
`audio{squelch,gain,agc,inputLevel,riseMs,fallMs,scale,balance,balanceS}`, `response` (derived on GET; on
POST a preset name calm/normal/lively applied before explicit `audio` keys), `sending` (false = pause),
`eq[5]{on,type,freq,gain,q}`, `cal[16]` (dB), `trim[16]` (dB, -24..12), `noise[16]`, `noiseLevel`,
`mqtt{enabled,host,port,user,prefix,musicOffDelayS}` (password only in NVS; import keeps it; reset clears
MQTT).

## Home Assistant (MQTT)

- Availability `<host>/status` (LWT "offline", retained; "online" on connect). States
  `<host>/<entity>/state`, commands `<host>/<entity>/set`, discovery
  `<prefix>/<component>/<host>_<entity>/config` (retained).
- Entities: switch `sending`, select `response`, number `gain` and `squelch`, select `agc`
  (off/normal/vivid/lazy), button `restart`, binary_sensor `music`, sensor `level` (volume after the gate,
  at most 1/s), `receivers` (number receiving); diagnostic `rssi`, `ip`, `uptime`, `version` (every 60 s).
- On `<prefix>/status` = "online" (HA restart) the device sends discovery and states again.
- Retained commands are refused (a retained restart would loop). Non-finite numbers are refused.
- `music`: on after 3 s of gated volume >= 2, off after `musicOffDelayS` of quiet. The squelch gates the
  raw level before the gain, so the volume is never compared with the squelch.
- Test broker:

  ```sh
  printf 'listener 1883\nallow_anonymous true\n' > $TMPDIR/mosquitto.conf
  docker run -d --rm --name xas-mosquitto -p 1883:1883 \
    -v $TMPDIR/mosquitto.conf:/mosquitto/config/mosquitto.conf:ro eclipse-mosquitto:2
  docker exec xas-mosquitto mosquitto_sub -v -t '#'
  docker exec xas-mosquitto mosquitto_pub -t xiao-audio-sync/sending/set -m OFF
  ```

## Decisions to keep

- **WLED fidelity.** The chain follows WLED v16.0.1 `usermods/audioreactive/audio_reactive.cpp`
  (fetch it from `raw.githubusercontent.com/wled/WLED/v16.0.1/...` to check). Read whole functions
  before claiming the port matches: `fftAddAvg()` returns the MEAN of the bins (sum * 0.0625 / count);
  an earlier port summed them and made the highs 62x too strong.
- **Integer FFT** as WLED uses on the C3/S2, plus block scaling (shift each block up to fill int16).
  Without block scaling quiet rooms lose up to 7 dB. The float FFT used ~19 of the 23 ms per block and
  starved the sync sender.
- The FFT always runs (also below the squelch) so the noise floor works; the WLED band chain still gets
  zero bins while the noise gate is closed.
- **Bar response.** Rise/fall are time constants (keep = exp(-23.22 ms / tau)); defaults 17/125 ms give
  WLED's fixed 0.25/0.83 factors, and a test pins today's bars. Scaling modes 0-3 are ported from WLED
  (`FFT_DOWNSCALE` only when mode > 0). Presets: calm (log, 50, 500), normal (sqrt, 17, 125), lively
  (linear, 10, 60), in `settings.cpp` and `index.html`.
- **Adaptive balance** (`audio.balance` 0-100 %, default 0 = WLED; `balanceS` 5-60 s). Music falls off
  faster than the pink calibration target, so the top bands rarely fired (measured -8..-12 dB vs pink).
  Each band follows its own level (only while the noise gate is open) and gets the gain that brings its
  bar to the mean bar of all bands (inverse of `scale_band`, so it depends on the scaling mode), raised to
  the strength, limited to +-12 dB, no lift for bands 18-30 dB below the mean. `BalanceSolver` spreads the
  slow math over 6 blocks; all 16 gains at once made dsp max 12-21 ms. Trims cannot do this (they act
  after the scaling threshold).
- **Calibration** corrects mic + speaker + room so that measured band energies match ideal pink noise
  (`kPinkReferenceDb`, generated by `tools/gen_pink_reference.cpp` from this chain; the table must sum to
  0). It does not aim for flat bars. Correction is clamped to +-12 dB. A test checks that the table
  matches the chain; regenerate it if the chain changes.
- Optional silence run stores a noise floor; then each band of the pink noise must be >= 10 dB above it.
  "Too quiet" without a noise floor = a band's bin sum < 1.
- **Bar trims** are a display choice, separate from calibration. Applied to the 0..255 bars before
  the 255 limit.
- **OTA rollback.** The firmware overrides `verifyRollbackLater()` and marks a new image valid after 60 s
  with audio running, or before a restart requested by the web UI. A crash or power cut earlier boots the
  previous image.
- **Release images.** `-full.bin` is the merged image without its erased (0xFF) tail (8 MB -> ~1.6 MB).
  It covers NVS and otadata, so a full install erases the settings. `-ota.bin` is the app for
  `/api/update` and keeps the settings.
- Sync packets every 22 ms: WLED drops packets that arrive less than 20 ms apart.
- Multicast does not cross subnets. The receivers and the XIAO must be on the same network.
- Hostname: one lowercase DNS label (RFC 1123), set on its own endpoint; a change restarts the device.
- Wi-Fi uses a full channel scan and joins the strongest access point (`net.cpp`). The default fast
  scan joined the first match, a distant AP, and failed for minutes after restarts. Disconnects are
  logged with the reason code.
- Setup AP "Xiao Audio Sync" (open) when no SSID or no connection for 30 s; closes 60 s after the
  station connects.

## Known limitations

- The NVS save 2 s after a settings change stalls the main loop for about 0.28 s (about 13 packets).
- DSP max (wall time) reaches 10-22 ms when Wi-Fi and the web UI are busy; blocks stay at 215 per 5 s.
- A settings import or POST keeps the MQTT password when the host changes. The MQTT prefix accepts `+`,
  `#` and `/`. Balance levels are not reset when the balance is turned off.

## Project rules

- Write the failing test first for application code (TDD); run the whole suite before each commit.
- Commits: Scoped Commits style (`<scope>: <lowercase verb ...>`, <= 72 chars), small and one purpose
  each, body only for what the diff does not say. Stage files by name. Never commit `docs/` or
  `info.json`. Do not bypass hooks or signing.
- Do not change settings on the WLED controllers without asking the owner first.
- Wi-Fi and MQTT passwords must not appear in logs, command lines or agent context.
