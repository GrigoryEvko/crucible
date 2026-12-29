// Splits of an owned region into shards: the chunk arithmetic for an
// exact, an uneven and a short region, and the rebuild of the whole
// through the frame door split_in.

#include "owned_region.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace test_owned_region {

void test_split_into_chunk_math(TestRunnerCtx const& test) {
    Arena arena = region_arena();
    auto perm = mint_permission_root<DataA>();
    using Brand = decltype(perm)::brand_type;
    auto region = OwnedRegion<std::uint64_t, DataA, Brand>::adopt(
        test_alloc_token(), arena, ::foundation::core::ElementCount{1000}, std::move(perm));

    // Each element holds its own index, so a shard's contents identify
    // the offset it was cut from.
    auto seeded = ::fixy::with_mut(std::move(region), [](auto run) noexcept {
        std::uint64_t position = 0;
        for (std::uint64_t& element : run)
            element = position++;
    });

    auto whole = ::fixy::split_in<8>(std::move(seeded), [&test](auto shards) noexcept {
        auto const& s0 = shards.at(::foundation::core::index<0>());
        auto const& s1 = shards.at(::foundation::core::index<1>());
        auto const& s3 = shards.at(::foundation::core::index<3>());
        auto const& s7 = shards.at(::foundation::core::index<7>());

        // 1000 over 8 divides exactly, so every shard is the same size.
        CRUCIBLE_TEST_ASSERT(test, s0.size() == 125);
        CRUCIBLE_TEST_ASSERT(test, s1.size() == 125);
        CRUCIBLE_TEST_ASSERT(test, s7.size() == 125);

        // The shards are views into one buffer, not copies, which is what
        // reading the seeded indices back at the right offsets shows.
        auto const holds_run_from = [](auto const& shard, std::uint64_t first) noexcept {
            std::uint64_t expected = first;
            for (std::uint64_t const element : ::fixy::mint_borrowed(shard)) {
                if (element != expected) return false;
                ++expected;
            }
            return expected == first + 125;
        };
        CRUCIBLE_TEST_ASSERT(test, holds_run_from(s0, 0));
        CRUCIBLE_TEST_ASSERT(test, holds_run_from(s1, 125));
        CRUCIBLE_TEST_ASSERT(test, holds_run_from(s7, 875));

        // Each shard carries its own slice index in its tag.
        static_assert(std::remove_cvref_t<decltype(s3)>::tag_type::index == 3);
        static_assert(std::is_same_v<typename std::remove_cvref_t<decltype(s3)>::tag_type::parent_type, DataA>);
        return shards;
    });
    ::foundation::linear::drop(std::move(whole).release());
}

void test_split_uneven(TestRunnerCtx const& test) {
    Arena arena = region_arena();
    auto perm = mint_permission_root<DataA>();
    using Brand = decltype(perm)::brand_type;
    auto region = OwnedRegion<std::uint64_t, DataA, Brand>::adopt(
        test_alloc_token(), arena, ::foundation::core::ElementCount{1001}, std::move(perm));
    // Each element holds its own position, so the elements of a shard tell
    // the range that the split gave it.
    auto seeded = ::fixy::with_mut(std::move(region), [](auto run) noexcept {
        std::uint64_t position = 0;
        for (std::uint64_t& element : run)
            element = position++;
    });

    auto whole = ::fixy::split_in<8>(std::move(seeded), [&test](auto shards) noexcept {
        auto const& s0 = shards.at(::foundation::core::index<0>());
        auto const& s1 = shards.at(::foundation::core::index<1>());
        auto const& s6 = shards.at(::foundation::core::index<6>());
        auto const& s7 = shards.at(::foundation::core::index<7>());

        // 1001 over 8 leaves a remainder of one, so the first shard takes one
        // element more than the 125 that each other shard takes.
        CRUCIBLE_TEST_ASSERT(test, s0.size() == 126);
        CRUCIBLE_TEST_ASSERT(test, s1.size() == 125);
        CRUCIBLE_TEST_ASSERT(test, s6.size() == 125);
        CRUCIBLE_TEST_ASSERT(test, s7.size() == 125);
        CRUCIBLE_TEST_ASSERT(test, holds_positions_from(s0, 0));
        CRUCIBLE_TEST_ASSERT(test, holds_positions_from(s1, 126));
        CRUCIBLE_TEST_ASSERT(test, holds_positions_from(s7, 1001 - 125));
        return shards;
    });
    ::foundation::linear::drop(std::move(whole).release());
}

void test_split_smaller_than_n(TestRunnerCtx const& test) {
    Arena arena = region_arena();
    auto perm = mint_permission_root<DataA>();
    using Brand = decltype(perm)::brand_type;
    auto region = OwnedRegion<std::uint64_t, DataA, Brand>::adopt(test_alloc_token(), arena,
                                                                  ::foundation::core::ElementCount{5}, std::move(perm));
    auto seeded = ::fixy::with_mut(std::move(region), [](auto run) noexcept {
        std::uint64_t position = 0;
        for (std::uint64_t& element : run)
            element = position++;
    });

    auto whole = ::fixy::split_in<8>(std::move(seeded), [&test](auto shards) noexcept {
        auto const& s0 = shards.at(::foundation::core::index<0>());
        auto const& s4 = shards.at(::foundation::core::index<4>());
        auto const& s5 = shards.at(::foundation::core::index<5>());
        auto const& s6 = shards.at(::foundation::core::index<6>());
        auto const& s7 = shards.at(::foundation::core::index<7>());

        // With fewer elements than shards, each of the first five shards takes
        // one element, and the last three are empty.  The check file of
        // fixy/OwnedRegion.h proves that each empty shard starts at the end of
        // the region, not past it.
        CRUCIBLE_TEST_ASSERT(test, s0.size() == 1);
        CRUCIBLE_TEST_ASSERT(test, s4.size() == 1);
        CRUCIBLE_TEST_ASSERT(test, s5.size() == 0);
        CRUCIBLE_TEST_ASSERT(test, s6.size() == 0);
        CRUCIBLE_TEST_ASSERT(test, s7.size() == 0);
        CRUCIBLE_TEST_ASSERT(test, s5.empty());
        CRUCIBLE_TEST_ASSERT(test, holds_positions_from(s0, 0));
        CRUCIBLE_TEST_ASSERT(test, holds_positions_from(s4, 4));
        return shards;
    });
    ::foundation::linear::drop(std::move(whole).release());
}

