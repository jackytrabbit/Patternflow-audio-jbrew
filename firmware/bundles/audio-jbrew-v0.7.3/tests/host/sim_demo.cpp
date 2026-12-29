// Host-side simulation tests for features/demo (core_demo.h, core_demo_http.h,
// feature_demo.h). Compiled by run_tests.ps1 against the stub Arduino /
// Preferences / registry headers in ./stubs - the real feature files are
// copied into the build tree unmodified, so this exercises what ships.
//
// Not a hardware test: it proves the state machine, the gesture parser, the
// mark store and the HTTP handlers, on one task, with a fake clock.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

#include "Arduino.h"
#include "Preferences.h"
#include "pattern_registry.h"
#include "src/core_banner.h"    // only to prove the demo never touches it
#include "src/core_ui_text.h"
#include "features/demo/feature_demo.h"

static int g_fail = 0;
static int g_checks = 0;
static const char* g_test = "";

#define CHECK(c)                                                        \
  do {                                                                  \
    g_checks++;                                                         \
    if (!(c)) {                                                         \
      g_fail++;                                                         \
      printf("  FAIL [%s] line %d: %s\n", g_test, __LINE__, #c);        \
    }                                                                   \
  } while (0)

#define CHECK_INT(a, b)                                                 \
  do {                                                                  \
    g_checks++;                                                         \
    long long _a = (long long)(a), _b = (long long)(b);                 \
    if (_a != _b) {                                                     \
      g_fail++;                                                         \
      printf("  FAIL [%s] line %d: %s == %lld, wanted %s == %lld\n",    \
             g_test, __LINE__, #a, _a, #b, _b);                         \
    }                                                                   \
  } while (0)

static std::string S(const char* x) { return x ? x : ""; }
static std::string S(const std::string& x) { return x; }

#define CHECK_STR(a, b)                                                 \
  do {                                                                  \
    g_checks++;                                                         \
    std::string _a = S(a), _b = S(b);                                   \
    if (_a != _b) {                                                     \
      g_fail++;                                                         \
      printf("  FAIL [%s] line %d: %s\n         got    \"%s\"\n"        \
             "         wanted \"%s\"\n",                                \
             g_test, __LINE__, #a, _a.c_str(), _b.c_str());             \
    }                                                                   \
  } while (0)

using namespace PatternflowDemo;

// ── Pattern list under test ─────────────────────────────────
enum { ORIGIN = 0, BLACK = 1, WEATHER = 2, ALPHA = 3, BETA = 4, GAMMA = 5 };

static void buildBaseList(int count = 6) {
  static const char* names[6] = {"Origin", "Black", "Weather", "Alpha", "Beta", "Gamma"};
  static const char* paths[6] = {nullptr, nullptr, nullptr, "/patterns/alpha.pfm",
                                 "/patterns/beta.pfm", "/patterns/gamma.pfm"};
  for (int i = 0; i < count; i++) {
    g_patternEntries[i] = {names[i], paths[i], i == BLACK};
  }
  patterns = g_patternEntries;
  NUM_PATTERNS = count;
}

// ── World reset ─────────────────────────────────────────────
static uint32_t g_t = 0;   // test clock
static int g_cur = 0;      // currentPatternIdx
static int g_active = 0;   // activePatternIdx
// g_chrome stands in for the sketch's own chrome (info screen, knob map...)
// being on the panel across a run of ticks.
static bool g_chrome = false;

static void resetWorld(bool listBuilt = true) {
  g_millis = 0;
  g_t = 0;
  g_nvs = FakeNvs();
  g_serialLog.clear();
  PatternflowBanner::clear();
  PatternflowBanner::shows = 0;
  PatternflowDemo::clearNotice();
  PatternflowUiText::resetDrawLog();
  PFModuleLoader::storageGeneration = 0;
  moduleStorageMounted = true;
  FFat.files.clear();
  FFat.files.insert("/patterns/alpha.pfm");
  FFat.files.insert("/patterns/beta.pfm");
  FFat.files.insert("/patterns/gamma.pfm");
  FFat.files.insert("/patterns/delta.pfm");
  patterns = nullptr;
  NUM_PATTERNS = 0;
  g_cur = ORIGIN;
  g_active = ORIGIN;
  currentPatternIdx = ORIGIN;
  activePatternIdx = ORIGIN;
  loadInFlight = false;
  loadTargetIdx = -1;
  loadQueuedIdx = -1;
  PatternflowPatternsHttp::consolePaused = false;
  PatternflowPatternsHttp::pageOpenedReturnsTrue = false;
  PatternflowPatternsHttp::wakePages = 0;
  PatternflowPatternsHttp::apiCalls = 0;
  PatternflowPatternsHttp::srv = WebServer();
  PatternflowWifi::link = true;
  PatternflowHttp::stalled = 0;
  PFLoopSync::stalled = false;
  PFLoopSync::runs = 0;
  PFSend::gzCalls = 0;
  PFSend::lastGz = nullptr;
  PFSend::lastLen = 0;
  PFSend::lastContentType = nullptr;
  PatternflowDemoHttp::initialized = false;
  g_chrome = false;
  if (markTable) {
    free(markTable);
    markTable = nullptr;
  }
  markCount = 0;
  markTableReady = false;
  storageGenSeen = 0;
  storageGenPrimed = false;
  marksPruned = 0;
  mode = MODE_OFF;
  sleeping = false;
  canTrack = false;
  lastTickMs = 0;
  dwellMs = 0;
  dwellIdx = -1;
  knownPatternCount = -1;
  stuckTiming = false;
  stuckSinceMs = 0;
  targetIdx = -1;
  requestPending = false;
  servedAtMs = 0;
  seqDir = 0;
  seqStep = 0;
  seqAtMs = 0;
  dwellMsCfg = DWELL_MS;   // setup() has not run yet in a fresh world
  if (listBuilt) buildBaseList();
}

// ── NVS helpers ─────────────────────────────────────────────
static bool nvsHasMarksKey() {
  auto it = g_nvs.ns.find("pf_demo");
  return it != g_nvs.ns.end() && it->second.count("marks") > 0;
}
static std::string nvsBlob() {
  auto it = g_nvs.ns.find("pf_demo");
  if (it == g_nvs.ns.end()) return "<no-namespace>";
  auto k = it->second.find("marks");
  if (k == it->second.end()) return "<no-key>";
  return k->second;
}
static void seedMarks(const std::string& blob) {
  Preferences p;
  p.begin("pf_demo", false);
  p.putBytes("marks", blob.data(), blob.size());
  p.end();
}
static bool nvsHasDwell() {
  auto it = g_nvs.ns.find("pf_demo");
  return it != g_nvs.ns.end() && it->second.count("dwell") > 0;
}
static std::string nvsDwell() {
  auto it = g_nvs.ns.find("pf_demo");
  if (it == g_nvs.ns.end()) return "<no-namespace>";
  auto k = it->second.find("dwell");
  if (k == it->second.end()) return "<no-key>";
  return k->second;
}
static void seedDwell(uint32_t sec) {
  Preferences p;
  p.begin("pf_demo", false);
  p.putUInt("dwell", sec);
  p.end();
}

// ── Frame / input helpers ───────────────────────────────────
static void frameAt(uint32_t now, bool running = true, bool chrome = g_chrome) {
  g_t = now;
  g_millis = now;
  currentPatternIdx = g_cur;
  activePatternIdx = g_active;
  PFFeatureFrame f{0.016f, nullptr, running, chrome, g_cur, 0};
  PFFeatureDemo::descriptor.loop(f);
}

// Advance the clock in whole ticks of at most `stepMs`.
static void advance(uint32_t ms, uint32_t stepMs = 1000) {
  const uint32_t end = g_t + ms;
  while (g_t < end) {
    uint32_t d = std::min(stepMs, end - g_t);
    frameAt(g_t + d);
  }
}

// A pattern switch landing: the sketch makes `idx` current and loaded.
static void goTo(int idx) {
  g_cur = idx;
  g_active = idx;
  currentPatternIdx = idx;
  activePatternIdx = idx;
  loadInFlight = false;
  loadTargetIdx = -1;
  loadQueuedIdx = -1;
  frameAt(g_t);
}

// A gesture tap: press frame, hold, release frame, gap. All through the
// descriptor's fillInput hook, as the sketch calls it.
static void pressBtn(int b, uint32_t now) {
  g_millis = now;
  InputFrame in{};
  in.now = now;
  in.btnPressed[b] = true;
  in.btnHeld[b] = true;
  PFFeatureDemo::descriptor.fillInput(in);
}
static void releaseBtn(int b, uint32_t now) {
  g_millis = now;
  InputFrame in{};
  in.now = now;
  PFFeatureDemo::descriptor.fillInput(in);
}
static void tap(int b, uint32_t hold = 60, uint32_t gap = 200) {
  pressBtn(b, g_t);
  g_t += hold;
  releaseBtn(b, g_t);
  g_t += gap;
  g_millis = g_t;   // the gap passes on the real clock too
}
static void pressSequence(std::initializer_list<int> bs, uint32_t hold = 60, uint32_t gap = 200) {
  for (int b : bs) tap(b, hold, gap);
}

static bool logHas(const char* needle) { return g_serialLog.find(needle) != std::string::npos; }
static bool jsonHas(const String& j, const char* needle) { return j.s.find(needle) != std::string::npos; }
static bool strHas(const std::string& s, const char* needle) { return s.find(needle) != std::string::npos; }

// The HTTP layer's loop-task actions and handlers, reached through the stub
// server exactly as the network task would.
static WebServer& srv() { return PatternflowPatternsHttp::server(); }
static void clearReply() { srv().clearReply(); }

// ════════════════════════════════════════════════════════════
// 1. Marks: load from one NVS blob, reconcile on delete, prune gating
// ════════════════════════════════════════════════════════════
static void test_marks_and_reconcile() {
  g_test = "marks/reconcile";
  resetWorld(false);

  // Six stored marks: one preset that never existed here, one module whose
  // .pfm is gone, four live ones.
  seedMarks("p:origin=p\nm:alpha=l\nm:beta=p\nm:ghost=l\np:oldpreset=p\nm:gamma=p\n");
  g_t = 50;
  frameAt(50);   // before setup: nothing may happen
  CHECK_INT(mode, MODE_OFF);

  PatternflowDemo::setup();
  CHECK(markTable != nullptr);
  CHECK(markTableReady);
  CHECK_INT(markCount, 6);
  CHECK_INT(orientOfKey(1, "origin"), ORIENT_PORTRAIT);
  CHECK_INT(orientOfKey(0, "alpha"), ORIENT_LANDSCAPE);
  CHECK_INT(orientOfKey(0, "beta"), ORIENT_PORTRAIT);
  CHECK_INT(orientOfKey(0, "gamma"), ORIENT_PORTRAIT);
  CHECK_INT(orientOfKey(0, "ghost"), ORIENT_LANDSCAPE);
  CHECK_INT(orientOfKey(1, "oldpreset"), ORIENT_PORTRAIT);
  CHECK(logHas("[DEMO] ready - 6 orientation mark(s)"));
  CHECK(g_nvs.maxNsLen <= 15);
  CHECK(g_nvs.maxKeyLen <= 15);
  CHECK_STR("pf_demo", NVS_NAMESPACE);
  CHECK_INT(strlen(NVS_NAMESPACE), 7);
  CHECK_INT(strlen(NVS_KEY), 5);

  // The list is not built yet (setup() runs before buildPatternList()): a
  // tick with no list must prune nothing, neither presets nor modules.
  g_t = 100;
  frameAt(100);
  CHECK_INT(markCount, 6);
  CHECK_INT(marksPruned, 0);
  CHECK(!storageGenPrimed);

  // First tick with the list and the mounted volume: the ghost and the
  // unknown preset go, the rest stay, NVS is rewritten to exactly those.
  buildBaseList();
  g_t = 150;
  frameAt(150);
  CHECK_INT(markCount, 4);
  CHECK_INT(marksPruned, 2);
  CHECK(storageGenPrimed);
  CHECK_STR(nvsBlob(), "p:origin=p\nm:alpha=l\nm:beta=p\nm:gamma=p\n");
  CHECK(logHas("[DEMO] dropping mark for deleted pattern ghost"));
  CHECK(logHas("[DEMO] dropping mark for deleted preset oldpreset"));
  CHECK(logHas("[DEMO] 2 stale mark(s) removed, 4 left"));
  CHECK_INT(findMark(0, "ghost"), -1);
  CHECK_INT(findMark(1, "oldpreset"), -1);

  // Marks resolved through the live list: index -> key -> orientation.
  CHECK_INT(orientOfIndex(ORIGIN), ORIENT_PORTRAIT);
  CHECK_INT(orientOfIndex(BLACK), ORIENT_NONE);
  CHECK_INT(orientOfIndex(WEATHER), ORIENT_NONE);
  CHECK_INT(orientOfIndex(ALPHA), ORIENT_LANDSCAPE);
  CHECK_INT(orientOfIndex(BETA), ORIENT_PORTRAIT);
  CHECK_INT(orientOfIndex(GAMMA), ORIENT_PORTRAIT);
  CHECK_INT(orientOfIndex(-1), ORIENT_NONE);
  CHECK_INT(orientOfIndex(99), ORIENT_NONE);

  // Unmounted volume: never prune blind. Mounted again: the stale mark goes.
  CHECK(setMark(0, "delta", ORIENT_PORTRAIT));
  CHECK_INT(markCount, 5);
  moduleStorageMounted = false;
  FFat.files.erase("/patterns/delta.pfm");
  PFModuleLoader::noteStorageWrite();
  g_t += 100;
  frameAt(g_t);
  CHECK_INT(markCount, 5);
  CHECK_INT(findMark(0, "delta"), 4);   // still there, not pruned
  moduleStorageMounted = true;
  g_t += 100;
  frameAt(g_t);
  CHECK_INT(markCount, 4);
  CHECK_INT(marksPruned, 3);
  CHECK_INT(findMark(0, "delta"), -1);
  CHECK(logHas("dropping mark for deleted pattern delta"));
  CHECK_STR(nvsBlob(), "p:origin=p\nm:alpha=l\nm:beta=p\nm:gamma=p\n");

  // Deleting a pattern through the patterns API: file removed + generation
  // bumped; the mark goes on the next tick with nothing left behind.
  FFat.files.erase("/patterns/alpha.pfm");
  PFModuleLoader::noteStorageWrite();
  buildBaseList(5);   // list rebuilt without Alpha: 5 entries now
  g_t += 100;
  frameAt(g_t);
  CHECK_INT(markCount, 3);
  CHECK_INT(marksPruned, 4);
  CHECK_INT(findMark(0, "alpha"), -1);
  CHECK_STR(nvsBlob(), "p:origin=p\nm:beta=p\nm:gamma=p\n");
  CHECK(!strHas(nvsBlob(), "alpha"));
  CHECK(logHas("[DEMO] dropping mark for deleted pattern alpha"));

  // Persistence: a reboot reloads the same table from NVS.
  free(markTable);
  markTable = nullptr;
  markCount = 0;
  markTableReady = false;
  PatternflowDemo::setup();
  CHECK_INT(markCount, 3);
  CHECK_INT(orientOfKey(1, "origin"), ORIENT_PORTRAIT);
  CHECK_INT(orientOfKey(0, "beta"), ORIENT_PORTRAIT);
  CHECK_INT(orientOfKey(0, "gamma"), ORIENT_PORTRAIT);

  // Clearing the last mark removes the NVS key entirely - no empty leftover.
  CHECK(setMark(1, "origin", ORIENT_NONE));
  CHECK(setMark(0, "beta", ORIENT_NONE));
  CHECK(nvsHasMarksKey());
  CHECK(setMark(0, "gamma", ORIENT_NONE));
  CHECK_INT(markCount, 0);
  CHECK(!nvsHasMarksKey());
  CHECK_INT(g_nvs.ns["pf_demo"].size(), 0);
  CHECK(setMark(0, "beta", ORIENT_NONE));   // clearing nothing is fine
  CHECK(!nvsHasMarksKey());
  CHECK(g_nvs.maxKeyLen <= 15);
  CHECK(g_nvs.maxNsLen <= 15);
}

// ════════════════════════════════════════════════════════════
// 2. Mark validation, write failures, blob budget, persistence
// ════════════════════════════════════════════════════════════
static void test_mark_validation_and_budget() {
  g_test = "marks/validation";
  resetWorld();
  PatternflowDemo::setup();
  frameAt(10);

  // Set, change, clear; NVS blob mirrors each step.
  CHECK(setMark(0, "alpha", ORIENT_PORTRAIT));
  CHECK_INT(markCount, 1);
  CHECK_STR(nvsBlob(), "m:alpha=p\n");
  CHECK(logHas("[DEMO] mark portrait for module:alpha"));
  CHECK(setMark(0, "alpha", ORIENT_PORTRAIT));   // idempotent
  CHECK_INT(g_nvs.writes, 1);
  CHECK(setMark(0, "alpha", ORIENT_LANDSCAPE));
  CHECK_INT(markCount, 1);
  CHECK_INT(orientOfKey(0, "alpha"), ORIENT_LANDSCAPE);
  CHECK_STR(nvsBlob(), "m:alpha=l\n");
  CHECK(logHas("[DEMO] mark landscape for module:alpha"));
  CHECK(setMark(0, "alpha", ORIENT_NONE));
  CHECK_INT(markCount, 0);
  CHECK(!nvsHasMarksKey());
  CHECK(logHas("[DEMO] mark cleared for module:alpha"));

  // Rejected inputs leave the table and NVS untouched.
  CHECK(!setMark(0, "bad slug", ORIENT_PORTRAIT));
  CHECK(!setMark(0, "", ORIENT_PORTRAIT));
  CHECK(!setMark(0, nullptr, ORIENT_PORTRAIT));
  CHECK(!setMark(0, "alpha", 99));
  CHECK(!setMark(0, "alpha", 3));
  CHECK(!setMark(0, "s012345678901234567890123456789012345678", ORIENT_PORTRAIT));  // 40 chars
  CHECK_INT(markCount, 0);
  CHECK(!nvsHasMarksKey());

  // A failed NVS write rolls RAM back so the two never disagree.
  g_nvs.failWrites = true;
  CHECK(!setMark(0, "alpha", ORIENT_PORTRAIT));
  CHECK_INT(markCount, 0);
  CHECK_INT(orientOfKey(0, "alpha"), ORIENT_NONE);
  CHECK(logHas("[DEMO] FAILED to save orientation marks"));
  g_nvs.failWrites = false;
  CHECK(setMark(0, "alpha", ORIENT_PORTRAIT));
  g_nvs.failWrites = true;
  CHECK(!setMark(0, "alpha", ORIENT_NONE));
  CHECK_INT(markCount, 1);
  CHECK_INT(orientOfKey(0, "alpha"), ORIENT_PORTRAIT);
  CHECK(!setMark(0, "beta", ORIENT_PORTRAIT));
  CHECK_INT(markCount, 1);
  CHECK_STR(nvsBlob(), "m:alpha=p\n");
  g_nvs.failWrites = false;

  // Blob budget: 39-character slugs cost 44 bytes each (39 + "m:" ... the
  // serialiser writes "m:" + slug + "=p\n"); 3072 / 44 = 69 fit, the 70th
  // is refused and nothing is half-written.
  g_serialLog.clear();
  int added = 0;
  for (int i = 0; i < 80; i++) {
    char slug[48];
    snprintf(slug, sizeof(slug), "s%02d%s", i, "0123456789abcdefghijklmnopqrstuvwxyz");  // 39 chars
    CHECK_INT(strlen(slug), 39);
    if (setMark(0, slug, ORIENT_PORTRAIT)) {
      added++;
    } else {
      break;
    }
  }
  // m:alpha (10 bytes) was already stored, so 69 long marks join it: 70 in
  // all, 10 + 69 * 44 = 3046 bytes; the next one would pass 3072.
  CHECK_INT(added, 69);
  CHECK_INT(markCount, 70);
  CHECK(logHas("[DEMO] mark storage full - not saved"));
  CHECK(g_nvs.ns["pf_demo"]["marks"].size() <= MARK_BLOB_BUDGET);
  CHECK_INT(nvsBlob().size(), 10 + 69 * 44);
  // Clearing one makes room again.
  CHECK(setMark(0, "s00" "0123456789abcdefghijklmnopqrstuvwxyz", ORIENT_NONE));
  CHECK_INT(markCount, 69);
  CHECK(setMark(0, "s70" "0123456789abcdefghijklmnopqrstuvwxyz", ORIENT_PORTRAIT));
  CHECK_INT(markCount, 70);
  // Round-trip: reload from NVS restores every mark with its orientation.
  const std::string blobBefore = nvsBlob();
  free(markTable);
  markTable = nullptr;
  markTableReady = false;
  markCount = 0;
  PatternflowDemo::setup();
  CHECK_INT(markCount, 70);
  CHECK_STR(nvsBlob(), blobBefore);
  CHECK_INT(orientOfKey(0, "s70" "0123456789abcdefghijklmnopqrstuvwxyz"), ORIENT_PORTRAIT);
}

// ════════════════════════════════════════════════════════════
// 3. Gestures, modes, switching, refusing, leaving
// ════════════════════════════════════════════════════════════
static void test_gestures_modes() {
  g_test = "gestures/modes";
  resetWorld();
  PatternflowDemo::setup();
  CHECK(setMark(0, "alpha", ORIENT_LANDSCAPE));   // index ALPHA (3)
  CHECK(setMark(0, "beta", ORIENT_PORTRAIT));     // index BETA (4)
  g_t = 100;
  frameAt(100);
  CHECK_INT(mode, MODE_OFF);
  CHECK(!PFFeatureDemo::descriptor.claimsPattern());
  CHECK(!PFFeatureDemo::descriptor.isRuntimeEnabled());

  // No eligible pattern for portrait -> refused, nothing changes.
  // (First check with the marks in place but on an unmatching current.)
  // canTrack gating: a chrome overlay, a stopped pattern, or sleep means the
  // gesture is not read.
  frameAt(g_t + 16, false, false);
  CHECK(!canTrack);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_OFF);
  frameAt(g_t + 16, true, true);
  CHECK(!canTrack);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_OFF);
  frameAt(g_t + 16, true, false);
  CHECK(canTrack);
  PFFeatureDemo::descriptor.onSleep(true);
  frameAt(g_t + 16, true, false);
  CHECK(!canTrack);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_OFF);
  PFFeatureDemo::descriptor.onSleep(false);
  frameAt(g_t + 16, true, false);
  CHECK(canTrack);

  // K1->K2->K3->K4 from Origin (unmarked) enters portrait and asks for the
  // first eligible pattern at once: Beta.
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_PORTRAIT);
  CHECK_INT(seqStep, 0);
  CHECK_INT(seqDir, 0);
  CHECK_STR(PatternflowDemo::noticeMessage(), "DEMO PORTRAIT");
  CHECK_INT(targetIdx, BETA);
  CHECK(requestPending);
  CHECK(PFFeatureDemo::descriptor.claimsPattern());
  CHECK(PFFeatureDemo::descriptor.isRuntimeEnabled());
  CHECK(logHas("[DEMO] mode ON - portrait patterns only, 60 s each"));
  int want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, BETA);
  CHECK(!requestPending);
  CHECK(!PFFeatureDemo::descriptor.takePattern(&want));   // one shot
  CHECK(logHas("[DEMO] switching to Beta"));
  goTo(BETA);
  CHECK_INT(targetIdx, -1);
  CHECK_INT(dwellIdx, BETA);
  CHECK_INT(dwellMs, 0);

  // Dwell: nothing happens before 60 s; at 60 s the carousel advances. With
  // a single eligible pattern it simply stays on Beta and starts over.
  advance(59000);
  CHECK_INT(targetIdx, -1);
  CHECK(!requestPending);
  CHECK_INT(dwellMs, 59000);
  advance(1000);
  CHECK_INT(dwellMs, 0);
  CHECK_INT(targetIdx, -1);
  CHECK(!requestPending);
  CHECK_INT(mode, MODE_PORTRAIT);
  CHECK_INT(g_cur, BETA);
  advance(59000);
  CHECK_INT(targetIdx, -1);
  advance(1000);
  CHECK_INT(targetIdx, -1);
  CHECK_INT(mode, MODE_PORTRAIT);

  // K4->K3->K2->K1 while in portrait switches straight to landscape and asks
  // for Alpha (the only landscape mark, current Beta does not match).
  pressSequence({3, 2, 1, 0});
  CHECK_INT(mode, MODE_LANDSCAPE);
  CHECK_STR(PatternflowDemo::noticeMessage(), "DEMO LANDSCAPE");
  CHECK_INT(targetIdx, ALPHA);
  CHECK(requestPending);
  CHECK(logHas("[DEMO] mode ON - landscape patterns only, 60 s each"));
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, ALPHA);
  goTo(ALPHA);
  CHECK_INT(targetIdx, -1);
  CHECK_INT(dwellIdx, ALPHA);
  CHECK_INT(dwellMs, 0);

  // Wiring through the descriptor's loop hook (not tick() directly) already
  // proved above. Now exit with the same landscape sequence: stays on Alpha.
  pressSequence({3, 2, 1, 0});
  CHECK_INT(mode, MODE_OFF);
  CHECK_STR(PatternflowDemo::noticeMessage(), "DEMO OFF");
  CHECK_INT(targetIdx, -1);
  CHECK(!requestPending);
  CHECK(!PFFeatureDemo::descriptor.claimsPattern());
  CHECK(!PFFeatureDemo::descriptor.isRuntimeEnabled());
  CHECK_INT(g_cur, ALPHA);
  CHECK(logHas("[DEMO] mode OFF - staying on Alpha"));
  frameAt(g_t + 16);
  CHECK_INT(dwellMs, 0);
  advance(90000);   // off: the minute never elapses into a switch
  CHECK_INT(mode, MODE_OFF);
  CHECK_INT(targetIdx, -1);

  // Entering landscape from Alpha... Alpha is already marked landscape, so
  // no switch is requested: it stays and gets a fresh minute.
  frameAt(g_t + 16);
  pressSequence({3, 2, 1, 0});
  CHECK_INT(mode, MODE_LANDSCAPE);
  CHECK_INT(targetIdx, -1);
  CHECK(!requestPending);
  CHECK_INT(g_cur, ALPHA);
  CHECK_STR(PatternflowDemo::noticeMessage(), "DEMO LANDSCAPE");

  // While in landscape (current Alpha), the portrait sequence switches to
  // portrait: current does not match, so first eligible Beta is requested.
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_PORTRAIT);
  CHECK_INT(targetIdx, BETA);
  CHECK(requestPending);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, BETA);
  goTo(BETA);
  CHECK_INT(targetIdx, -1);
  CHECK_INT(dwellIdx, BETA);

  // Same sequence leaves portrait, staying on Beta.
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_OFF);
  CHECK_INT(g_cur, BETA);

  // Entering portrait when the current pattern already matches: stays, no
  // request, fresh minute.
  frameAt(g_t + 16);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_PORTRAIT);
  CHECK_INT(targetIdx, -1);
  CHECK(!requestPending);
  CHECK_INT(g_cur, BETA);
  CHECK_INT(dwellIdx, -1);   // reset; the next tick re-anchors it on Beta
  lastTickMs = g_t;          // the loop kept ticking through the taps
  frameAt(g_t + 16);
  CHECK_INT(dwellIdx, BETA);
  CHECK_INT(dwellMs, 16);

  // Editing marks while a mode runs re-checks the mode on the loop. Marking
  // Gamma landscape leaves Beta as the only portrait pattern, so portrait
  // keeps running on Beta.
  CHECK(setMark(0, "gamma", ORIENT_LANDSCAPE));
  marksEdited();
  CHECK_INT(mode, MODE_PORTRAIT);
  CHECK_INT(targetIdx, -1);
  CHECK_INT(g_cur, BETA);

  // Marking Beta landscape too leaves nothing marked portrait: the mode ends
  // on the loop and the panel stays on Beta.
  CHECK(setMark(0, "beta", ORIENT_LANDSCAPE));
  marksEdited();
  CHECK_INT(mode, MODE_OFF);
  CHECK_STR(PatternflowDemo::noticeMessage(), "DEMO OFF");
  CHECK(logHas("[DEMO] no portrait-marked patterns left - mode OFF"));
  CHECK_INT(g_cur, BETA);

  // The landscape sequence from Beta: Beta is marked landscape, so it stays
  // and gets a fresh minute, no switch requested.
  frameAt(g_t + 16);
  pressSequence({3, 2, 1, 0});
  CHECK_INT(mode, MODE_LANDSCAPE);
  CHECK_INT(targetIdx, -1);
  CHECK_INT(g_cur, BETA);
  // Clearing Beta's mark while landscape runs leaves the current pattern
  // outside the mode: the carousel pulls back to the first eligible, Alpha.
  CHECK(setMark(0, "beta", ORIENT_NONE));
  marksEdited();
  CHECK_INT(mode, MODE_LANDSCAPE);
  CHECK_INT(targetIdx, ALPHA);
  CHECK(requestPending);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, ALPHA);
  goTo(ALPHA);
  CHECK_INT(targetIdx, -1);

  // Portrait has nothing marked now: the sequence is refused and the panel
  // stays in landscape on Alpha, with no pending switch.
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_LANDSCAPE);
  CHECK_INT(targetIdx, -1);
  CHECK(!requestPending);
  CHECK_INT(g_cur, ALPHA);
  CHECK_STR(PatternflowDemo::noticeMessage(), "NO PORTRAIT");
  CHECK(logHas("[DEMO] portrait mode refused - no pattern is marked portrait"));
  // Landscape is still healthy after the refusal: 60 s advances to Gamma.
  frameAt(g_t + 16);
  advance(60000);
  CHECK_INT(targetIdx, GAMMA);
  CHECK(requestPending);
  CHECK_INT(mode, MODE_LANDSCAPE);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, GAMMA);
  goTo(GAMMA);
  // Gamma (last) wraps round to Alpha.
  advance(60000);
  CHECK_INT(targetIdx, ALPHA);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, ALPHA);
  goTo(ALPHA);
  CHECK_INT(dwellIdx, ALPHA);

  // Refusal with an empty world: no portrait mark at all, from OFF, stays OFF.
  pressSequence({3, 2, 1, 0});   // exit landscape, stays on Alpha
  CHECK_INT(mode, MODE_OFF);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_OFF);
  CHECK_INT(targetIdx, -1);
  CHECK(!requestPending);
  CHECK_INT(g_cur, ALPHA);
}

