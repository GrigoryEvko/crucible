#pragma once

// The memory forms of the level of a unit, over Views
// (foundation/core/MemoryForms.h).
//
//   copy_bytes_of_level(to, from)        the bytes of from in to, two runs of
//                                        one count, also when they overlap
//   fill_bytes_of_level(to, value)       value in each byte of to
//   compare_bytes_of_level(left, right)  the int of memcmp of two runs of one
//                                        count: the difference of the first
//                                        two different bytes, or 0
//   memory_stream_bytes()                the count from which a copy of two
//                                        runs apart stores past the caches,
//                                        the start fact of the memory forms,
//                                        or kNoStreamStart before its start
//                                        step and on a core with no start
//                                        (foundation/os/StreamStart.h)
//   memory_clear_bytes()                 the count from which a clear of memory
//                                        that its owner takes next stores past
//                                        the caches, or kNoStreamStart in the
//                                        same cases
//   MemoryLine                           a line of eight words at an address
//                                        that is a multiple of 64
//   PastCacheStores                      a run of stores of lines past the
//                                        caches, which fences them at its end
//
// The C symbols memcpy, memmove, memset and memcmp of a program run the forms
// of the level of its build (src/foundation/os/Memory.cpp).  These doors run
// the forms of the level of the unit that calls them, because the forms are in
// the inline namespace CRUCIBLE_SIMD_TARGET.  So a program with units of
// several levels runs the forms of each level, and a program of one level runs
// the forms of that level, as each program of the harness of the forms does
// (test/foundation/memory_harness.h).  Two counts that differ give
// LengthMismatch, and the copy then writes nothing.  Complexity: linear in
// the count.

#include <foundation/core/MemoryForms.h>
#include <foundation/core/Region.h>

#include <cstdint>

namespace foundation::os {

// The start fact of the memory forms of the library of the caller.  One
// acquire load.
[[nodiscard]] inline std::size_t memory_stream_bytes() noexcept {
    return __atomic_load_n(&detail::memory_starts_.copy, __ATOMIC_ACQUIRE);
}

// The start fact of a clear of the library of the caller.  One acquire load.
[[nodiscard]] inline std::size_t memory_clear_bytes() noexcept {
    return __atomic_load_n(&detail::memory_starts_.clear, __ATOMIC_ACQUIRE);
}

inline namespace CRUCIBLE_SIMD_TARGET {

[[nodiscard]] inline core::Result<core::Unit, core::LengthMismatch>
copy_bytes_of_level(core::View<std::uint8_t> to, core::View<std::uint8_t const> from) noexcept {
    if (to.size() != from.size()) return core::err(core::LengthMismatch{});
    detail::copy_bytes_(first_of_(core::detail::BaseLayerRead{}, to), first_of_(core::detail::BaseLayerRead{}, from),
                        to.size());
    return core::Unit{};
}

inline void fill_bytes_of_level(core::View<std::uint8_t> to, std::uint8_t value) noexcept {
    detail::fill_bytes_(first_of_(core::detail::BaseLayerRead{}, to), value, to.size());
}

[[nodiscard]] inline core::Result<int, core::LengthMismatch>
compare_bytes_of_level(core::View<std::uint8_t const> left, core::View<std::uint8_t const> right) noexcept {
    if (left.size() != right.size()) return core::err(core::LengthMismatch{});
    return detail::compare_bytes_(first_of_(core::detail::BaseLayerRead{}, left),
                                  first_of_(core::detail::BaseLayerRead{}, right), left.size());
}

class PastCacheStores;

// A line of 64 bytes at an address that is a multiple of 64, as eight words:
// the unit of a store past the caches.  A line copies as a plain value.
class alignas(64) MemoryLine {
public:
    static constexpr std::size_t word_count = 8;

    // The line of eight zero words.
    constexpr MemoryLine() noexcept = default;

    // The line with each word equal to word.
    explicit constexpr MemoryLine(std::uint64_t word) noexcept {
        for (std::uint64_t& slot : words_) {
            slot = word;
        }
    }

    // The eight words of the line.  The view borrows the line, so a view of a
    // temporary line is refused: it would dangle at the end of the full
    // expression.
    [[nodiscard]] constexpr core::View<std::uint64_t const, word_count> words() const& noexcept {
        return core::detail::view_of_array_(words_);
    }
    core::View<std::uint64_t const, word_count>
    words() const&& = delete("a view of a temporary MemoryLine points into an object that the full expression ends");

private:
    friend class PastCacheStores;

    std::uint64_t words_[word_count]{};
};

// A run of stores of lines past the caches: non-temporal stores, which write
// each line to memory through a buffer of write combining and read no line
// first.  Those stores are weakly ordered.  The end of the run fences them,
// so a release store after the run orders after each store of the run, as
// after a plain store.  The run has no copy and no move, so each of its
// stores ends in the scope that holds it.  On aarch64 each store goes
// through the caches, and the end fences nothing.
class PastCacheStores {
public:
    PastCacheStores() noexcept = default;
    PastCacheStores(PastCacheStores const&) = delete("the end of the run fences its stores in the scope of the run");
    PastCacheStores&
    operator=(PastCacheStores const&) = delete("the end of the run fences its stores in the scope of the run");
    ~PastCacheStores() { detail::fence_stores_past_caches_(); }

    // The words of value in the line to, past the caches.
    void store(MemoryLine& to, MemoryLine const& value) noexcept { detail::stream_line_(to.words_, value.words_); }
};

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace foundation::os
