// ══════════════════════════════════════════════════════════
// Patternflow audio-jbrew v0.7.3 — settings this firmware changes.
//
// The core includes this from config.h before anything has a default, so
// every `#ifndef`-guarded value in config.h and net_config.h can be set here.
// No core file is edited.
//
// The base is bundles/audio/overrides.h at v0.7.3; the differences are the
// edition name/version this firmware reports and nothing else.
// ══════════════════════════════════════════════════════════
#pragma once

// ── Wi-Fi transmit power ────────────────────────────────────────────────
//
// Nothing is set here: as in the Audio edition, this firmware transmits at
// the core's power (net_config.h).

// ── What this firmware calls itself ─────────────────────────────────────
//
// Reported at /api/status and worn as a badge in the console header on every
// page, linking to https://patternflow.work/editions#audio-jbrew. It must
// never be "core": a variant that claims to be core would be offered a core
// release by the update banner, and nobody looking at the panel could tell
// what was flashed onto it.
//
// This define IS the version. Must match the bundle folder name
// audio-jbrew-v0.7.3 (checked by verify_bundle.py in this folder).
#define PF_VARIANT "audio-jbrew"
#define PF_VARIANT_VERSION "v0.7.3"

// ── The on-board microphone drives the knobs ────────────────────────────
//
// Same as the Audio edition: audio_in defaults this off (it was written as a
// cost measurement); the PDM MEMS microphone is on GPIO43/44 and this edition
// is for it. It yields to the browser audio path on any lane that path has
// claimed, and both yield to a hand on the encoder.
#define PF_AUDIO_IN_DRIVES_KNOBS 1
