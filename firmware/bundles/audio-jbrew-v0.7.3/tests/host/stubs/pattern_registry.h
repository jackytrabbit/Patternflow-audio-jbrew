// Host-side stand-in for pattern_registry.h: the pattern list, the active /
// loading indices the sketch owns, the FATFS exists() check and the storage
// generation counter, with the same names and types the demo feature reads.
#pragma once
#include <Arduino.h>
#include <set>
#include <string>

struct PatternEntry {
  const char* name;
  const char* modulePath;
  bool hidden;
};

inline PatternEntry g_patternEntries[200];
inline PatternEntry* patterns = nullptr;   // null until buildPatternList()
inline int NUM_PATTERNS = 0;
inline int currentPatternIdx = 0;
inline int activePatternIdx = -1;
inline volatile bool loadInFlight = false;
inline int loadTargetIdx = -1;
inline int loadQueuedIdx = -1;
inline bool moduleStorageMounted = false;

constexpr int MAX_MODULE_PATTERNS = 128;
constexpr size_t MODULE_NAME_BYTES = 40;
constexpr size_t MODULE_PATH_BYTES = 72;
constexpr const char* MODULE_DIR = "/patterns";
constexpr int PF_CUSTOM_SLOT_COUNT = 0;

namespace PFModuleLoader {
inline uint32_t storageGeneration = 0;
inline uint32_t storageNow() { return storageGeneration; }
inline void noteStorageWrite() { storageGeneration++; }
}  // namespace PFModuleLoader

struct FakeFFat {
  std::set<std::string> files;
  bool exists(const char* path) const { return files.count(path ? path : "") > 0; }
};
inline FakeFFat FFat;
