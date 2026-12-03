// Counts calls to `new`. This is a program of its own, because it replaces new and delete
// for everything in it. Nothing can slip past: the pool also gets its memory from `new`.
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <vector>

#include "books.hpp"

namespace {

std::size_t allocations = 0;

void* counted(std::size_t size, std::size_t alignment) {
  ++allocations;
  // aligned_alloc wants a size that is a multiple of the alignment.
  const std::size_t rounded = (size + alignment - 1) / alignment * alignment;
  void* memory = std::aligned_alloc(alignment, rounded == 0 ? alignment : rounded);
  if (memory == nullptr) throw std::bad_alloc();
  return memory;
}

}  // namespace

void* operator new(std::size_t size) { return counted(size, alignof(std::max_align_t)); }
void* operator new[](std::size_t size) { return counted(size, alignof(std::max_align_t)); }
void* operator new(std::size_t size, std::align_val_t alignment) {
  return counted(size, static_cast<std::size_t>(alignment));
}
void* operator new[](std::size_t size, std::align_val_t alignment) {
  return counted(size, static_cast<std::size_t>(alignment));
}
// std::stable_sort uses a no-throw form. Normally that calls our `new` above, but ASan brings
// its own version. Then memory from ASan's `new` would reach our `delete`, which it reports.
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  ++allocations;
  return std::malloc(size == 0 ? 1 : size);
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
  ++allocations;
  return std::malloc(size == 0 ? 1 : size);
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete(void* memory, std::align_val_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::align_val_t) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t, std::align_val_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t, std::align_val_t) noexcept { std::free(memory); }

namespace orderbook::test {
namespace {

constexpr Price kBid = 1'000'000;
constexpr Price kAsk = 1'000'001;
constexpr int kLevels = 2000;
// 100 ticks between levels spreads them over 200,000 ticks: inside and outside every window.
constexpr Price kGap = 100;

DepthSnapshot full_book() {
  DepthSnapshot snapshot;
  for (Price i = 0; i < kLevels; ++i) {
    snapshot.bids.push_back({kBid - i * kGap, 1});
    snapshot.asks.push_back({kAsk + i * kGap, 1});
  }
  return snapshot;
}

template <Book B>
std::size_t allocations_of(B& book, const DepthUpdate& update) {
  const std::size_t before = allocations;
  book.apply(update);
  return allocations - before;
}

TEST(AllocationCounter, SeesAllocations) {
  const std::size_t before = allocations;
  const std::vector<int> some(100);
  EXPECT_EQ(some.size(), 100U);
  EXPECT_GT(allocations, before);
}

template <class B>
class AllocationTest : public ::testing::Test {};
TYPED_TEST_SUITE(AllocationTest, Books);

TYPED_TEST(AllocationTest, QuantityChangesAllocateNothing) {
  TypeParam book;
  book.apply(full_book());
  DepthUpdate update;
  update.bids = full_book().bids;
  update.asks = full_book().asks;
  for (Quantity quantity = 2; quantity < 5; ++quantity) {
    for (Level& level : update.bids) level.quantity = quantity;
    for (Level& level : update.asks) level.quantity = quantity;
    EXPECT_EQ(allocations_of(book, update), 0U);
  }
}

TYPED_TEST(AllocationTest, RemovingAMissingLevelAllocatesNothing) {
  TypeParam book;
  book.apply(full_book());
  DepthUpdate update;
  for (Price i = 0; i < kLevels; ++i) update.bids.push_back({kBid - i * kGap - 1, 0});
  EXPECT_EQ(allocations_of(book, update), 0U);
}

// A report, not a limit: adding may allocate, and the books differ in how often.
TYPED_TEST(AllocationTest, ReportsWhatAddsAllocate) {
  TypeParam book;
  book.apply(full_book());
  DepthUpdate add;
  for (Price i = 0; i < 1000; ++i) add.bids.push_back({kBid - i * kGap - 1, 1});
  DepthUpdate remove = add;
  for (Level& level : remove.bids) level.quantity = 0;

  const std::size_t first = allocations_of(book, add);
  const std::size_t removing = allocations_of(book, remove);
  const std::size_t again = allocations_of(book, add);
  std::printf("allocations: 1000 adds %zu, removing them %zu, adding them again %zu\n", first,
              removing, again);
  EXPECT_EQ(book.bid_count(), 3000U);
}

TYPED_TEST(AllocationTest, ReportsWhatTheBookItselfAllocates) {
  const std::size_t start = allocations;
  TypeParam book;
  const std::size_t empty = allocations - start;
  const DepthSnapshot snapshot = full_book();
  const std::size_t before = allocations;
  book.apply(snapshot);
  std::printf("allocations: empty book %zu, snapshot of 2 x %d levels %zu\n", empty, kLevels,
              allocations - before);
  EXPECT_EQ(book.bid_count(), 2000U);
}

}  // namespace
}  // namespace orderbook::test
