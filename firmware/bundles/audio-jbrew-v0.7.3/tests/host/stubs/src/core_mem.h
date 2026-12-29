// Host-side stub of src/core_mem.h: PSRAM-first allocation is plain malloc here.
#pragma once
#include <cstddef>
#include <cstdlib>
namespace PFMem {
inline void* alloc(size_t bytes) { return malloc(bytes); }
}  // namespace PFMem
