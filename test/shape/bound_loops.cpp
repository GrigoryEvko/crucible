// The probes of the vector loops over a type that states a bound.
//
// check_bound_loops.py compiles this unit with its own command of the compile
// database, and it reads the vector loop of each probe.  Each run has a fixed
// extent, so no probe has code for a short run or for a rest of one.

#include <foundation/core/Index.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace crucible::shape {

namespace {

namespace core = ::foundation::core;

constexpr std::size_t kWords = 1024;
using Word = core::Ranged<0, 1000000>;

// A word whose read states its bound with a plain comparison.
struct ComparedWord final {
    std::uint32_t value = 0;

    [[nodiscard]] std::uint32_t raw() const noexcept {
        std::uint32_t const read = value;
        [[assume(read <= 1000000)]];
        return read;
    }
};

}  // namespace

// The sum of plain words: the loop that each other probe must equal.
[[gnu::used, gnu::noinline]] static std::uint32_t plain_sum(core::View<std::uint32_t const, kWords> run) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t const& element : run)
        sum += element;
    return sum;
}

// The sum of the words of a run of Ranged.
[[gnu::used, gnu::noinline]] static std::uint32_t ranged_sum(core::View<Word const, kWords> run) noexcept {
    std::uint32_t sum = 0;
    for (Word const& element : run)
        sum += element.raw();
    return sum;
}

// The control: the assume of a plain comparison keeps a branch in the loop.
[[gnu::used, gnu::noinline]] static std::uint32_t compared_sum(core::View<ComparedWord const, kWords> run) noexcept {
    std::uint32_t sum = 0;
    for (ComparedWord const& element : run)
        sum += element.raw();
    return sum;
}

}  // namespace crucible::shape