// ════════════════════════════════════════════════════════════
// 4. Gesture parser edge cases
// ════════════════════════════════════════════════════════════
static void test_gesture_edge_cases() {
  g_test = "gestures/edges";
  resetWorld();
  PatternflowDemo::setup();
  CHECK(setMark(0, "alpha", ORIENT_LANDSCAPE));
  CHECK(setMark(0, "beta", ORIENT_PORTRAIT));
  g_t = 100;
  frameAt(100);
  goTo(ORIGIN);
  CHECK_INT(mode, MODE_OFF);

  // Starting with K2, K3 or K4 alone... K4 starts the landscape sequence.
  pressSequence({1, 2, 1, 0, 1, 2, 3});
  CHECK_INT(mode, MODE_PORTRAIT);
  // leave again
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_OFF);
  goTo(ORIGIN);
  frameAt(g_t + 16);

  // K1, K2 then K4: K4 is not the expected third tap, but it is the start of
  // the landscape sequence, so the landscape sequence begins with it.
  pressSequence({0, 1, 3, 2, 1, 0});
  CHECK_INT(mode, MODE_LANDSCAPE);
  pressSequence({3, 2, 1, 0});
  CHECK_INT(mode, MODE_OFF);
  goTo(ORIGIN);
  frameAt(g_t + 16);

  // K4, K3 then K1: restarts as the portrait sequence's first tap.
  pressSequence({3, 2, 0, 1, 2, 3});
  CHECK_INT(mode, MODE_PORTRAIT);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_OFF);
  goTo(ORIGIN);
  frameAt(g_t + 16);

  // A doubled first key restarts: K1, K1, K2, K3, K4 still enters portrait.
  pressSequence({0, 0, 1, 2, 3});
  CHECK_INT(mode, MODE_PORTRAIT);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_OFF);
  goTo(ORIGIN);
  frameAt(g_t + 16);

  // A tap that is not the expected one and cannot start a sequence (K2/K3
  // mid-sequence) clears the progress.
  pressSequence({0, 1, 1, 0, 2, 3});
  // K1(step1) K2(step2) K1(not expected -> restart step1) K2(step2)
  // K3? no: sequence is K1 K2 K1 K2 K3 -> steps 1,2,1,2,3 = three taps, not four.
  CHECK_INT(mode, MODE_OFF);
  pressSequence({0, 1, 3, 1, 2, 3});
  // K1(1) K2(2) K4(not expected, starts landscape: dir2 step1)
  // K2? expected for dir2 step1 is K3 -> K2 is wrong, cannot start -> reset
  // K3 reset, K4 starts landscape step1: not a completed sequence.
  CHECK_INT(mode, MODE_OFF);
  pressSequence({2, 3, 1, 2, 0});
  // K3 reset, K4 starts landscape step1, K2? expected K3 -> wrong, reset...
  CHECK_INT(mode, MODE_OFF);
  goTo(ORIGIN);
  frameAt(g_t + 16);

  // Timeout: gap > 1500 ms between taps drops the sequence.
  tap(0, 60, 1600);
  tap(1);
  tap(2);
  tap(3);
  CHECK_INT(mode, MODE_OFF);
  // The exact boundary is allowed: press-to-press gap of 1500 ms (hold 60 +
  // gap 1440) is not "more than" the timeout.
  g_t += 5000;
  frameAt(g_t);
  tap(0, 60, 1440);
  tap(1, 60, 1440);
  tap(2, 60, 1440);
  tap(3);
  CHECK_INT(mode, MODE_PORTRAIT);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_OFF);
  g_t += 5000;
  frameAt(g_t);
  // One millisecond past it fails.
  tap(0, 60, 1441);
  tap(1, 60, 1441);
  tap(2, 60, 1441);
  tap(3);
  CHECK_INT(mode, MODE_OFF);

  // Long hold on the last key: release after more than 800 ms is not a tap.
  g_t += 5000;
  frameAt(g_t);
  tap(0);
  tap(1);
  tap(2);
  tap(3, 900);
  CHECK_INT(mode, MODE_OFF);
  // A long hold that never releases as a tap: the sequence is dropped while
  // K4 is still down, so releasing later does nothing, even quickly.
  tap(0);
  tap(1);
  tap(2);
  pressBtn(3, g_t);
  {
    // 810 ms later, K4 still held: tick a frame of input to let it drop.
    g_t += 810;
    g_millis = g_t;
    InputFrame in{};
    in.now = g_t;
    in.btnHeld[3] = true;
    PFFeatureDemo::descriptor.fillInput(in);
  }
  releaseBtn(3, g_t + 10);
  CHECK_INT(mode, MODE_OFF);
  CHECK_INT(seqStep, 0);
  // Exactly 800 ms is still a short tap.
  g_t += 2000;
  tap(0);
  tap(1);
  tap(2);
  tap(3, 800);
  CHECK_INT(mode, MODE_PORTRAIT);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_OFF);

  // Holding K1 past 800 ms (as a long press would be) mid-sequence drops it;
  // the following taps cannot continue it.
  g_t += 5000;
  frameAt(g_t);
  tap(0);
  pressBtn(1, g_t);
  {
    // K2 pressed while K1 is still held 810 ms after K1 went down: not a
    // clean series of taps.
    g_t += 10;
    g_millis = g_t;
    InputFrame in{};
    in.now = g_t;
    in.btnPressed[1] = true;
    in.btnHeld[0] = true;
    in.btnHeld[1] = true;
    PFFeatureDemo::descriptor.fillInput(in);
  }
  releaseBtn(0, g_t + 10);
  releaseBtn(1, g_t + 20);
  tap(2);
  tap(3);
  CHECK_INT(mode, MODE_OFF);

  // Another key pressed while the last key is down cancels the sequence.
  g_t += 5000;
  frameAt(g_t);
  tap(0);
  tap(1);
  tap(2);
  pressBtn(3, g_t);
  {
    g_t += 50;
    g_millis = g_t;
    InputFrame in{};
    in.now = g_t;
    in.btnPressed[0] = true;
    in.btnHeld[0] = true;
    in.btnHeld[3] = true;
    PFFeatureDemo::descriptor.fillInput(in);
  }
  releaseBtn(0, g_t + 10);
  releaseBtn(3, g_t + 20);
  CHECK_INT(mode, MODE_OFF);
  CHECK_INT(seqStep, 0);

  // A gesture while a frame is not the running pattern is ignored and clears
  // any partial sequence.
  g_t += 5000;
  frameAt(g_t);
  pressSequence({0, 1});
  CHECK_INT(seqStep, 2);
  frameAt(g_t + 16, true, true);   // chrome takes the panel
  CHECK(!canTrack);
  pressSequence({2, 3});
  CHECK_INT(mode, MODE_OFF);
  CHECK_INT(seqStep, 0);
}

