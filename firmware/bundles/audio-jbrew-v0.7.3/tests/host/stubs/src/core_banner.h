// Host-side stub of src/core_banner.h: the transient message the panel shows.
#pragma once
#include <Arduino.h>
namespace PatternflowBanner {
inline std::string text;
inline uint32_t expiresMs = 0;
inline int shows = 0;
inline void show(const char* body, uint32_t durationMs) {
  text = body ? body : "";
  expiresMs = g_millis + durationMs;
  shows++;
}
inline void hold(const char* body) { show(body, 0xFFFFFFFFu); }
inline void clear() { text.clear(); expiresMs = 0; }
inline bool active() { return !text.empty() && g_millis < expiresMs; }
inline const char* message() { return text.c_str(); }
}  // namespace PatternflowBanner
