// Host-side stub of src/core_send.h: records the gzip page send.
#pragma once
#include <Arduino.h>
#include "webserver/WebServer.h"
namespace PFSend {
inline const uint8_t* lastGz = nullptr;
inline size_t lastLen = 0;
inline int gzCalls = 0;
inline const char* lastContentType = nullptr;
inline void gz(WebServer&, const uint8_t* bytes, size_t len,
               const char* contentType = "text/html", const char* = "page") {
  lastGz = bytes;
  lastLen = len;
  lastContentType = contentType;
  gzCalls++;
}
}  // namespace PFSend
