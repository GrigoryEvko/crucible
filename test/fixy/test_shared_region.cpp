// The three axes as one surface: a read that a brand, a share and an
// effect row all agree on.
//
// The static cells stand on what the type system refuses.  The runtime
// cells stand on what only a running program shows: that a read sees
// the bytes the region holds, that an upgrade waits for every share,
// and that two readers hold one region at once.

#include <fixy/SharedRegion.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Lifetime.h>
#include <foundation/Linear.h>
#include <foundation/core/BumpArena.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

// The tag of a singleton root has a stable identity, so it has external
// linkage.
namespace test_shared_region_singleton {
struct ErasedCache {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace test_shared_region_singleton

namespace {

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// A lend and an upgrade of a pool read the schedule, so the context holds
// Nondet.
using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Nondet>>;

struct Cache {
    using permission_row = eff::Row<>;
};
struct Spilled {
    using permission_row = eff::Row<eff::Effect::IO>;
};
// The tag of the regions of the region scope door.  A region scope door mints
// its tokens.
struct ScopedCache {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

// The arena of the regions of a root permission: a bump arena of the base,
// which gives each request a run that no other request holds.  Each element
// of a run holds the value-initialized T.
// The bump arena is the one member of the class, so it takes a member tag
// that the class nests.
class Arena {
    struct[[= ::foundation::brand::arena_member_brand{}]] Bump final {};

