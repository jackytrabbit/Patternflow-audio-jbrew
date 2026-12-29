// Host-side stub of features/pf_feature.h: the frame structs and the hook
// table layout the descriptor in feature_demo.h is built against.
#pragma once
#include <Arduino.h>

struct InputFrame {
  bool btnPressed[4];
  bool btnHeld[4];
  uint32_t now;
};

struct PFFeatureFrame {
  float dt;
  const char* patternName;
  bool running;
  bool chromeVisible;
  int patternIndex;
  int appMode;
};

struct PFFeature {
  const char* name;
  const char* cap;
  void (*setup)();
  void (*onNetwork)();
  void (*loop)(const PFFeatureFrame&);
  void (*observeFrame)(const InputFrame&, const PFFeatureFrame&);
  void (*fillInput)(InputFrame&);
  void (*onUserInput)();
  bool (*claimsPattern)();
  bool (*takePattern)(int*);
  void (*onSleep)(bool);
  bool (*requestSleep)(bool*);
  const char* shortName;
  bool (*isRuntimeEnabled)();
  void (*setRuntimeEnabled)(bool);
  void (*appendStatus)(String&);
  void (*drawOverlay)(const PFFeatureFrame&);
  const char* navPath;
  const char* navLabel;
  const char* navDesc;
  const uint8_t* (*composeFrame)(const uint8_t*, int, int);
  bool (*handleSelectInput)(InputFrame&);
  bool (*drawSelect)();
  void (*decorateSelect)();
  bool (*overlayActive)(const PFFeatureFrame&);
};
