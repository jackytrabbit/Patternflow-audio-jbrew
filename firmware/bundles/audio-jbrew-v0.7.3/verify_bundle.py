#!/usr/bin/env python3
"""Check the audio-jbrew bundle against itself and against its firmware.bin.

Pure standard library, ASCII only, runs from any directory:

    python firmware/bundles/audio-jbrew-v0.7.3/verify_bundle.py

Exit code 0 when every check passes, 1 otherwise.
"""
from __future__ import annotations

import gzip
import hashlib
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
FEATURES = HERE.parents[1] / "patternflow" / "features"

EXPECTED_FEATURES = ["osc", "audio", "audio_in", "demo", "midi"]

# Same markers as firmware/bundles/build.sh, plus the demo feature's own.
MUST_HAVE = {
    "osc": b"/patternflow/knob",
    "audio": b"[AUDIO] Ready",
    "audio_in": b"PDM up: CLK",
    "midi": b"[MIDI] rtp listening",
    "demo page": b"[DEMO] /demo ready",
    "demo boot": b"[DEMO] ready - %d orientation mark(s)",
    "demo all mode": b"[DEMO] mode ON - all visible patterns, %lu s each",
    "demo orient mode": b"[DEMO] mode ON - %s patterns only, %lu s each",
    "demo dwell": b"[DEMO] dwell set to %lu s",
    "demo dwell API": b"/api/demo/dwell",
    "demo reconcile": b"[DEMO] dropping mark for deleted %s %s",
    "demo NVS": b"pf_demo",
    "demo API": b"/api/demo/mark",
    "demo status": b"demoOrientation",
}
MUST_NOT_HAVE = {
    "mqtt": b"[MQTT] ",
    "show": b"[SHOW] ",
    "weather": b"openweathermap",
    "clock": b"[CLOCK] /clock ready",
    "ble": b"[BLE] setup advertising",
    "midi usb": b"[MIDI] usb device",
    "clock page": b"/clock/glyphs",
    "weather page": b"/api/weather",
    "mqtt page": b"/api/mqtt",
    "show page": b"/show",
}

failures: list[str] = []


def check(ok: bool, what: str) -> bool:
    print(("  ok    " if ok else "  FAIL  ") + what)
    if not ok:
        failures.append(what)
    return ok


def main() -> int:
    local = (HERE / "features_local.h").read_text(encoding="utf-8")
    over = (HERE / "overrides.h").read_text(encoding="utf-8")

    print("bundle headers")
    variant = re.search(r'#define\s+PF_VARIANT\s+"([^"]+)"', over)
    version = re.search(r'#define\s+PF_VARIANT_VERSION\s+"([^"]+)"', over)
    check(variant is not None, "PF_VARIANT is defined")
    check(version is not None, "PF_VARIANT_VERSION is defined")
    if variant and version:
        v, ver = variant.group(1), version.group(1)
        check(v != "core", f'variant "{v}" is not "core"')
        check(
            HERE.name == f"{v}-{ver}",
            f'folder name {HERE.name!r} == variant + "-" + version ({v}-{ver})',
        )
    check(
        re.search(r"#define\s+PF_AUDIO_IN_DRIVES_KNOBS\s+1\b", over) is not None,
        "PF_AUDIO_IN_DRIVES_KNOBS is 1 (on-board microphone drives knobs)",
    )

    print("feature list")
    includes = re.findall(r'#include\s+"([^"/]+)/feature_[^"]+"', local)
    check(includes == EXPECTED_FEATURES, f"includes in order: {includes}")
    listed = re.findall(r"&PFFeature(\w+)::descriptor", local)
    # The macro writes PFFeatureOsc, PFFeatureAudio, PFFeatureAudioIn, ...
    want_ns = ["PFFeature" + "".join(p.capitalize() for p in f.split("_")) for f in EXPECTED_FEATURES]
    got_ns = ["PFFeature" + n for n in listed]
    check(got_ns == want_ns, f"descriptors in order: {got_ns}")
    for name in EXPECTED_FEATURES:
        check((FEATURES / name / f"feature_{name}.h").is_file(), f"feature source exists: {name}")

    print("firmware.bin")
    bin_path = HERE / "firmware.bin"
    if not check(bin_path.is_file(), "firmware.bin is present"):
        return 1
    data = bin_path.read_bytes()
    print(f"  size   {len(data)} bytes")
    print(f"  sha256 {hashlib.sha256(data).hexdigest()}")
    for what, needle in MUST_HAVE.items():
        check(needle in data, f"carries {what} marker {needle!r}")
    for what, needle in MUST_NOT_HAVE.items():
        check(needle not in data, f"does not carry {what} marker {needle!r}")
    check(b"YOUR_WIFI_SSID" in data, "Wi-Fi placeholder YOUR_WIFI_SSID is baked in (no secrets)")
    check(b"audio-jbrew" in data, "variant string audio-jbrew is in the image")

    print("demo page twin")
    hdr = FEATURES / "demo" / "demo_index.h"
    if check(hdr.is_file(), f"generated page header exists: {hdr}"):
        text = hdr.read_text(encoding="utf-8")
        m = re.search(
            r"static const uint8_t DEMO_INDEX_HTML_GZ\[\] PROGMEM = \{(.*?)\};", text, re.S
        )
        if check(m is not None, "demo_index.h carries DEMO_INDEX_HTML_GZ[]"):
            gz = bytes(int(h, 16) for h in re.findall(r"0x([0-9a-fA-F]{2})", m.group(1)))
            check(gz in data, f"gzip twin ({len(gz)} bytes) is present in firmware.bin")
            try:
                page = gzip.decompress(gz)
                check(b"/api/demo/mark" in page, "page twin mentions /api/demo/mark")
                check(b"/api/patterns" in page, "page twin reads /api/patterns")
            except OSError as exc:
                check(False, f"gzip twin decompresses ({exc})")

    print()
    if failures:
        print(f"FAILED: {len(failures)} check(s)")
        return 1
    print("bundle ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
