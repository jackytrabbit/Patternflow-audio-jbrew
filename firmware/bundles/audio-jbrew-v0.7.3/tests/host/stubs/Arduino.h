// Host-side stub of the Arduino core for the demo feature's simulation tests.
// Only what features/demo/*.h actually touch is modelled; nothing here ships.
#pragma once
#include <algorithm>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifndef PROGMEM
#define PROGMEM
#endif

inline uint32_t g_millis = 0;
inline uint32_t millis() { return g_millis; }

class String {
 public:
  std::string s;
  String() {}
  String(const char* c) : s(c ? c : "") {}
  String(const std::string& x) : s(x) {}
  String(int v) { char b[24]; snprintf(b, sizeof(b), "%d", v); s = b; }
  String(unsigned int v) { char b[24]; snprintf(b, sizeof(b), "%u", v); s = b; }
  String(long v) { char b[32]; snprintf(b, sizeof(b), "%ld", v); s = b; }
  String(unsigned long v) { char b[32]; snprintf(b, sizeof(b), "%lu", v); s = b; }
  const char* c_str() const { return s.c_str(); }
  size_t length() const { return s.size(); }
  void reserve(size_t n) { s.reserve(n); }
  void clear() { s.clear(); }
  String& operator+=(const char* c) { if (c) s += c; return *this; }
  String& operator+=(const String& o) { s += o.s; return *this; }
  String& operator+=(char c) { s += c; return *this; }
  String& operator+=(int v) { s += String(v).s; return *this; }
  String& operator+=(unsigned int v) { s += String(v).s; return *this; }
  String& operator+=(long v) { s += String(v).s; return *this; }
  String& operator+=(unsigned long v) { s += String(v).s; return *this; }
  bool operator==(const char* c) const { return s == (c ? c : ""); }
  bool operator==(const String& o) const { return s == o.s; }
  bool operator!=(const char* c) const { return !(*this == c); }
  bool startsWith(const char* c) const { return s.rfind(c, 0) == 0; }
};
inline String operator+(const String& a, const char* b) { return String(a.s + (b ? b : "")); }
inline String operator+(const char* a, const String& b) { return String(std::string(a ? a : "") + b.s); }
inline String operator+(const String& a, const String& b) { return String(a.s + b.s); }

// Captures serial output; tests assert on lines in `serialLog`.
inline std::string g_serialLog;
class FakeSerial {
 public:
  void print(const char* c) { g_serialLog += c ? c : ""; }
  void println(const char* c) { g_serialLog += c ? c : ""; g_serialLog += "\n"; }
  void println() { g_serialLog += "\n"; }
  int printf(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_serialLog += buf;
    return n;
  }
};
inline FakeSerial Serial;
