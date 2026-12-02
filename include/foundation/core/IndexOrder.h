#pragma once

// The ordered set of the Region family: each key of N positions at most one
// time, in the order of its first insert.
//
//   IndexOrder<N>       a BitSet<N> of the keys that it holds, and a
//                       FixedList<Index<N>, N> of the same keys in the order
//                       of their inserts.  Only N different keys exist, so
//                       the list has room for each new key, and no door gives
//                       an Option, a Result or a check
//   IndexOrderInsert    the result of an insert: added for a new key, and
//                       held for a key that the order holds
//
// Operations
//   insert(key)         puts a new key after the last key and gives added, or
//                       gives held for a key that the order holds: one test of
//                       one bit
//   contains(key)       true when the order holds the key: one test of one bit
//   size()              the count of the keys
//   view()              the View<Index<N> const> of the keys, in the order of
//                       their inserts.  A View of a temporary order is refused
//   for (key : order)   each key, in the order of the inserts
//
// Invariant: the list holds each key of the bit set one time, and no other
// key.  So size() is the count of the set bits, and the count of the list is
// the one word of the position of the next key.  A key that the bit set does
// not hold proves that the set holds at most N - 1 keys, so the slot at the
// count of the list is free.  FixedList names this class as a friend, so
// insert starts the key in that slot with no Result, and a home row of
// utils/rule-table.txt keeps the one definition of the class in this header.

#include <foundation/core/BitSet.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace foundation::core {

// The result of IndexOrder::insert.
enum class IndexOrderInsert : std::uint8_t {
    added,
    held,
};

template <std::size_t N>
    requires IndexCount<N>
class IndexOrder final {
    BitSet<N> held_{};
    FixedList<Index<N>, N> order_{};

public:
    // The empty order.
    constexpr IndexOrder() noexcept = default;

    // Puts key after the last key and gives added, or gives held when the
    // order holds key.  Complexity: O(1), one test and one set of a bit, and
    // one store of the key.
    [[nodiscard]] constexpr IndexOrderInsert insert(Index<N> key) & noexcept {
        if (held_.test(key)) {
            return IndexOrderInsert::held;
        }
        held_.set(key);
        order_.start_slot_(order_.size(), Index<N>{key});
        ++order_.count_;
        return IndexOrderInsert::added;
    }

    // True when the order holds key.  Complexity: O(1).
    [[nodiscard]] constexpr bool contains(Index<N> key) const noexcept { return held_.test(key); }

    // The count of the keys, at most N.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return order_.size(); }

    // The keys in the order of their inserts.  An insert ends what the View
    // borrows.
    [[nodiscard]] constexpr View<Index<N> const> view() const& noexcept { return order_.view(); }
    void view() const&& = delete("a view of a temporary order points into keys that the full expression ends: name "
                                 "the order first");

    [[nodiscard]] constexpr ViewCursor<Index<N> const> begin() const& noexcept { return order_.begin(); }
    [[nodiscard]] constexpr typename ViewCursor<Index<N> const>::End end() const& noexcept { return order_.end(); }
    void begin() const&& = delete("a cursor of a temporary order points into keys that the full expression ends: "
                                  "name the order first");
    void end() const&& = delete("a cursor of a temporary order points into keys that the full expression ends: name "
                                "the order first");
};

}  // namespace foundation::core
