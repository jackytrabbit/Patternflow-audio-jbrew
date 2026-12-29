// ===========================================================
// PatternFlow - demo mode, as a feature
//
// A carousel that plays patterns for one minute each, wrapping forever:
//
//   all        every visible pattern (the original demo; the NETWORK
//              screen's DEMO row and the page's Demo switch toggle it)
//   portrait   only visible patterns marked portrait  - K1,K2,K3,K4 toggles
//   landscape  only visible patterns marked landscape - K4,K3,K2,K1 toggles
//
// Orientation is never guessed. A person marks each pattern by hand on this
// feature's own console page (/demo), and those marks are the only input the
// two orientation modes read. The marks live in NVS under "pf_demo"; marks
// for patterns that have been deleted are erased with them.
//
// The behaviour lives in core_demo.h, the page and API in core_demo_http.h;
// this file says which of their functions answers which moment.
//
// Hooks used: setup, onNetwork, loop, fillInput, claimsPattern, takePattern,
// onSleep, the runtime-toggle trio (the NETWORK screen's DEMO row),
// appendStatus, drawOverlay, nav, overlayActive.
//
// License: MIT
// ===========================================================
#pragma once

#include "../pf_feature.h"
#include "core_demo.h"
#include "core_demo_http.h"

namespace PFFeatureDemo {

inline void setup() { PatternflowDemo::setup(); }

inline void onNetwork() { PatternflowDemoHttp::begin(); }

inline void loop(const PFFeatureFrame& frame) {
  PatternflowDemo::tick(frame);
}

inline void fillInput(InputFrame& input) {
  PatternflowDemo::fillInput(input);
}

// While the carousel runs it owns the pattern: remote pickers stand down,
// and the switches it makes are transient rather than saved to NVS.
inline bool claimsPattern() {
  return PatternflowDemo::isEnabled();
}

inline bool takePattern(int* idx) {
  return PatternflowDemo::takePattern(idx);
}

inline void onSleep(bool sleeping) {
  PatternflowDemo::onSleep(sleeping);
}

inline bool isRuntimeEnabled() {
  return PatternflowDemo::isEnabled();
}

inline void setRuntimeEnabled(bool on) {
  PatternflowDemo::setRuntimeEnabled(on);
}

inline void appendStatus(String& json) {
  PatternflowDemo::appendStatus(json);
}

inline void drawOverlay(const PFFeatureFrame& frame) {
  PatternflowDemo::drawOverlay(frame);
}

inline bool overlayActive(const PFFeatureFrame& frame) {
  return PatternflowDemo::overlayActive(frame);
}

inline const PFFeature descriptor = {
    "demo",        // name
    "demo",        // cap reported by /api/status
    setup,
    onNetwork,
    loop,
    nullptr,       // observeFrame
    fillInput,
    nullptr,       // onUserInput
    claimsPattern,
    takePattern,
    onSleep,
    nullptr,       // requestSleep
    "DEMO",        // shortName - the NETWORK screen row, K2 turns it
    isRuntimeEnabled,
    setRuntimeEnabled,
    appendStatus,
    drawOverlay,   // drawOverlay - mode feedback, in the pattern-name notice style
    "/demo",       // navPath - the console header link
    "Demo",        // navLabel
    "Demo carousel and orientation marks: patterns marked portrait or "
    "landscape cycle on their own, one minute each.",
    nullptr,       // composeFrame
    nullptr,       // handleSelectInput
    nullptr,       // drawSelect
    nullptr,       // decorateSelect
    overlayActive, // overlayActive
};

}  // namespace PFFeatureDemo