// ════════════════════════════════════════════════════════════
// 5. All-patterns mode: hidden skipped, wrap, sleep/chrome/console pauses,
//    runtime toggle contract, status fields
// ════════════════════════════════════════════════════════════
static void test_runtime_status_and_dwell() {
  g_test = "runtime/status";
  resetWorld();
  PatternflowDemo::setup();
  frameAt(100);
  goTo(ORIGIN);

  String st;
  PFFeatureDemo::descriptor.appendStatus(st);
  CHECK(jsonHas(st, "\"demoMode\":false"));
  CHECK(jsonHas(st, "\"demoSecondsLeft\":0"));
  CHECK(jsonHas(st, "\"demoOrientation\":\"off\""));
  CHECK(jsonHas(st, "\"demoMarks\":{\"portrait\":0,\"landscape\":0}"));

  // Runtime toggle on: the plain all-patterns carousel. Current stays.
  PFFeatureDemo::descriptor.setRuntimeEnabled(true);
  CHECK_INT(mode, MODE_ALL);
  CHECK_STR(PatternflowDemo::noticeMessage(), "DEMO ON");
  CHECK(logHas("[DEMO] mode ON - all visible patterns, 60 s each"));
  CHECK(PFFeatureDemo::descriptor.claimsPattern());
  CHECK(PFFeatureDemo::descriptor.isRuntimeEnabled());
  CHECK_INT(g_cur, ORIGIN);
  CHECK_INT(targetIdx, -1);
  frameAt(g_t + 16);
  CHECK_INT(dwellIdx, ORIGIN);

  st = String();
  PFFeatureDemo::descriptor.appendStatus(st);
  CHECK(jsonHas(st, "\"demoMode\":true"));
  CHECK(jsonHas(st, "\"demoSecondsLeft\":60"));
  CHECK(jsonHas(st, "\"demoOrientation\":\"all\""));

  // 30 s in: 30 s left; nothing switches early.
  advance(30000);
  st = String();
  PFFeatureDemo::descriptor.appendStatus(st);
  CHECK(jsonHas(st, "\"demoSecondsLeft\":30"));
  CHECK_INT(targetIdx, -1);
  CHECK(!requestPending);
  // 30 more: switching, hidden Black (1) is skipped -> Weather (2).
  advance(30000);
  CHECK_INT(targetIdx, WEATHER);
  CHECK(requestPending);
  st = String();
  PFFeatureDemo::descriptor.appendStatus(st);
  CHECK(jsonHas(st, "\"demoSecondsLeft\":60"));   // a pending switch reports a full minute
  int want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, WEATHER);
  CHECK(logHas("[DEMO] switching to Weather"));
  goTo(WEATHER);
  CHECK_INT(targetIdx, -1);

  // Weather -> Alpha -> Beta -> Gamma -> wraps to Origin.
  const int order[] = {ALPHA, BETA, GAMMA, ORIGIN};
  for (int expected : order) {
    advance(59000);
    CHECK_INT(targetIdx, -1);
    advance(1000);
    CHECK_INT(targetIdx, expected);
    want = -1;
    CHECK(PFFeatureDemo::descriptor.takePattern(&want));
    CHECK_INT(want, expected);
    goTo(expected);
    CHECK_INT(targetIdx, -1);
  }

  // Sleeping stands the clock still.
  advance(20000);
  PFFeatureDemo::descriptor.onSleep(true);
  frameAt(g_t + 1000);
  advance(120000);
  CHECK_INT(targetIdx, -1);
  st = String();
  PFFeatureDemo::descriptor.appendStatus(st);
  CHECK(jsonHas(st, "\"demoSecondsLeft\":40"));
  PFFeatureDemo::descriptor.onSleep(false);
  frameAt(g_t + 16);            // 20 016 ms on the clock
  advance(39983);
  CHECK_INT(targetIdx, -1);     // 59 999 ms
  advance(1);
  CHECK_INT(targetIdx, WEATHER);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, WEATHER);
  goTo(WEATHER);

  // Core chrome (info screen, knob map, brightness bar...) stands it still.
  advance(10000);
  g_chrome = true;
  frameAt(g_t + 1000);          // the sketch's own chrome takes the panel
  advance(90000);
  g_chrome = false;
  CHECK_INT(targetIdx, -1);
  CHECK_INT(dwellMs, 10000);
  frameAt(g_t + 1000);          // 11 000 ms: the clock resumes where it froze
  advance(48999);
  CHECK_INT(targetIdx, -1);     // 59 999 ms
  advance(1);
  CHECK_INT(targetIdx, ALPHA);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  goTo(ALPHA);

  // A console pause resets the minute and freezes it.
  advance(45000);
  PatternflowPatternsHttp::consolePaused = true;
  frameAt(g_t + 1000);
  CHECK_INT(dwellMs, 0);
  CHECK_INT(dwellIdx, -1);
  advance(120000);
  CHECK_INT(targetIdx, -1);
  PatternflowPatternsHttp::consolePaused = false;
  frameAt(g_t + 16);            // the first tick after the pause: ~one frame elapsed
  CHECK_INT(dwellIdx, ALPHA);
  CHECK_INT(dwellMs, 16);
  advance(59983);
  CHECK_INT(targetIdx, -1);
  advance(1);
  CHECK_INT(targetIdx, BETA);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, BETA);
  goTo(BETA);

  // Turning the runtime toggle on while an orientation mode runs leaves it
  // alone; turning it off leaves whichever mode is running.
  CHECK(setMark(0, "alpha", ORIENT_PORTRAIT));
  PFFeatureDemo::descriptor.setRuntimeEnabled(false);
  CHECK_INT(mode, MODE_OFF);
  frameAt(g_t + 16);
  goTo(ORIGIN);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_PORTRAIT);
  CHECK_INT(targetIdx, ALPHA);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  goTo(ALPHA);
  PFFeatureDemo::descriptor.setRuntimeEnabled(true);
  CHECK_INT(mode, MODE_PORTRAIT);   // already running: unchanged
  st = String();
  PFFeatureDemo::descriptor.appendStatus(st);
  CHECK(jsonHas(st, "\"demoOrientation\":\"portrait\""));
  CHECK(jsonHas(st, "\"demoDwellSeconds\":60"));
  CHECK(jsonHas(st, "\"demoMarks\":{\"portrait\":1,\"landscape\":0}"));
  PFFeatureDemo::descriptor.setRuntimeEnabled(false);
  CHECK_INT(mode, MODE_OFF);
  CHECK_INT(g_cur, ALPHA);

  // A gesture during the all-patterns carousel: portrait has no marks now

  // A gesture during the all-patterns carousel: portrait has no marks now
  // (Alpha was marked portrait above, so clear it first) -> refused, the
  // carousel keeps running untouched.
  CHECK(setMark(0, "alpha", ORIENT_NONE));
  PFFeatureDemo::descriptor.setRuntimeEnabled(true);
  CHECK_INT(mode, MODE_ALL);
  frameAt(g_t + 16);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_ALL);
  CHECK_STR(PatternflowDemo::noticeMessage(), "NO PORTRAIT");
  CHECK_INT(targetIdx, -1);
  PFFeatureDemo::descriptor.setRuntimeEnabled(false);
  CHECK_INT(mode, MODE_OFF);
}

