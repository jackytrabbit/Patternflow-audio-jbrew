// Host-side stub of Arduino Preferences (NVS): one map of namespaces and keys,
// with the real key/namespace length limits checked, so a test can prove the
// demo feature never uses a key longer than NVS allows and that removing the
// last mark removes the key.
#pragma once
#include <Arduino.h>
#include <map>
#include <string>

struct FakeNvs {
  std::map<std::string, std::map<std::string, std::string>> ns;
  bool failWrites = false;
  size_t maxKeyLen = 0;
  size_t maxNsLen = 0;
  int writes = 0;
  int removes = 0;
};
inline FakeNvs g_nvs;

class Preferences {
 public:
  std::string cur;
  bool readOnly = false;

  bool begin(const char* name, bool ro = false) {
    cur = name ? name : "";
    readOnly = ro;
    g_nvs.maxNsLen = std::max(g_nvs.maxNsLen, cur.size());
    if (cur.size() > 15) return false;            // NVS_NAMESPACENAME_MAX - 1
    if (g_nvs.ns.count(cur) == 0) {
      if (ro) return false;                       // real NVS: no namespace yet
      g_nvs.ns[cur];                              // creates it
    }
    return true;
  }
  void end() {}

  bool isKey(const char* key) {
    auto it = g_nvs.ns.find(cur);
    return it != g_nvs.ns.end() && it->second.count(key ? key : "") > 0;
  }

  bool remove(const char* key) {
    if (readOnly) return false;
    if (g_nvs.failWrites) return false;
    auto it = g_nvs.ns.find(cur);
    if (it == g_nvs.ns.end()) return false;
    g_nvs.removes++;
    return it->second.erase(key ? key : "") > 0;
  }

  size_t getBytesLength(const char* key) {
    auto it = g_nvs.ns.find(cur);
    if (it == g_nvs.ns.end()) return 0;
    auto k = it->second.find(key ? key : "");
    return k == it->second.end() ? 0 : k->second.size();
  }

  size_t getBytes(const char* key, void* buf, size_t maxLen) {
    auto it = g_nvs.ns.find(cur);
    if (it == g_nvs.ns.end()) return 0;
    auto k = it->second.find(key ? key : "");
    if (k == it->second.end()) return 0;
    size_t n = std::min(maxLen, k->second.size());
    if (n) memcpy(buf, k->second.data(), n);
    return n;
  }

  size_t putBytes(const char* key, const void* buf, size_t len) {
    if (readOnly) return 0;
    if (g_nvs.failWrites) return 0;
    const std::string k = key ? key : "";
    g_nvs.maxKeyLen = std::max(g_nvs.maxKeyLen, k.size());
    if (k.size() > 15) return 0;                  // NVS_KEY_NAME_MAX_SIZE - 1
    if (len > 8000) return 0;                     // well inside the 20 KB NVS partition
    g_nvs.ns[cur][k].assign(static_cast<const char*>(buf), len);
    g_nvs.writes++;
    return len;
  }

  uint32_t getUInt(const char* key, uint32_t defaultValue = 0) {
    auto it = g_nvs.ns.find(cur);
    if (it == g_nvs.ns.end()) return defaultValue;
    auto k = it->second.find(key ? key : "");
    if (k == it->second.end()) return defaultValue;
    try {
      return (uint32_t)std::stoul(k->second);
    } catch (...) {
      return defaultValue;
    }
  }

  size_t putUInt(const char* key, uint32_t value) {
    if (readOnly) return 0;
    if (g_nvs.failWrites) return 0;
    const std::string k = key ? key : "";
    g_nvs.maxKeyLen = std::max(g_nvs.maxKeyLen, k.size());
    if (k.size() > 15) return 0;
    g_nvs.ns[cur][k] = std::to_string(value);
    g_nvs.writes++;
    return 1;
  }
};