// One shard of 800 elements in 8 shards: it holds the 100 positions of the
// range of its slice index.
template <typename Shard>
void check_slice_range(TestRunnerCtx const& test, Shard const& shard) {
    constexpr std::size_t shard_index = Shard::tag_type::index;
    CRUCIBLE_TEST_ASSERT(test, shard.size() == 100);
    CRUCIBLE_TEST_ASSERT(test, holds_positions_from(shard, shard_index * 100));
}

// The join, spelled out once: every shard holds the positions of its own
// range, and the body gives the shards back to split_in, which folds their
// Slice permissions back into the parent's.  The scan of the shards shows
// both that no two shards hold one element and that each element is in a
// shard.
void test_split_then_rebuild_through_recombine(TestRunnerCtx const& test) {
    Arena arena = region_arena();
    constexpr std::size_t N = 800;  // 8 × 100, exact division
    auto perm = mint_permission_root<DataA>();
    using Whole = OwnedRegion<std::uint64_t, DataA, decltype(perm)::brand_type>;
    auto region = Whole::adopt(test_alloc_token(), arena, ::foundation::core::ElementCount{N}, std::move(perm));

    // Each element holds its own position, so the elements of a shard tell
    // the range that the split gave it.
    auto seeded = ::fixy::with_mut(std::move(region), [](auto run) noexcept {
        std::uint64_t position = 0;
        for (std::uint64_t& element : run)
            element = position++;
    });

    ::foundation::core::View<std::uint64_t const> const all = ::fixy::mint_borrowed(seeded);
    const std::size_t count = seeded.size();

    auto recombined = ::fixy::split_in<8>(std::move(seeded), [&test](auto shards) noexcept {
        [&test, &shards]<std::size_t... Is>(std::index_sequence<Is...>) {
            (check_slice_range(test, shards.at(::foundation::core::index<Is>())), ...);
        }(std::make_index_sequence<8>{});
        return shards;
    });

    // The rebuild derives the base and the count from the shards rather than
    // being told, so check it recovered the extent the split started from.
    CRUCIBLE_TEST_ASSERT(test, starts_at(all, recombined, 0));
    CRUCIBLE_TEST_ASSERT(test, recombined.size() == count);
    CRUCIBLE_TEST_ASSERT(test, recombined.size() == N);
    CRUCIBLE_TEST_ASSERT(test, holds_positions_from(recombined, 0));
}

// The frame door of a split: the body writes each shard, gives the Record of
// the shards back, and the door rebuilds the whole.  A body that gives a
// value beside the shards gives the value beside the whole.
void test_split_in_rebuilds_the_region(TestRunnerCtx const& test) {
    Arena arena = region_arena();
    constexpr std::size_t N = 800;
    auto perm = mint_permission_root<DataA>();
    using Whole = OwnedRegion<std::uint64_t, DataA, decltype(perm)::brand_type>;
    auto region = Whole::adopt(test_alloc_token(), arena, ::foundation::core::ElementCount{N}, std::move(perm));
    ::foundation::core::View<std::uint64_t const> const all = ::fixy::mint_borrowed(region);

    auto seeded = ::fixy::split_in<2>(std::move(region), [](auto shards) noexcept {
        auto [low, high] = std::move(shards);
        auto low_written = ::fixy::with_mut(std::move(low), [](auto run) noexcept {
            std::uint64_t position = 0;
            for (std::uint64_t& element : run)
                element = position++;
        });
        auto high_written = ::fixy::with_mut(std::move(high), [](auto run) noexcept {
            std::uint64_t position = N / 2;
            for (std::uint64_t& element : run)
                element = position++;
        });
        return decltype(shards){std::move(low_written), std::move(high_written)};
    });
    CRUCIBLE_TEST_ASSERT(test, starts_at(all, seeded, 0));
    CRUCIBLE_TEST_ASSERT(test, seeded.size() == N);
    CRUCIBLE_TEST_ASSERT(test, holds_positions_from(seeded, 0));

    auto [low_size, rebuilt] = ::fixy::split_in<2>(std::move(seeded), [](auto shards) noexcept {
        std::size_t const size = shards.at(::foundation::core::index<0>()).size();
        return ::foundation::core::Record<std::size_t, decltype(shards)>{size, std::move(shards)};
    });
    CRUCIBLE_TEST_ASSERT(test, low_size == N / 2);
    CRUCIBLE_TEST_ASSERT(test, rebuilt.size() == N);
    CRUCIBLE_TEST_ASSERT(test, holds_positions_from(rebuilt, 0));
    ::foundation::linear::drop(std::move(rebuilt).release());
}

}  // namespace test_owned_region
