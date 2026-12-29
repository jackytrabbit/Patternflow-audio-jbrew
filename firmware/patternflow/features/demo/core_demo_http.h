// ===========================================================
// PatternFlow - /demo page and /api/demo (demo carousel + orientation marks)
//
//   GET  /demo               the page (feature-owned, PROGMEM + gzip)
//   GET  /api/demo           mode, time left, and every orientation mark
//   POST /api/demo/mark      key=<m:slug|p:slug>&orient=none|portrait|landscape
//                            persisted in NVS under this feature's own
//                            namespace; answers with the whole state
//   POST /api/demo/mode      mode=off|all|portrait|landscape
//                            409 when an orientation mode has nothing marked
//   POST /api/demo/clear     forget every mark (the NVS key is removed)
//
// The marks and the mode belong to the render core's state, so every handler
// that touches them runs on the loop task through PFLoopSync (the rule every
// feature's config handler follows). The page and the JSON are small; the
// JSON is built on the loop task and sent from the network task.
//
// Like the core's own pages, opening /demo goes through the console-pause
// handshake in core_patterns_http.h so a resident module and a page never
// fight over internal RAM, and every API call notes the console as active.
//
// License: MIT
// ===========================================================
#pragma once

#include "core_demo.h"

#include "../../net_config.h"
#include "../../src/core_patterns_http.h"
#include "../../src/core_loop_sync.h"

#ifndef PF_DEMO_HTTP_ENABLED
#define PF_DEMO_HTTP_ENABLED 1
#endif

#if PF_DEMO_HTTP_ENABLED && PF_PATTERNS_HTTP_ENABLED

#include "../../src/webserver/WebServer.h"  // vendored: see src/webserver/VENDORED.md
#include <WiFi.h>
#include "../../src/core_send.h"
#include "demo_index.h"