// ════════════════════════════════════════════════════════════
// 6. Failure handling: refused switch, load timeout, stuck pattern,
//    takeover, mark edits and storage changes while running
// ════════════════════════════════════════════════════════════
static void test_failures_and_changes() {
  g_test = "failures/changes";
  resetWorld();
  PatternflowDemo::setup();
  CHECK(setMark(0, "alpha", ORIENT_LANDSCAPE));
  CHECK(setMark(0, "beta", ORIENT_PORTRAIT));
  CHECK(setMark(0, "gamma", ORIENT_PORTRAIT));
  frameAt(100);
  goTo(ORIGIN);

  // Enter portrait from Origin: first eligible = Beta.
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_PORTRAIT);
  CHECK_INT(targetIdx, BETA);
  int want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, BETA);

  // The module fails to load: current becomes Beta, nothing active, no load
  // in flight. Within the grace window nothing happens; past it, skip ahead.
  g_cur = BETA;
  g_active = -1;
  frameAt(g_t + 100);
  CHECK_INT(targetIdx, BETA);
  advance(400, 400);
  CHECK_INT(targetIdx, BETA);
  advance(1, 1);
  CHECK(logHas("[DEMO] idx 4 did not start, skipping"));
  CHECK_INT(targetIdx, GAMMA);
  CHECK(requestPending);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, GAMMA);
  goTo(GAMMA);
  CHECK_INT(targetIdx, -1);
  CHECK_INT(dwellIdx, GAMMA);

  // A minute on Gamma: wraps to Beta. That load hangs: in flight past 15 s is
  // skipped back to Gamma.
  advance(60000);
  CHECK_INT(targetIdx, BETA);
  CHECK(requestPending);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, BETA);
  g_cur = BETA;
  loadInFlight = true;
  loadTargetIdx = BETA;
  frameAt(g_t + 100);
  advance(14900, 100);          // exactly 15 000 ms since the request was served
  CHECK_INT(targetIdx, BETA);
  CHECK(loadInFlight);
  CHECK(!logHas("[DEMO] idx 4 did not load in time, skipping"));
  advance(1, 1);
  CHECK(logHas("[DEMO] idx 4 did not load in time, skipping"));
  CHECK_INT(targetIdx, GAMMA);
  CHECK(requestPending);
  loadInFlight = false;
  loadTargetIdx = -1;
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, GAMMA);
  goTo(GAMMA);
  CHECK_INT(targetIdx, -1);
  CHECK_INT(dwellIdx, GAMMA);

  // A current pattern that is not running (paused card, failed fallback)
  // with nothing in flight and no request: skipped after 1 s.
  g_active = -1;
  frameAt(g_t + 16);
  CHECK(stuckTiming);
  advance(900, 100);
  CHECK(stuckTiming);
  CHECK(logHas("[DEMO] Gamma is not running, skipping") == false);
  advance(100, 100);
  CHECK(logHas("[DEMO] Gamma is not running, skipping"));
  CHECK(!stuckTiming);
  CHECK_INT(targetIdx, BETA);
  CHECK(requestPending);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, BETA);
  goTo(BETA);
  CHECK_INT(targetIdx, -1);
  CHECK_INT(dwellIdx, BETA);

  // Something else took the panel while portrait runs: a knob turn to the
  // unmarked Origin. The demo pulls it back to the first eligible pattern.
  advance(10000);
  goTo(ORIGIN);
  CHECK_INT(targetIdx, BETA);
  CHECK(requestPending);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, BETA);
  goTo(BETA);
  CHECK_INT(targetIdx, -1);

  // Editing marks while running: Gamma loses its portrait mark through the
  // API edit path. On Gamma (or Beta) the carousel re-checks: Beta keeps its
  // mark, so nothing changes now...
  CHECK(setMark(0, "gamma", ORIENT_NONE));
  marksEdited();
  CHECK_INT(mode, MODE_PORTRAIT);
  CHECK_INT(targetIdx, -1);
  CHECK_INT(g_cur, BETA);
  // ...now move to Gamma via landscape? Instead mark Beta landscape: Beta no
  // longer portrait, so the current pattern drops out -> first eligible
  // portrait... there is none left -> mode OFF, staying on Beta.
  CHECK(setMark(0, "beta", ORIENT_LANDSCAPE));
  marksEdited();
  CHECK_INT(mode, MODE_OFF);
  CHECK_STR(PatternflowDemo::noticeMessage(), "DEMO OFF");
  CHECK(logHas("[DEMO] no portrait-marked patterns left - mode OFF"));
  CHECK_INT(g_cur, BETA);
  CHECK(!PFFeatureDemo::descriptor.claimsPattern());

  // Only landscape marks remain (Alpha, Beta). Enter landscape from Beta:
  // current matches; make Gamma (unmarked) the current -> pulls back to Alpha.
  frameAt(g_t + 16);
  pressSequence({3, 2, 1, 0});
  CHECK_INT(mode, MODE_LANDSCAPE);
  CHECK_INT(targetIdx, -1);
  CHECK_INT(g_cur, BETA);
  frameAt(g_t + 16);
  goTo(GAMMA);
  CHECK_INT(targetIdx, ALPHA);
  CHECK(requestPending);
  CHECK_INT(firstEligible(MODE_LANDSCAPE), ALPHA);
  CHECK_INT(nextEligible(ALPHA, MODE_LANDSCAPE), BETA);
  CHECK_INT(nextEligible(BETA, MODE_LANDSCAPE), ALPHA);
  CHECK_INT(countEligible(MODE_LANDSCAPE), 2);
  CHECK_INT(countEligible(MODE_ALL), 5);   // visible patterns only (Black hidden)

  // The pattern list is rebuilt while a switch is pending (count changed):
  // the pending target is dropped and the carousel re-normalises.
  buildBaseList(4);   // Origin, Black, Weather, Alpha (Beta and Gamma gone)
  frameAt(g_t + 16);
  CHECK_INT(NUM_PATTERNS, 4);
  CHECK(storageGenPrimed);
  CHECK_INT(targetIdx, ALPHA);
  CHECK(requestPending);
  // An upload lands (generation bumps, nothing deleted): still Alpha, still
  // pending and served exactly once.
  FFat.files.insert("/patterns/zeta.pfm");
  PFModuleLoader::noteStorageWrite();
  frameAt(g_t + 16);
  CHECK_INT(targetIdx, ALPHA);
  CHECK(requestPending);
  want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, ALPHA);
  goTo(ALPHA);
  CHECK_INT(targetIdx, -1);
  CHECK_INT(mode, MODE_LANDSCAPE);

  // takePattern never hands out a pattern the mode does not allow, and
  // refuses when the demo is off.
  requestPending = true;
  targetIdx = ORIGIN;   // unmarked Origin in landscape mode
  want = -1;
  CHECK(!PFFeatureDemo::descriptor.takePattern(&want));
  CHECK(!requestPending);
  CHECK_INT(mode, MODE_LANDSCAPE);
  PFFeatureDemo::descriptor.setRuntimeEnabled(false);
  requestPending = true;
  targetIdx = ALPHA;
  CHECK(!PFFeatureDemo::descriptor.takePattern(&want));
  CHECK(!requestPending);
}

