#pragma once

#include <functional>
#include <map>
#include <memory_resource>

#include "orderbook/map_book.hpp"

namespace orderbook {

// Base classes are built left to right, so the pool exists before the maps that use it.
struct PoolOwner {
  std::pmr::unsynchronized_pool_resource pool;  // "unsynchronized": for one thread only
};

// The same trees as MapBook, but deleted levels go back to a pool and are used again.
// Comparing the two shows how much of MapBook's time is spent on memory allocation.
// It can't be copied, because the maps point to this book's own pool.
class PoolMapBook : private PoolOwner,
                    public MapSides<std::pmr::map<Price, Quantity, std::greater<>>,
                                    std::pmr::map<Price, Quantity>> {
 public:
  PoolMapBook() : MapSides(&pool) {}
};

static_assert(Book<PoolMapBook>);

}  // namespace orderbook
