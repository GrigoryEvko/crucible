// The hot region registry of crucible/warden/Registry.h.
//
//   - 8 threads hold 128 regions each at one time, 1024 regions in all, past
//     the 256 regions at which the registry of one list ended the process.
//   - A full table refuses a registration with registry_full, counts the
//     refusal, and the process goes on.  The withdrawal of each key empties
//     the table again.
//   - Two registrations of one range take two slots, and each key withdraws
//     only its own region.  A withdrawn key changes nothing, and an empty
//     range is refused.  A withdrawal by a range drops one region of the
//     range for each call.
//   - 8 threads register and withdraw a short and a long region in turn,
//     while 8 threads walk the regions.  Each region of a walk has the length
//     of the shape of its own registration.

#include <crucible/warden/Registry.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Pages.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace warden = ::crucible::warden;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using ::fixy::pages::PageRange;

// The threads of the cases with many threads, and the regions of one thread
// of the first case.
inline constexpr std::size_t kThreads = 8;
inline constexpr std::size_t kRegionsPerThread = 128;
inline constexpr std::size_t kRegionBytes = 64;

// The turns of each writer of the race, and the bytes of its two regions.
inline constexpr std::uint32_t kRaceTurns = 20000;
inline constexpr std::size_t kShortBytes = 64;
inline constexpr std::size_t kLongBytes = 4096;

[[nodiscard]] warden::HotRegionRegistry& registry() noexcept { return warden::HotRegionRegistry::instance(); }

// Spins until the count reaches the target.
void wait_for_count(::fixy::Atomic<std::size_t> const& count, std::size_t target) noexcept {
    while (count.load_acquire() < target)
        CRUCIBLE_SPIN_PAUSE;
}

// Runs the bodies on threads of their own, and joins them.
template <class... Bodies>
auto run_threads(Bodies&&... bodies) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    return ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::forward<Bodies>(bodies)...)
        .expect("the host starts the threads of the test");
}

// Each thread registers its regions, and waits until each thread holds its
// regions.  Then each thread reads the count of the table, waits until each
// thread has read it, and withdraws its regions.  A thread gives true when its
// count held each region of the case.
template <std::size_t... Threads>
void threads_hold_more_regions_than_one_list_held(TestRunnerCtx const& test,
                                                  std::index_sequence<Threads...> /*threads*/) {
    std::size_t const baseline = registry().size();
    ::fixy::Atomic<std::size_t> registered{0};
    ::fixy::Atomic<std::size_t> counted{0};
    auto const holder = [&registered, &counted, baseline] noexcept {
        alignas(64)::fixy::FixedArray<std::byte, kRegionsPerThread * kRegionBytes> buffer{};
        ::fixy::View<std::byte const> const bytes = buffer.view();
        ::fixy::FixedList<warden::HotRegionKey, kRegionsPerThread> keys{};
        for (std::size_t region = 0; region < kRegionsPerThread; ++region) {
            PageRange const range =
                ::fixy::pages::storage_of(bytes.window(region * kRegionBytes, kRegionBytes).expect("the window fits"));
            warden::HotRegionKey const key =
                warden::register_hot_region(range).expect("the table holds each region of the case");
            static_cast<void>(keys.append(key).expect("a thread holds kRegionsPerThread keys"));
        }
        static_cast<void>(registered.fetch_add_acq_rel(1));
        wait_for_count(registered, kThreads);
        bool const is_held = registry().size() >= baseline + kThreads * kRegionsPerThread;
        static_cast<void>(counted.fetch_add_acq_rel(1));
        wait_for_count(counted, kThreads);
        for (warden::HotRegionKey const key : keys)
            warden::unregister_hot_region(key);
        return is_held;
    };
    auto values = run_threads((static_cast<void>(Threads), auto{holder})...);
    CRUCIBLE_TEST_ASSERT(test, (values.at(::fixy::index<Threads>()) && ...));
    CRUCIBLE_TEST_ASSERT(test, registry().size() == baseline);
    pass(test, "  threads_hold_more_regions_than_one_list_held: PASSED for {} regions\n", kThreads * kRegionsPerThread);
}

