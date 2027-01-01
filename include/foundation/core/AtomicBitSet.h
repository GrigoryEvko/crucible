#pragma once

// A set of keys that many threads change at the same time: one bit for each
// key, in atomic words of 64 bits.
//
//   AtomicBitSet<N, Key>   a set of the keys of N positions.  The keys are the
//                          keys of a BitSet (foundation/core/BitSet.h): an
//                          Index<N>, the Side of an Index<N>, a scoped enum or
//                          an Id, and a key past N ends the process in each
//                          build.  The set starts empty
//
// Operations
//   set(key), reset(key)     put the key into the set, take it out
//   take(key)                takes the key out, and gives true when the set
//                            held it.  Of the threads that take one key at
//                            the same time, one gets true, so a take claims
//                            the key
//   test(key)                true when the set holds the key
//   take_first_in(first, end)
//                            takes the first key at a position of
//                            [first, end) that the set holds, and gives it,
//                            or no value when the run holds no key
//   first_in(first, end)     the first key at a position of [first, end) that
//                            the set holds, or no value when the run holds
//                            no key.  It takes nothing, so the key can leave
//                            the set at once
//   lowest()                 first_in of the whole set
//   count_before(end)        the count of the keys at the positions before end.
//                            Each word is read at its own moment, as for
//                            snapshot()
//   claim_first_absent()     puts the first key that the set does not hold
//                            into the set, and gives it, or no value when the
//                            set holds each key
//   snapshot()               the BitSet of the keys that the set holds, word by
//                            word.  Another thread can change a word after its
//                            read, so the snapshot is the state of no single
//                            moment
//
// Order
//   Each change is one read-modify-write of one word with acquire and release
//   order, and each read is an acquire load.  So a thread that finds a key
//   sees each write that the thread that put the key made before the put.  A
//   put and a take of one key order like a store and a load of one atomic.
//   Two keys of different words have no order between them.
//
// Words
//   The position i is the bit i % 64 of the word i / 64.  No door sets a bit
//   past N, so the bits past the last position of the last word stay zero.
//
// The words are atomics of the base, and each door reads or writes them
// atomically, so two threads can use one set at the same time: the class is
// Synchronized by its structure (foundation/Transfer.h).  It does not copy and
// does not move, because a thread can hold a reference to it.

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/Number.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail {

// The key of a BitSet at a position below N.  A proven key checks the
// position, so a position past N ends the process here too.
template <class Key, std::size_t N>
[[nodiscard]] constexpr Key bit_key_at_(std::size_t position) noexcept {
    if constexpr (std::is_scoped_enum_v<Key>) {
        return static_cast<Key>(position);
    } else if constexpr (requires { typename Key::tag_type; }) {
        using Proven = typename Key::value_type;
        return Key{Proven::check(position).expect("a position of an atomic bit set lies below its count")};
    } else if constexpr (BitKeyKind<Key>::is_proven) {
        return Key::check(position).expect("a position of an atomic bit set lies below its count");
    } else {
        using IdWord = std::remove_cvref_t<decltype(std::declval<Key const&>().raw())>;
        return Key{position_as_<IdWord>(position)};
    }
}

}  // namespace detail

template <std::size_t N, class Key = Index<N>>
    requires IndexCount<N> && BitSetKey<Key, N>
class AtomicBitSet final : ::foundation::Pinned<AtomicBitSet<N, Key>> {
    using KeyKind = detail::BitKeyKind<Key>;

    static_assert(detail::enumerators_below_<Key>(N), "each enumerator of the key of an AtomicBitSet lies below the "
                                                      "count of its positions");
    static constexpr std::size_t word_bits_ = 64;
    static constexpr std::size_t word_count_ = (N + word_bits_ - 1) / word_bits_;
    using WordIndex = Index<word_count_>;
    using Cell = Atomic<std::uint64_t>;

    FixedArray<Cell, word_count_> words_{};