// ════════════════════════════════════════════════════════════
// 7. HTTP layer: routes, /api/demo JSON, marks, modes, clear, page
// ════════════════════════════════════════════════════════════
static void post(const char* uri, std::map<std::string, std::string> args) {
  clearReply();
  for (auto& kv : args) srv().args[kv.first] = kv.second;
  CHECK(srv().dispatch(uri, HTTP_POST));
}
static void get(const char* uri, std::map<std::string, std::string> args = {}) {
  clearReply();
  for (auto& kv : args) srv().args[kv.first] = kv.second;
  CHECK(srv().dispatch(uri, HTTP_GET));
}

static void test_http_api() {
  g_test = "http";
  resetWorld();
  PatternflowDemo::setup();
  frameAt(100);
  goTo(ORIGIN);

  // Route registration is gated on the Wi-Fi link edge and is idempotent.
  PatternflowWifi::link = false;
  PatternflowDemoHttp::begin();
  CHECK(!PatternflowDemoHttp::initialized);
  CHECK_INT(srv().routes.size(), 0);
  PatternflowWifi::link = true;
  PatternflowDemoHttp::begin();
  CHECK(PatternflowDemoHttp::initialized);
  CHECK_INT(srv().routes.size(), 6);
  CHECK(logHas("[DEMO] /demo ready"));
  PatternflowDemoHttp::begin();
  CHECK_INT(srv().routes.size(), 6);

  // GET /api/demo: fresh state.
  get("/api/demo");
  CHECK_INT(srv().lastCode, 200);
  CHECK_STR(srv().lastType, "application/json");
  CHECK_INT(PatternflowPatternsHttp::apiCalls, 1);
  CHECK_STR(srv().lastBody,
            "{\"ok\":true,\"mode\":\"off\",\"on\":false,\"secondsLeft\":0,\"dwellSeconds\":60,"
            "\"currentIndex\":0,"
            "\"current\":\"Origin\",\"mounted\":true,\"counts\":{\"portrait\":0,\"landscape\":0},"
            "\"pruned\":0,\"marks\":{}}");

  // Marks through the API, persisted in NVS.
  post("/api/demo/mark", {{"key", "m:alpha"}, {"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK(jsonHas(srv().lastBody, "\"ok\":true"));
  CHECK(jsonHas(srv().lastBody, "\"marks\":{\"m:alpha\":\"portrait\"}"));
  CHECK(jsonHas(srv().lastBody, "\"counts\":{\"portrait\":1,\"landscape\":0}"));
  CHECK_STR(nvsBlob(), "m:alpha=p\n");
  CHECK(logHas("[DEMO] mark portrait for module:alpha"));

  post("/api/demo/mark", {{"key", "p:origin"}, {"orient", "landscape"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK(jsonHas(srv().lastBody, "\"marks\":{\"m:alpha\":\"portrait\",\"p:origin\":\"landscape\"}"));
  CHECK(jsonHas(srv().lastBody, "\"counts\":{\"portrait\":1,\"landscape\":1}"));
  CHECK_STR(nvsBlob(), "m:alpha=p\np:origin=l\n");
  CHECK_INT(PatternflowPatternsHttp::apiCalls, 3);

  // Re-marking the same value is a no-op that still answers 200.
  post("/api/demo/mark", {{"key", "m:alpha"}, {"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK_STR(nvsBlob(), "m:alpha=p\np:origin=l\n");

  // Changing a mark.
  post("/api/demo/mark", {{"key", "m:alpha"}, {"orient", "landscape"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK(jsonHas(srv().lastBody, "\"counts\":{\"portrait\":0,\"landscape\":2}"));
  CHECK_STR(nvsBlob(), "m:alpha=l\np:origin=l\n");

  // Clearing a mark; clearing one that was never set is harmless.
  post("/api/demo/mark", {{"key", "m:alpha"}, {"orient", "none"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK(jsonHas(srv().lastBody, "\"marks\":{\"p:origin\":\"landscape\"}"));
  CHECK_STR(nvsBlob(), "p:origin=l\n");
  post("/api/demo/mark", {{"key", "p:weather"}, {"orient", "none"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK(jsonHas(srv().lastBody, "\"ok\":true"));
  post("/api/demo/mark", {{"key", "m:alpha"}});   // missing orient = none
  CHECK_INT(srv().lastCode, 200);

  // Bad keys and orientations are refused without touching anything.
  const std::string blobBefore = nvsBlob();
  post("/api/demo/mark", {{"key", "x:alpha"}, {"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 400);
  CHECK(jsonHas(srv().lastBody, "\"ok\":false"));
  CHECK(jsonHas(srv().lastBody, "\"error\":\"bad key or orientation\""));
  CHECK(jsonHas(srv().lastBody, "\"mode\":\"off\""));
  post("/api/demo/mark", {{"key", "m:bad slug"}, {"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 400);
  post("/api/demo/mark", {{"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 400);
  post("/api/demo/mark", {{"key", "m:"}, {"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 400);
  post("/api/demo/mark", {{"key", "m:alpha"}, {"orient", "sideways"}});
  CHECK_INT(srv().lastCode, 400);
  post("/api/demo/mark", {{"key", "m:s012345678901234567890123456789012345678"}, {"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 400);
  CHECK_STR(nvsBlob(), blobBefore);

  // Marking a pattern that is not on the device.
  post("/api/demo/mark", {{"key", "m:nofile"}, {"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 404);
  CHECK(jsonHas(srv().lastBody, "\"error\":\"no such pattern\""));
  post("/api/demo/mark", {{"key", "p:nosuch"}, {"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 404);
  moduleStorageMounted = false;
  post("/api/demo/mark", {{"key", "m:alpha"}, {"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 409);
  CHECK(jsonHas(srv().lastBody, "\"error\":\"module storage not mounted\""));
  moduleStorageMounted = true;
  // A hidden preset is still a real entry and can be marked (it simply never
  // plays while hidden).
  post("/api/demo/mark", {{"key", "p:black"}, {"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 200);
  post("/api/demo/mark", {{"key", "p:black"}, {"orient", "none"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK_STR(nvsBlob(), blobBefore);

  // NVS write failure: 500, state rolled back.
  g_nvs.failWrites = true;
  post("/api/demo/mark", {{"key", "m:beta"}, {"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 500);
  CHECK(jsonHas(srv().lastBody, "\"ok\":false"));
  CHECK(jsonHas(srv().lastBody, "\"error\":\"could not save the mark\""));
  CHECK(!jsonHas(srv().lastBody, "m:beta"));
  g_nvs.failWrites = false;
  CHECK_STR(nvsBlob(), blobBefore);

  // Loop stalled: 503 from the core helper, no reply sent by the feature.
  PFLoopSync::stalled = true;
  get("/api/demo");
  CHECK_INT(PatternflowHttp::stalled, 1);
  CHECK_INT(srv().sends, 0);
  post("/api/demo/mark", {{"key", "m:beta"}, {"orient", "portrait"}});
  CHECK_INT(PatternflowHttp::stalled, 2);
  PFLoopSync::stalled = false;

  // Mode endpoint. Currently marked: p:origin = landscape only.
  post("/api/demo/mode", {{"mode", "portrait"}});
  CHECK_INT(srv().lastCode, 409);
  CHECK(jsonHas(srv().lastBody, "\"ok\":false"));
  CHECK(jsonHas(srv().lastBody, "\"error\":\"no patterns marked portrait\""));
  CHECK(jsonHas(srv().lastBody, "\"mode\":\"off\""));
  CHECK_INT(mode, MODE_OFF);

  post("/api/demo/mode", {{"mode", "landscape"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK(jsonHas(srv().lastBody, "\"ok\":true"));
  CHECK(jsonHas(srv().lastBody, "\"mode\":\"landscape\""));
  CHECK(jsonHas(srv().lastBody, "\"on\":true"));
  CHECK(jsonHas(srv().lastBody, "\"secondsLeft\":60"));
  CHECK(jsonHas(srv().lastBody, "\"marks\":{\"p:origin\":\"landscape\"}"));
  CHECK_INT(mode, MODE_LANDSCAPE);
  CHECK(PFFeatureDemo::descriptor.claimsPattern());
  frameAt(g_t + 16);
  get("/api/demo");
  CHECK(jsonHas(srv().lastBody, "\"current\":\"Origin\""));
  CHECK(jsonHas(srv().lastBody, "\"secondsLeft\":60"));

  // Refused while in another mode: stays in landscape.
  post("/api/demo/mode", {{"mode", "portrait"}});
  CHECK_INT(srv().lastCode, 409);
  CHECK(jsonHas(srv().lastBody, "\"mode\":\"landscape\""));
  CHECK_INT(mode, MODE_LANDSCAPE);

  post("/api/demo/mode", {{"mode", "all"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK(jsonHas(srv().lastBody, "\"mode\":\"all\""));
  CHECK_INT(mode, MODE_ALL);
  post("/api/demo/mode", {{"mode", "on"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK_INT(mode, MODE_ALL);
  post("/api/demo/mode", {{"mode", "off"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK(jsonHas(srv().lastBody, "\"mode\":\"off\",\"on\":false"));
  CHECK_INT(mode, MODE_OFF);
  post("/api/demo/mode", {{"mode", "sideways"}});
  CHECK_INT(srv().lastCode, 400);
  CHECK(jsonHas(srv().lastBody, "\"error\":\"unknown mode\""));
  post("/api/demo/mode", {});
  CHECK_INT(srv().lastCode, 400);
  CHECK_INT(mode, MODE_OFF);

  // Marking the last portrait pattern through the API while in portrait,
  // then clearing it: the mode drops to off on the loop and the reply says so.
  post("/api/demo/mark", {{"key", "m:gamma"}, {"orient", "portrait"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK_INT(mode, MODE_OFF);
  post("/api/demo/mode", {{"mode", "portrait"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK_INT(mode, MODE_PORTRAIT);
  int want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, GAMMA);
  goTo(GAMMA);
  // Clearing Gamma's portrait mark while it is the only one: mode -> off.
  post("/api/demo/mark", {{"key", "m:gamma"}, {"orient", "none"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK(jsonHas(srv().lastBody, "\"mode\":\"off\""));
  CHECK_INT(mode, MODE_OFF);
  CHECK_INT(g_cur, GAMMA);

  // Clear all: removes the marks and the NVS key.
  post("/api/demo/mark", {{"key", "m:alpha"}, {"orient", "portrait"}});
  post("/api/demo/mark", {{"key", "p:weather"}, {"orient", "landscape"}});
  CHECK(nvsHasMarksKey());
  post("/api/demo/clear", {});
  CHECK_INT(srv().lastCode, 200);
  CHECK(jsonHas(srv().lastBody, "\"marks\":{}"));
  CHECK(jsonHas(srv().lastBody, "\"counts\":{\"portrait\":0,\"landscape\":0}"));
  CHECK_INT(markCount, 0);
  CHECK(!nvsHasMarksKey());
  CHECK(logHas("[DEMO] cleared 3 mark(s)"));   // p:origin, m:alpha, p:weather
  post("/api/demo/clear", {});   // nothing to clear: still ok
  CHECK_INT(srv().lastCode, 200);
  // Clear with a failing NVS write leaves RAM and NVS as they were.
  post("/api/demo/mark", {{"key", "m:alpha"}, {"orient", "portrait"}});
  g_nvs.failWrites = true;
  post("/api/demo/clear", {});
  CHECK_INT(srv().lastCode, 500);
  CHECK(jsonHas(srv().lastBody, "\"error\":\"could not clear the marks\""));
  CHECK(jsonHas(srv().lastBody, "\"marks\":{\"m:alpha\":\"portrait\"}"));
  CHECK_INT(markCount, 1);
  g_nvs.failWrites = false;
  CHECK_STR(nvsBlob(), "m:alpha=p\n");

  // The page: console-pause handshake first, gzip twin otherwise.
  PatternflowPatternsHttp::pageOpenedReturnsTrue = true;
  get("/demo");
  CHECK_INT(PatternflowPatternsHttp::wakePages, 1);
  CHECK_INT(PFSend::gzCalls, 0);
  PatternflowPatternsHttp::pageOpenedReturnsTrue = false;
  get("/demo");
  CHECK_INT(PFSend::gzCalls, 1);
  CHECK(PFSend::lastGz == DEMO_INDEX_HTML_GZ);
  CHECK_INT(PFSend::lastLen, DEMO_INDEX_HTML_GZ_LEN);
  CHECK_STR(PFSend::lastContentType, "text/html");
  CHECK_INT(PFSend::lastGz[0], 0x1f);
  CHECK_INT(PFSend::lastGz[1], 0x8b);
  CHECK(DEMO_INDEX_HTML_GZ_LEN > 1000);
  CHECK_INT(strlen(DEMO_INDEX_HTML), sizeof(DEMO_INDEX_HTML) - 1);
  CHECK(strHas(DEMO_INDEX_HTML, "<script src=\"/pf-console.js?h="));
  CHECK(strHas(DEMO_INDEX_HTML, "<title>Patternflow - Demo</title>"));
  CHECK(!strHas(DEMO_INDEX_HTML, "<script src=\"/pf-console.js\"></script>"));

  // "current" is JSON-escaped when a name needs it.
  g_patternEntries[0].name = "Quote\"Slash\\Name";
  g_cur = ORIGIN;
  g_active = ORIGIN;
  frameAt(g_t + 16);
  get("/api/demo");
  CHECK(jsonHas(srv().lastBody, "\"current\":\"Quote\\\"Slash\\\\Name\""));
  buildBaseList(6);
  frameAt(g_t + 16);
}

// ════════════════════════════════════════════════════════════
// 8. Descriptor wiring
// ════════════════════════════════════════════════════════════
static void test_descriptor() {
  g_test = "descriptor";
  const PFFeature& d = PFFeatureDemo::descriptor;
  CHECK_STR(d.name, "demo");
  CHECK_STR(d.cap, "demo");
  CHECK(d.setup != nullptr);
  CHECK(d.onNetwork != nullptr);
  CHECK(d.loop != nullptr);
  CHECK(d.observeFrame == nullptr);
  CHECK(d.fillInput != nullptr);
  CHECK(d.onUserInput == nullptr);
  CHECK(d.claimsPattern != nullptr);
  CHECK(d.takePattern != nullptr);
  CHECK(d.onSleep != nullptr);
  CHECK(d.requestSleep == nullptr);
  CHECK_STR(d.shortName, "DEMO");
  CHECK(d.isRuntimeEnabled != nullptr);
  CHECK(d.setRuntimeEnabled != nullptr);
  CHECK(d.appendStatus != nullptr);
  CHECK(d.drawOverlay != nullptr);
  CHECK_STR(d.navPath, "/demo");
  CHECK_STR(d.navLabel, "Demo");
  CHECK(d.navDesc != nullptr && strlen(d.navDesc) > 20);
  CHECK(!strHas(d.navDesc, "\""));
  CHECK(!strHas(d.navDesc, "\\"));
  CHECK(d.composeFrame == nullptr);
  CHECK(d.handleSelectInput == nullptr);
  CHECK(d.drawSelect == nullptr);
  CHECK(d.decorateSelect == nullptr);
  CHECK(d.overlayActive != nullptr);
}

// ════════════════════════════════════════════════════════════
// 8b. Mode feedback notice: drawn by the feature's own overlay hook in the
//     core's pattern-name notice style (portrait, wrapped stock font, white
//     ink, no PatternflowBanner title card / coloured frame)
// ════════════════════════════════════════════════════════════
static void test_notice_overlay() {
  g_test = "notice/overlay";
  resetWorld();
  PatternflowDemo::setup();
  CHECK(setMark(0, "alpha", ORIENT_LANDSCAPE));
  CHECK(setMark(0, "beta", ORIENT_PORTRAIT));
  g_t = 100;
  frameAt(100);
  goTo(ORIGIN);

  const PFFeature& d = PFFeatureDemo::descriptor;
  PFFeatureFrame f{0.016f, nullptr, true, false, g_cur, 0};
  CHECK(!noticeActive());
  CHECK(!d.overlayActive(f));
  CHECK(!PatternflowBanner::active());

  // Entering portrait puts up "DEMO PORTRAIT" for 1500 ms on the real clock.
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_PORTRAIT);
  CHECK_STR(noticeMessage(), "DEMO PORTRAIT");
  CHECK(noticeActive());
  CHECK(d.overlayActive(f));
  CHECK_INT(PatternflowBanner::shows, 0);
  CHECK(!PatternflowBanner::active());

  PatternflowUiText::resetDrawLog();
  d.drawOverlay(f);
  // "DEMO" and "PORTRAIT" on two centered lines, the pair lower than the
  // middle of the 64x128 portrait panel: block middle 89 (= 64 + 128/5), line
  // middles 80 and 98 (one 9 px pitch either side), both still fully on panel.
  CHECK_INT(PatternflowUiText::drawnCalls, 2);
  CHECK_STR(PatternflowUiText::drawnLines[0].text, "DEMO");
  CHECK_STR(PatternflowUiText::drawnLines[1].text, "PORTRAIT");
  CHECK_INT(PatternflowUiText::drawnLines[0].yMiddle, 80);
  CHECK_INT(PatternflowUiText::drawnLines[1].yMiddle, 98);
  CHECK_INT(PatternflowUiText::drawnLines[0].color, 0xFFFF);   // white ink
  CHECK_INT(PatternflowUiText::drawnLines[1].color, 0xFFFF);
  CHECK_INT(PatternflowUiText::drawnLines[0].rotation, 1);     // upright portrait
  CHECK_INT(PatternflowUiText::drawnLines[1].rotation, 1);
  CHECK_INT(g_fakePanel.rotation, 0);                 // restored for the core

  // Still up one millisecond before the deadline; gone exactly at 1500 ms.
  // (The gesture's last release is what started the clock, before the tap's
  // trailing gap.)
  const uint32_t shownAt = noticeUntilMs - NOTICE_MS;
  g_millis = g_t = shownAt + 1499;
  CHECK(noticeActive());
  CHECK(d.overlayActive(f));
  g_millis = g_t = shownAt + 1500;
  CHECK(!noticeActive());
  CHECK(!d.overlayActive(f));
  PatternflowUiText::resetDrawLog();
  d.drawOverlay(f);
  CHECK_INT(PatternflowUiText::drawnCalls, 0);

  // Every other feedback string takes the same path, and the banner is
  // never touched.
  // DEMO OFF via the same gesture.
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_OFF);
  CHECK_STR(noticeMessage(), "DEMO OFF");
  CHECK(noticeActive());
  PatternflowUiText::resetDrawLog();
  d.drawOverlay(f);
  // Single-word notices stay on one line, centered below the panel middle.
  CHECK_INT(PatternflowUiText::drawnCalls, 1);
  CHECK_STR(PatternflowUiText::drawnName, "DEMO OFF");
  CHECK_INT(PatternflowUiText::drawnYMiddle, 89);

  // DEMO ON via the runtime toggle.
  d.setRuntimeEnabled(true);
  CHECK_INT(mode, MODE_ALL);
  CHECK_STR(noticeMessage(), "DEMO ON");
  CHECK(noticeActive());
  PatternflowUiText::resetDrawLog();
  d.drawOverlay(f);
  CHECK_INT(PatternflowUiText::drawnCalls, 1);
  CHECK_STR(PatternflowUiText::drawnName, "DEMO ON");
  CHECK_INT(PatternflowUiText::drawnYMiddle, 89);

  // Refusals: the new mode would have nothing to play.
  CHECK(setMark(0, "beta", ORIENT_NONE));
  CHECK(!setMode(MODE_PORTRAIT, g_millis));
  CHECK_INT(mode, MODE_ALL);
  CHECK_STR(noticeMessage(), "NO PORTRAIT");
  CHECK(noticeActive());
  CHECK(setMark(0, "alpha", ORIENT_NONE));
  CHECK(!setMode(MODE_LANDSCAPE, g_millis));
  CHECK_INT(mode, MODE_ALL);
  CHECK_STR(noticeMessage(), "NO LANDSCAPE");
  CHECK(noticeActive());

  // DEMO LANDSCAPE once Alpha is marked again.
  CHECK(setMark(0, "alpha", ORIENT_LANDSCAPE));
  CHECK(setMode(MODE_LANDSCAPE, g_millis));
  CHECK_INT(mode, MODE_LANDSCAPE);
  CHECK_STR(noticeMessage(), "DEMO LANDSCAPE");
  CHECK(noticeActive());
  PatternflowUiText::resetDrawLog();
  d.drawOverlay(f);
  CHECK_INT(PatternflowUiText::drawnCalls, 2);
  CHECK_STR(PatternflowUiText::drawnLines[0].text, "DEMO");
  CHECK_STR(PatternflowUiText::drawnLines[1].text, "LANDSCAPE");
  CHECK_INT(PatternflowUiText::drawnLines[0].yMiddle, 80);
  CHECK_INT(PatternflowUiText::drawnLines[1].yMiddle, 98);

  // The refusals break the same way: "NO" over the orientation.
  CHECK(setMark(0, "beta", ORIENT_PORTRAIT));
  PatternflowUiText::resetDrawLog();
  showNotice("NO PORTRAIT", g_millis);
  d.drawOverlay(f);
  CHECK_INT(PatternflowUiText::drawnCalls, 2);
  CHECK_STR(PatternflowUiText::drawnLines[0].text, "NO");
  CHECK_STR(PatternflowUiText::drawnLines[1].text, "PORTRAIT");
  CHECK_INT(PatternflowUiText::drawnLines[0].yMiddle, 80);
  CHECK_INT(PatternflowUiText::drawnLines[1].yMiddle, 98);
  PatternflowUiText::resetDrawLog();
  showNotice("NO LANDSCAPE", g_millis);
  d.drawOverlay(f);
  CHECK_INT(PatternflowUiText::drawnCalls, 2);
  CHECK_STR(PatternflowUiText::drawnLines[0].text, "NO");
  CHECK_STR(PatternflowUiText::drawnLines[1].text, "LANDSCAPE");

  // A 64x64 panel keeps the two-line layout, lower than the middle and on
  // panel: middle 44 (= 32 + 64/5), lines at 35 and 53.
  g_fakePanel.square = true;
  PatternflowUiText::resetDrawLog();
  showNotice("DEMO PORTRAIT", g_millis);
  d.drawOverlay(f);
  CHECK_INT(PatternflowUiText::drawnCalls, 2);
  CHECK_INT(PatternflowUiText::drawnLines[0].yMiddle, 35);
  CHECK_INT(PatternflowUiText::drawnLines[1].yMiddle, 53);
  CHECK_INT(g_fakePanel.rotation, 0);
  g_fakePanel.square = false;

  CHECK_INT(PatternflowBanner::shows, 0);
  CHECK(!PatternflowBanner::active());
}

// ════════════════════════════════════════════════════════════
// 9. Hidden patterns, slug folding, first-tick storage gating
// ════════════════════════════════════════════════════════════
static void test_hidden_folding_and_gating() {
  g_test = "hidden/folding";

  // A hidden pattern can be marked, but it is never played - in `all` or in
  // an orientation mode.
  resetWorld();
  PatternflowDemo::setup();
  CHECK(setMark(1, "black", ORIENT_PORTRAIT));     // p:black, the hidden entry
  CHECK_INT(orientOfIndex(BLACK), ORIENT_PORTRAIT);
  CHECK_INT(countEligible(MODE_PORTRAIT), 0);      // hidden: not eligible
  CHECK_INT(firstEligible(MODE_PORTRAIT), -1);
  CHECK_INT(countEligible(MODE_ALL), 5);           // 6 entries, Black hidden
  CHECK(!isEligible(BLACK, MODE_ALL));
  CHECK(setMark(0, "beta", ORIENT_PORTRAIT));
  CHECK_INT(countEligible(MODE_PORTRAIT), 1);
  CHECK_INT(firstEligible(MODE_PORTRAIT), BETA);   // the hidden mark is skipped
  CHECK_INT(nextEligible(BETA, MODE_PORTRAIT), -1);
  frameAt(100);
  goTo(ORIGIN);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_PORTRAIT);
  CHECK_INT(targetIdx, BETA);
  // A pending switch to the hidden pattern is never handed out.
  requestPending = true;
  targetIdx = BLACK;
  int want = -1;
  CHECK(!PFFeatureDemo::descriptor.takePattern(&want));
  CHECK(!requestPending);

  // Only the hidden pattern marked: the mode is refused, stays off.
  resetWorld();
  PatternflowDemo::setup();
  CHECK(setMark(1, "black", ORIENT_PORTRAIT));
  frameAt(100);
  goTo(ORIGIN);
  pressSequence({0, 1, 2, 3});
  CHECK_INT(mode, MODE_OFF);
  CHECK_STR(PatternflowDemo::noticeMessage(), "NO PORTRAIT");
  CHECK(logHas("[DEMO] portrait mode refused - no pattern is marked portrait"));
  // The carousel in `all` skips it too: Gamma (last) wraps to Origin (0).
  PFFeatureDemo::descriptor.setRuntimeEnabled(true);
  CHECK_INT(mode, MODE_ALL);
  goTo(GAMMA);
  frameAt(g_t + 16);
  advance(60000);
  CHECK_INT(targetIdx, ORIGIN);
  PFFeatureDemo::descriptor.setRuntimeEnabled(false);

  // Preset names fold like patternSlugAt(): lower case, spaces and dashes to
  // underscore, everything else dropped. Module entries key on their file.
  resetWorld(false);
  static const char* oddNames[4] = {"Rainbow Dash!", "a-b", "MiXeD 42", "Whatever"};
  static const char* oddPaths[4] = {nullptr, nullptr, nullptr, "/patterns/foo_bar.pfm"};
  for (int i = 0; i < 4; i++) g_patternEntries[i] = {oddNames[i], oddPaths[i], false};
  patterns = g_patternEntries;
  NUM_PATTERNS = 4;
  PatternflowDemo::setup();
  char slug[MODULE_NAME_BYTES];
  presetSlugFromName("Rainbow Dash!", slug, sizeof(slug));
  CHECK_STR(slug, "rainbow_dash");
  presetSlugFromName("a-b", slug, sizeof(slug));
  CHECK_STR(slug, "a_b");
  presetSlugFromName("MiXeD 42", slug, sizeof(slug));
  CHECK_STR(slug, "mixed_42");
  moduleSlugFromPath("/patterns/foo_bar.pfm", slug, sizeof(slug));
  CHECK_STR(slug, "foo_bar");
  CHECK(setMark(1, "rainbow_dash", ORIENT_PORTRAIT));
  CHECK_INT(orientOfIndex(0), ORIENT_PORTRAIT);
  CHECK(setMark(1, "a_b", ORIENT_LANDSCAPE));
  CHECK_INT(orientOfIndex(1), ORIENT_LANDSCAPE);
  CHECK(setMark(1, "mixed_42", ORIENT_PORTRAIT));
  CHECK_INT(orientOfIndex(2), ORIENT_PORTRAIT);
  CHECK(setMark(0, "foo_bar", ORIENT_LANDSCAPE));
  CHECK_INT(orientOfIndex(3), ORIENT_LANDSCAPE);
  CHECK_INT(countEligible(MODE_PORTRAIT), 2);
  CHECK_INT(countEligible(MODE_LANDSCAPE), 2);
  // A module and a preset that share a slug keep separate marks.
  CHECK(setMark(1, "foo_bar", ORIENT_PORTRAIT));
  CHECK_INT(findMark(0, "foo_bar"), 3);
  CHECK_INT(findMark(1, "foo_bar"), 4);
  CHECK_INT(orientOfIndex(3), ORIENT_LANDSCAPE);
  CHECK_STR(nvsBlob(), "p:rainbow_dash=p\np:a_b=l\np:mixed_42=p\nm:foo_bar=l\np:foo_bar=p\n");

  // First tick with the list built but the module volume not mounted yet:
  // nothing is pruned and the reconcile is not primed; mounting prunes.
  resetWorld(false);
  seedMarks("m:ghost=p\np:origin=p\nm:alpha=l\np:nosuch=l\n");
  PatternflowDemo::setup();
  buildBaseList();
  moduleStorageMounted = false;
  frameAt(100);
  CHECK_INT(markCount, 4);
  CHECK_INT(marksPruned, 0);
  CHECK(!storageGenPrimed);
  CHECK_STR(nvsBlob(), "m:ghost=p\np:origin=p\nm:alpha=l\np:nosuch=l\n");
  moduleStorageMounted = true;
  frameAt(200);
  CHECK(storageGenPrimed);
  CHECK_INT(markCount, 2);
  CHECK_INT(marksPruned, 2);
  CHECK_STR(nvsBlob(), "p:origin=p\nm:alpha=l\n");
  CHECK(logHas("[DEMO] dropping mark for deleted pattern ghost"));
  CHECK(logHas("[DEMO] dropping mark for deleted preset nosuch"));
}

// ════════════════════════════════════════════════════════════
// 10. Carousel dwell (seconds each pattern): bounds, persistence, HTTP
// ════════════════════════════════════════════════════════════
static void test_dwell_seconds() {
  g_test = "dwell";
  resetWorld();
  PatternflowDemo::setup();
  CHECK_INT(dwellMsSec(), 60);                       // default until changed
  CHECK(!nvsHasDwell());
  CHECK_INT(PatternflowDemo::dwellMsCfg, DWELL_MS);

  // Out-of-range values are refused and change nothing.
  CHECK(!setDwellSeconds(9));
  CHECK(!setDwellSeconds(10000));
  CHECK(!setDwellSeconds(0));
  CHECK_INT(dwellMsSec(), 60);
  CHECK_INT(PatternflowDemo::dwellMsCfg, DWELL_MS);
  CHECK(!nvsHasDwell());

  // A valid value applies and is persisted as whole seconds.
  CHECK(setDwellSeconds(10));
  CHECK_INT(dwellMsSec(), 10);
  CHECK_INT(PatternflowDemo::dwellMsCfg, 10000);
  CHECK(nvsHasDwell());
  CHECK_STR(nvsDwell(), "10");
  CHECK(logHas("[DEMO] dwell set to 10 s"));
  // The marks blob is untouched by a dwell write.
  CHECK(setMark(0, "alpha", ORIENT_LANDSCAPE));
  CHECK_STR(nvsBlob(), "m:alpha=l\n");
  CHECK_STR(nvsDwell(), "10");

  CHECK(setDwellSeconds(9999));
  CHECK_INT(dwellMsSec(), 9999);
  CHECK_INT(PatternflowDemo::dwellMsCfg, 9999000);
  CHECK_STR(nvsDwell(), "9999");
  // Boundary values are accepted.
  CHECK(setDwellSeconds(10));
  CHECK_INT(dwellMsSec(), 10);
  CHECK(setDwellSeconds(9999));
  CHECK_INT(dwellMsSec(), 9999);

  // A failed NVS write rolls the RAM value back.
  CHECK(setDwellSeconds(45));
  CHECK_INT(dwellMsSec(), 45);
  g_nvs.failWrites = true;
  CHECK(!setDwellSeconds(120));
  CHECK_INT(dwellMsSec(), 45);                       // rolled back
  g_nvs.failWrites = false;

  // The carousel honours the new period: at 10 s the switch fires after
  // 10 000 ms, not 60 000.
  CHECK(setDwellSeconds(10));
  frameAt(100);
  goTo(ORIGIN);
  PFFeatureDemo::descriptor.setRuntimeEnabled(true);
  CHECK_INT(mode, MODE_ALL);
  frameAt(g_t + 16);
  advance(9000);
  CHECK_INT(targetIdx, -1);                          // not yet
  advance(1000);
  CHECK_INT(targetIdx, WEATHER);                     // 10 s: switches
  int want = -1;
  CHECK(PFFeatureDemo::descriptor.takePattern(&want));
  CHECK_INT(want, WEATHER);
  goTo(WEATHER);
  // And the status/API reflect the configured period.
  String st;
  PFFeatureDemo::descriptor.appendStatus(st);
  CHECK(jsonHas(st, "\"demoDwellSeconds\":10"));
  CHECK(jsonHas(st, "\"demoSecondsLeft\":10"));      // pending switch reports a full period

  // loadDwell() restores a stored value at boot and clamps a corrupt one.
  resetWorld();
  seedDwell(120);
  PatternflowDemo::setup();
  CHECK_INT(dwellMsSec(), 120);
  CHECK_INT(PatternflowDemo::dwellMsCfg, 120000);
  resetWorld();
  seedDwell(5);                                      // below the floor: clamped up
  PatternflowDemo::setup();
  CHECK_INT(dwellMsSec(), 10);
  resetWorld();
  seedDwell(50000);                                  // above the ceiling: clamped down
  PatternflowDemo::setup();
  CHECK_INT(dwellMsSec(), 9999);
  resetWorld();
  PatternflowDemo::setup();                          // no key: default
  CHECK_INT(dwellMsSec(), 60);

  // HTTP: /api/demo/dwell validates, applies, and answers with state.
  resetWorld();
  PatternflowDemo::setup();
  PatternflowDemoHttp::begin();
  post("/api/demo/dwell", {{"seconds", "30"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK(jsonHas(srv().lastBody, "\"ok\":true"));
  CHECK(jsonHas(srv().lastBody, "\"dwellSeconds\":30"));
  CHECK_INT(dwellMsSec(), 30);
  CHECK_STR(nvsDwell(), "30");
  post("/api/demo/dwell", {{"seconds", "5"}});       // below range: 400
  CHECK_INT(srv().lastCode, 400);
  CHECK(jsonHas(srv().lastBody, "\"error\":\"dwell must be 10-9999 seconds\""));
  CHECK_INT(dwellMsSec(), 30);                       // unchanged
  post("/api/demo/dwell", {{"seconds", "10000"}});   // above range: 400
  CHECK_INT(srv().lastCode, 400);
  post("/api/demo/dwell", {{"seconds", "abc"}});     // not a number: 400
  CHECK_INT(srv().lastCode, 400);
  post("/api/demo/dwell", {{"seconds", "12x"}});     // trailing junk: 400
  CHECK_INT(srv().lastCode, 400);
  post("/api/demo/dwell", {});                       // missing: 400
  CHECK_INT(srv().lastCode, 400);
  g_nvs.failWrites = true;
  post("/api/demo/dwell", {{"seconds", "75"}});      // NVS refused: 500, RAM intact
  CHECK_INT(srv().lastCode, 500);
  CHECK_INT(dwellMsSec(), 30);
  g_nvs.failWrites = false;
  post("/api/demo/dwell", {{"seconds", "75"}});
  CHECK_INT(srv().lastCode, 200);
  CHECK_INT(dwellMsSec(), 75);
  // GET /api/demo carries the dwell alongside the rest of the state.
  get("/api/demo");
  CHECK(jsonHas(srv().lastBody, "\"dwellSeconds\":75"));
}

int main() {
  test_marks_and_reconcile();
  test_mark_validation_and_budget();
  test_gestures_modes();
  test_gesture_edge_cases();
  test_runtime_status_and_dwell();
  test_failures_and_changes();
  test_http_api();
  test_descriptor();
  test_notice_overlay();
  test_hidden_folding_and_gating();
  test_dwell_seconds();
  printf("%d checks, %d failed\n", g_checks, g_fail);
  return g_fail == 0 ? 0 : 1;
}
