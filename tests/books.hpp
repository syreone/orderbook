#pragma once

#include <gtest/gtest.h>

#include "orderbook/ladder_book.hpp"
#include "orderbook/map_book.hpp"
#include "orderbook/pool_map_book.hpp"
#include "orderbook/vector_book.hpp"

namespace orderbook::test {

// Every book has to pass all the typed tests. The 64-tick ladder is there because the tests'
// prices fit in the default window: the small one has to move and use its fallback all the time.
using Books = ::testing::Types<MapBook, PoolMapBook, VectorBook, VectorFrontBook, LadderBook<>,
                               LadderBook<6>>;

}  // namespace orderbook::test
