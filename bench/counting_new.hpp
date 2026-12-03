#pragma once

// Replaces new and delete for the whole program and counts. Include it in one .cpp only.
#include <malloc.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <new>

namespace orderbook::bench {

inline std::size_t allocations = 0;
inline std::size_t live_bytes = 0;
inline std::size_t peak_bytes = 0;

// What a block really takes: the size glibc gave it, plus the 8 byte header before it.
inline std::size_t true_size(void* memory) { return malloc_usable_size(memory) + 8; }

inline void* count(void* memory) {
  if (memory == nullptr) return nullptr;
  ++allocations;
  live_bytes += true_size(memory);
  peak_bytes = std::max(peak_bytes, live_bytes);
  return memory;
}

inline void* allocate(std::size_t size, std::size_t alignment) {
  // aligned_alloc only when needed: it can round up differently from malloc.
  if (alignment <= alignof(std::max_align_t)) return count(std::malloc(size == 0 ? 1 : size));
  return count(std::aligned_alloc(alignment, (size + alignment - 1) / alignment * alignment));
}

inline void* allocate_or_throw(std::size_t size, std::size_t alignment) {
  void* memory = allocate(size, alignment);
  if (memory == nullptr) throw std::bad_alloc();
  return memory;
}

inline void release(void* memory) {
  if (memory != nullptr) live_bytes -= true_size(memory);
  std::free(memory);
}

}  // namespace orderbook::bench

// NOLINTBEGIN(misc-definitions-in-headers)
void* operator new(std::size_t size) {
  return orderbook::bench::allocate_or_throw(size, alignof(std::max_align_t));
}
void* operator new[](std::size_t size) {
  return orderbook::bench::allocate_or_throw(size, alignof(std::max_align_t));
}
void* operator new(std::size_t size, std::align_val_t alignment) {
  return orderbook::bench::allocate_or_throw(size, static_cast<std::size_t>(alignment));
}
void* operator new[](std::size_t size, std::align_val_t alignment) {
  return orderbook::bench::allocate_or_throw(size, static_cast<std::size_t>(alignment));
}
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  return orderbook::bench::allocate(size, alignof(std::max_align_t));
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
  return orderbook::bench::allocate(size, alignof(std::max_align_t));
}
void operator delete(void* memory) noexcept { orderbook::bench::release(memory); }
void operator delete[](void* memory) noexcept { orderbook::bench::release(memory); }
void operator delete(void* memory, std::size_t) noexcept { orderbook::bench::release(memory); }
void operator delete[](void* memory, std::size_t) noexcept { orderbook::bench::release(memory); }
void operator delete(void* memory, std::align_val_t) noexcept { orderbook::bench::release(memory); }
void operator delete[](void* memory, std::align_val_t) noexcept {
  orderbook::bench::release(memory);
}
void operator delete(void* memory, std::size_t, std::align_val_t) noexcept {
  orderbook::bench::release(memory);
}
void operator delete[](void* memory, std::size_t, std::align_val_t) noexcept {
  orderbook::bench::release(memory);
}
// NOLINTEND(misc-definitions-in-headers)
