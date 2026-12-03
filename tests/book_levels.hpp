#pragma once

#include <vector>

#include "orderbook/book.hpp"

namespace orderbook::test {

using Levels = std::vector<Level>;

template <Book B>
Levels bids_of(const B& book) {
  Levels levels;
  book.for_each_bid([&levels](const Level& level) { levels.push_back(level); });
  return levels;
}

template <Book B>
Levels asks_of(const B& book) {
  Levels levels;
  book.for_each_ask([&levels](const Level& level) { levels.push_back(level); });
  return levels;
}

}  // namespace orderbook::test
