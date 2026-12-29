// Host-side stub of src/core_ui_text.h: just enough of the panel and the
// notice-text helper that features/demo draws its mode feedback with. Records
// every line drawn so the tests can assert on it; nothing here ships.
#pragma once
#include <Arduino.h>

struct PFFakePanel {
  uint8_t rotation = 0;
  bool square = false;   // true models the 64x64 single-module panel
  void setRotation(uint8_t r) { rotation = r; }
  uint8_t getRotation() const { return rotation; }
  int width() const { return rotation ? 64 : 128; }
  int height() const { return square ? 64 : (rotation ? 128 : 64); }
  uint16_t color565(uint8_t r, uint8_t g, uint8_t b) const {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
  }
};
inline PFFakePanel g_fakePanel;
inline PFFakePanel* dma_display = &g_fakePanel;

namespace PatternflowUiText {

struct DrawCall {
  char text[64];
  uint16_t color;
  int yMiddle;
  uint8_t rotation;
};

inline DrawCall drawnLines[8] = {};
inline int drawnCalls = 0;
// First call's fields, kept for quick single-line assertions.
inline char (&drawnName)[64] = drawnLines[0].text;
inline uint16_t& drawnColor = drawnLines[0].color;
inline int& drawnYMiddle = drawnLines[0].yMiddle;
inline uint8_t& drawnRotation = drawnLines[0].rotation;

inline void resetDrawLog() {
  for (int i = 0; i < 8; i++) {
    drawnLines[i] = DrawCall{};
  }
  drawnCalls = 0;
  g_fakePanel.rotation = 0;
}

inline int drawWrappedName(const char* name, int yMiddle, uint16_t color) {
  if (drawnCalls < 8) {
    DrawCall& c = drawnLines[drawnCalls];
    snprintf(c.text, sizeof(c.text), "%s", name ? name : "");
    c.yMiddle = yMiddle;
    c.color = color;
    c.rotation = g_fakePanel.rotation;
  }
  drawnCalls++;
  return 9;
}

inline void useDefaultFont() {}

}  // namespace PatternflowUiText
