// Host-side stub of src/core_loop_sync.h: the single-task test runs the body
// inline, like PFLoopSync does when the caller is already the loop task.
#pragma once
namespace PFLoopSync {
inline bool stalled = false;
inline int runs = 0;
template <typename F>
inline bool run(F&& f) {
  if (stalled) return false;
  runs++;
  f();
  return true;
}
}  // namespace PFLoopSync