    // The position of a key, below N.  A key that no type proves below N is
    // compared with N, and a key at or past N ends the process.
    [[nodiscard]] static constexpr std::size_t position_of_(Key key) noexcept {
        std::size_t const position = KeyKind::position_of_(key);
        if constexpr (!KeyKind::is_proven) {
            if (position >= N) [[unlikely]] {
                detail::report_bit_key_outside_();
            }
        }
        return position;
    }

    [[nodiscard]] static constexpr WordIndex word_of_(std::size_t position) noexcept {
        return WordIndex::check(position / word_bits_).expect("a position of a set lies below the count of the set");
    }

    [[nodiscard]] static constexpr std::uint64_t bit_of_(std::size_t position) noexcept {
        return std::uint64_t{1} << (position % word_bits_);
    }

    // The bits of the positions [first, end) of the word of first, with end
    // past first and at most the end of that word.
    [[nodiscard]] static constexpr std::uint64_t run_mask_(std::size_t first, std::size_t end) noexcept {
        std::uint64_t const below_end =
            low_mask<std::uint64_t>(static_cast<int>(end - first / word_bits_ * word_bits_));
        std::uint64_t const below_first = low_mask<std::uint64_t>(static_cast<int>(first % word_bits_));
        return below_end & ~below_first;
    }

    // The bits of the positions of a word that lie below N.
    [[nodiscard]] static constexpr std::uint64_t positions_of_(WordIndex word) noexcept {
        std::size_t const first = word.raw() * word_bits_;
        std::size_t const end = N < first + word_bits_ ? N : first + word_bits_;
        return low_mask<std::uint64_t>(static_cast<int>(end - first));
    }

    // The key of the one bit of a word.
    [[nodiscard]] static constexpr Key key_of_bit_(WordIndex word, std::uint64_t bit) noexcept {
        return detail::bit_key_at_<Key, N>(word.raw() * word_bits_ + static_cast<std::size_t>(countr_zero(bit)));
    }

    // One fetch_or or fetch_and of a word, which gives the word before it.
    [[nodiscard]] std::uint64_t or_word_(WordIndex word, std::uint64_t bits) noexcept {
        return words_.with_element(word, [bits](Cell& cell) noexcept { return cell.fetch_or_acq_rel(bits); });
    }
    [[nodiscard]] std::uint64_t and_word_(WordIndex word, std::uint64_t bits) noexcept {
        return words_.with_element(word, [bits](Cell& cell) noexcept { return cell.fetch_and_acq_rel(bits); });
    }

public:
    using index_type = Key;

    // The empty set.
    constexpr AtomicBitSet() noexcept = default;

    // Puts the key into the set.  Complexity: one fetch_or.
    void set(Key key) noexcept {
        std::size_t const position = position_of_(key);
        static_cast<void>(or_word_(word_of_(position), bit_of_(position)));
    }

    // Takes the key out of the set.  Complexity: one fetch_and.
    void reset(Key key) noexcept { static_cast<void>(take(key)); }

    // Takes the key out of the set, and gives true when the set held it.
    // Complexity: one fetch_and.
    [[nodiscard]] bool take(Key key) noexcept {
        std::size_t const position = position_of_(key);
        std::uint64_t const bit = bit_of_(position);
        return (and_word_(word_of_(position), ~bit) & bit) != 0;
    }

    // True when the set holds the key.  Complexity: one acquire load.
    [[nodiscard]] bool test(Key key) const noexcept {
        std::size_t const position = position_of_(key);
        return (words_.at(word_of_(position)).load_acquire() & bit_of_(position)) != 0;
    }

