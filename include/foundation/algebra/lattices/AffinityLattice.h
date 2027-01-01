#pragma once

// Boolean lattice over a CPU affinity bitmask: the powerset of the core
// ids 0 through kMaxCore.  leq is set inclusion, join is union and meet
// is intersection.  bottom admits no core and top admits every core, so
// a larger set sits higher and is the more permissive claim.
//
// The mask holds every CPU that a cpu_set_t can name.  cpu_capacity fixes
// the width at 1024 cores, which is CPU_SETSIZE of glibc, and
// fixy/os/CpuPinned.h asserts that the two widths agree.  So a runtime pin
// to one CPU goes through a mask with no loss.
//
// The backing store is a plain array of words rather than a
// std::bitset.  A bitset is functionally equivalent, but its
// implementation is not guaranteed trivially relocatable, and this type
// is the grade of a layout-critical carrier.

#include <foundation/algebra/Graded.h>
#include <foundation/algebra/Lattice.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Id.h>
#include <foundation/core/Text.h>

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace foundation::algebra::lattices {

// The index of a CPU, as the kernel numbers the CPUs from zero.  An index is
// no integer, and its number comes out only through raw().  A walk of an
// AffinityMask gives the index of each CPU of the mask.
struct CpuIndexTag final {};
using CpuIndex = ::foundation::core::Id<CpuIndexTag, std::uint32_t>;

// The count of the CPUs that an AffinityMask can name: the ids 0 to 1023, the
// CPU_SETSIZE of glibc.  It is the one cap of a CPU id in the tree.  A reader
// of a CPU list or of a sysfs tree refuses a CPU at or past it with a typed
// refusal, and never cuts the set.  To raise it, write a pin door with a
// dynamic cpusetsize (CPU_ALLOC_SIZE) first, because the pin doors of
// fixy/os/Sched.h pass the kernel a mask of this width.
inline constexpr std::size_t cpu_capacity = 1024;

struct AffinityMask {
    static constexpr std::size_t kWords = cpu_capacity / 64;
    static constexpr std::size_t kBits = kWords * 64;
    static constexpr std::uint16_t kMaxCore = static_cast<std::uint16_t>(kBits - 1);

    std::array<std::uint64_t, kWords> words{};

    [[nodiscard]] constexpr bool operator==(AffinityMask const&) const noexcept = default;
    [[nodiscard]] constexpr auto operator<=>(AffinityMask const&) const noexcept = default;

    // A core index past the mask width would index outside the word
    // array.  The checks on this factory, on contains and on range fence
    // that.  They guard memory, so each one holds under each contract
    // semantic.  A failed check also stops a constant evaluation, so every
    // static assertion in the check file of this header is a real test of
    // the bound.
    [[nodiscard]] static constexpr AffinityMask single(std::uint16_t core) noexcept {
        CRUCIBLE_FATAL_INVARIANT(::foundation::decide::in_range<std::uint16_t>(core, 0, kMaxCore));
        Words bits{};
        bits.word[core / 64] = std::uint64_t{1} << (core % 64);
        return of_words_(bits);
    }

    [[nodiscard]] constexpr bool contains(std::uint16_t core) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(::foundation::decide::in_range<std::uint16_t>(core, 0, kMaxCore));
        return (word_at_(core / 64U) & (std::uint64_t{1} << (core % 64))) != 0;
    }

    // True when the mask holds the CPU.  A CPU past kMaxCore is in no mask.
    [[nodiscard]] constexpr bool holds(CpuIndex cpu) const noexcept {
        return cpu.raw() <= kMaxCore && contains(::foundation::core::wrapping_narrow<std::uint16_t>(cpu.raw()));
    }

    // The mask with each CPU but this one.  A CPU past kMaxCore is in no mask, so the mask stays then.
    [[nodiscard]] constexpr AffinityMask without(CpuIndex cpu) const noexcept {
        Words rest = words_();
        if (cpu.raw() <= kMaxCore) rest.word[cpu.raw() / 64] &= ~(std::uint64_t{1} << (cpu.raw() % 64));
        return of_words_(rest);
    }

    [[nodiscard]] constexpr std::uint16_t popcount() const noexcept {
        std::uint16_t count = 0;
        for (auto w : words) {
            count = static_cast<std::uint16_t>(count + ::foundation::core::popcount(w));
        }
        return count;
    }

    // An assumption that first_core <= last_core lets the optimizer write the
    // word of first_core before the first compare of the loop.  So the order
    // of the two cores guards memory too.
    [[nodiscard]] static constexpr AffinityMask range(std::uint16_t first_core, std::uint16_t last_core) noexcept {
        CRUCIBLE_FATAL_INVARIANT(first_core <= last_core);
        CRUCIBLE_FATAL_INVARIANT(::foundation::decide::in_range<std::uint16_t>(last_core, 0, kMaxCore));
        Words bits{};
        for (std::uint16_t c = first_core; c <= last_core; ++c) {
            bits.word[c / 64] |= std::uint64_t{1} << (c % 64);
        }
        // The loop writes each core from first_core to last_core.  The check
        // file proves the count at the edges of each word and of the mask.
        return of_words_(bits);
    }

    // The position past the last core, where a walk ends: kBits.
    static constexpr std::uint32_t kEndCore = 1024;

    // The position of a walk over the CPUs of a mask, in increasing order
    // (begin and end below): the word of the next CPU, and the bits of that
    // word from that CPU on.  The cursor reads the mask that it names, so the
    // mask lives for the walk.  A cursor stands on a CPU of the mask or on
    // kEndCore: the constructor moves from to the first CPU of the mask at
    // from or past it.
    class Cursor {
    public:
        constexpr Cursor(AffinityMask const& mask, std::uint32_t from) noexcept : mask_{&mask} {
            if (from >= kEndCore) return;
            word_ = from / 64;
            bits_ = mask.word_at_(word_) & (~std::uint64_t{0} << (from % 64));
            settle_();
        }

        [[nodiscard]] constexpr CpuIndex operator*() const noexcept { return CpuIndex{core_}; }

        // Clears the bit of this CPU, and moves to the next bit of the word or
        // to the next word with a bit.
        constexpr Cursor& operator++() noexcept {
            bits_ &= bits_ - 1;
            settle_();
            return *this;
        }

        [[nodiscard]] constexpr bool operator==(Cursor const& other) const noexcept { return core_ == other.core_; }

    private:
        // Moves past each word with no bit, and names the lowest bit of the
        // word, or kEndCore past the last word.
        constexpr void settle_() noexcept {
            while (bits_ == 0) {
                ++word_;
                if (word_ >= kWords) {
                    core_ = kEndCore;
                    return;
                }
                bits_ = mask_->word_at_(word_);
            }
            core_ = word_ * 64 + ::foundation::core::wrapping_narrow<std::uint32_t>(__builtin_ctzg(bits_));
        }

        AffinityMask const* mask_ = nullptr;
        std::uint32_t word_ = 0;
        std::uint64_t bits_ = 0;
        std::uint32_t core_ = kEndCore;
    };

    // The CPUs of the mask in increasing order, for a range-for:
    // for (CpuIndex cpu : mask).  Complexity: O(kWords + the CPUs of the
    // mask) for the whole walk, with the count of the trailing zeros of each
    // word.
    [[nodiscard]] constexpr Cursor begin() const noexcept { return Cursor{*this, 0}; }
    [[nodiscard]] constexpr Cursor end() const noexcept { return Cursor{*this, kEndCore}; }

    // True when the mask holds no CPU.
    [[nodiscard]] constexpr bool is_empty() const noexcept { return *this == AffinityMask{}; }

    // The lowest CPU of the mask, or no value for an empty mask.  Complexity:
    // O(kWords).
    [[nodiscard]] constexpr ::foundation::core::Option<CpuIndex> first() const noexcept {
        Cursor const lowest = begin();
        if (lowest == end()) return ::foundation::core::none;
        return ::foundation::core::Option<CpuIndex>::some(*lowest);
    }

    // The highest CPU of the mask, or no value for an empty mask.
    // Complexity: O(kWords).
    [[nodiscard]] constexpr ::foundation::core::Option<CpuIndex> last() const noexcept {
        for (std::uint32_t word = kWords; word > 0; --word) {
            std::uint64_t const bits = word_at_(word - 1);
            if (bits == 0) continue;
            std::uint32_t const top = ::foundation::core::wrapping_narrow<std::uint32_t>(63 - __builtin_clzg(bits));
            return ::foundation::core::Option<CpuIndex>::some(CpuIndex{(word - 1) * 64 + top});
        }
        return ::foundation::core::none;
    }

private:
    friend struct AffinityLattice;

    // The words of a mask as a plain array.  The code of the mask and of its
    // lattice reads and writes a word through it, and not through the
    // subscript of std::array, whose assertion of a debug build calls a
    // function of libstdc++.  Each caller keeps the position below kWords.
    struct Words {
        std::uint64_t word[kWords]{};
    };

    [[nodiscard]] constexpr Words words_() const noexcept { return __builtin_bit_cast(Words, *this); }

    [[nodiscard]] static constexpr AffinityMask of_words_(Words const& bits) noexcept {
        return __builtin_bit_cast(AffinityMask, bits);
    }

    // The word at the position.
    [[nodiscard]] constexpr std::uint64_t word_at_(std::uint32_t position) const noexcept {
        return words_().word[position];
    }
};

