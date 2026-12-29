// Host-side stub of src/core_patterns_http.h (and the bits of core_http.h /
// core_wifi.h the demo layer calls): the shared server, the console-pause
// handshake, the link check and the loop-stalled reply.
#pragma once
#include <Arduino.h>
#include "webserver/WebServer.h"

#ifndef PF_PATTERNS_HTTP_ENABLED
#define PF_PATTERNS_HTTP_ENABLED 1
#endif

namespace PatternflowPatternsHttp {
inline WebServer srv;
inline bool consolePaused = false;
inline bool pageOpenedReturnsTrue = false;
inline int wakePages = 0;
inline int apiCalls = 0;
inline WebServer& server() { return srv; }
inline bool isConsolePaused() { return consolePaused; }
inline bool noteConsolePageOpened() { return pageOpenedReturnsTrue; }
inline void sendConsoleWakePage() { wakePages++; }
inline void noteConsoleApiCall() { apiCalls++; }
}  // namespace PatternflowPatternsHttp

namespace PatternflowWifi {
inline bool link = true;
inline bool linkUp() { return link; }
}  // namespace PatternflowWifi

namespace PatternflowHttp {
inline int stalled = 0;
inline void sendLoopStalled() { stalled++; }
inline void appendJsonText(String& json, const char* s) {
  if (!s) return;
  for (const char* p = s; *p; ++p) {
    const unsigned char c = (unsigned char)*p;
    if (c == '"' || c == '\\') {
      json += '\\';
      json += (char)c;
    } else if (c < 0x20) {
      char b[8];
      snprintf(b, sizeof(b), "\\u%04x", c);
      json += b;
    } else {
      json += (char)c;
    }
  }
}
}  // namespace PatternflowHttp