    // Takes the first key at a position of [first, end) that the set holds,
    // and gives it, or no value when the run holds no key.  An end at or
    // before first is an empty run.  A key that a second thread takes first
    // is no key of the run any more, so the walk goes on past it.
    // Complexity: O(w + t) for the w words of the run and the t takes that a
    // second thread won.
    [[nodiscard]] Option<Key> take_first_in(Index<N> first, Index<N + 1> end) noexcept {
        std::size_t position = first.raw();
        std::size_t const stop = end.raw();
        while (position < stop) {
            WordIndex const word = word_of_(position);
            std::size_t const word_end = (position / word_bits_ + 1) * word_bits_;
            std::size_t const run_end = stop < word_end ? stop : word_end;
            std::uint64_t const mask = run_mask_(position, run_end);
            std::uint64_t held = words_.at(word).load_acquire() & mask;
            while (held != 0) {
                std::uint64_t const bit = held & (~held + 1);
                std::uint64_t const before = and_word_(word, ~bit);
                if ((before & bit) != 0) return Option<Key>::some(key_of_bit_(word, bit));
                held = before & mask & ~bit;
            }
            position = run_end;
        }
        return Option<Key>{none};
    }

    // The first key at a position of [first, end) that the set holds, or no value
    // when the run holds no key.  An end at or before first is an empty run.  The
    // key can leave the set after the read of its word, so a thread that wants to
    // own the key takes it (take).  Complexity: O(w) for the w words of the run.
    [[nodiscard]] Option<Key> first_in(Index<N> first, Index<N + 1> end) const noexcept {
        std::size_t position = first.raw();
        while (position < end.raw()) {
            WordIndex const word = word_of_(position);
            std::size_t const word_end = (position / word_bits_ + 1) * word_bits_;
            std::size_t const run_end = end.raw() < word_end ? end.raw() : word_end;
            std::uint64_t const held = words_.at(word).load_acquire() & run_mask_(position, run_end);
            if (held != 0) return Option<Key>::some(key_of_bit_(word, held & (~held + 1)));
            position = run_end;
        }
        return Option<Key>{none};
    }

    // The first key that the set holds, or no value for the empty set (first_in).
    [[nodiscard]] Option<Key> lowest() const noexcept { return first_in(index<0>(), index<N>()); }

    // The count of the keys at the positions before end, word by word, as a
    // snapshot reads them.  A set whose keys all stand in its first words needs
    // no read of the others.  Complexity: O(end / 64).
    [[nodiscard]] std::size_t count_before(Index<N + 1> end) const noexcept {
        std::size_t count = 0;
        for (std::size_t position = 0; position < end.raw(); position += word_bits_) {
            std::size_t const word_end = position + word_bits_;
            std::uint64_t const mask = run_mask_(position, end.raw() < word_end ? end.raw() : word_end);
            count += static_cast<std::size_t>(popcount(words_.at(word_of_(position)).load_acquire() & mask));
        }
        return count;
    }

    // Puts the first key that the set does not hold into the set, and gives
    // it, or no value when the set holds each key.  Of the threads that claim
    // at the same time, each one gets a key of its own.  Complexity: O(w + c)
    // for the w words of the set and the c compare-and-swaps that a second
    // thread made fail.
    [[nodiscard]] Option<Key> claim_first_absent() noexcept {
        for (WordIndex const word : IndexRange<word_count_>{}) {
            std::uint64_t const positions = positions_of_(word);
            std::uint64_t held = words_.at(word).load_acquire();
            while ((held & positions) != positions) {
                // The positions are the low bits of the word, so the first
                // bit that the word lacks is one of them.
                std::uint64_t const bit = ~held & (held + 1);
                bool const is_claimed = words_.with_element(
                    word, [held, bit](Cell& cell) noexcept { return cell.cas_acq_rel(held, held | bit).is_ok(); });
                if (is_claimed) return Option<Key>::some(key_of_bit_(word, bit));
                held = words_.at(word).load_acquire();
            }
        }
        return Option<Key>{none};
    }

    // The keys that the set holds, read word by word with acquire loads.
    // Complexity: O(w + k) for the w words and the k keys.
    [[nodiscard]] BitSet<N, Key> snapshot() const noexcept {
        BitSet<N, Key> keys{};
        for (WordIndex const word : IndexRange<word_count_>{}) {
            std::uint64_t held = words_.at(word).load_acquire();
            while (held != 0) {
                keys.set(key_of_bit_(word, held & (~held + 1)));
                held &= held - 1;
            }
        }
        return keys;
    }
};

}  // namespace foundation::core
