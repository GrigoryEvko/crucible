#pragma once

// The shared parts of the tests of fixy/concurrent/ParallelTree.h: the
// context of the threads, the allocation capability, the floats of probe E4,
// the compare of bits, and the counts of the runs.
//
// Each test runs a form with 1, 2, 4, 8 and 16 ranges, the cap of the factor
// of the parallelism rule.  The waiting parts of a count of ranges
// (waiting_ranges) give each range its own thread, so those runs use as many
// threads.  The independent parts of a count of ranges (independent_ranges)
// run one call of the ranges on the seats of a host of pool_host_rig.h and on
// the calling thread.  Each result must have the bits of the form of one
// thread of foundation/core.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/effects/Effect.h>

#include "../foundation/philox_stream.h"
#include "pool_host_rig.h"

#include <cstddef>
#include <cstdint>

namespace crucible::test::parallel_tree {

namespace eff = ::foundation::effects;

// The context of the forms: it owns Bg for the threads of the waiting parts,
// and Block for the park of the caller on the joins of a host.
using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block>>;

[[nodiscard]] inline ::foundation::core::Alloc test_alloc() noexcept { return eff::testing::test().alloc; }

// The waiting parts of a loop of count ranges, each range on a thread of its
// own.
[[nodiscard]] inline ::fixy::spawn::WaitingRanges<> waiting_ranges(std::uint32_t count) noexcept {
    return ::fixy::spawn::waiting_parts(::fixy::concurrent::RangeCount{count});
}

// The independent parts of a loop of count ranges on the seats of host, in
// place of the count of the parallelism rule.
template <class Host>
[[nodiscard]] ::fixy::spawn::IndependentParts<Host> independent_ranges(Host const& host, std::uint32_t count) noexcept {
    return ::fixy::spawn::independent_parts_of_shape(
        ::fixy::TestRunnerCtx{eff::testing::test()}, host,
        ::fixy::concurrent::CallShape{.most_ranges = ::fixy::concurrent::RangeCount{count}});
}

// A float with a random sign, a random mantissa and an exponent from -12 to
// 11, as probe E4 drew them: the association of a sum changes its bits.
[[nodiscard]] inline float draw_float(::crucible::test::PhiloxStream& stream) noexcept {
    std::uint64_t const bits = stream.next_wide();
    auto const mantissa = static_cast<std::uint32_t>(bits & 0x7FFFFFu);
    auto const exponent = static_cast<std::uint32_t>(127 + (bits >> 23) % 24 - 12);
    auto const sign = static_cast<std::uint32_t>((bits >> 40) & 1u);
    return ::fixy::bit_cast<float>((sign << 31) | (exponent << 23) | mantissa);
}

[[nodiscard]] inline ::foundation::core::HeapArray<float> draw_floats(std::size_t count, std::uint64_t seed) noexcept {
    ::crucible::test::PhiloxStream stream{seed};
    return ::foundation::core::mint_heap_array_with<float>(
        test_alloc(), ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"),
        [&stream](std::size_t) noexcept { return draw_float(stream); });
}

[[nodiscard]] inline bool same_bits(float left, float right) noexcept {
    return ::fixy::bit_cast<std::uint32_t>(left) == ::fixy::bit_cast<std::uint32_t>(right);
}

[[nodiscard]] inline bool same_runs(::foundation::core::View<float const> left,
                                    ::foundation::core::View<float const> right) noexcept {
    if (left.size() != right.size()) return false;
    for (auto const [first, second] : left.walk().try_zip(right.walk()).expect("the two runs have one count")) {
        if (!same_bits(*first, *second)) return false;
    }
    return true;
}

// The counts of the runs: no element, one, less than one grain, the counts
// around one grain, and 65 grains with a short last grain.
inline constexpr std::size_t kLongest = (std::size_t{1} << 20) + 7;
inline constexpr ::fixy::FixedArray<std::size_t, 7> kCounts{0, 1, 1000, 16383, 16384, 16385, kLongest};

// The counts of a run of the most threads: each run starts 16 threads, and a
// start costs about a millisecond under AddressSanitizer.
inline constexpr ::fixy::FixedArray<std::size_t, 3> kWideCounts{0, 16385, kLongest};

}  // namespace crucible::test::parallel_tree