// The mask of the one CPU, or no value for a CPU past AffinityMask::kMaxCore.
[[nodiscard]] constexpr ::foundation::core::Option<AffinityMask> mask_of_cpu(CpuIndex cpu) noexcept {
    if (cpu.raw() > AffinityMask::kMaxCore) return ::foundation::core::none;
    return ::foundation::core::Option<AffinityMask>::some(
        AffinityMask::single(::foundation::core::wrapping_narrow<std::uint16_t>(cpu.raw())));
}

struct AffinityLattice {
    using element_type = AffinityMask;

    // A larger mask says less about where the thread runs, and it is the
    // weaker claim.
    static constexpr ClaimOrientation claim_orientation = ClaimOrientation::weaker_is_higher;

    [[nodiscard]] static constexpr element_type bottom() noexcept { return element_type{}; }
    [[nodiscard]] static constexpr element_type top() noexcept {
        AffinityMask::Words bits{};
        for (std::uint64_t& w : bits.word)
            w = std::numeric_limits<std::uint64_t>::max();
        return AffinityMask::of_words_(bits);
    }
    [[nodiscard]] static constexpr bool leq(element_type a, element_type b) noexcept {
        AffinityMask::Words const lower = a.words_();
        AffinityMask::Words const upper = b.words_();
        for (std::size_t i = 0; i < AffinityMask::kWords; ++i) {
            if ((lower.word[i] & upper.word[i]) != lower.word[i]) return false;
        }
        return true;
    }
    [[nodiscard]] static constexpr element_type join(element_type a, element_type b) noexcept {
        AffinityMask::Words bits = a.words_();
        AffinityMask::Words const other = b.words_();
        for (std::size_t i = 0; i < AffinityMask::kWords; ++i) {
            bits.word[i] |= other.word[i];
        }
        return AffinityMask::of_words_(bits);
    }
    [[nodiscard]] static constexpr element_type meet(element_type a, element_type b) noexcept {
        AffinityMask::Words bits = a.words_();
        AffinityMask::Words const other = b.words_();
        for (std::size_t i = 0; i < AffinityMask::kWords; ++i) {
            bits.word[i] &= other.word[i];
        }
        return AffinityMask::of_words_(bits);
    }
    // The CPUs of a that b does not hold: the relative complement of b in a.
    // The meet of the result and b is the bottom, and the join of the result
    // and the meet of a and b is a.  Complexity: O(kWords).
    [[nodiscard]] static constexpr element_type difference(element_type a, element_type b) noexcept {
        AffinityMask::Words bits = a.words_();
        AffinityMask::Words const other = b.words_();
        for (std::size_t i = 0; i < AffinityMask::kWords; ++i) {
            bits.word[i] &= ~other.word[i];
        }
        return AffinityMask::of_words_(bits);
    }

    // A timestamp-counter read is sound only when the thread cannot
    // migrate, so a pin proof tests the mask for exactly one core.
    [[nodiscard]] static constexpr bool is_singleton(element_type m) noexcept { return m.popcount() == 1; }

    [[nodiscard]] static consteval ::foundation::core::TextView name() noexcept { return "AffinityLattice"; }
};

}  // namespace foundation::algebra::lattices
