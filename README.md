# Patternflow — audio-jbrew v0.7.3

A modified edition based on the original Patternflow audio firmware: the
**Audio** edition (v0.7.3) plus a custom **demo** feature — an orientation-aware
pattern carousel with its own console page.

Patternflow is created by [engmung](https://github.com/engmung/Patternflow).
This repository is a self-contained snapshot: the Patternflow core (v3.12.0),
the audio features, the demo feature, the build tooling, the bundled libraries,
and a prebuilt firmware image. No upstream core file is modified — the demo
feature lives entirely in `firmware/patternflow/features/demo/`.

## What's in the image

| Feature | What it does |
|---|---|
| `osc` | OSC / UDP control (knobs, patterns, buttons) from Max, TouchDesigner, Ableton |
| `audio` | Browser / phone audio-reactive control over a WebSocket (port 81) |
| `audio_in` | On-board PDM microphone drives the knobs (`PF_AUDIO_IN_DRIVES_KNOBS 1`) |
| `demo` | **Custom:** pattern carousel with manual portrait / landscape marks |
| `midi` | MIDI over USB and RTP-MIDI |

Dispatch order is `osc → audio → audio_in → demo → midi`. The demo feature sits
before MIDI so a gesture tap is never read as MIDI-injected button input, and
after the audio lanes so their input has been read first.

## The demo feature

A carousel that plays patterns automatically and wraps around forever:

- **All patterns** — every visible pattern (hidden ones are skipped);
- **Portrait / Landscape** — only the patterns a person has marked for that
  orientation. The panel cannot tell how a pattern is drawn, so marks are manual
  and stored on the device.

Controls:

- Panel gestures (short taps while a pattern is on screen):
  `K1→K2→K3→K4` toggles Portrait, `K4→K3→K2→K1` toggles Landscape;
  the other sequence switches modes directly.
- Web console page `http://patternflow.local/demo`: mark patterns
  portrait / landscape, switch modes, set **seconds per pattern** (10–9999,
  default 60), clear all marks.
- HTTP API: `GET /api/demo`, `POST /api/demo/mark`, `POST /api/demo/mode`,
  `POST /api/demo/dwell`, `POST /api/demo/clear`.

Details, rules and the full API are in the source: `core_demo.h` /
`core_demo_http.h` under `firmware/patternflow/features/demo/`, and the demo
page's own help text at `/demo`. The bundle's `verify_bundle.py` self-checks
the image.

## Repository layout

```
firmware/
  patternflow/                the Patternflow core (v3.12.0), unmodified
    patternflow.ino           the sketch
    src/                      core headers
    features/                 features, including demo/ (the custom feature)
    presets/                  compiled-in patterns
    abi/                      frozen ABI headers
    lib/                      bundled PlatformIO libraries (HUB75, Adafruit_GFX,
                              Adafruit_BusIO, WebSockets) — no Library Manager step
    platformio.ini
    partitions/
  bundles/
    build.sh                  named-bundle build script
    shelf.sh                  release-image staging script
    audio-jbrew-v0.7.3/       this edition's bundle
      features_local.h        the feature list for this build
      overrides.h             variant name/version + mic-driving-knobs flag
      firmware.bin            prebuilt image (1,237,952 bytes)
      verify_bundle.py        bundle self-check
      tests/host/             host-side simulation tests for the demo feature
  toolchain/                  build + check scripts (read-only, unmodified)
```

## Building

Requirements: [PlatformIO](https://platformio.org/) (Core 6.x), Python 3, and
the libraries in `firmware/patternflow/lib/` (already bundled).

```bash
cd firmware/patternflow
pio run -e firmware
# image: .pio/build/firmware/firmware.bin  (or set PLATFORMIO_BUILD_DIR)
```

To build **this edition** (osc + audio + audio_in + demo + midi), copy the two
bundle headers into `features/` first:

```bash
cp firmware/bundles/audio-jbrew-v0.7.3/features_local.h firmware/patternflow/features/
cp firmware/bundles/audio-jbrew-v0.7.3/overrides.h     firmware/patternflow/features/
cd firmware/patternflow && pio run -e firmware
```

(`./firmware/bundles/build.sh audio-jbrew-v0.7.3` does the same on bash/git.)

### Wi-Fi credentials

`firmware/patternflow/patternflow_secrets.h` is **not** in this repository and
must not be committed: it bakes your home Wi-Fi password into the image in
plaintext. Copy `patternflow_secrets.example.h` to `patternflow_secrets.h` and
fill in your network before building an image for your own device.

### Verifying a build

```bash
python firmware/bundles/audio-jbrew-v0.7.3/verify_bundle.py
```

checks the bundle headers, the feature order, and the markers inside
`firmware.bin`.

### Running the demo feature's host tests

The demo feature has a host-side simulation suite (no hardware needed); it
needs a C++ compiler on PATH:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File firmware\bundles\audio-jbrew-v0.7.3\tests\host\run_tests.ps1
```

## Flashing

- **Wi-Fi OTA** (recommended): the device serves an update page at
  `http://patternflow.local/update`; upload `firmware.bin`, or
  `./firmware/bundles/build.sh audio-jbrew-v0.7.3 flash patternflow.local`.
- **USB**: `pio run -t upload` from a build copy (only for a board that already
  has a matching bootloader and partition table).

The prebuilt `firmware.bin` was built **without** any `patternflow_secrets.h`,
so it carries the placeholder `YOUR_WIFI_SSID` and no credentials. Configure
Wi-Fi on the device (or via the hotspot flow) after flashing.

## License

Patternflow is dual-licensed by content type:

- **Code** (firmware, web, tools, integrations): MIT — see `LICENSE-MIT`;
- **Works** (hardware, docs, build guides, bundled patterns): CC BY-SA 4.0 —
  see `LICENSE-CC-BY-SA`.

Bundled third-party libraries keep their own licenses.

## Upstream

- Site: https://patternflow.work
- Source: https://github.com/engmung/Patternflow
- This build: Patternflow core v3.12.0 + Audio v0.7.3 + demo feature,
  variant `audio-jbrew`, version `v0.7.3`.
