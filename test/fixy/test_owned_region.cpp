// The claim these tests exist to support: several threads may write to
// one buffer, with no atomics and no locks in the worker bodies, and the
// result is still well defined.
//
// That holds because a split hands each worker a sub-region over a
// distinct range of the same buffer, the permission tags prove those
// ranges are disjoint, and the only synchronization is the join at the
// end of the fork.  So the tests below are mostly about disjointness and
// about the chunk arithmetic that produces it: every element written
// exactly once, nothing skipped, nothing touched twice.
//
// The join is spelled out once through the public door.  The arena is a
// bump allocator over a fixed block, which is all adopt reads of an arena.
//
// The test is several source files of one executable, so that no
// translation unit holds every test:
//
//   owned_region.h                the shared part
//   this file                     the compile-time properties, adopt,
//                                 the region scope door, the brand, the
//                                 oracle of the rebuild, the doors that
//                                 empty a region, the driver of every
//                                 total and count, and main
//   ..._split.cpp                 splits into shards and the rebuild of
//                                 the whole
//   ..._every_total_<k>.cpp       every total over the shard counts of
//                                 range k

#include "owned_region.h"

#include <fixy/Core.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <type_traits>
#include <utility>

namespace test_owned_region {

// The door refuses a proof type, and an aggregate that holds one.  The proof has
// a brand of its own, so the check names no erased identity.
struct ProofBrand final {};
using BrandedProof = ::foundation::permissions::Permission<DataA, ProofBrand>;
struct HoldsPermission {
    BrandedProof proof;
};
static_assert(::fixy::RegionArena<Arena, float> && !::fixy::RegionArena<Arena const, float>);
static_assert(!::fixy::RegionArena<Arena, BrandedProof>, "the door must refuse a proof type");
static_assert(!::fixy::RegionArena<Arena, HoldsPermission>,
              "the door must refuse an aggregate that holds a proof type");

namespace {

using ::fixy::check::expect_dies;
using ::fixy::check::pass;

// The report of the oracle of a rebuild from shards that do not tile one
// region.
constexpr ::fixy::TextView kRefusedRecombine{"foundation: fatal invariant failed: contiguous"};

// A lookalike declares the two member types that the extractors read, so
// a refusal of it is the constraint's and not a missing member's.
struct RegionLookalike {
    using value_type = int;
    using tag_type = DataA;
};
template <typename T>
concept HasRegionValue = requires { typename ::fixy::owned_region_value_t<T>; };
template <typename T>
concept HasRegionTag = requires { typename ::fixy::owned_region_tag_t<T>; };

void test_compile_time_properties() {
    // A region is a pointer and a count.  The permission token costs
    // nothing because it has no state to store.
    static_assert(sizeof(OwnedRegion<float, DataA>) == sizeof(float*) + sizeof(std::size_t));
    static_assert(sizeof(OwnedRegion<std::uint64_t, DataA>) == sizeof(std::uint64_t*) + sizeof(std::size_t));

    static_assert(!std::is_copy_constructible_v<OwnedRegion<float, DataA>>);
    static_assert(std::is_move_constructible_v<OwnedRegion<float, DataA>>);
    static_assert(std::is_nothrow_move_constructible_v<OwnedRegion<float, DataA>>);

    // One door: the constructor is private, and both factories take
    // the permission by rvalue.
    static_assert(!std::is_constructible_v<OwnedRegion<float, DataA>, float*, std::size_t,
                                           ::foundation::permissions::Permission<DataA>&&>);

    // The split relation is generated rather than written out, so these
    // three widths stand in for any N.
    static_assert(SplitsInto<DataA, Slice<DataA, 0, 2>, Slice<DataA, 1, 2>>);
    static_assert(SplitsInto<DataA, Slice<DataA, 0, 4>, Slice<DataA, 1, 4>, Slice<DataA, 2, 4>, Slice<DataA, 3, 4>>);
    static_assert(SplitsInto<DataA, Slice<DataA, 0, 8>, Slice<DataA, 1, 8>, Slice<DataA, 2, 8>, Slice<DataA, 3, 8>,
                             Slice<DataA, 4, 8>, Slice<DataA, 5, 8>, Slice<DataA, 6, 8>, Slice<DataA, 7, 8>>);

    // A part of the shards of a split is no split of the parent: the first
    // shard alone, a prefix, and a shard with an index past the count.
    static_assert(!SplitsInto<DataA, Slice<DataA, 0, 2>>);
    static_assert(!SplitsInto<DataA, Slice<DataA, 0, 4>, Slice<DataA, 1, 4>>);
    static_assert(!SplitsInto<DataA, Slice<DataA, 0, 2>, Slice<DataA, 2, 2>>);
    static_assert(!SplitsInto<DataA, Slice<DataA, 0, 2>, Slice<DataA, 1, 3>>);

    // The detection surface, with the cv-ref strip, and the two
    // extractors.
    using OR_int_x = OwnedRegion<int, DataA>;
    using OR_float_x = OwnedRegion<float, DataA>;
    using OR_int_y = OwnedRegion<int, DataB>;
    static_assert(::fixy::is_owned_region_v<OR_int_x>);
    static_assert(::fixy::is_owned_region_v<OR_float_x>);
    static_assert(::fixy::is_owned_region_v<OR_int_y>);
    static_assert(::fixy::is_owned_region_v<OR_int_x&>);
    static_assert(::fixy::is_owned_region_v<OR_int_x&&>);
    static_assert(::fixy::is_owned_region_v<OR_int_x const>);
    static_assert(::fixy::is_owned_region_v<OR_int_x const&>);
    static_assert(::fixy::is_owned_region_v<OR_int_x const&&>);
    static_assert(::fixy::is_owned_region_v<OR_int_x volatile>);
    static_assert(::fixy::is_owned_region_v<OR_int_x const volatile>);
    static_assert(!::fixy::is_owned_region_v<int>);
    static_assert(!::fixy::is_owned_region_v<int*>);
    static_assert(!::fixy::is_owned_region_v<int&>);
    static_assert(!::fixy::is_owned_region_v<int&&>);
    static_assert(!::fixy::is_owned_region_v<void>);
    static_assert(!::fixy::is_owned_region_v<DataA>);
    static_assert(::fixy::IsOwnedRegion<OR_int_y const&>);
    static_assert(std::is_same_v<::fixy::owned_region_value_t<OR_float_x&&>, float>);
    static_assert(std::is_same_v<::fixy::owned_region_tag_t<OR_int_y const&>, DataB>);
    static_assert(HasRegionValue<OR_int_x> && HasRegionTag<OR_int_x>);
    static_assert(!HasRegionValue<RegionLookalike> && !HasRegionTag<RegionLookalike>);
    static_assert(!HasRegionValue<int> && !HasRegionTag<void>);
}

void test_adopt_and_view(TestRunnerCtx const& test) {
    Arena arena = region_arena();
    auto perm = mint_permission_root<DataA>();
    using Brand = decltype(perm)::brand_type;
    auto region =
        OwnedRegion<float, DataA, Brand>::adopt(test_alloc_token(), arena, ::fixy::ElementCount{64}, std::move(perm));

    CRUCIBLE_TEST_ASSERT(test, region.size() == 64);
    CRUCIBLE_TEST_ASSERT(test, !region.empty());
    CRUCIBLE_TEST_ASSERT(test, ::fixy::mint_borrowed(region).size() == 64);

    // The frame door lends the run of the region to the body, and gives the
    // region back.
    auto written = ::fixy::with_mut(std::move(region), [](auto run) noexcept {
        CRUCIBLE_FATAL_INVARIANT(run.size() == 64);
        std::size_t position = 0;
        for (float& element : run)
            element = static_cast<float>(position++);
    });
    CRUCIBLE_TEST_ASSERT(test, written.size() == 64);
    // Compared as bits rather than as floats, because -Werror=float-equal
    // forbids the direct comparison.  These small integers survive the
    // round trip through float exactly, so the bit compare is sound.
    std::size_t place = 0;
    for (float const element : ::fixy::mint_borrowed(written)) {
        const std::uint32_t got = std::bit_cast<std::uint32_t>(element);
        const std::uint32_t exp = std::bit_cast<std::uint32_t>(static_cast<float>(place++));
        CRUCIBLE_TEST_ASSERT(test, got == exp);
    }
    CRUCIBLE_TEST_ASSERT(test, place == 64);
}

// A helper gives a region of the arena of its caller, and the mark states that borrow.
template <class Brand>
[[nodiscard]] OwnedRegion<std::uint64_t, DataA, Brand>
region_of(Arena& arena CRUCIBLE_LIFETIMEBOUND, ::fixy::ElementCount count,
          ::foundation::permissions::Permission<DataA, Brand>&& perm) noexcept {
    return ::fixy::mint_owned_region<std::uint64_t>(test_alloc_token(), arena, count, std::move(perm));
}
template <class Brand>
void region_of(Arena&& arena, ::fixy::ElementCount count,
               ::foundation::permissions::Permission<DataA, Brand>&& perm) = delete(CRUCIBLE_ARENA_TEMPORARY_REFUSAL);

// A region that a helper made ends inside the life of its arena, so it is a correct one.
void test_helper_gives_a_region_of_the_arena_of_its_caller(TestRunnerCtx const& test) {
    Arena arena = region_arena();
    auto region = region_of(arena, ::fixy::ElementCount{4}, mint_permission_root<DataA>());
    std::uint64_t sum = region.size();
    for (std::uint64_t const element : ::fixy::mint_borrowed(region))
        sum += element;
    CRUCIBLE_TEST_ASSERT(test, sum == 4);
    ::foundation::linear::drop(std::move(region).release());
}

// Two regions of one arena hold two runs, so no element of one lies in the run
// of the other, and each element of a fresh run holds the value of T{}.
void test_two_regions_of_one_arena_share_no_element(TestRunnerCtx const& test) {
    Arena arena = region_arena();
    auto first = ::fixy::mint_owned_region<std::uint64_t>(test_alloc_token(), arena, ::fixy::ElementCount{5},
                                                          mint_permission_root<DataA>());
    auto second = ::fixy::mint_owned_region<std::uint64_t>(test_alloc_token(), arena, ::fixy::ElementCount{3},
                                                           mint_permission_root<DataB>());
    ::foundation::core::View<std::uint64_t const> const one = ::fixy::mint_borrowed(first);
    ::foundation::core::View<std::uint64_t const> const two = ::fixy::mint_borrowed(second);
    CRUCIBLE_TEST_ASSERT(test, one.size() == 5 && two.size() == 3);
    CRUCIBLE_TEST_ASSERT(test, ::foundation::core::offset_of(one, two).is_none()
                                   && ::foundation::core::offset_of(two, one).is_none());
    for (std::uint64_t const element : one)
        CRUCIBLE_TEST_ASSERT(test, element == 0);
    for (std::uint64_t const element : two)
        CRUCIBLE_TEST_ASSERT(test, element == 0);
    ::foundation::linear::drop(std::move(first).release());
    ::foundation::linear::drop(std::move(second).release());
}

// The region scope door covers the run that the frame door of an array
// lends.  The region proves ownership of the bytes but does not own the
// storage, so a write through it lands in the array of the caller.
void test_region_scope_door_writes_its_storage(TestRunnerCtx const& test) {
    auto storage = ::fixy::mint_keyed(::fixy::fixed_array_owner<std::uint64_t, 6>,
                                      ::fixy::FixedArray<std::uint64_t, 6>{1, 2, 3, 4, 5, 6});
    storage.with_mut([&test](auto run) noexcept {
        auto [sum, back] = ::fixy::with_region<DataScope>(std::move(run), [](auto region) noexcept {
            auto written = ::fixy::with_mut(std::move(region), [](auto elements) noexcept {
                auto element = elements.get_mut(5).expect("the region holds six elements");
                *element = 60;
            });
            std::uint64_t total = 0;
            for (auto const value : ::fixy::mint_borrowed(written))
                total += value;
            return ::foundation::core::Record{total, std::move(written)};
        });
        static_cast<void>(back);
        CRUCIBLE_TEST_ASSERT(test, sum == 1 + 2 + 3 + 4 + 5 + 60);
    });
    CRUCIBLE_TEST_ASSERT(test, storage.read(::fixy::index<5>()) == 60);
}

// Every total from 0 to 64 into every shard count from 1 to 16.  A split
// that puts a shard past the end of its region, or leaves a gap between
// two shards, fails the offset check, and recombine aborts on it.  Each
// range of shard counts is in a source file of its own.
void test_split_and_recombine_every_total_and_count(TestRunnerCtx const& test) {
    split_and_recombine_every_total_of_counts_1_to_9(test);
    split_and_recombine_every_total_of_counts_10_to_13(test);
    split_and_recombine_every_total_of_counts_14_to_16(test);
}

// The brand travels with the region: a region minted from a branded
// permission carries that brand, so do the shards of its split, and the
// recombined whole carries it back out.  No conversion reaches the erased
// spelling from any of them.  A borrow of the region is a View, which
// names no brand.
void test_brand_travels_through_split_and_recombine(TestRunnerCtx const& test) {
    Arena arena = region_arena();
    auto perm = mint_permission_root<DataA>();
    using Brand = ::foundation::brand::brand_of_t<decltype(perm)>;
    auto region =
        ::fixy::mint_owned_region<std::uint64_t>(test_alloc_token(), arena, ::fixy::ElementCount{8}, std::move(perm));
    static_assert(std::is_same_v<decltype(region), OwnedRegion<std::uint64_t, DataA, Brand>>);
    using Region = decltype(region);

    auto borrow = ::fixy::mint_borrowed(region);
    static_assert(std::is_same_v<decltype(borrow), ::fixy::View<std::uint64_t const>>);
    CRUCIBLE_TEST_ASSERT(test, borrow.size() == 8);

    auto whole = ::fixy::split_in<2>(std::move(region), [&test](auto shards) noexcept {
        auto const& s0 = shards.at(::foundation::core::index<0>());
        auto const& s1 = shards.at(::foundation::core::index<1>());
        static_assert(::foundation::brand::SameBrand<std::remove_cvref_t<decltype(s0)>, Region>);
        static_assert(::foundation::brand::SameBrand<std::remove_cvref_t<decltype(s1)>, Region>);
        CRUCIBLE_TEST_ASSERT(test, s0.size() == 4 && s1.size() == 4);
        return shards;
    });
    static_assert(std::is_same_v<decltype(whole), OwnedRegion<std::uint64_t, DataA, Brand>>);
    static_assert(::foundation::brand::SameBrand<decltype(whole), Region>);
    CRUCIBLE_TEST_ASSERT(test, whole.size() == 8);
    CRUCIBLE_TEST_ASSERT(test, starts_at(borrow, whole, 0));
    static_assert(!std::is_constructible_v<OwnedRegion<std::uint64_t, DataA>, decltype(whole)&&>,
                  "a branded region does not erase");
}

// A body of split_in that moves a shard out of its Record leaves an empty
// shard at a null base there, so the chain of the shards breaks.  In a build
// with the test oracles the rebuild then ends the process.  In a Release
// build no run-time check reads the chain: the rules use-after-move and
// must-consume refuse such a body.  The body runs in a child through
// expect_dies of the Check family.
template <std::size_t KeptIndex>
void require_rebuild_aborts_without_shard(TestRunnerCtx const& test) {
    if constexpr (::foundation::has_test_oracles) {
        expect_dies(
            test,
            [] noexcept {
                Arena arena = region_arena();
                auto region = ::fixy::mint_owned_region<std::uint64_t>(
                    test_alloc_token(), arena, ::fixy::ElementCount{4}, mint_permission_root<DataA>());
                auto whole = ::fixy::split_in<2>(std::move(region), [](auto shards) noexcept {
                    auto kept = std::move(shards.at(::foundation::core::index<KeptIndex>()));
                    ::foundation::linear::drop(std::move(kept).release());
                    return shards;
                });
                ::foundation::linear::drop(std::move(whole).release());
            },
            kRefusedRecombine);
    }
}

void test_recombine_refuses_a_shard_moved_out_of_the_record(TestRunnerCtx const& test) {
    require_rebuild_aborts_without_shard<0>(test);
    require_rebuild_aborts_without_shard<1>(test);
}

// One mint site is one brand, so two regions from this helper are one
// type and one can be assigned to the other.
auto branded_at_one_site(Arena& arena, ::fixy::ElementCount count) {
    return ::fixy::mint_owned_region<std::uint64_t>(test_alloc_token(), arena, count, mint_permission_root<DataA>());
}

// Each door that consumes a region leaves it empty: the move, the split of
// split_in and the release.  No consumed region keeps the bytes that
// its successor owns.  A region has no move assignment, because the
// assignment would drop the token of the target.
void test_every_consuming_door_empties_the_region(TestRunnerCtx const& test) {
    Arena arena = region_arena();
    auto source = branded_at_one_site(arena, ::fixy::ElementCount{4});
    using Branded = decltype(source);
    ::foundation::core::View<std::uint64_t const> const all = ::fixy::mint_borrowed(source);

    Branded moved_into = std::move(source);
    CRUCIBLE_TEST_ASSERT(test, lies_outside(all, source));
    CRUCIBLE_TEST_ASSERT(test, starts_at(all, moved_into, 0) && moved_into.size() == 4);

    auto whole = ::fixy::split_in<2>(std::move(moved_into), [](auto shards) noexcept { return shards; });
    CRUCIBLE_TEST_ASSERT(test, lies_outside(all, moved_into));
    CRUCIBLE_TEST_ASSERT(test, starts_at(all, whole, 0) && whole.size() == 4);

    // The release door gives the token back, and the token adopts a fresh
    // run of the arena, which lies past the run of the released region.
    auto token = std::move(whole).release();
    CRUCIBLE_FATAL_INVARIANT(lies_outside(all, whole));
    auto readopted = Branded::adopt(test_alloc_token(), arena, ::fixy::ElementCount{4}, std::move(token));
    CRUCIBLE_FATAL_INVARIANT(::foundation::core::offset_of(all, ::fixy::mint_borrowed(readopted)).is_none()
                             && readopted.size() == 4);
}

// A zero-length request is the one arm of adopt that asks the arena for
// nothing.  The region it returns has to answer as empty on all three
// queries, because a null pointer with a non-zero count would read as a
// live region.
void test_adopt_zero_length(TestRunnerCtx const& test) {
    Arena arena = region_arena();
    auto perm = mint_permission_root<DataA>();
    using Brand = decltype(perm)::brand_type;
    auto region =
        OwnedRegion<int, DataA, Brand>::adopt(test_alloc_token(), arena, ::fixy::ElementCount{0}, std::move(perm));

    CRUCIBLE_TEST_ASSERT(test, region.empty());
    CRUCIBLE_TEST_ASSERT(test, region.size() == 0);
    CRUCIBLE_TEST_ASSERT(test, ::fixy::mint_borrowed(region).size() == 0);
    // The empty region is at a null base, so it lies inside each other run
    // with no address, and in no run that has one.
    CRUCIBLE_TEST_ASSERT(
        test, ::foundation::core::offset_of(::foundation::core::View<int const>{}, ::fixy::mint_borrowed(region))
                  == ::foundation::core::Option<std::size_t>::some(0uz));
}

}  // namespace

}  // namespace test_owned_region

