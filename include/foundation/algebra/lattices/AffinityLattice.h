#pragma once

// Boolean lattice over a CPU affinity bitmask: the powerset of the core
// ids 0 through kMaxCore.  leq is set inclusion, join is union and meet
// is intersection.  bottom admits no core and top admits every core, so
// a larger set sits higher and is the more permissive claim.
//
// The mask holds every CPU that a cpu_set_t can name.  kWords fixes the
// width at 1024 cores, which is CPU_SETSIZE of glibc, and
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
#include <foundation/core/Text.h>

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace foundation::algebra::lattices {

struct AffinityMask {
    static constexpr std::size_t kWords = 16;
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
        AffinityMask m{};
        m.words[core / 64] = std::uint64_t{1} << (core % 64);
        return m;
    }

    [[nodiscard]] constexpr bool contains(std::uint16_t core) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(::foundation::decide::in_range<std::uint16_t>(core, 0, kMaxCore));
        return (words[core / 64] & (std::uint64_t{1} << (core % 64))) != 0;
    }

    [[nodiscard]] constexpr std::uint16_t popcount() const noexcept {
        std::uint16_t count = 0;
        for (auto w : words) {
            count = static_cast<std::uint16_t>(count + __builtin_popcountll(w));
        }
        return count;
    }

    // An assumption that first_core <= last_core lets the optimizer write the
    // word of first_core before the first compare of the loop.  So the order
    // of the two cores guards memory too.
    [[nodiscard]] static constexpr AffinityMask range(std::uint16_t first_core, std::uint16_t last_core) noexcept {
        CRUCIBLE_FATAL_INVARIANT(first_core <= last_core);
        CRUCIBLE_FATAL_INVARIANT(::foundation::decide::in_range<std::uint16_t>(last_core, 0, kMaxCore));
        AffinityMask m{};
        for (std::uint16_t c = first_core; c <= last_core; ++c) {
            m.words[c / 64] |= std::uint64_t{1} << (c % 64);
        }
        // The loop writes each core from first_core to last_core.  The check
        // file proves the count at the edges of each word and of the mask.
        return m;
    }

    // The position past the last core, where a walk ends: kBits.
    static constexpr std::uint16_t kEndCore = 1024;

    // The position of a walk over the cores of a mask, in increasing order
    // (begin and end below).  The cursor reads the mask that it names, so
    // the mask lives for the walk.  A cursor stands on a core of the mask or
    // on kEndCore: the constructor moves from to the first core of the mask
    // at from or past it.
    class Cursor {
    public:
        constexpr Cursor(AffinityMask const& mask, std::uint16_t from) noexcept
            : mask_{&mask}, core_{mask.first_core_from_(from)} {}

        [[nodiscard]] constexpr std::uint16_t operator*() const noexcept { return core_; }

        constexpr Cursor& operator++() noexcept {
            std::uint16_t next = core_;
            ++next;
            core_ = mask_->first_core_from_(next);
            return *this;
        }

        [[nodiscard]] constexpr bool operator==(Cursor const& other) const noexcept { return core_ == other.core_; }

    private:
        AffinityMask const* mask_ = nullptr;
        std::uint16_t core_ = kEndCore;
    };

    // The cores of the mask in increasing order, for a range-for:
    // for (std::uint16_t core : mask).  Complexity: O(kBits) for the whole
    // walk, one test of each core.
    [[nodiscard]] constexpr Cursor begin() const noexcept { return Cursor{*this, 0}; }
    [[nodiscard]] constexpr Cursor end() const noexcept { return Cursor{*this, kEndCore}; }

private:
    // The first core of the mask at from or past it, or kEndCore when the
    // mask holds no such core.
    [[nodiscard]] constexpr std::uint16_t first_core_from_(std::uint16_t from) const noexcept {
        for (std::uint16_t core = from; core <= kMaxCore; ++core) {
            if (contains(core)) return core;
        }
        return kEndCore;
    }
};

struct AffinityLattice {
    using element_type = AffinityMask;

    // A larger mask says less about where the thread runs, and it is the
    // weaker claim.
    static constexpr ClaimOrientation claim_orientation = ClaimOrientation::weaker_is_higher;

    [[nodiscard]] static constexpr element_type bottom() noexcept { return element_type{}; }
    [[nodiscard]] static constexpr element_type top() noexcept {
        element_type m{};
        for (auto& w : m.words)
            w = std::numeric_limits<std::uint64_t>::max();
        return m;
    }
    [[nodiscard]] static constexpr bool leq(element_type a, element_type b) noexcept {
        for (std::size_t i = 0; i < AffinityMask::kWords; ++i) {
            if ((a.words[i] & b.words[i]) != a.words[i]) return false;
        }
        return true;
    }
    [[nodiscard]] static constexpr element_type join(element_type a, element_type b) noexcept {
        element_type r{};
        for (std::size_t i = 0; i < AffinityMask::kWords; ++i) {
            r.words[i] = a.words[i] | b.words[i];
        }
        return r;
    }
    [[nodiscard]] static constexpr element_type meet(element_type a, element_type b) noexcept {
        element_type r{};
        for (std::size_t i = 0; i < AffinityMask::kWords; ++i) {
            r.words[i] = a.words[i] & b.words[i];
        }
        return r;
    }

    // A timestamp-counter read is sound only when the thread cannot
    // migrate, so a pin proof tests the mask for exactly one core.
    [[nodiscard]] static constexpr bool is_singleton(element_type m) noexcept { return m.popcount() == 1; }

    [[nodiscard]] static consteval ::foundation::core::TextView name() noexcept { return "AffinityLattice"; }
};

}  // namespace foundation::algebra::lattices
