#pragma once

// The raw word doors of the Atomic family.
//
// Each atomic operation of the family is one call of a door of this header,
// and only this header holds the atomic builtins of the family.  The cells of
// foundation/core/Atomic.h call these doors, and so does the atomic step of a
// LendCount of foundation/core/LendCount.h.  Choice.h includes LendCount.h,
// and Atomic.h includes Choice.h, so the doors live in a header below the
// two.  A model check that swaps this one header reaches each cell of the
// family and each atomic lend count.
//
// The doors are in namespace detail.  Only a cell of the family and a lend
// count call them, and each such caller states the order of each operation.
// A caller outside the family takes a cell of Atomic.h, whose names give the
// order.
//
//   load_word<Order>(word)                   the word
//   store_word<Order>(word, value)           stores value
//   exchange_word<Order>(word, value)        stores value, and gives the word before
//   compare_exchange_word<Strength, Success, Failure>(word, expected, desired)
//                                            stores desired if the word holds
//                                            expected.  A failure writes the
//                                            word that it read into expected
//   fetch_add_word<Order>(word, delta)       and fetch_sub, fetch_or, fetch_and,
//                                            fetch_xor: the word before the step
//   fence_words<Order>()                     a fence of the calling thread.  A cell gives
//                                            an acquire or a release order by itself, so
//                                            only a test of the memory model calls it
//                                            with such an order
//
// Fence
//   fence_seq_cst() is a fence with the sequentially consistent order.  It
//   orders each store of the calling thread before it against each load of
//   the calling thread after it, the store-load order.  Two threads that each
//   store one cell, run the fence and load the cell of the other thread
//   cannot both read the old values: at least one reads the store of the
//   other.  The wait of a park and wake protocol needs that order.  The
//   waiter enters a count of the waiters and then tests its condition again,
//   and the waker stores the condition and then loads the count.
//
//   No acquire, release or acq_rel operation gives that order.  Each of them
//   lets the core run a load before a store of the same thread to a
//   different cell.  The x86-64 code is a locked OR of zero to the top of
//   the stack (lock orq $0, (%rsp)), and the aarch64 code is dmb ish.

#include <foundation/Platform.h>

#include <type_traits>

namespace foundation::core {

namespace detail {

// The memory order of a raw door.  Each value is the order of the builtin.
enum class WordOrder : int {
    relaxed = __ATOMIC_RELAXED,
    acquire = __ATOMIC_ACQUIRE,
    release = __ATOMIC_RELEASE,
    acq_rel = __ATOMIC_ACQ_REL,
    seq_cst = __ATOMIC_SEQ_CST,
};

// The two kinds of a compare-and-swap.  A weak one can fail when the word
// holds the expected value, so a caller runs it in a loop.
enum class CasStrength : unsigned char {
    strong,
    weak,
};

// The word of a raw door: an integer, an enum or a pointer, not
// cv-qualified, whose atomic operations take no lock on this target.  The
// builtins take only such a word.
template <class W>
concept RawAtomicWord = (std::is_integral_v<W> || std::is_enum_v<W> || std::is_pointer_v<W>)
                     && !std::is_const_v<W> && !std::is_volatile_v<W> && __atomic_always_lock_free(sizeof(W), 0);

// The orders that a load admits, that a store admits, and that the failure
// of a compare-and-swap admits.  The builtins give undefined behavior for
// each other order.
template <WordOrder Order>
concept LoadOrder = Order == WordOrder::relaxed || Order == WordOrder::acquire || Order == WordOrder::seq_cst;

template <WordOrder Order>
concept StoreOrder = Order == WordOrder::relaxed || Order == WordOrder::release || Order == WordOrder::seq_cst;

template <WordOrder Success, WordOrder Failure>
concept CasOrders = LoadOrder<Failure> && static_cast<int>(Failure) <= static_cast<int>(Success);

template <WordOrder Order, RawAtomicWord W>
    requires LoadOrder<Order>
[[nodiscard]] CRUCIBLE_INLINE W load_word(W const& word) noexcept {
    return __atomic_load_n(&word, static_cast<int>(Order));
}

template <WordOrder Order, RawAtomicWord W>
    requires StoreOrder<Order>
CRUCIBLE_INLINE void store_word(W& word, W value) noexcept {
    __atomic_store_n(&word, value, static_cast<int>(Order));
}

template <WordOrder Order, RawAtomicWord W>
[[nodiscard]] CRUCIBLE_INLINE W exchange_word(W& word, W value) noexcept {
    return __atomic_exchange_n(&word, value, static_cast<int>(Order));
}

// True when the word held expected and now holds desired.  A failure writes
// the word that it read into expected, with the order Failure.
template <CasStrength Strength, WordOrder Success, WordOrder Failure, RawAtomicWord W>
    requires CasOrders<Success, Failure>
[[nodiscard]] CRUCIBLE_INLINE bool compare_exchange_word(W& word, W& expected, W desired) noexcept {
    return __atomic_compare_exchange_n(&word, &expected, desired, Strength == CasStrength::weak,
                                       static_cast<int>(Success), static_cast<int>(Failure));
}

// Unsigned arithmetic wraps, and signed arithmetic of an atomic operation
// wraps too.
template <WordOrder Order, RawAtomicWord W>
    requires std::is_integral_v<W>
[[nodiscard]] CRUCIBLE_INLINE W fetch_add_word(W& word, W delta) noexcept {
    return __atomic_fetch_add(&word, delta, static_cast<int>(Order));
}

template <WordOrder Order, RawAtomicWord W>
    requires std::is_integral_v<W>
[[nodiscard]] CRUCIBLE_INLINE W fetch_sub_word(W& word, W delta) noexcept {
    return __atomic_fetch_sub(&word, delta, static_cast<int>(Order));
}

template <WordOrder Order, RawAtomicWord W>
    requires std::is_integral_v<W>
[[nodiscard]] CRUCIBLE_INLINE W fetch_or_word(W& word, W bits) noexcept {
    return __atomic_fetch_or(&word, bits, static_cast<int>(Order));
}

template <WordOrder Order, RawAtomicWord W>
    requires std::is_integral_v<W>
[[nodiscard]] CRUCIBLE_INLINE W fetch_and_word(W& word, W bits) noexcept {
    return __atomic_fetch_and(&word, bits, static_cast<int>(Order));
}

template <WordOrder Order, RawAtomicWord W>
    requires std::is_integral_v<W>
[[nodiscard]] CRUCIBLE_INLINE W fetch_xor_word(W& word, W bits) noexcept {
    return __atomic_fetch_xor(&word, bits, static_cast<int>(Order));
}

// A relaxed fence has no effect, so no door gives one.
template <WordOrder Order>
    requires(Order != WordOrder::relaxed)
CRUCIBLE_INLINE void fence_words() noexcept {
    __atomic_thread_fence(static_cast<int>(Order));
}

}  // namespace detail

// The fence of the store-load order (the fence).
CRUCIBLE_INLINE void fence_seq_cst() noexcept { detail::fence_words<detail::WordOrder::seq_cst>(); }

}  // namespace foundation::core
