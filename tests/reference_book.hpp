#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace orderbook::test {

// One side of a deliberately slow and simple book: unsorted, searched from start to
// end, sorted only when read. It shares no code or data structure with the real
// books, so the same bug is unlikely to be in both.
class ReferenceSide {
 public:
  using Entry = std::pair<std::int64_t, std::int64_t>;  // price, quantity

  void clear() { entries_.clear(); }

  void set(std::int64_t price, std::int64_t quantity) {
    for (std::size_t i = 0; i < entries_.size(); ++i) {
      if (entries_[i].first != price) continue;
      if (quantity == 0) {
        entries_[i] = entries_.back();
        entries_.pop_back();
      } else {
        entries_[i].second = quantity;
      }
      return;
    }
    if (quantity != 0) entries_.emplace_back(price, quantity);
  }

  std::vector<Entry> lowest_first() const {
    auto sorted = entries_;
    std::sort(sorted.begin(), sorted.end());
    return sorted;
  }

  std::vector<Entry> highest_first() const {
    auto sorted = lowest_first();
    std::reverse(sorted.begin(), sorted.end());
    return sorted;
  }

 private:
  std::vector<Entry> entries_;
};

}  // namespace orderbook::test