void a_full_table_refuses_and_counts(TestRunnerCtx const& test) {
    alignas(64)::fixy::FixedArray<std::byte, kRegionBytes> buffer{};
    PageRange const range = ::fixy::pages::storage_of(buffer.view());
    std::size_t const baseline = registry().size();
    std::uint64_t const refused_before = registry().refused_registrations();
    ::fixy::FixedList<warden::HotRegionKey, warden::kHotRegionCapacity> keys{};
    bool is_full = false;
    while (!is_full) {
        warden::register_hot_region(range).match(
            [&keys](warden::HotRegionKey key) noexcept {
                static_cast<void>(keys.append(key).expect("the table holds at most its capacity"));
            },
            [&is_full](warden::RegionRefusal refusal) noexcept {
                CRUCIBLE_FATAL_INVARIANT(refusal == warden::RegionRefusal::registry_full);
                is_full = true;
            });
    }
    CRUCIBLE_TEST_ASSERT(test, keys.size() + baseline == warden::kHotRegionCapacity);
    CRUCIBLE_TEST_ASSERT(test, registry().size() == warden::kHotRegionCapacity);
    CRUCIBLE_TEST_ASSERT(test, registry().refused_registrations() == refused_before + 1);
    CRUCIBLE_TEST_ASSERT(test,
                         warden::register_hot_region(range).is_err_and([](warden::RegionRefusal refusal) noexcept {
                             return refusal == warden::RegionRefusal::registry_full;
                         }));
    CRUCIBLE_TEST_ASSERT(test, registry().refused_registrations() == refused_before + 2);
    for (warden::HotRegionKey const key : keys)
        warden::unregister_hot_region(key);
    CRUCIBLE_TEST_ASSERT(test, registry().size() == baseline);
    pass(test, "  a_full_table_refuses_and_counts: PASSED after {} regions\n", keys.size());
}

void each_key_withdraws_its_own_region(TestRunnerCtx const& test) {
    alignas(64)::fixy::FixedArray<std::byte, 4096> buffer{};
    PageRange const range = ::fixy::pages::storage_of(buffer.view());
    std::size_t const baseline = registry().size();

    CRUCIBLE_TEST_ASSERT(
        test, warden::register_hot_region(PageRange{}).is_err_and([](warden::RegionRefusal refusal) noexcept {
            return refusal == warden::RegionRefusal::empty_range;
        }));
    CRUCIBLE_TEST_ASSERT(test, registry().size() == baseline);

    warden::HotRegionKey const first =
        warden::register_hot_region(range, warden::RegionShape::resized).expect("the table has room");
    warden::HotRegionKey const second =
        warden::register_hot_region(range, warden::RegionShape::stable).expect("the table has room");
    CRUCIBLE_TEST_ASSERT(test, first.slot().raw() != second.slot().raw());
    CRUCIBLE_TEST_ASSERT(test, registry().size() == baseline + 2);

    warden::unregister_hot_region(first);
    CRUCIBLE_TEST_ASSERT(test, registry().size() == baseline + 1);
    std::size_t stable_regions = 0;
    registry().for_each_region([&range, &stable_regions](warden::HotRegion const& region) noexcept {
        if (region.range.has_same_start(range) && region.shape == warden::RegionShape::stable) ++stable_regions;
    });
    CRUCIBLE_TEST_ASSERT(test, stable_regions == 1);

    warden::unregister_hot_region(first);
    CRUCIBLE_TEST_ASSERT(test, registry().size() == baseline + 1);
    warden::unregister_hot_region(second);
    CRUCIBLE_TEST_ASSERT(test, registry().size() == baseline);

    // An owner with no key withdraws by the range: one region for each call,
    // and nothing once the table holds no region of the range.
    static_cast<void>(warden::register_hot_region(range).expect("the table has room"));
    static_cast<void>(warden::register_hot_region(range).expect("the table has room"));
    PageRange const window = ::fixy::pages::storage_of(buffer.view().window(0, 64).expect("the window fits"));
    warden::unregister_hot_region_at(window);
    CRUCIBLE_TEST_ASSERT(test, registry().size() == baseline + 2);
    warden::unregister_hot_region_at(range);
    CRUCIBLE_TEST_ASSERT(test, registry().size() == baseline + 1);
    warden::unregister_hot_region_at(range);
    CRUCIBLE_TEST_ASSERT(test, registry().size() == baseline);
    warden::unregister_hot_region_at(range);
    CRUCIBLE_TEST_ASSERT(test, registry().size() == baseline);
    pass(test, "  each_key_withdraws_its_own_region: PASSED\n");
}