using namespace test_owned_region;

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    pass(test, "test_owned_region:\n");

    test_compile_time_properties();  // pure compile-time

    test_adopt_zero_length(test);
    pass(test, "  test_adopt_zero_length: PASSED\n");
    test_adopt_and_view(test);
    pass(test, "  test_adopt_and_view: PASSED\n");
    test_helper_gives_a_region_of_the_arena_of_its_caller(test);
    pass(test, "  test_helper_gives_a_region_of_the_arena_of_its_caller: PASSED\n");
    test_two_regions_of_one_arena_share_no_element(test);
    pass(test, "  test_two_regions_of_one_arena_share_no_element: PASSED\n");
    test_region_scope_door_writes_its_storage(test);
    pass(test, "  test_region_scope_door_writes_its_storage: PASSED\n");
    test_split_into_chunk_math(test);
    pass(test, "  test_split_into_chunk_math: PASSED\n");
    test_split_uneven(test);
    pass(test, "  test_split_uneven: PASSED\n");
    test_split_smaller_than_n(test);
    pass(test, "  test_split_smaller_than_n: PASSED\n");
    test_split_and_recombine_every_total_and_count(test);
    pass(test, "  test_split_and_recombine_every_total_and_count: PASSED\n");
    test_split_then_rebuild_through_recombine(test);
    pass(test, "  test_split_then_rebuild_through_recombine: PASSED\n");
    test_split_in_rebuilds_the_region(test);
    pass(test, "  test_split_in_rebuilds_the_region: PASSED\n");
    test_brand_travels_through_split_and_recombine(test);
    pass(test, "  test_brand_travels_through_split_and_recombine: PASSED\n");
    test_recombine_refuses_a_shard_moved_out_of_the_record(test);
    pass(test, "  test_recombine_refuses_a_shard_moved_out_of_the_record: PASSED\n");
    test_every_consuming_door_empties_the_region(test);
    pass(test, "  test_every_consuming_door_empties_the_region: PASSED\n");
    pass(test, "test_owned_region: ALL PASSED\n");
    return 0;
}