namespace PatternflowDemoHttp {

using namespace PatternflowDemo;

inline WebServer& server() { return PatternflowPatternsHttp::server(); }
inline bool initialized = false;

// ── JSON state ──────────────────────────────────────────────

// Built on the loop task only. `ok`/`error` describe the request that just
// ran; the state fields always describe the device as it is now.
inline String buildState(bool ok, const char* error) {
  String json;
  json.reserve(512 + markCount * 48);
  if (ok) {
    json = "{\"ok\":true,\"mode\":\"";
  } else {
    json = "{\"ok\":false,\"error\":\"";
    json += error ? error : "failed";
    json += "\",\"mode\":\"";
  }
  json += modeName(mode);
  json += "\",\"on\":";
  json += (mode != MODE_OFF) ? "true" : "false";

  uint32_t remainMs = 0;
  if (mode != MODE_OFF) {
    remainMs = (targetIdx >= 0 || dwellMs >= dwellMsCfg) ? dwellMsCfg : (dwellMsCfg - dwellMs);
  }
  json += ",\"secondsLeft\":";
  json += (unsigned long)((remainMs + 999) / 1000);

  json += ",\"dwellSeconds\":";
  json += (unsigned long)dwellMsSec();

  json += ",\"currentIndex\":";
  json += (int)currentPatternIdx;
  json += ",\"current\":\"";
  if (patterns && currentPatternIdx >= 0 && currentPatternIdx < NUM_PATTERNS &&
      patterns[currentPatternIdx].name) {
    PatternflowHttp::appendJsonText(json, patterns[currentPatternIdx].name);
  }
  json += "\",\"mounted\":";
  json += moduleStorageMounted ? "true" : "false";
  json += ",\"counts\":{\"portrait\":";
  json += countMarks(ORIENT_PORTRAIT);
  json += ",\"landscape\":";
  json += countMarks(ORIENT_LANDSCAPE);
  json += "},\"pruned\":";
  json += (unsigned long)marksPruned;
  json += ",\"marks\":{";
  bool first = true;
  if (markTable) {
    for (int i = 0; i < markCount; i++) {
      char key[KEY_BYTES];
      if (!markKey(markTable[i].preset, markTable[i].slug, key, sizeof(key))) continue;
      if (!first) json += ',';
      first = false;
      json += '"';
      json += key;
      json += "\":\"";
      json += (markTable[i].orient == ORIENT_PORTRAIT) ? "portrait" : "landscape";
      json += '"';
    }
  }
  json += "}}";
  return json;
}

inline void reply(int code, bool ok, const char* error) {
  String body;
  if (!PFLoopSync::run([&] { body = buildState(ok, error); })) {
    PatternflowHttp::sendLoopStalled();
    return;
  }
  server().sendHeader("Cache-Control", "no-store");
  server().send(code, "application/json", body);
}

template <typename Fn>
inline bool onLoop(Fn fn) {
  if (!PFLoopSync::run([&] { fn(); })) {
    PatternflowHttp::sendLoopStalled();
    return false;
  }
  return true;
}

// ── Loop-task actions ───────────────────────────────────────

// Returns 0 on success, else an HTTP status; `err` names the refusal.
inline int markOnLoop(const String& key, const String& orientArg) {
  uint8_t preset = 0;
  char slug[MODULE_NAME_BYTES];
  if (!parseMarkKey(key.c_str(), &preset, slug, sizeof(slug))) return 400;

  uint8_t orient;
  if (orientArg.length() == 0 || orientArg == "none") orient = ORIENT_NONE;
  else if (orientArg == "portrait") orient = ORIENT_PORTRAIT;
  else if (orientArg == "landscape") orient = ORIENT_LANDSCAPE;
  else return 400;

  // Clearing a mark needs nothing to exist: it is how a stale key is tidied.
  if (orient != ORIENT_NONE) {
    if (preset) {
      if (!patterns || NUM_PATTERNS <= 0 || !presetExists(slug)) return 404;
    } else {
      if (!moduleStorageMounted) return 409;
      char path[MODULE_PATH_BYTES];
      snprintf(path, sizeof(path), "%s/%s.pfm", MODULE_DIR, slug);
      if (!FFat.exists(path)) return 404;
    }
  }
  if (!setMark(preset, slug, orient)) return 500;
  marksEdited();
  return 0;
}

inline int modeOnLoop(const String& arg, String& err) {
  uint8_t next;
  if (arg == "off") next = MODE_OFF;
  else if (arg == "on" || arg == "all" || arg == "1") next = MODE_ALL;
  else if (arg == "portrait") next = MODE_PORTRAIT;
  else if (arg == "landscape") next = MODE_LANDSCAPE;
  else { err = "unknown mode"; return 400; }
  if (!setMode(next, millis())) {
    err = String("no patterns marked ") + modeName(next);
    return 409;
  }
  return 0;
}

inline int clearOnLoop() {
  if (!markTableReady) return 500;
  const int oldCount = markCount;
  if (oldCount == 0) return 0;
  // Keep a copy so a failed NVS write can put RAM back the way it was: the
  // table is small and this only runs when somebody presses Clear.
  MarkEntry* saved = static_cast<MarkEntry*>(PFMem::alloc(sizeof(MarkEntry) * oldCount));
  if (!saved) return 500;
  memcpy(saved, markTable, sizeof(MarkEntry) * oldCount);
  markCount = 0;
  const bool ok = saveMarks();
  if (!ok) {
    memcpy(markTable, saved, sizeof(MarkEntry) * oldCount);
    markCount = oldCount;
    free(saved);
    return 500;
  }
  free(saved);
  Serial.printf("[DEMO] cleared %d mark(s)\n", oldCount);
  marksEdited();
  return 0;
}

// Parse and apply the dwell. Accepts a whole number of seconds in
// [10, 9999]; anything else is a 400. A refused NVS write is a 500 and the
// previous value stays in RAM.
inline int dwellOnLoop(const String& arg) {
  if (arg.length() == 0) return 400;
  char* end = nullptr;
  const unsigned long sec = strtoul(arg.c_str(), &end, 10);
  if (!end || *end != '\0' || sec < 10 || sec > 9999) return 400;
  if (!setDwellSeconds((uint32_t)sec)) return 500;
  return 0;
}

// ── HTTP handlers ───────────────────────────────────────────

inline void handleIndex() {
  if (PatternflowPatternsHttp::noteConsolePageOpened()) {
    PatternflowPatternsHttp::sendConsoleWakePage();
    return;
  }
  PFSend::gz(server(), DEMO_INDEX_HTML_GZ, DEMO_INDEX_HTML_GZ_LEN);
}

inline void handleGet() {
  PatternflowPatternsHttp::noteConsoleApiCall();
  reply(200, true, nullptr);
}

inline void handleMark() {
  PatternflowPatternsHttp::noteConsoleApiCall();
  const String key = server().hasArg("key") ? server().arg("key") : String();
  const String orient = server().hasArg("orient") ? server().arg("orient") : String("none");
  int code = 0;
  if (!onLoop([&] { code = markOnLoop(key, orient); })) return;
  if (code == 0) { reply(200, true, nullptr); return; }
  const char* err = code == 400 ? "bad key or orientation"
                    : code == 404 ? "no such pattern"
                    : code == 409 ? "module storage not mounted"
                    : "could not save the mark";
  reply(code, false, err);
}

inline void handleMode() {
  PatternflowPatternsHttp::noteConsoleApiCall();
  const String arg = server().hasArg("mode") ? server().arg("mode") : String();
  int code = 0;
  String err;
  if (!onLoop([&] { code = modeOnLoop(arg, err); })) return;
  if (code == 0) { reply(200, true, nullptr); return; }
  reply(code, false, err.c_str());
}

inline void handleClear() {
  PatternflowPatternsHttp::noteConsoleApiCall();
  int code = 0;
  if (!onLoop([&] { code = clearOnLoop(); })) return;
  if (code == 0) { reply(200, true, nullptr); return; }
  reply(code, false, "could not clear the marks");
}

inline void handleDwell() {
  PatternflowPatternsHttp::noteConsoleApiCall();
  const String arg = server().hasArg("seconds") ? server().arg("seconds") : String();
  int code = 0;
  if (!onLoop([&] { code = dwellOnLoop(arg); })) return;
  if (code == 0) { reply(200, true, nullptr); return; }
  reply(code, false, code == 400 ? "dwell must be 10-9999 seconds"
                                 : "could not save the dwell");
}

inline void begin() {
  if (initialized) return;
  if (!PatternflowWifi::linkUp()) return;
  server().on("/demo", HTTP_GET, handleIndex);
  server().on("/api/demo", HTTP_GET, handleGet);
  server().on("/api/demo/mark", HTTP_POST, handleMark);
  server().on("/api/demo/mode", HTTP_POST, handleMode);
  server().on("/api/demo/clear", HTTP_POST, handleClear);
  server().on("/api/demo/dwell", HTTP_POST, handleDwell);
  initialized = true;
  // This line is the feature's marker in the bundle's binary scan.
  Serial.println("[DEMO] /demo ready");
}

#else

inline void begin() {}

#endif

}  // namespace PatternflowDemoHttp
