// ===========================================================
// PatternFlow - demo mode with orientation-aware cycling
//
// A carousel that plays patterns from the panel's own list for one minute
// each and wraps round forever. It has three ways to pick what plays:
//
//   all        every visible pattern (the original demo)
//   portrait   only visible patterns a person has marked portrait
//   landscape  only visible patterns a person has marked landscape
//
// The marks are the whole of the orientation knowledge: nothing here
// guesses a pattern's orientation. A .pfm carries no such metadata and the
// host cannot see what a module draws, so a person marks each pattern by
// hand on this feature's own console page (/demo). Unmarked patterns are
// never played by the two orientation modes; they still play in `all`.
// Only this carousel reads the marks - the knob, SELECT, OSC and the rest
// of the console go on treating every pattern alike.
//
// Gestures (short taps while the panel is showing a pattern):
//
//   K1 -> K2 -> K3 -> K4   enter / leave portrait mode
//   K4 -> K3 -> K2 -> K1   enter / leave landscape mode
//
// Pressing the other sequence while in a mode switches straight to that
// mode. Entering a mode while the current pattern does not belong to it
// switches to the first eligible pattern at once; if the current pattern
// already matches it stays and gets a fresh minute. A mode with no eligible
// pattern is refused and the panel stays where it is. Leaving a mode (or
// a refused entry) leaves the current pattern playing.
//
// Marks live in NVS under this feature's own namespace ("pf_demo"), one
// blob keyed "marks". They are reconciled against the pattern storage
// whenever it changes: a mark whose .pfm has been deleted (or a mark for a
// preset this firmware does not carry) is erased from NVS, so deleting a
// pattern leaves no mark behind. Demo mode itself is RAM only: a reboot
// leaves it and stays on the pattern NVS remembers.
//
// Nothing here edits the device. The gesture is read in fillInput, the
// clock runs in loop, and the switch is a takePattern request that the
// sketch performs - loading a module stays its job.
//
// What the gesture cannot hide: the taps reach the running pattern as
// ordinary short presses, because fillInput runs before the pattern sees
// the frame. On Origin that resets each knob's parameter to its default.
// Long presses still belong to the core (K1 brightness, K2 NETWORK,
// K3 KNOB MAP, K4 SELECT); a tap held past MAX_TAP_HOLD_MS is dropped from
// the sequence before the core's 1000 ms threshold fires.
//
// License: MIT
// ===========================================================
#pragma once

#include <Arduino.h>
#include <Preferences.h>
#include "../../pattern_registry.h"
#include "../../src/core_mem.h"
#include "../../src/core_patterns_http.h"
#include "../../src/core_ui_text.h"