    ::foundation::core::BumpArena<Bump> bump_ = ::foundation::core::mint_bump_arena<Bump>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{std::size_t{1} << 12});

public:
    template <typename T>
        requires ::foundation::lifetime::ImplicitLifetimeThroughout<T>
    [[nodiscard]] ::fixy::View<T> alloc_array(eff::Alloc alloc, std::size_t count) noexcept {
        auto run = bump_.array(alloc, count, T{});
        // A plain View of an arena run: the View carries no brand of its arena.
        return run.view();
    }
};

// The allocation capability of the test context.
[[nodiscard]] eff::Alloc test_alloc() noexcept { return eff::testing::test().alloc; }

// The storage of count elements that hold first, first + 1, and on.
[[nodiscard]] ::fixy::HeapArray<std::uint64_t> storage_from(std::uint64_t first, std::size_t count) noexcept {
    return ::fixy::mint_heap_array_with<std::uint64_t>(
        test_alloc(), ::fixy::HeapCount<std::uint64_t>::expect_fits(count, "the count of the test fits a layout"),
        [first](std::size_t position) noexcept { return first + std::uint64_t{position}; });
}

// Writes first, first + 1, and on into the elements of a region, and gives
// the region back.  Complexity: O(region.size()).
template <typename Region>
[[nodiscard]] Region write_from(std::uint64_t first, Region region) noexcept {
    return ::fixy::with_mut(std::move(region), [first](auto run) noexcept {
        std::uint64_t value = first;
        for (std::uint64_t& element : run)
            element = value++;
    });
}

// The value that no cell of these tests holds.
constexpr std::uint64_t kNoCell = ~std::uint64_t{0};

// The element of a read at position through its element door, or kNoCell
// at or past the count of the read.
template <typename Read>
[[nodiscard]] std::uint64_t read_at(Read const& read, std::size_t position) noexcept {
    return read.with_element(
        position, [](std::uint64_t const& value) noexcept { return value; }, []() noexcept { return kNoCell; });
}

// The region comes from a region scope door, so the region goes back to the
// door at the end: the upgrade gives it back when no share is out.
void test_a_read_sees_the_region(TestRunnerCtx const& test) {
    BgCtx ctx{eff::testing::bg()};
    auto const storage = ::fixy::with_region<ScopedCache>(storage_from(10, 6), [&test, &ctx](auto region) noexcept {
        ::fixy::SharedRegion shared{std::move(region)};
        CRUCIBLE_TEST_ASSERT(test, shared.size() == 6);
        CRUCIBLE_TEST_ASSERT(test, !shared.empty());
        {
            auto read = shared.read(ctx).expect("an idle region lends a read");
            CRUCIBLE_TEST_ASSERT(test, shared.outstanding() == 1);
            CRUCIBLE_TEST_ASSERT(test, read.size() == 6);
            CRUCIBLE_TEST_ASSERT(test, read_at(read, 0) == 10);
            CRUCIBLE_TEST_ASSERT(test, read_at(read, 5) == 15);

            std::uint64_t const sum = read.with_view([](::fixy::View<std::uint64_t const> run) noexcept {
                std::uint64_t total = 0;
                for (std::uint64_t value : run)
                    total += value;
                return total;
            });
            CRUCIBLE_TEST_ASSERT(test, sum == 75);

            // The element door compares the position with the count, so a
            // read at or past the end runs on_none, and no arm reads past
            // the elements.
            CRUCIBLE_TEST_ASSERT(test, read_at(read, read.size()) == kNoCell);
            CRUCIBLE_TEST_ASSERT(test, read_at(read, read.size() + 1) == kNoCell);

            // The read names the region that made it, and it holds a share
            // of the pool of that region.
            static_assert(::foundation::brand::SameBrand<decltype(read), decltype(shared)>);
        }
        CRUCIBLE_TEST_ASSERT(test, shared.outstanding() == 0);
        return shared.try_upgrade(ctx).expect("no share is out, so the upgrade gives the region");
    });
    CRUCIBLE_TEST_ASSERT(test, storage.size() == 6);
}

void test_an_upgrade_waits_for_every_share(TestRunnerCtx const& test) {
    BgCtx ctx{eff::testing::bg()};
    auto const storage = ::fixy::with_region<ScopedCache>(storage_from(1, 4), [&test, &ctx](auto region) noexcept {
        ::fixy::View<std::uint64_t const> const all = ::fixy::mint_borrowed(region);
        ::fixy::SharedRegion shared{std::move(region)};

        {
            auto guard = shared.lend(ctx);
            CRUCIBLE_TEST_ASSERT(test, guard.is_some());
            CRUCIBLE_TEST_ASSERT(test, shared.outstanding() == 1);
            // A region that the upgrade gives here ends at once.
            const bool is_upgraded_under_a_share = shared.try_upgrade(ctx).match(
                [](auto owned) noexcept {
                    ::foundation::linear::drop(std::move(owned));
                    return true;
                },
                []() noexcept { return false; });
            CRUCIBLE_TEST_ASSERT(test, !is_upgraded_under_a_share);
        }

        CRUCIBLE_TEST_ASSERT(test, shared.outstanding() == 0);
        auto owned = shared.try_upgrade(ctx).expect("no share is out, so the upgrade gives the region");
        const bool is_whole_region = owned.size() == 4
                                  && ::foundation::core::offset_of(all, ::fixy::mint_borrowed(owned))
                                         == ::foundation::core::Option<std::size_t>::some(0uz);
        CRUCIBLE_TEST_ASSERT(test, is_whole_region);
        return owned;
    });
    CRUCIBLE_TEST_ASSERT(test, storage.size() == 4);
}

void test_two_readers_hold_one_region(TestRunnerCtx const& test) {
    BgCtx ctx{eff::testing::bg()};
    auto const storage = ::fixy::with_region<ScopedCache>(storage_from(7, 3), [&test, &ctx](auto region) noexcept {
        ::fixy::SharedRegion shared{std::move(region)};
        {
            auto read_a = shared.read(ctx).expect("an idle region lends a read");
            auto read_b = shared.read(ctx).expect("a region lends a second read");
            CRUCIBLE_TEST_ASSERT(test, shared.outstanding() == 2);
            CRUCIBLE_TEST_ASSERT(test, read_a.size() == 3 && read_b.size() == 3);
            CRUCIBLE_TEST_ASSERT(test, read_at(read_a, 1) == 8 && read_at(read_b, 1) == 8);
            // The two reads lend one run: the run of each lies inside the
            // other at the position zero.
            const bool is_one_run = read_a.with_view([&read_b](::fixy::View<std::uint64_t const> run_a) noexcept {
                return read_b.with_view([run_a](::fixy::View<std::uint64_t const> run_b) noexcept {
                    return ::foundation::core::offset_of(run_a, run_b)
                            == ::foundation::core::Option<std::size_t>::some(0uz)
                        && run_a.size() == run_b.size();
                });
            });
            CRUCIBLE_TEST_ASSERT(test, is_one_run);
        }
        return shared.try_upgrade(ctx).expect("no share is out, so the upgrade gives the region");
    });
    CRUCIBLE_TEST_ASSERT(test, storage.size() == 3);
}

// Two regions of one tag minted at two sites are two brands, and the read
// of each region names its own brand and reads its own run.
void test_each_region_reads_its_own_run(TestRunnerCtx const& test) {
    Arena arena;
    BgCtx ctx{eff::testing::bg()};

    auto region_a = write_from(1, ::fixy::mint_owned_region<std::uint64_t>(test_alloc(), arena, ::fixy::ElementCount{2},
                                                                           perm::mint_permission_root<Cache>()));
    auto region_b = write_from(3, ::fixy::mint_owned_region<std::uint64_t>(test_alloc(), arena, ::fixy::ElementCount{2},
                                                                           perm::mint_permission_root<Cache>()));
    static_assert(!::foundation::brand::SameBrand<decltype(region_a), decltype(region_b)>,
                  "two roots at two sites are two brands");

    ::fixy::SharedRegion shared_a{std::move(region_a)};
    ::fixy::SharedRegion shared_b{std::move(region_b)};

    auto read_a = shared_a.read(ctx).expect("an idle region lends a read");
    auto read_b = shared_b.read(ctx).expect("an idle region lends a read");
    static_assert(::foundation::brand::SameBrand<decltype(read_a), decltype(shared_a)>);
    static_assert(!::foundation::brand::SameBrand<decltype(read_a), decltype(read_b)>);
    CRUCIBLE_TEST_ASSERT(test, read_at(read_a, 0) == 1 && read_at(read_a, 1) == 2);
    CRUCIBLE_TEST_ASSERT(test, read_at(read_b, 0) == 3 && read_at(read_b, 1) == 4);
    CRUCIBLE_TEST_ASSERT(test, shared_a.outstanding() == 1 && shared_b.outstanding() == 1);
}

// The effect axis.  A context that does not admit the tag's row cannot take
// the read at all, and a context with no Nondet cannot lend.
void test_a_context_that_refuses_the_row_refuses_the_read(TestRunnerCtx const& test) {
    using PureCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Nondet>>;
    using IoCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO, eff::Effect::Nondet>>;
    using FixedCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;

    static_assert(::fixy::CtxFitsSharedRead<std::uint64_t, Cache, PureCtx>);
    static_assert(!::fixy::CtxFitsSharedRead<std::uint64_t, Spilled, PureCtx>,
                  "a context with no IO does not admit a region whose tag says IO");
    static_assert(::fixy::CtxFitsSharedRead<std::uint64_t, Spilled, IoCtx>, "and a context that carries IO does");
    static_assert(!::fixy::CtxFitsSharedRead<std::uint64_t, Cache, FixedCtx>,
                  "a lend reads the schedule, so a context with no Nondet takes no read");

    // The cell is a compile-time claim, so the runtime half only proves
    // the claim was instantiated.
    CRUCIBLE_TEST_ASSERT(test, true);
}

// A read holds a share of its pool, so the upgrade waits for the end of the
// read.  A move takes the share, so the count stays one.
void test_a_read_holds_its_share(TestRunnerCtx const& test) {
    Arena arena;
    BgCtx ctx{eff::testing::bg()};
    ::fixy::SharedRegion shared{
        write_from(5, ::fixy::mint_owned_region<std::uint64_t>(test_alloc(), arena, ::fixy::ElementCount{2},
                                                               perm::mint_permission_root<Cache>()))};
    {
        auto read = shared.read(ctx).expect("an idle region lends a read");
        auto moved = std::move(read);
        CRUCIBLE_TEST_ASSERT(test, shared.outstanding() == 1);
        CRUCIBLE_TEST_ASSERT(test, moved.size() == 2 && read_at(moved, 1) == 6);
        const bool is_upgraded_under_a_read = shared.try_upgrade(ctx).match(
            [](auto owned) noexcept {
                ::foundation::linear::drop(std::move(owned));
                return true;
            },
            []() noexcept { return false; });
        CRUCIBLE_TEST_ASSERT(test, !is_upgraded_under_a_read);
    }
    CRUCIBLE_TEST_ASSERT(test, shared.outstanding() == 0);
}

// The erased brand reads its own region too, because the region pairs its
// own pool with its own run.  The region holds the singleton root of the
// tag, and the root goes back when no share is out.
void test_the_erased_brand_reads_its_region(TestRunnerCtx const& test) {
    Arena arena;
    BgCtx ctx{eff::testing::bg()};

    using test_shared_region_singleton::ErasedCache;
    perm::with_singleton_root<ErasedCache>([&](perm::ErasedPermission<ErasedCache>&& root) noexcept {
        ::fixy::SharedRegion<std::uint64_t, ErasedCache> shared{::fixy::OwnedRegion<std::uint64_t, ErasedCache>::adopt(
            test_alloc(), arena, ::fixy::ElementCount{2}, std::move(root))};
        {
            auto read = shared.read(ctx).expect("an idle region lends a read");
            static_assert(::foundation::brand::IsErased<decltype(read)>);
            CRUCIBLE_TEST_ASSERT(test, read.size() == 2 && read_at(read, 1) == 0);
        }
        auto owned = shared.try_upgrade(ctx).expect("no share is out, so the upgrade gives the region");
        return std::move(owned).release();
    });
}

// A brand names a mint site, so two regions built by one statement are
// one type, and so are their reads.  Each read comes from the pool of its
// own region, so the two read apart, with no check at run time.  Each region
// takes a fresh run of the arena, and its elements hold first and first + 1.
auto region_at_one_site(Arena& arena, std::uint64_t first) {
    return write_from(first, ::fixy::mint_owned_region<std::uint64_t>(test_alloc(), arena, ::fixy::ElementCount{2},
                                                                      perm::mint_permission_root<Cache>()));
}

void test_two_regions_of_one_site_read_apart(TestRunnerCtx const& test) {
    Arena arena;
    BgCtx ctx{eff::testing::bg()};

    ::fixy::SharedRegion shared_a{region_at_one_site(arena, 7)};
    ::fixy::SharedRegion shared_b{region_at_one_site(arena, 9)};
    static_assert(std::is_same_v<decltype(shared_a), decltype(shared_b)>, "one site is one brand");

    auto read_a = shared_a.read(ctx).expect("an idle region lends a read");
    auto read_b = shared_b.read(ctx).expect("an idle region lends a read");
    static_assert(std::is_same_v<decltype(read_a), decltype(read_b)>, "one site is one brand");
    CRUCIBLE_TEST_ASSERT(test, read_at(read_a, 0) == 7 && read_at(read_a, 1) == 8);
    CRUCIBLE_TEST_ASSERT(test, read_at(read_b, 0) == 9 && read_at(read_b, 1) == 10);
    CRUCIBLE_TEST_ASSERT(test, shared_a.outstanding() == 1 && shared_b.outstanding() == 1);
}

// The door takes the base and the count out of the region it consumes.
// A region that kept them could write the bytes that every share reads.
void test_the_consumed_region_is_empty(TestRunnerCtx const& test) {
    Arena arena;
    auto region = ::fixy::mint_owned_region<std::uint64_t>(test_alloc(), arena, ::fixy::ElementCount{3},
                                                           perm::mint_permission_root<Cache>());
    ::fixy::SharedRegion shared{std::move(region)};
    CRUCIBLE_TEST_ASSERT(test, region.empty());
    // The consumed region is at a null base, so it lies inside the run of a
    // default View, which has no address.
    CRUCIBLE_TEST_ASSERT(
        test, ::foundation::core::offset_of(::fixy::View<std::uint64_t const>{}, ::fixy::mint_borrowed(region))
                  == ::foundation::core::Option<std::size_t>::some(0uz));
    CRUCIBLE_TEST_ASSERT(test, shared.size() == 3);
}

}  // namespace

int main() {
    TestRunnerCtx const test{eff::testing::test()};
    pass(test, "test_shared_region:\n");
    test_the_consumed_region_is_empty(test);
    pass(test, "  test_the_consumed_region_is_empty: PASSED\n");
    test_a_read_sees_the_region(test);
    pass(test, "  test_a_read_sees_the_region: PASSED\n");
    test_an_upgrade_waits_for_every_share(test);
    pass(test, "  test_an_upgrade_waits_for_every_share: PASSED\n");
    test_two_readers_hold_one_region(test);
    pass(test, "  test_two_readers_hold_one_region: PASSED\n");
    test_each_region_reads_its_own_run(test);
    pass(test, "  test_each_region_reads_its_own_run: PASSED\n");
    test_a_context_that_refuses_the_row_refuses_the_read(test);
    pass(test, "  test_a_context_that_refuses_the_row_refuses_the_read: PASSED\n");
    test_a_read_holds_its_share(test);
    pass(test, "  test_a_read_holds_its_share: PASSED\n");
    test_the_erased_brand_reads_its_region(test);
    pass(test, "  test_the_erased_brand_reads_its_region: PASSED\n");
    test_two_regions_of_one_site_read_apart(test);
    pass(test, "  test_two_regions_of_one_site_read_apart: PASSED\n");
    pass(test, "test_shared_region: ALL PASSED\n");
    return 0;
}
