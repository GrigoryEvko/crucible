#pragma once

// Cells with one shard for each thread: a sum, a maximum, a minimum or a
// bitwise or that many threads combine values into with no locked
// instruction, as the counters of each CPU of Linux and the cells of
// LongAdder of Java do.
//
//   ShardedCell<Monoid, T>   one shard of T at one offset of each slot block
//                            (foundation/SlotCell.h)
//   cell.add(value)          combines value into the shard of the calling
//                            thread
//   cell.read(nondet)        combines the shards of each slot that a thread
//                            ever held
//   ShardedTally             ShardedCell<ShardSum, std::uint64_t>
//   ShardedMonotonic         ShardedCell<ShardMax, std::uint64_t>, a
//                            monotone counter of many writers
//
// Monoids
//   ShardSum, ShardMax, ShardMin and ShardBitOr are the closed set of the
//   monoids (ShardMonoid).  Each one is commutative and associative, so the
//   value of a read after the last add does not depend on the order of the
//   adds or of the slots.  T is std::uint32_t or std::uint64_t: a sum wraps
//   modulo 2^N, and no promotion of a smaller type changes a combine.
//
// Shards
//   A shard is a word in the block of the slot of its thread.  A new shard
//   holds zero bytes (foundation/SlotCell.h), and zero is the identity of a
//   sum, of a maximum and of an or.  A minimum keeps the complement of each
//   value, so its shards combine with a maximum, and the zero word is the
//   complement of the largest T, its identity.  A shard outlives its thread:
//   the next owner of the slot combines into the value of the last owner, so
//   a read keeps the values of each ended thread.
//
// Add
//   The calling thread is the one writer of its shard.  So an add is a
//   relaxed load of the shard, the combine, and a release store: no
//   read-modify-write instruction, and no line that another writer takes.
//
// Read
//   A read loads each shard with acquire order, in the order of the slots,
//   up to the high water of the slots (thread_slot_high_water).  While
//   threads add, its value depends on the schedule, so it takes the right
//   to read nondeterminism (cap::Nondet).  The deterministic read after a
//   join of each writer waits for the join proof of the base.  Linear in the
//   slots that a thread ever held.
//
// End
//   The cell owns its offset.  The destructor gives the offset back
//   (release_slot_offset), which zeroes the shard in each block.  An add
//   after the end of the cell is a use of an ended object, so the end of the
//   cell proves that no thread adds to it any more.  The offsets of the
//   process are bounded (kSlotOffsetWords words of the map), so a cell is
//   for a counter of a structure, not for each element of a large table.

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/SlotCell.h>
#include <foundation/ThreadSlot.h>
#include <foundation/Transfer.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/effects/Effect.h>

#include <concepts>
#include <cstdint>
#include <utility>

namespace foundation {

// The type of a shard: an unsigned word of 32 or 64 bits.
template <class T>
concept ShardWordType = std::same_as<T, std::uint32_t> || std::same_as<T, std::uint64_t>;

// The sum, modulo 2^N.
struct ShardSum {
    template <ShardWordType T>
    [[nodiscard]] static constexpr T encode(T value) noexcept {
        return value;
    }
    template <ShardWordType T>
    [[nodiscard]] static constexpr T combine(T left, T right) noexcept {
        return left + right;
    }
    template <ShardWordType T>
    [[nodiscard]] static constexpr T decode(T word) noexcept {
        return word;
    }
};

// The maximum.
struct ShardMax {
    template <ShardWordType T>
    [[nodiscard]] static constexpr T encode(T value) noexcept {
        return value;
    }
    template <ShardWordType T>
    [[nodiscard]] static constexpr T combine(T left, T right) noexcept {
        return left < right ? right : left;
    }
    template <ShardWordType T>
    [[nodiscard]] static constexpr T decode(T word) noexcept {
        return word;
    }
};

// The minimum, which a shard keeps as the complement of the value (the
// shards).
struct ShardMin {
    template <ShardWordType T>
    [[nodiscard]] static constexpr T encode(T value) noexcept {
        return ~value;
    }
    template <ShardWordType T>
    [[nodiscard]] static constexpr T combine(T left, T right) noexcept {
        return left < right ? right : left;
    }
    template <ShardWordType T>
    [[nodiscard]] static constexpr T decode(T word) noexcept {
        return ~word;
    }
};

// The bitwise or.
struct ShardBitOr {
    template <ShardWordType T>
    [[nodiscard]] static constexpr T encode(T value) noexcept {
        return value;
    }
    template <ShardWordType T>
    [[nodiscard]] static constexpr T combine(T left, T right) noexcept {
        return left | right;
    }
    template <ShardWordType T>
    [[nodiscard]] static constexpr T decode(T word) noexcept {
        return word;
    }
};

// The closed set of the monoids of a sharded cell.
template <class Monoid>
concept ShardMonoid = std::same_as<Monoid, ShardSum> || std::same_as<Monoid, ShardMax> || std::same_as<Monoid, ShardMin>
                   || std::same_as<Monoid, ShardBitOr>;

namespace detail {

// The shard of a cell in one slot block.  Its value-initialized object is
// zero bytes, so a new offset holds the identity of each monoid.
template <ShardWordType T>
struct ShardWord {
    T word{};
};

}  // namespace detail

// One shard of T for each thread slot (the shards), combined by Monoid.
// The cell does not copy and does not move: each adder names it in place.
// Many threads add to one cell at the same time (synchronized).  Each add
// writes only the shard of its own thread in the slot blocks, and no member
// of the cell, so each door is const.  The one private part is the offset,
// which the constructor writes and the destructor gives back.
template <ShardMonoid Monoid, ShardWordType T>
class[[= ::foundation::transfer::synchronized{}]] ShardedCell : public ::foundation::Pinned<ShardedCell<Monoid, T>> {
    SlotOffset<detail::ShardWord<T>> offset_;

public:
    ShardedCell() noexcept : offset_{mint_slot_offset<detail::ShardWord<T>>()} {}

    // Gives the offset back, and zeroes the shard in each block (the end).
    ~ShardedCell() { release_slot_offset(std::move(offset_)); }

    // Combines value into the shard of the calling thread.  The first add of
    // a thread claims its slot.  Complexity: one load of the thread storage,
    // one load and one store of the shard.
    CRUCIBLE_INLINE void add(T value) const noexcept {
        using core::detail::WordOrder;
        T& word = own_slot_cell(offset_).word;
        T const before = core::detail::load_word<WordOrder::relaxed>(word);
        core::detail::store_word<WordOrder::release>(word, Monoid::combine(before, Monoid::encode(value)));
    }

    // The combine of the shards of each slot that a thread ever held (the
    // read).  Complexity: linear in those slots.
    [[nodiscard]] T read(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        T total{};
        for_each_slot_cell(offset_, [&total](detail::ShardWord<T> const& shard) noexcept {
            total = Monoid::combine(total, core::detail::load_word<core::detail::WordOrder::acquire>(shard.word));
        });
        return Monoid::decode(total);
    }
};

// A sum of 64 bits that many threads add to.
using ShardedTally = ShardedCell<ShardSum, std::uint64_t>;

// A monotone counter of 64 bits that many threads advance: the maximum of
// the values that they give.
using ShardedMonotonic = ShardedCell<ShardMax, std::uint64_t>;

}  // namespace foundation