namespace PatternflowDemo {

// ── Tunables ────────────────────────────────────────────────
constexpr uint32_t DWELL_MS = 60000;                 // one minute per pattern
constexpr uint32_t DWELL_MS_MIN = 10000;             // the carousel's own dwell floor
constexpr uint32_t DWELL_MS_MAX = 9999000;           // ...and ceiling: 9999 s
constexpr uint32_t MAX_TAP_HOLD_MS = 800;            // shorter than the core's 1000 ms long press
constexpr uint32_t SEQUENCE_STEP_TIMEOUT_MS = 1500;  // gap allowed between one tap and the next
constexpr uint32_t REQUEST_GRACE_MS = 500;           // how long a served switch may take to show up
constexpr uint32_t LOAD_TIMEOUT_MS = 15000;          // heaviest setups take about 3 s; past this a load is stuck
constexpr uint32_t FAILED_HOLD_MS = 1000;            // a current pattern stuck on the paused card is skipped after this
constexpr uint32_t NOTICE_MS = 1500;                 // how long the mode feedback line stays on the panel

// Where the marks live. A namespace of this feature's own - the core never
// hears about it - and one blob, because the NVS key limit is 15 characters
// and a module slug alone may be 39. MAX marks are capped by both the table
// and the blob budget: the NVS partition is 20 KB and holds every other
// setting on the board too, so this stays a small tenant.
constexpr const char* NVS_NAMESPACE = "pf_demo";
constexpr const char* NVS_KEY = "marks";
constexpr int MARK_CAPACITY = MAX_MODULE_PATTERNS + 16;
constexpr size_t MARK_BLOB_BUDGET = 3072;
constexpr size_t KEY_BYTES = MODULE_NAME_BYTES + 2;  // "m:" + longest slug + NUL

// ── Modes and marks ─────────────────────────────────────────
enum Mode : uint8_t {
  MODE_OFF = 0,
  MODE_ALL = 1,        // every visible pattern - the original demo
  MODE_PORTRAIT = 2,   // only patterns marked portrait
  MODE_LANDSCAPE = 3,  // only patterns marked landscape
};

enum Orient : uint8_t {
  ORIENT_NONE = 0,
  ORIENT_PORTRAIT = 1,
  ORIENT_LANDSCAPE = 2,
};

inline const char* modeName(uint8_t m) {
  switch (m) {
    case MODE_ALL: return "all";
    case MODE_PORTRAIT: return "portrait";
    case MODE_LANDSCAPE: return "landscape";
    default: return "off";
  }
}

inline const char* orientName(uint8_t o) {
  switch (o) {
    case ORIENT_PORTRAIT: return "portrait";
    case ORIENT_LANDSCAPE: return "landscape";
    default: return "none";
  }
}

inline uint8_t orientFromName(const char* s) {
  if (!s) return ORIENT_NONE;
  if (strcmp(s, "portrait") == 0) return ORIENT_PORTRAIT;
  if (strcmp(s, "landscape") == 0) return ORIENT_LANDSCAPE;
  return ORIENT_NONE;
}

inline bool isValidMode(uint8_t m) { return m <= MODE_LANDSCAPE; }
inline bool isOrientMode(uint8_t m) { return m == MODE_PORTRAIT || m == MODE_LANDSCAPE; }

// One stored orientation. `preset` separates compiled-in patterns (Origin,
// a feature's hidden faces) from installed .pfm modules, so a module that
// happens to share a preset's slug cannot inherit - or erase - its mark.
struct MarkEntry {
  char slug[MODULE_NAME_BYTES];
  uint8_t preset;
  uint8_t orient;
};

// ── State ───────────────────────────────────────────────────
// RAM only. A reboot leaves the demo and stays on whatever pattern NVS
// remembers, which is the ordinary behaviour of the device.
inline uint8_t mode = MODE_OFF;
inline bool sleeping = false;
inline bool canTrack = false;   // last frame was the running pattern, undecorated; read by fillInput

// The carousel's per-pattern dwell, in milliseconds. Settable from /demo
// (and /api/demo/dwell) within [DWELL_MS_MIN, DWELL_MS_MAX]; persisted in its
// own NVS key so it survives a reboot like the marks do. The mode itself is
// still RAM only - only this one setting is remembered.
inline uint32_t dwellMsCfg = DWELL_MS;
inline uint32_t dwellMsSec() { return (dwellMsCfg + 999) / 1000; }
inline bool dwellMsValid(uint32_t ms) {
  return ms >= DWELL_MS_MIN && ms <= DWELL_MS_MAX;
}

// Persist the dwell. Separate NVS key ("dwell", value = whole seconds) from
// the marks blob: a settings write must never touch the marks, and the marks
// blob format stays exactly as it was. Returns false when NVS refused the
// write - the caller decides whether to roll the RAM value back.
inline bool saveDwell() {
  Preferences p;
  if (!p.begin(NVS_NAMESPACE, false)) {
    Serial.println("[DEMO] mark storage unavailable");
    return false;
  }
  const bool ok = p.putUInt("dwell", dwellMsSec()) == 1;
  p.end();
  if (!ok) Serial.println("[DEMO] FAILED to save dwell");
  return ok;
}

// Load the dwell at boot (setup()). Missing key = the default; anything out
// of range or unreadable is clamped, never fatal.
inline void loadDwell() {
  dwellMsCfg = DWELL_MS;
  Preferences p;
  if (!p.begin(NVS_NAMESPACE, true)) return;   // no settings stored yet
  if (p.isKey("dwell")) {
    const uint32_t sec = p.getUInt("dwell", 0);
    if (sec > 0) {
      const uint32_t ms = sec * 1000;
      if (dwellMsValid(ms)) dwellMsCfg = ms;
      else dwellMsCfg = (ms < DWELL_MS_MIN) ? DWELL_MS_MIN : DWELL_MS_MAX;
    }
  }
  p.end();
}

// Mode feedback ("DEMO ON", "NO PORTRAIT"...), drawn over the running pattern
// for NOTICE_MS. Owned by this feature rather than PatternflowBanner: that
// draws a full-width title card with an LED-coloured frame, while the panel's
// own notices (the pattern-name notice, SELECT) are plain white text on a
// tight black scrim. drawNotice() below calls the same core helper the
// pattern-name notice uses, so this reads like the rest of the system, and
// breaks "DEMO PORTRAIT" / "NO PORTRAIT" into two centred lines ("DEMO" over
// "PORTRAIT", "NO" over "PORTRAIT") set a little below the panel's middle.
inline char noticeText[24] = {};
inline uint32_t noticeUntilMs = 0;

inline void showNotice(const char* body, uint32_t now) {
  if (!body || !body[0]) {
    noticeText[0] = '\0';
    noticeUntilMs = 0;
    return;
  }
  snprintf(noticeText, sizeof(noticeText), "%s", body);
  noticeUntilMs = now + NOTICE_MS;
}

inline void clearNotice() {
  noticeText[0] = '\0';
  noticeUntilMs = 0;
}

inline bool noticeActive() {
  return noticeText[0] != '\0' && (int32_t)(noticeUntilMs - millis()) > 0;
}

inline const char* noticeMessage() { return noticeText; }

// Orientation marks, loaded from NVS at boot and kept in PSRAM (the table is
// ~6 KB, too much for the internal DRAM loadable modules need).
inline MarkEntry* markTable = nullptr;
inline int markCount = 0;
inline bool markTableReady = false;
// Storage generation the marks were last reconciled against. Primed is
// false until the first reconcile: PFFeatures::setup() runs before
// buildPatternList(), so nothing here may assume the list or the volume
// exists before the first tick.
inline uint32_t storageGenSeen = 0;
inline bool storageGenPrimed = false;
inline uint32_t marksPruned = 0;   // lifetime count, for /api/demo and the log

// Dwell timer. Accumulated from millis() differences only while the pattern
// is actually on the panel, so sleeping, a core menu, SELECT, the console
// pause and a module load all stand the clock still instead of eating into
// the minute.
inline uint32_t lastTickMs = 0;
inline uint32_t dwellMs = 0;
inline int dwellIdx = -1;
inline int knownPatternCount = -1;
inline bool stuckTiming = false;
inline uint32_t stuckSinceMs = 0;

// A switch asked for through takePattern and not yet resolved. requestPending
// is true from the moment the target is chosen until takePattern hands it to
// the sketch; only after that do the grace and load timeouts start, so a frame
// that skips the sketch's takePattern (sleep, a paused console) cannot make
// the request look refused.
inline int targetIdx = -1;
inline bool requestPending = false;
inline uint32_t servedAtMs = 0;

// Sequence detector. seqDir is which gesture is being tapped - 1 portrait
// (K1..K4), 2 landscape (K4..K1) - and seqStep how many taps it has
// accepted. seqStep 4 means the last button is down and its release decides
// whether the gesture completes as a short tap.
inline uint8_t seqDir = 0;
inline uint8_t seqStep = 0;
inline uint32_t seqAtMs = 0;

// ── Helpers ─────────────────────────────────────────────────

// The console pause and the stored-module registry are both optional in a
// stripped build. With no patterns HTTP there is nothing to pause for.
#if PF_PATTERNS_HTTP_ENABLED
inline bool consolePaused() { return PatternflowPatternsHttp::isConsolePaused(); }
#else
inline bool consolePaused() { return false; }
#endif

inline const char* nameAt(int idx) {
  if (!patterns || idx < 0 || idx >= NUM_PATTERNS) return "?";
  return patterns[idx].name ? patterns[idx].name : "?";
}

inline bool validSlug(const char* s) {
  if (!s || !s[0]) return false;
  for (size_t i = 0; s[i]; i++) {
    if (i + 1 >= MODULE_NAME_BYTES) return false;
    const char c = s[i];
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

// Same rule as patternSlugAt() in pattern_registry.h: presets are keyed by
// their display name folded to lower case, spaces and dashes as underscore.
// The /demo page folds names the same way, so both sides build the same key.
inline void presetSlugFromName(const char* name, char* out, size_t n) {
  out[0] = '\0';
  if (!name || n == 0) return;
  size_t j = 0;
  for (size_t i = 0; name[i] && j + 1 < n; ++i) {
    char c = name[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if (c == ' ' || c == '-') c = '_';
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') out[j++] = c;
  }
  out[j] = '\0';
}

// "/patterns/foo.pfm" -> "foo". Same slug /api/patterns reports as `module`.
inline void moduleSlugFromPath(const char* path, char* out, size_t n) {
  out[0] = '\0';
  if (!path || n == 0) return;
  const char* file = strrchr(path, '/');
  snprintf(out, n, "%s", file ? file + 1 : path);
  char* dot = strrchr(out, '.');
  if (dot) *dot = '\0';
}

// The key /api/demo speaks and the page builds: "m:<slug>" for an installed
// module, "p:<slug>" for a compiled-in preset.
inline bool markKey(uint8_t preset, const char* slug, char* out, size_t n) {
  if (!slug || !slug[0] || n == 0) { if (n) out[0] = '\0'; return false; }
  const int w = snprintf(out, n, "%c:%s", preset ? 'p' : 'm', slug);
  return w > 0 && (size_t)w < n;
}

inline bool parseMarkKey(const char* key, uint8_t* preset, char* slug, size_t slugSize) {
  if (!key || !slug || slugSize == 0) return false;
  if (key[0] != 'm' && key[0] != 'p') return false;
  if (key[1] != ':') return false;
  if (!validSlug(key + 2)) return false;
  *preset = key[0] == 'p' ? 1 : 0;
  snprintf(slug, slugSize, "%s", key + 2);
  return true;
}

// ── Mark table ──────────────────────────────────────────────

inline int findMark(uint8_t preset, const char* slug) {
  if (!markTable || !slug || !slug[0]) return -1;
  for (int i = 0; i < markCount; i++) {
    if (markTable[i].preset == preset && strcmp(markTable[i].slug, slug) == 0) return i;
  }
  return -1;
}

inline uint8_t orientOfKey(uint8_t preset, const char* slug) {
  const int i = findMark(preset, slug);
  return i >= 0 ? markTable[i].orient : (uint8_t)ORIENT_NONE;
}

// The mark on the pattern at `idx` in the live registry list.
inline uint8_t orientOfIndex(int idx) {
  if (!patterns || idx < 0 || idx >= NUM_PATTERNS) return ORIENT_NONE;
  char slug[MODULE_NAME_BYTES];
  if (patterns[idx].modulePath) {
    moduleSlugFromPath(patterns[idx].modulePath, slug, sizeof(slug));
    return orientOfKey(0, slug);
  }
  presetSlugFromName(patterns[idx].name, slug, sizeof(slug));
  return orientOfKey(1, slug);
}

inline int countMarks(uint8_t orient) {
  int n = 0;
  for (int i = 0; i < markCount; i++) if (markTable[i].orient == orient) n++;
  return n;
}

// Serialise the table as NVS blob text: one line per mark, "m:<slug>=p",
// "m:<slug>=l", "p:<slug>=p" or "p:<slug>=l". Text rather than packed
// bytes so a future reader can still tell what a dump means.
inline void serialiseMarks(String& out) {
  char line[KEY_BYTES + 4];
  for (int i = 0; i < markCount; i++) {
    const MarkEntry& e = markTable[i];
    snprintf(line, sizeof(line), "%c:%s=%c\n", e.preset ? 'p' : 'm', e.slug,
             e.orient == ORIENT_PORTRAIT ? 'p' : 'l');
    out += line;
  }
}

inline size_t marksBlobBytes() {
  size_t bytes = 0;
  for (int i = 0; i < markCount; i++) bytes += strlen(markTable[i].slug) + 5;
  return bytes;
}

inline bool saveMarks() {
  if (!markTableReady) return false;
  if (marksBlobBytes() > MARK_BLOB_BUDGET) {
    Serial.println("[DEMO] mark storage full - not saved");
    return false;
  }
  Preferences p;
  if (!p.begin(NVS_NAMESPACE, false)) {
    Serial.println("[DEMO] mark storage unavailable");
    return false;
  }
  bool ok;
  if (markCount == 0) {
    // Nothing left to remember: remove the key, so a device whose marks
    // were all cleared (or whose patterns were all deleted) carries no
    // leftover in NVS.
    ok = !p.isKey(NVS_KEY) || p.remove(NVS_KEY);
  } else {
    String blob;
    blob.reserve(marksBlobBytes());
    serialiseMarks(blob);
    ok = p.putBytes(NVS_KEY, blob.c_str(), blob.length()) == blob.length();
  }
  p.end();
  if (!ok) Serial.println("[DEMO] FAILED to save orientation marks");
  return ok;
}

inline void loadMarks() {
  markTable = static_cast<MarkEntry*>(PFMem::alloc(sizeof(MarkEntry) * MARK_CAPACITY));
  markTableReady = markTable != nullptr;
  markCount = 0;
  if (!markTableReady) {
    Serial.println("[DEMO] no memory for orientation marks");
    return;
  }
  Preferences p;
  if (!p.begin(NVS_NAMESPACE, true)) return;   // no marks stored yet
  size_t len = p.getBytesLength(NVS_KEY);
  if (len == 0 || len > MARK_BLOB_BUDGET) {
    p.end();
    return;
  }
  char* buf = static_cast<char*>(PFMem::alloc(len + 1));
  if (!buf) {
    p.end();
    return;
  }
  const size_t got = p.getBytes(NVS_KEY, buf, len);
  p.end();
  if (got == 0) {
    free(buf);
    return;
  }
  buf[got] = '\0';

  char* line = buf;
  while (line && *line) {
    char* nl = strchr(line, '\n');
    if (nl) *nl = '\0';
    const size_t n = strlen(line);
    char* eq = (n > 4 && (line[0] == 'm' || line[0] == 'p') && line[1] == ':')
                   ? strchr(line + 2, '=')
                   : nullptr;
    if (eq && (eq[1] == 'p' || eq[1] == 'l') && eq[2] == '\0') {
      const size_t slugLen = (size_t)(eq - (line + 2));
      char slug[MODULE_NAME_BYTES];
      if (slugLen > 0 && slugLen < sizeof(slug)) {
        memcpy(slug, line + 2, slugLen);
        slug[slugLen] = '\0';
        const uint8_t preset = line[0] == 'p' ? 1 : 0;
        if (validSlug(slug) && findMark(preset, slug) < 0 && markCount < MARK_CAPACITY) {
          MarkEntry& e = markTable[markCount++];
          memset(&e, 0, sizeof(e));
          snprintf(e.slug, sizeof(e.slug), "%s", slug);
          e.preset = preset;
          e.orient = eq[1] == 'p' ? ORIENT_PORTRAIT : ORIENT_LANDSCAPE;
        }
      }
    }
    line = nl ? nl + 1 : nullptr;
  }
  free(buf);
}

// Set (or with ORIENT_NONE clear) one pattern's mark and persist it. Returns
// false when storage refused the write - the in-memory table is then put
// back the way it was, so RAM and NVS never disagree.
inline bool setMark(uint8_t preset, const char* slug, uint8_t orient) {
  if (!markTableReady || !validSlug(slug)) return false;
  if (orient != ORIENT_NONE && orient != ORIENT_PORTRAIT && orient != ORIENT_LANDSCAPE) return false;
  const int i = findMark(preset, slug);
  if (orient == ORIENT_NONE) {
    if (i < 0) return true;
    MarkEntry old = markTable[i];
    for (int k = i; k + 1 < markCount; k++) markTable[k] = markTable[k + 1];
    markCount--;
    if (!saveMarks()) {
      for (int k = markCount; k > i; k--) markTable[k] = markTable[k - 1];
      markTable[i] = old;
      markCount++;
      return false;
    }
    Serial.printf("[DEMO] mark cleared for %s:%s\n", preset ? "preset" : "module", slug);
    return true;
  }
  if (i >= 0) {
    if (markTable[i].orient == orient) return true;
    const uint8_t old = markTable[i].orient;
    markTable[i].orient = orient;
    if (!saveMarks()) {
      markTable[i].orient = old;
      return false;
    }
  } else {
    if (markCount >= MARK_CAPACITY) return false;
    MarkEntry& e = markTable[markCount];
    memset(&e, 0, sizeof(e));
    snprintf(e.slug, sizeof(e.slug), "%s", slug);
    e.preset = preset ? 1 : 0;
    e.orient = orient;
    markCount++;
    if (!saveMarks()) {
      markCount--;
      return false;
    }
  }
  Serial.printf("[DEMO] mark %s for %s:%s\n", orientName(orient), preset ? "preset" : "module", slug);
  return true;
}

inline bool presetExists(const char* slug) {
  if (!patterns || NUM_PATTERNS <= 0) return true;   // list not built yet: prune nothing
  for (int i = 0; i < NUM_PATTERNS; i++) {
    if (patterns[i].modulePath) continue;
    char other[MODULE_NAME_BYTES];
    presetSlugFromName(patterns[i].name, other, sizeof(other));
    if (strcmp(other, slug) == 0) return true;
  }
  return false;
}

// True when the pattern a mark belongs to is still on the device:
//   module -> /patterns/<slug>.pfm exists on FATFS
//   preset -> a compiled-in preset folds to that slug in the live list
// A module whose .pfm exists but failed to load keeps its mark on purpose:
// the file was not deleted, and a fixed copy should come back marked.
inline bool markStillExists(const MarkEntry& m) {
  if (m.preset) return presetExists(m.slug);
  char path[MODULE_PATH_BYTES];
  snprintf(path, sizeof(path), "%s/%s.pfm", MODULE_DIR, m.slug);
  return FFat.exists(path);
}

// Erase every mark whose pattern is gone. Runs on the loop task only, from
// syncMarksWithStorage(). Returns how many entries were removed; each one
// is logged. Only call with the module storage mounted - an unmounted
// volume would make every .pfm look deleted.
inline int reconcileMarks() {
  if (!markTableReady || !moduleStorageMounted) return 0;
  int removed = 0;
  for (int i = markCount - 1; i >= 0; i--) {
    if (markStillExists(markTable[i])) continue;
    Serial.printf("[DEMO] dropping mark for deleted %s %s\n",
                  markTable[i].preset ? "preset" : "pattern", markTable[i].slug);
    for (int k = i; k + 1 < markCount; k++) markTable[k] = markTable[k + 1];
    markCount--;
    removed++;
  }
  if (removed > 0) {
    marksPruned += (uint32_t)removed;
    if (!saveMarks()) Serial.println("[DEMO] pruned marks could not be written back");
    Serial.printf("[DEMO] %d stale mark(s) removed, %d left\n", removed, markCount);
  }
  return removed;
}

// ── Eligibility ─────────────────────────────────────────────

inline bool markMatchesMode(uint8_t orient, uint8_t m) {
  if (m == MODE_PORTRAIT) return orient == ORIENT_PORTRAIT;
  if (m == MODE_LANDSCAPE) return orient == ORIENT_LANDSCAPE;
  return true;
}

// Can the pattern at `idx` be played in mode `m`? Hidden entries (a
// feature's night face) are never played; orientation modes additionally
// require the matching mark.
inline bool isEligible(int idx, uint8_t m) {
  if (!patterns || idx < 0 || idx >= NUM_PATTERNS) return false;
  if (patterns[idx].hidden) return false;
  if (m == MODE_ALL) return true;
  if (!isOrientMode(m)) return false;
  return markMatchesMode(orientOfIndex(idx), m);
}

// The next eligible pattern after `from`, wrapping round the list. `from`
// itself is never returned: -1 means there is no OTHER eligible pattern
// (the caller keeps the current one, or leaves the mode if none exists).
inline int nextEligible(int from, uint8_t m) {
  if (!patterns || NUM_PATTERNS <= 0) return -1;
  const int start = (from >= 0 && from < NUM_PATTERNS) ? from : NUM_PATTERNS - 1;
  for (int step = 1; step < NUM_PATTERNS; step++) {
    int idx = start + step;
    if (idx >= NUM_PATTERNS) idx -= NUM_PATTERNS;
    if (isEligible(idx, m)) return idx;
  }
  return -1;
}

// The first eligible pattern in list order - where a mode starts when the
// pattern on the panel does not belong to it.
inline int firstEligible(uint8_t m) {
  if (!patterns) return -1;
  for (int i = 0; i < NUM_PATTERNS; i++) {
    if (isEligible(i, m)) return i;
  }
  return -1;
}

inline int countEligible(uint8_t m) {
  int n = 0;
  if (!patterns) return 0;
  for (int i = 0; i < NUM_PATTERNS; i++) {
    if (isEligible(i, m)) n++;
  }
  return n;
}

// ── Mode and switch state ───────────────────────────────────

inline void resetCycle(uint32_t now) {
  targetIdx = -1;
  requestPending = false;
  dwellMs = 0;
  dwellIdx = -1;
  stuckTiming = false;
  lastTickMs = now;
}

inline void beginSwitch(int idx, uint32_t now) {
  targetIdx = (idx >= 0 && idx < NUM_PATTERNS) ? idx : -1;
  requestPending = targetIdx >= 0;
  servedAtMs = now;
  dwellMs = 0;
  dwellIdx = -1;
  stuckTiming = false;
}

// Ask for mode `next` (MODE_OFF..MODE_LANDSCAPE). The one gate every path
// goes through - gestures, the NETWORK row, /api/demo/mode - so the rules
// are the same whichever way a mode is asked for. Returns true when the
// device is in `next` afterwards, false when the request was refused.
inline bool setMode(uint8_t next, uint32_t now) {
  if (!isValidMode(next)) next = MODE_OFF;
  if (next == mode) return true;

  // An orientation mode with nothing to play is not entered at all, and
  // the panel stays exactly as it was (including staying in the mode it
  // may already be in).
  if (isOrientMode(next) && firstEligible(next) < 0) {
    Serial.printf("[DEMO] %s mode refused - no pattern is marked %s\n", modeName(next), modeName(next));
    showNotice(next == MODE_PORTRAIT ? "NO PORTRAIT" : "NO LANDSCAPE", now);
    return false;
  }

  mode = next;
  resetCycle(now);
  knownPatternCount = NUM_PATTERNS;

  if (next == MODE_OFF) {
    showNotice("DEMO OFF", now);
    Serial.printf("[DEMO] mode OFF - staying on %s\n", nameAt(currentPatternIdx));
    return true;
  }
  if (next == MODE_ALL) {
    showNotice("DEMO ON", now);
    Serial.printf("[DEMO] mode ON - all visible patterns, %lu s each\n",
                  (unsigned long)dwellMsSec());
    return true;
  }

  showNotice(next == MODE_PORTRAIT ? "DEMO PORTRAIT" : "DEMO LANDSCAPE", now);
  Serial.printf("[DEMO] mode ON - %s patterns only, %lu s each\n", modeName(next),
                (unsigned long)dwellMsSec());

  // Starting the other orientation mode: the pattern on the panel is
  // almost always marked for the mode being left, so the first eligible
  // pattern for the new one is requested right here.
  const bool currentMatches = currentPatternIdx >= 0 && currentPatternIdx < NUM_PATTERNS &&
                              isEligible(currentPatternIdx, next);
  if (!currentMatches) {
    const int first = firstEligible(next);
    if (first >= 0) beginSwitch(first, now);
  }
  return true;
}

// Start the next pattern after `fromIdx` in the current mode, or handle
// running out of candidates: with a single eligible pattern the carousel
// keeps it on the panel (beginSwitch is simply not called); with none left
// an orientation mode ends rather than sitting on a pattern it may not play.
inline void advanceFrom(int fromIdx, uint32_t now) {
  dwellMs = 0;
  const int next = nextEligible(fromIdx, mode);
  if (next >= 0) {
    beginSwitch(next, now);
    return;
  }
  if (isOrientMode(mode) && countEligible(mode) == 0) {
    Serial.printf("[DEMO] no %s-marked patterns left - mode OFF\n", modeName(mode));
    setMode(MODE_OFF, now);
  }
}

// Put the carousel back in step with the marks and the live list: used
// when a mark changes, after a reconcile, and right after a list rebuild.
// In an orientation mode the pattern on the panel (or the one a pending
// switch is heading for) must belong to the mode; otherwise start over at
// the first eligible pattern, or leave the mode if there is none.
inline void normalizeMode(uint32_t now) {
  if (!isOrientMode(mode)) return;
  if (countEligible(mode) == 0) {
    Serial.printf("[DEMO] no %s-marked patterns left - mode OFF\n", modeName(mode));
    setMode(MODE_OFF, now);
    return;
  }
  if (targetIdx >= 0) {
    if (targetIdx < NUM_PATTERNS && isEligible(targetIdx, mode)) return;
    resetCycle(now);
  }
  if (currentPatternIdx >= 0 && currentPatternIdx < NUM_PATTERNS &&
      isEligible(currentPatternIdx, mode)) {
    return;
  }
  const int first = firstEligible(mode);
  if (first >= 0) beginSwitch(first, now);
}

// The marks or the pattern storage moved under a running carousel. Any
// switch in flight may point at a renumbered or unmarked pattern, so it is
// dropped and the minute starts again on a pattern that still qualifies.
inline void afterPatternsChanged(uint32_t now) {
  dwellMs = 0;
  dwellIdx = -1;
  stuckTiming = false;
  if (mode == MODE_OFF) return;
  targetIdx = -1;
  requestPending = false;
  normalizeMode(now);
}

// Compare the mark table with the pattern storage. storageGeneration moves
// on every write to /patterns, including the deletes and the format done by
// the core's own pages, so this is one atomic read per frame in the common
// case and a reconcile (file-exists checks + an NVS write if anything went
// stale) only after something actually changed on the volume.
inline void syncMarksWithStorage() {
  if (!markTableReady) return;
  // setup() runs before buildPatternList(); until the list exists an empty
  // preset half must not be read as "every preset was removed".
  if (!patterns || NUM_PATTERNS <= 0) return;
  const uint32_t gen = PFModuleLoader::storageNow();
  if (storageGenPrimed && gen == storageGenSeen) return;
  if (!moduleStorageMounted) return;   // retry once the volume is up; never prune blind
  storageGenSeen = gen;
  storageGenPrimed = true;
  reconcileMarks();
  // The list may have been rebuilt too (a .pfm landed, one was deleted); any
  // switch in flight may point at a stale index, so let the carousel re-check.
  afterPatternsChanged(millis());
}

// Called on the loop task after a mark was set or cleared through the API.
inline void marksEdited() {
  afterPatternsChanged(millis());
}

// ── Feedback overlay ────────────────────────────────────────
// Its own overlay hook instead of PatternflowBanner, so the mode feedback is
// drawn the way the core draws its pattern-name notice (drawContentNotice in
// patternflow.ino): upright portrait, the stock 5x7 name font wrapped to the
// panel, white ink, and only a tight black scrim around the glyphs - no
// full-width plate and no coloured outline.
//
// "DEMO PORTRAIT", "DEMO LANDSCAPE", "NO PORTRAIT" and "NO LANDSCAPE" are
// head word + orientation: drawn on two lines, one centred word each, with
// the pair lower than the middle so it does not cover the focus of the
// pattern. Short notices ("DEMO ON", "DEMO OFF") stay on one line, also
// below the middle.
inline bool splitNotice(const char* body, char* first, size_t firstSize,
                        char* second, size_t secondSize) {
  if (!body) return false;
  const char* space = strchr(body, ' ');
  if (!space || space == body || !space[1]) return false;
  const char* tail = space + 1;
  if (strcmp(tail, "PORTRAIT") != 0 && strcmp(tail, "LANDSCAPE") != 0) {
    return false;
  }
  size_t headLen = (size_t)(space - body);
  if (headLen >= firstSize) headLen = firstSize - 1;
  memcpy(first, body, headLen);
  first[headLen] = '\0';
  snprintf(second, secondSize, "%s", tail);
  return true;
}

// Middle of the notice block: below the panel's vertical centre (about a
// fifth of the panel height lower) on both the 64x128 stock panel and a
// 64x64 one.
inline int noticeMiddleY(int panelHeight) {
  return panelHeight / 2 + panelHeight / 5;
}

inline void drawNotice() {
  if (!dma_display || !noticeText[0]) return;
  dma_display->setRotation(1);
  const int middle = noticeMiddleY(dma_display->height());
  const uint16_t white = dma_display->color565(255, 255, 255);

  char first[24];
  char second[24];
  if (splitNotice(noticeText, first, sizeof(first), second, sizeof(second))) {
    // Two lines, one centred word each, on the same 9 px line pitch the
    // stock font uses when the helper wraps: the block is two pitches tall
    // around `middle`, so line tops are middle-9 and middle.
    PatternflowUiText::drawWrappedName(first, middle - 9, white);
    PatternflowUiText::drawWrappedName(second, middle + 9, white);
  } else {
    PatternflowUiText::drawWrappedName(noticeText, middle, white);
  }
  PatternflowUiText::useDefaultFont();
  dma_display->setRotation(0);
}

inline void drawOverlay(const PFFeatureFrame& frame) {
  (void)frame;
  if (noticeActive()) drawNotice();
}

inline bool overlayActive(const PFFeatureFrame& frame) {
  (void)frame;
  return noticeActive();
}

// Set the carousel's per-pattern dwell from a whole number of seconds.
// Returns false (and changes nothing) when the value is outside
// [DWELL_MS_MIN/1000, DWELL_MS_MAX/1000] or NVS refused the write - the RAM
// value is then rolled back so RAM and NVS never disagree. Does NOT disturb
// a running carousel beyond restarting the current pattern's count from
// zero, so the new period applies immediately without a mode change.
inline bool setDwellSeconds(uint32_t sec) {
  if (sec < DWELL_MS_MIN / 1000 || sec > DWELL_MS_MAX / 1000) return false;
  const uint32_t ms = sec * 1000;
  const uint32_t old = dwellMsCfg;
  dwellMsCfg = ms;
  if (!saveDwell()) {
    dwellMsCfg = old;
    return false;
  }
  // The count so far belongs to the old period: restart it so the new value
  // takes effect on the pattern that is on the panel right now.
  dwellMs = 0;
  Serial.printf("[DEMO] dwell set to %lu s\n", (unsigned long)sec);
  return true;
}

// ── Hooks ───────────────────────────────────────────────────

inline void setup() {
  loadDwell();
  loadMarks();
  Serial.printf("[DEMO] ready - %d orientation mark(s), %lu s dwell\n",
                markCount, (unsigned long)dwellMsSec());
}

inline void onSleep(bool nowSleeping) {
  sleeping = nowSleeping;
}

inline void tick(const PFFeatureFrame& frame) {
  const uint32_t now = millis();
  const uint32_t elapsed = now - lastTickMs;
  lastTickMs = now;

  const bool paused = consolePaused();
  const bool onPanel = frame.running && !frame.chromeVisible && !paused;
  canTrack = onPanel && !sleeping;

  syncMarksWithStorage();
  if (mode == MODE_OFF) return;

  // An upload batch holds the module out; the panel is not the demo's to
  // count right now.
  if (paused) {
    resetCycle(now);
    knownPatternCount = NUM_PATTERNS;
    return;
  }

  // The list was rebuilt after an install or delete. An index picked before
  // it is stale; start again from what is on the panel now.
  if (NUM_PATTERNS != knownPatternCount) {
    const bool hadPending = targetIdx >= 0;
    resetCycle(now);
    knownPatternCount = NUM_PATTERNS;
    if (hadPending) normalizeMode(now);
    return;
  }

  // A switch is in flight: wait for the loader, never count dwell for it.
  if (targetIdx >= 0) {
    // The sketch takes no pattern requests while asleep (its loop returns
    // before takePattern). Hold the request and the timeouts until it wakes;
    // the minute is not running either.
    if (sleeping) return;
    stuckTiming = false;
    if (activePatternIdx == targetIdx) {
      // On the panel. The minute starts here, not when the request was sent.
      targetIdx = -1;
      requestPending = false;
      dwellMs = 0;
      dwellIdx = frame.patternIndex;
    } else if (loadInFlight &&
               (loadTargetIdx == targetIdx || loadQueuedIdx == targetIdx)) {
      if (!requestPending && (uint32_t)(now - servedAtMs) > LOAD_TIMEOUT_MS) {
        Serial.printf("[DEMO] idx %d did not load in time, skipping\n", targetIdx);
        advanceFrom(targetIdx, now);
      }
    } else if (!requestPending &&
               (uint32_t)(now - servedAtMs) > REQUEST_GRACE_MS) {
      // Served, but not loading and not active: the request was refused, the
      // module failed to load, or another switch overtook it. Move on so one
      // bad file cannot park the demo on the paused card.
      Serial.printf("[DEMO] idx %d did not start, skipping\n", targetIdx);
      advanceFrom(targetIdx, now);
    }
    return;
  }

  if (frame.patternIndex != dwellIdx) {
    dwellIdx = frame.patternIndex;
    dwellMs = 0;
    stuckTiming = false;
  }

  if (!onPanel || sleeping) {
    stuckTiming = false;
    return;
  }

  // In an orientation mode the panel must show a pattern that belongs to
  // it. Something else can have taken the panel - a knob turn, OSC, MIDI, a
  // failed load falling back - and this mode only plays what it may.
  if (isOrientMode(mode) && !isEligible(frame.patternIndex, mode)) {
    if (countEligible(mode) == 0) {
      Serial.printf("[DEMO] no %s-marked patterns left - mode OFF\n", modeName(mode));
      setMode(MODE_OFF, now);
    } else if (!loadInFlight) {
      const int first = firstEligible(mode);
      if (first >= 0) beginSwitch(first, now);
    }
    return;
  }

  if (activePatternIdx < 0 || activePatternIdx != frame.patternIndex) {
    // Not loaded and not on its way: the pick has failed and the panel is on
    // the paused card. Left alone the dwell clock would never start and the
    // demo would sit there forever, so step past it after a short look.
    if (!loadInFlight) {
      if (!stuckTiming) {
        stuckTiming = true;
        stuckSinceMs = now;
      } else if ((uint32_t)(now - stuckSinceMs) >= FAILED_HOLD_MS) {
        stuckTiming = false;
        Serial.printf("[DEMO] %s is not running, skipping\n", nameAt(frame.patternIndex));
        advanceFrom(frame.patternIndex, now);
      }
    } else {
      stuckTiming = false;
    }
    return;
  }
  stuckTiming = false;

  // Saturating add: a stalled frame must not wrap the dwell back to zero.
  if (elapsed >= dwellMsCfg - dwellMs) dwellMs = dwellMsCfg;
  else dwellMs += elapsed;

  if (dwellMs >= dwellMsCfg) {
    advanceFrom(frame.patternIndex, now);
  }
}

// The sketch serves this after fillInput and before the next tick. One
// shot: the request either becomes the running pattern or the tick sees it
// did not and moves on. Only a pattern the current mode allows is handed on.
inline bool takePattern(int* idx) {
  if (!requestPending) return false;
  requestPending = false;
  if (mode == MODE_OFF) return false;
  servedAtMs = millis();
  if (!patterns || targetIdx < 0 || targetIdx >= NUM_PATTERNS ||
      !isEligible(targetIdx, mode)) {
    return false;
  }
  *idx = targetIdx;
  Serial.printf("[DEMO] switching to %s\n", nameAt(targetIdx));
  return true;
}

inline void fillInput(InputFrame& input) {
  const uint32_t now = input.now;

  if (!canTrack) {
    seqDir = 0;
    seqStep = 0;
    return;
  }

  // The last button of a sequence is down: act on its release, so a long
  // press meant for the core (K4 SELECT, K1 brightness) never toggles a
  // mode on the way down. K4 ends the portrait sequence, K1 the landscape.
  if (seqStep == 4) {
    const int lastBtn = (seqDir == 1) ? 3 : 0;
    for (int b = 0; b < 4; b++) {
      if (b != lastBtn && input.btnPressed[b]) {
        seqDir = 0;
        seqStep = 0;
        return;
      }
    }
    if (input.btnHeld[lastBtn]) {
      if ((uint32_t)(now - seqAtMs) > MAX_TAP_HOLD_MS) {
        seqDir = 0;
        seqStep = 0;
      }
      return;
    }
    const bool shortPress = (uint32_t)(now - seqAtMs) <= MAX_TAP_HOLD_MS;
    const uint8_t dir = seqDir;
    seqDir = 0;
    seqStep = 0;
    if (shortPress) {
      const uint8_t target = (dir == 1) ? MODE_PORTRAIT : MODE_LANDSCAPE;
      // The same sequence leaves its own mode; the other sequence switches
      // straight over (setMode refuses if that mode has nothing to play).
      if (mode == target) setMode(MODE_OFF, now);
      else setMode(target, now);
    }
    return;
  }

  // Drop a partial sequence whose current button is being held into a long
  // press, or that has gone quiet for too long.
  if (seqStep > 0) {
    const int lastBtn = (seqDir == 1) ? (int)seqStep - 1 : 4 - (int)seqStep;
    const uint32_t sinceMs = now - seqAtMs;
    if ((input.btnHeld[lastBtn] && sinceMs > MAX_TAP_HOLD_MS) ||
        sinceMs > SEQUENCE_STEP_TIMEOUT_MS) {
      seqDir = 0;
      seqStep = 0;
    }
  }

  for (int b = 0; b < 4; b++) {
    if (!input.btnPressed[b]) continue;
    bool accepted = false;
    if (seqStep > 0) {
      const int expected = (seqDir == 1) ? (int)seqStep : 3 - (int)seqStep;
      const int lastBtn = (seqDir == 1) ? (int)seqStep - 1 : 4 - (int)seqStep;
      // The expected next tap, with the previous button already let go:
      // one finger walks 1-2-3-4 or 4-3-2-1, it does not drag across them.
      if (b == expected && !input.btnHeld[lastBtn]) accepted = true;
    }
    if (accepted) {
      seqStep++;
      seqAtMs = now;
      if (seqStep == 4) return;   // last button is down; its release decides
      continue;
    }
    // Not the expected next tap: K1 starts the portrait sequence, K4 starts
    // the landscape one, anything else leaves no sequence in progress.
    if (b == 0) {
      seqDir = 1;
      seqStep = 1;
      seqAtMs = now;
    } else if (b == 3) {
      seqDir = 2;
      seqStep = 1;
      seqAtMs = now;
    } else {
      seqDir = 0;
      seqStep = 0;
    }
  }
}

inline bool isEnabled() { return mode != MODE_OFF; }
inline uint8_t getMode() { return mode; }

// The NETWORK screen's DEMO row (and anything else using the runtime-toggle
// contract) is the plain on/off demo: on enters the all-patterns carousel
// unless a mode is already running, off leaves whichever mode is on.
inline void setRuntimeEnabled(bool on) {
  const uint32_t now = millis();
  if (on) {
    if (mode == MODE_OFF) setMode(MODE_ALL, now);
  } else {
    setMode(MODE_OFF, now);
  }
}

inline void appendStatus(String& json) {
  const bool on = mode != MODE_OFF;
  json += ",\"demoMode\":";
  json += on ? "true" : "false";
  uint32_t remainMs = 0;
  if (on) {
    remainMs = (targetIdx >= 0 || dwellMs >= dwellMsCfg) ? dwellMsCfg : (dwellMsCfg - dwellMs);
  }
  // 160 covers the worst case: 4-digit seconds left and dwell, the longest
  // mode name, and 3-digit mark counts, plus the NUL.
  char buf[160];
  snprintf(buf, sizeof(buf),
           ",\"demoSecondsLeft\":%lu,\"demoOrientation\":\"%s\",\"demoDwellSeconds\":%lu,"
           "\"demoMarks\":{\"portrait\":%d,\"landscape\":%d}",
           (unsigned long)((remainMs + 999) / 1000), modeName(mode),
           (unsigned long)dwellMsSec(),
           countMarks(ORIENT_PORTRAIT), countMarks(ORIENT_LANDSCAPE));
  json += buf;
}

}  // namespace PatternflowDemo
