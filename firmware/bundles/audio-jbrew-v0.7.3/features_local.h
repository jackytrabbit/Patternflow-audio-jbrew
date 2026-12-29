// ══════════════════════════════════════════════════════════
// Patternflow audio-jbrew v0.7.3 — what this firmware is, in one file.
//
// The Audio edition (v0.7.3) plus the demo feature. The core's
// features/features.h includes this if it is present; nothing in the core
// tree is edited.
//
//   osc       Max, TouchDesigner, Ableton. Knob and pattern control both
//             directions over UDP. Asks for patterns; never claims one.
//   audio     The browser path: the websocket on port 81 and the switch
//             that lets it drive (AUD on the NETWORK screen, /api/audio).
//   audio_in  On-board sound: the PDM microphone, which this edition turns
//             on to drive the knobs (PF_AUDIO_IN_DRIVES_KNOBS 1 in
//             overrides.h). Its page is /audio-in.
//   demo      The orientation-aware demo carousel, with its own console
//             page at /demo for marking patterns portrait or landscape.
//             It CLAIMS the pattern while it runs, so it sits after the
//             features that only ask (osc, audio, audio_in) and before
//             MIDI — otherwise the buttons a person taps to enter or leave
//             a demo mode would be read as MIDI-injected button input.
//   midi      USB / AppleMIDI (RTP-MIDI) in and out.
//
// Order is dispatch order. OSC asks first; demo sits before MIDI so a gesture
// tap is never doubled by MIDI-injected button input, and after the audio
// lanes so their input has been read before MIDI's deltas merge.
//
// Deliberately absent: the show player, weather, MQTT, clock, BLE.
// ══════════════════════════════════════════════════════════
#pragma once

#include "osc/feature_osc.h"
#include "audio/feature_audio.h"
#include "audio_in/feature_audio_in.h"
#include "demo/feature_demo.h"
#include "midi/feature_midi.h"

// features/ble/ (Wi-Fi setup from a phone over Bluetooth) is not here for the
// same reason it is not in the Audio edition: it costs ~12 KB of internal RAM.
#define PF_FEATURE_LIST                \
  &PFFeatureOsc::descriptor,           \
  &PFFeatureAudio::descriptor,         \
  &PFFeatureAudioIn::descriptor,       \
  &PFFeatureDemo::descriptor,          \
  &PFFeatureMidi::descriptor
