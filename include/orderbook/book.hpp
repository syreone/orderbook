#pragma once

#include <concepts>
#include <cstddef>
#include <optional>

#include "orderbook/messages.hpp"

namespace orderbook {

// What every book must offer. A concept instead of a base class, so the books
// are compared later without the cost of virtual calls in the timings.
template <class B>
concept Book = std::default_initializable<B> &&
               requires(B book, const B& const_book, const DepthSnapshot& snapshot,
                        const DepthUpdate& update, void (*visit)(const Level&)) {
                 book.apply(snapshot);
                 book.apply(update);
                 { const_book.best_bid() } -> std::same_as<std::optional<Level>>;
                 { const_book.best_ask() } -> std::same_as<std::optional<Level>>;
                 { const_book.bid_count() } -> std::same_as<std::size_t>;
                 { const_book.ask_count() } -> std::same_as<std::size_t>;
                 // Both visit from the best price outwards.
                 const_book.for_each_bid(visit);
                 const_book.for_each_ask(visit);
               };

}  // namespace orderbook