// The writers register and withdraw a short resized region and a long stable
// region in turn.  The walkers walk the table until each writer ends, and
// count each region whose length is not the length of its shape.
template <std::size_t... Threads>
void walks_see_whole_regions_while_threads_register(TestRunnerCtx const& test,
                                                    std::index_sequence<Threads...> /*threads*/) {
    ::fixy::Atomic<std::size_t> writers_done{0};
    ::fixy::Atomic<std::uint64_t> torn{0};
    ::fixy::Atomic<std::uint64_t> seen{0};
    auto const writer = [&writers_done] noexcept {
        alignas(64)::fixy::FixedArray<std::byte, kShortBytes + kLongBytes> buffer{};
        ::fixy::View<std::byte const> const bytes = buffer.view();
        PageRange const short_range = ::fixy::pages::storage_of(bytes.window(0, kShortBytes).expect("it fits"));
        PageRange const long_range = ::fixy::pages::storage_of(bytes.window(kShortBytes, kLongBytes).expect("it fits"));
        for (std::uint32_t turn = 0; turn < kRaceTurns; ++turn) {
            for (warden::HotRegionKey const key :
                 warden::register_hot_region(short_range, warden::RegionShape::resized).ok()) {
                warden::unregister_hot_region(key);
            }
            for (warden::HotRegionKey const key :
                 warden::register_hot_region(long_range, warden::RegionShape::stable).ok()) {
                warden::unregister_hot_region(key);
            }
        }
        static_cast<void>(writers_done.fetch_add_acq_rel(1));
    };
    auto const walker = [&writers_done, &torn, &seen] noexcept {
        std::uint64_t own_torn = 0;
        std::uint64_t own_seen = 0;
        while (writers_done.load_acquire() < kThreads) {
            registry().for_each_region([&own_torn, &own_seen](warden::HotRegion const& region) noexcept {
                ++own_seen;
                bool const is_short = region.shape == warden::RegionShape::resized;
                if (region.range.size() != (is_short ? kShortBytes : kLongBytes)) ++own_torn;
            });
        }
        static_cast<void>(torn.fetch_add_acq_rel(own_torn));
        static_cast<void>(seen.fetch_add_acq_rel(own_seen));
    };
    run_threads((static_cast<void>(Threads), auto{writer})..., (static_cast<void>(Threads), auto{walker})...);
    CRUCIBLE_TEST_ASSERT(test, torn.load_acquire() == 0);
    pass(test, "  walks_see_whole_regions_while_threads_register: PASSED with {} regions seen\n", seen.load_acquire());
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    threads_hold_more_regions_than_one_list_held(test, std::make_index_sequence<kThreads>{});
    a_full_table_refuses_and_counts(test);
    each_key_withdraws_its_own_region(test);
    walks_see_whole_regions_while_threads_register(test, std::make_index_sequence<kThreads>{});
    pass(test, "test_warden_registry: PASSED\n");
    return 0;
}
