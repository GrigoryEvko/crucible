// The two spawn mints, run for real: children that join, and shards that
// are recombined into the region they came from.
//
// The static properties of the mints live in fixy/concurrent/Spawn.h, where they
// fire wherever the types are used. What is here is the behaviour: that
// every child body ran, that the parent Permission comes back, and that
// a recombined region still describes the same storage.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/PermissionFork.h>
#include <fixy/concurrent/Spawn.h>
#include <fixy/check/Check.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Process.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>

#include "pool_host_rig.h"
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/permissions/Permission.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <set>
#include <thread>
#include <type_traits>
#include <utility>

namespace eff = foundation::effects;
namespace perm = foundation::permissions;
namespace spawn = fixy::spawn;

namespace {

// The fork's spawning arm starts one thread per child, which is
// background work, so the context has to own Bg.  The independent parts of a
// loop park on the latches of the host, so the context owns Block.
using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block>>;

// The parent states its children, and each child states its parent: a
// split of a parent into children declares nothing by itself.
struct Left;
struct Right;
struct Whole {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<Left, Right>;
};
struct Left {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};

// The tag of the regions of the region scope door.  A region scope door mints
// its tokens.
struct RegionWhole {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

// The tag of a region of const elements, which the arena door mints from a
// root permission.
struct ReadRegion {
    using permission_row = eff::Row<>;
};

// The allocation capability of the test context.
[[nodiscard]] eff::Alloc test_alloc() noexcept { return eff::testing::test().alloc; }

// The facts of this host, which the test reads with the bare tag of Nondet of
// its context.
[[nodiscard]] fixy::concurrent::HostFacts this_host() noexcept {
    return fixy::concurrent::ParallelismRule::host_facts(eff::testing::test().nondet);
}

}  // namespace

namespace {

// A budget past the L3 of this host, whose work also pays for the starts of two
// threads, so the parallelism rule chooses the spawning arm on two CPUs or more.
[[nodiscard]] fixy::concurrent::WorkBudget dram_bound_budget() noexcept {
    const fixy::concurrent::HostFacts host = this_host();
    return fixy::concurrent::WorkBudget{.read_bytes = ::fixy::max(host.l3_bytes * 2, host.thread_start_bytes * 8)};
}

[[nodiscard]] int spawn_runs_every_child_and_returns_the_parent() {
    BgCtx ctx{eff::testing::bg()};
    auto whole = perm::mint_permission_root<Whole>();
    using WholeBrand = ::foundation::brand::brand_of_t<decltype(whole)>;

    // Each body borrows its child under the brand of the parent, and a
    // body may spell that brand.  Independent bodies share no cell, so each one
    // gives its part back as its value.
    auto started = spawn::mint_spawn<spawn::BodyCoupling::Independent, Left, Right>(
        ctx, dram_bound_budget(), std::move(whole),
        [](perm::WriteView<Left, WholeBrand> const&, auto const&) noexcept { return 1; },
        [](perm::WriteView<Right, WholeBrand> const&, auto const&) noexcept { return 2; });
    auto [from_left, from_right, rebuilt] = std::move(started).expect("the spawn starts its bodies");
    if (from_left != 1 || from_right != 2) {
        ::fixy::report(::fixy::Sink::Err, "mint_spawn: the bodies gave {} and {}, want 1 and 2\n", from_left,
                       from_right);
        return 1;
    }

    // The parent permission is back, under the brand it went in with,
    // which is what lets the caller keep using the region the children
    // borrowed.
    static_assert(perm::IsPermissionFor<decltype(rebuilt), Whole>, "mint_spawn must hand the parent Permission back.");
    static_assert(::foundation::brand::IsBranded<decltype(rebuilt)>,
                  "the rebuilt parent carries the brand of the parent that was consumed");
    (void)rebuilt;
    return 0;
}

// The parallelism rule chooses the arm of independent bodies from the
// budget.  A set in one core's private cache runs both bodies on the calling
// thread, and a set past L3 runs each body on a thread of its own.
[[nodiscard]] int spawn_arm_follows_the_budget() {
    BgCtx ctx{eff::testing::bg()};
    ::fixy::process::ThreadId const caller = ::fixy::process::current_thread(::fixy::BgLoadCtx{eff::testing::bg()});

    // Each body gives back the thread that ran it, beside the parent.
    auto const thread_of_body = [](auto const&, auto const&) noexcept {
        return ::fixy::process::current_thread(::fixy::BgLoadCtx{eff::testing::bg()});
    };
    auto inline_spawn = spawn::mint_spawn<spawn::BodyCoupling::Independent, Left, Right>(
        ctx, fixy::concurrent::WorkBudget{.read_bytes = 64}, perm::mint_permission_root<Whole>(), thread_of_body,
        thread_of_body);
    auto [inline_left, inline_right, after_inline] = std::move(inline_spawn).expect("the spawn starts its bodies");
    (void)after_inline;
    if (inline_left != caller || inline_right != caller) {
        std::fprintf(stderr, "mint_spawn: a 64-byte budget must run both bodies on the calling thread\n");
        return 1;
    }

    // On one CPU, no independent spawn starts a thread.
    if (this_host().process_cpus < 2) return 0;
    auto thread_spawn = spawn::mint_spawn<spawn::BodyCoupling::Independent, Left, Right>(
        ctx, dram_bound_budget(), perm::mint_permission_root<Whole>(), thread_of_body, thread_of_body);
    auto [spawned_left, spawned_right, after_spawn] = std::move(thread_spawn).expect("the spawn starts its bodies");
    (void)after_spawn;
    if (spawned_left == caller || spawned_right == caller || spawned_left == spawned_right) {
        std::fprintf(stderr, "mint_spawn: a budget past L3 must run each body on a thread of its own\n");
        return 1;
    }
    return 0;
}

// True on the thread that runs main, and false on each worker thread.
constinit thread_local bool is_main_thread = false;

// The count of the shards of one barrier loop that started on this thread.
constinit thread_local int barrier_shards_on_this_thread = 0;

// Two bodies that exchange messages: the left body sends a ping and waits for
// the pong, and the right body waits for the ping and sends the pong.  The
// two waits end only when the two bodies run at the same time.  A body that
// runs on the spawning thread counts itself and does not wait, because a wait
// there never ends: the other body runs only after it returns.  The spawn
// gives the two bodies to the mint, and the test gives zero when no body ran
// on the spawning thread.
template <class Spawn>
[[nodiscard]] int exchange_messages(::fixy::TextView what, Spawn spawn) noexcept {
    ::fixy::Atomic<int> ping{0};
    ::fixy::Atomic<int> pong{0};
    ::fixy::Atomic<int> bodies_on_the_spawning_thread{0};
    spawn(
        [&ping, &pong, &bodies_on_the_spawning_thread](auto const&, auto const&) noexcept {
            if (is_main_thread) {
                static_cast<void>(bodies_on_the_spawning_thread.fetch_add_acq_rel(1));
                return;
            }
            ping.store_release(1);
            while (pong.load_acquire() == 0) {
                CRUCIBLE_SPIN_PAUSE;
            }
        },
        [&ping, &pong, &bodies_on_the_spawning_thread](auto const&, auto const&) noexcept {
            if (is_main_thread) {
                static_cast<void>(bodies_on_the_spawning_thread.fetch_add_acq_rel(1));
                return;
            }
            while (ping.load_acquire() == 0) {
                CRUCIBLE_SPIN_PAUSE;
            }
            pong.store_release(1);
        });
    if (int const count = bodies_on_the_spawning_thread.load_acquire(); count != 0) {
        ::fixy::report(::fixy::Sink::Err,
                       "{}: {} bodies that wait on each other ran one after another on the spawning thread, so the "
                       "first wait would never end\n",
                       what, count);
        return 1;
    }
    return 0;
}

// The budgets of the exchange: one in L1 of each host, one between L2 and L3
// of this host, and one past L3 of this host.
[[nodiscard]] fixy::concurrent::WorkBudget l3_resident_budget() noexcept {
    const fixy::concurrent::HostFacts host = this_host();
    return fixy::concurrent::WorkBudget{.read_bytes = (host.l2_bytes + host.l3_bytes) / 2};
}

constexpr std::size_t KiB = 1024;
constexpr std::size_t MiB = 1024 * KiB;
constexpr std::size_t GiB = 1024 * MiB;

// The fake hosts of the exchange: caches so small that no budget fits, and
// caches so large that each budget fits a private cache.
constexpr fixy::concurrent::HostFacts kTinyCaches{
    .l1d_bytes = 1 * KiB, .l2_bytes = 2 * KiB, .l3_bytes = 4 * KiB, .process_cpus = 4, .largest_l3_group_cores = 4};
constexpr fixy::concurrent::HostFacts kHugeCaches{
    .l1d_bytes = 1 * GiB, .l2_bytes = 2 * GiB, .l3_bytes = 4 * GiB, .process_cpus = 4, .largest_l3_group_cores = 4};

// The threads of a call begin near the caller for a set that fits the L3 cache of this
// host, and where Linux puts them for a set that the memory feeds.  Options that state
// where their threads begin keep it for each budget.
[[nodiscard]] int threads_begin_by_the_bytes_of_the_call() noexcept {
    using ::fixy::thread::ThreadBegin;
    using ::fixy::thread::ThreadOptions;
    auto const begins = [](ThreadBegin stated, fixy::concurrent::WorkBudget budget, ThreadOptions options) noexcept {
        return spawn::thread_options_for(options, budget)
            .begin.match([stated](ThreadBegin begin) noexcept { return begin == stated; },
                         []() noexcept { return false; });
    };
    bool const follows_bytes = begins(ThreadBegin::NearStarter, l3_resident_budget(), ThreadOptions{})
                            && begins(ThreadBegin::Anywhere, dram_bound_budget(), ThreadOptions{});
    ThreadOptions const near{.begin = ::fixy::some(ThreadBegin::NearStarter)};
    ThreadOptions const anywhere{.begin = ::fixy::some(ThreadBegin::Anywhere)};
    bool const keeps_stated = begins(ThreadBegin::NearStarter, dram_bound_budget(), near)
                           && begins(ThreadBegin::Anywhere, l3_resident_budget(), anywhere);
    if (follows_bytes && keeps_stated) return 0;
    ::fixy::report(::fixy::Sink::Err, "where the threads begin follows the bytes: {}, a stated place stays: {}\n",
                   follows_bytes, keeps_stated);
    return 1;
}

// Two bodies that exchange messages end under each budget, on this host and
// on each fake host, because bodies that wait on each other get a thread
// each.  The pure arm function gives the same answer for each budget and
// each host.  An independent spawn still follows the budget and the host.
[[nodiscard]] int spawn_exchange_ends_under_each_budget() noexcept {
    BgCtx ctx{eff::testing::bg()};
    const eff::Ctx<eff::Test, eff::Row<eff::Effect::Test>> test_ctx{eff::testing::test()};
    int failures = 0;
    ::fixy::FixedArray<fixy::concurrent::WorkBudget, 4> const budgets{
        fixy::concurrent::WorkBudget{.read_bytes = 64}, fixy::concurrent::WorkBudget{.read_bytes = 1 * MiB},
        l3_resident_budget(), dram_bound_budget()};
    ::fixy::FixedArray<fixy::concurrent::HostFacts, 3> const hosts{kTinyCaches, kHugeCaches, this_host()};
    for (fixy::concurrent::WorkBudget const budget : budgets) {
        failures += exchange_messages(
            "mint_spawn of two bodies that exchange messages", [&ctx, budget](auto&& left, auto&& right) noexcept {
                auto started = spawn::mint_spawn<spawn::BodyCoupling::WaitOnEachOther, Left, Right>(
                    ctx, budget, perm::mint_permission_root<Whole>(), std::forward<decltype(left)>(left),
                    std::forward<decltype(right)>(right));
                auto rebuilt = std::move(started).expect("the spawn starts its bodies");
                ::foundation::linear::drop(std::move(rebuilt));
            });
        for (fixy::concurrent::HostFacts const& host : hosts) {
            failures +=
                exchange_messages("mint_spawn_on_host of two bodies that exchange messages",
                                  [&ctx, &test_ctx, &host, budget](auto&& left, auto&& right) noexcept {
                                      auto started =
                                          spawn::mint_spawn_on_host<spawn::BodyCoupling::WaitOnEachOther, Left, Right>(
                                              ctx, test_ctx, host, budget, perm::mint_permission_root<Whole>(),
                                              std::forward<decltype(left)>(left), std::forward<decltype(right)>(right));
                                      auto rebuilt = std::move(started).expect("the spawn starts its bodies");
                                      ::foundation::linear::drop(std::move(rebuilt));
                                  });
            if (spawn::choose_spawn_arm(spawn::BodyCoupling::WaitOnEachOther, host, budget, 2)
                != spawn::SpawnArm::ThreadPerChild) {
                ::fixy::report(::fixy::Sink::Err, "the arm of bodies that wait on each other is not a thread each\n");
                ++failures;
            }
        }
    }

    // Independent bodies follow the host: the huge caches hold a budget of
    // 1 MiB in a private cache, and the tiny caches hold none.
    constexpr fixy::concurrent::WorkBudget one_mib{.read_bytes = 1 * MiB};
    if (spawn::choose_spawn_arm(spawn::BodyCoupling::Independent, kHugeCaches, one_mib, 2) != spawn::SpawnArm::Inline
        || spawn::choose_spawn_arm(spawn::BodyCoupling::Independent, kTinyCaches, one_mib, 2)
               != spawn::SpawnArm::ThreadPerChild) {
        ::fixy::report(::fixy::Sink::Err, "the arm of independent bodies does not follow the caches of the host\n");
        ++failures;
    }
    for (fixy::concurrent::HostFacts const& host :
         ::fixy::FixedArray<fixy::concurrent::HostFacts, 2>{kHugeCaches, kTinyCaches}) {
        auto const runs_on_main = [](auto const&, auto const&) noexcept { return is_main_thread ? 1 : 0; };
        auto started = spawn::mint_spawn_on_host<spawn::BodyCoupling::Independent, Left, Right>(
            ctx, test_ctx, host, one_mib, perm::mint_permission_root<Whole>(), runs_on_main, runs_on_main);
        auto [left_on_main, right_on_main, rebuilt] = std::move(started).expect("the spawn starts its bodies");
        ::foundation::linear::drop(std::move(rebuilt));
        spawn::SpawnArm const arm = spawn::choose_spawn_arm(spawn::BodyCoupling::Independent, host, one_mib, 2);
        int const want = arm == spawn::SpawnArm::Inline ? 2 : 0;
        if (int const bodies_on_main = left_on_main + right_on_main; bodies_on_main != want) {
            ::fixy::report(::fixy::Sink::Err,
                           "mint_spawn_on_host ran {} independent bodies on the calling thread, want {}\n",
                           bodies_on_main, want);
            ++failures;
        }
    }
    return failures;
}

// Independent bodies share data that nobody writes, and each one owns the objects that it
// writes: a Box and a half of a run.  The sum of each body comes back as its value, so no
// body shares a cell.  Both arms give the same values.
[[nodiscard]] int independent_bodies_share_only_what_nobody_writes() noexcept {
    BgCtx const ctx{eff::testing::bg()};
    const eff::Ctx<eff::Test, eff::Row<eff::Effect::Test>> test_ctx{eff::testing::test()};
    constexpr fixy::concurrent::WorkBudget one_mib{.read_bytes = 1 * MiB};
    ::fixy::FixedArray<int, 4> const factors{1, 2, 3, 4};
    int failures = 0;
    for (fixy::concurrent::HostFacts const& host :
         ::fixy::FixedArray<fixy::concurrent::HostFacts, 2>{kHugeCaches, kTinyCaches}) {
        int total = 0;
        ::fixy::FixedArray<int, 8> const products =
            ::foundation::core::build_fixed_array<int, 8>([&](auto whole) noexcept {
                auto [low, high] = split_at<4>(std::move(whole));
                auto const scale_half = [&factors](auto half, int first) noexcept {
                    auto start = ::fixy::mint_box<int>(eff::testing::test().alloc, first);
                    return [run = std::move(half), shared = factors.view(),
                            start = std::move(start)](auto const&, auto const&) mutable noexcept {
                        int sum = 0;
                        std::size_t place = 0;
                        for (int& product : run) {
                            product = *start * *shared.get(place).expect("the run holds 4 factors");
                            sum += product;
                            ++place;
                        }
                        return sum;
                    };
                };
                auto started = spawn::mint_spawn_on_host<spawn::BodyCoupling::Independent, Left, Right>(
                    ctx, test_ctx, host, one_mib, perm::mint_permission_root<Whole>(), scale_half(std::move(low), 1),
                    scale_half(std::move(high), 10));
                auto [low_sum, high_sum, rebuilt] = std::move(started).expect("the spawn starts its bodies");
                ::foundation::linear::drop(std::move(rebuilt));
                total = low_sum + high_sum;
            });
        if (total != 110 || products != ::fixy::FixedArray<int, 8>{1, 2, 3, 4, 10, 20, 30, 40}) {
            ::fixy::report(::fixy::Sink::Err, "independent bodies gave the sum {}, want 110, or a wrong run\n", total);
            ++failures;
        }
    }
    return failures;
}

// One shard per worker, each writing its own slice, then recombined. The
// sum is what says every element was visited exactly once.
[[nodiscard]] int parallel_for_visits_every_element_once() {
    constexpr std::size_t kCount = 4096;
    constexpr std::size_t kShards = 4;

    BgCtx ctx{eff::testing::bg()};
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    auto const parts = spawn::independent_parts(*host);

    // The body gets the ViewMut of its shard, and the shard stays in the
    // tuple of the runner, so recombine can consume it.  The region scope
    // door gives the storage back after the count of the recombined region.
    auto [whole_count, storage] = fixy::with_region<RegionWhole>(
        fixy::mint_heap_array(test_alloc(), fixy::HeapCount<int>::constant<kCount>(), 0),
        [&ctx, &parts](auto region) noexcept {
            auto whole = spawn::mint_parallel_for<kShards>(ctx, parts, dram_bound_budget(), std::move(region),
                                                           spawn::reads(), [](auto shard, auto) noexcept {
                                                               for (int& element : shard) {
                                                                   element += 1;
                                                               }
                                                           });
            std::size_t const count = whole.size();
            return fixy::Record{count, std::move(whole)};
        });

    long sum = 0;
    for (const int element : storage) {
        sum += element;
    }
    if (sum != static_cast<long>(kCount)) {
        std::fprintf(stderr,
                     "mint_parallel_for: visited sum is %ld, want %zu — a shard was skipped or "
                     "visited twice\n",
                     sum, kCount);
        return 1;
    }

    // Every element must be exactly one, not an average of one.
    std::size_t index = 0;
    for (const int element : storage) {
        if (element != 1) {
            ::fixy::report(::fixy::Sink::Err, "mint_parallel_for: element {} is {}, want 1\n", index, element);
            return 1;
        }
        ++index;
    }

    // The recombined region describes the same storage it started with.
    if (whole_count != kCount) {
        ::fixy::report(::fixy::Sink::Err, "the recombined region reports {} elements, want {}\n", whole_count, kCount);
        return 1;
    }
    return 0;
}

// N == 1 runs the body inline rather than on a thread, and must still
// recombine.
[[nodiscard]] int parallel_for_with_one_shard_runs_inline() {
    constexpr std::size_t kCount = 64;
    BgCtx ctx{eff::testing::bg()};
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    auto const parts = spawn::independent_parts(*host);

    auto [whole_count, storage] = fixy::with_region<RegionWhole>(
        fixy::mint_heap_array(test_alloc(), fixy::HeapCount<int>::constant<kCount>(), 7),
        [&ctx, &parts](auto region) noexcept {
            auto whole = spawn::mint_parallel_for<1>(ctx, parts, dram_bound_budget(), std::move(region), spawn::reads(),
                                                     [](auto shard, auto) noexcept {
                                                         for (int& element : shard) {
                                                             element = 9;
                                                         }
                                                     });
            std::size_t const count = whole.size();
            return fixy::Record{count, std::move(whole)};
        });

    std::size_t index = 0;
    for (const int element : storage) {
        if (element != 9) {
            ::fixy::report(::fixy::Sink::Err, "the single-shard body did not run: element {} is {}\n", index, element);
            return 1;
        }
        ++index;
    }
    if (whole_count != kCount) {
        ::fixy::report(::fixy::Sink::Err, "the single-shard recombine lost elements: {} of {}\n", whole_count, kCount);
        return 1;
    }
    return 0;
}

// A region of const elements lends each body the View of its elements, which
// the body reads, and the place of each shard gives the position of its first
// element in the region.  Each shard stores the sum of its elements and its
// first position in the cells of its own index, so no two shards write one
// cell.  The split cuts 4099 elements into 1025, 1025, 1025 and 1024.  The
// region covers an array that the test holds, whose elements hold their
// positions.  Such a loop lends no run to write, so its body gives its result
// through an Atomic, and only waiting parts take a body that reaches one.
[[nodiscard]] int parallel_for_of_const_elements_reads_each_shard() {
    constexpr std::size_t kCount = 4099;
    constexpr std::size_t kShards = 4;
    BgCtx ctx{eff::testing::bg()};
    fixy::HeapArray<int> const positions =
        fixy::mint_heap_array_with<int>(test_alloc(), fixy::HeapCount<int>::constant<kCount>(),
                                        [](std::size_t position) noexcept { return static_cast<int>(position); });
    fixy::View<int const> const run{positions.view()};
    ::fixy::FixedArray<::fixy::Atomic<std::uint64_t>, kShards> sums{};
    ::fixy::FixedArray<::fixy::Atomic<std::uint64_t>, kShards> firsts{};
    ::fixy::ElementCount const run_count{run.size()};
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[const-region-of-held-array]: only the foreign door gives a region of const elements, and the test probes the loop over one")
    auto region = fixy::mint_foreign_owned_region(::foundation::core::foreign_first(run), run_count,
                                                  perm::mint_permission_root<ReadRegion>());
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    auto whole = spawn::mint_parallel_for<kShards>(
        ctx, spawn::waiting_parts(), dram_bound_budget(), std::move(region), spawn::reads(),
        [&sums, &firsts](auto shard, auto place) noexcept {
            std::uint64_t sum = 0;
            for (int const element : shard) {
                sum += static_cast<std::uint64_t>(element);
            }
            std::uint64_t const first = place.first();
            sums.with_element(place.index(),
                              [sum](::fixy::Atomic<std::uint64_t>& cell) noexcept { cell.store_release(sum); });
            firsts.with_element(place.index(),
                                [first](::fixy::Atomic<std::uint64_t>& cell) noexcept { cell.store_release(first); });
        });
    ::foundation::linear::drop(std::move(whole));

    std::uint64_t first = 0;
    for (std::size_t shard = 0; shard < kShards; ++shard) {
        std::uint64_t const count = shard < kCount % kShards ? kCount / kShards + 1 : kCount / kShards;
        std::uint64_t const want_sum = count * (2 * first + count - 1) / 2;
        auto const index = ::fixy::Index<kShards>::check(shard).expect("each shard has its cells");
        std::uint64_t const got_first = firsts.with_element(
            index, [](::fixy::Atomic<std::uint64_t>& cell) noexcept { return cell.load_acquire(); });
        std::uint64_t const got_sum =
            sums.with_element(index, [](::fixy::Atomic<std::uint64_t>& cell) noexcept { return cell.load_acquire(); });
        if (got_first != first || got_sum != want_sum) {
            ::fixy::report(::fixy::Sink::Err,
                           "mint_parallel_for of const elements: shard {} starts at {} and sums {}, want {} and {}\n",
                           shard, got_first, got_sum, first, want_sum);
            return 1;
        }
        first += count;
    }
    return 0;
}

// The record of one shard: the thread that ran it and the count of its runs.
struct ShardRecord {
    std::thread::id thread{};
    int runs = 0;
};

// The thread each shard ran on, for a region with one record per shard.
// Each shard writes the records of its own part of the region, so no two
// shards share a record, and the body captures nothing.
template <std::size_t Shards>
struct ShardThreads {
    ::fixy::FixedArray<ShardRecord, Shards> records{};

    // Runs the shards under one budget on the parts and records who ran each
    // one.  The region scope door covers the run of the new records.
    template <class Parts>
    void run(Parts const& parts, fixy::concurrent::WorkBudget budget) noexcept {
        BgCtx ctx{eff::testing::bg()};
        records = ::fixy::build_fixed_array<ShardRecord, Shards>([&ctx, &parts, budget](auto elements) noexcept {
            static_cast<void>(
                fixy::with_region<RegionWhole>(std::move(elements), [&ctx, &parts, budget](auto region) noexcept {
                    return spawn::mint_parallel_for<Shards>(ctx, parts, budget, std::move(region), spawn::reads(),
                                                            [](auto shard, auto) noexcept {
                                                                for (ShardRecord& record : shard) {
                                                                    record.thread = std::this_thread::get_id();
                                                                    ++record.runs;
                                                                }
                                                            });
                }));
        });
    }

    [[nodiscard]] bool every_shard_ran_once() const noexcept {
        return records.view().walk().all_of([](ShardRecord const& record) noexcept { return record.runs == 1; });
    }

    [[nodiscard]] std::size_t distinct_threads() const noexcept {
        std::set<std::thread::id> threads{};
        for (ShardRecord const& record : records) {
            threads.insert(record.thread);
        }
        return threads.size();
    }

    [[nodiscard]] bool ran_on(std::thread::id thread) const noexcept {
        return records.view().walk().any_of(
            [thread](ShardRecord const& record) noexcept { return record.thread == thread; });
    }
};

// Runs Shards shards that wait on each other as a barrier under one budget:
// each shard waits until each shard of the loop started.  The wait ends only
// when the shards run at the same time.  A shard that runs on the calling
// thread, or on a thread that ran a different shard of the loop, counts
// itself and does not wait, because its wait would never end.  The count of
// such shards is the result.  The region is empty, because the shards read
// no element.
template <std::size_t Shards>
[[nodiscard]] int run_barrier_shards(fixy::concurrent::WorkBudget budget) noexcept {
    barrier_shards_on_this_thread = 0;
    ::fixy::Atomic<std::uint32_t> arrivals{0};
    ::fixy::futex::FutexWord gate{0};
    ::fixy::Atomic<int> stuck_shards{0};
    BgCtx ctx{eff::testing::bg()};
    // The last shard opens the gate and wakes the others, which sleep on the
    // futex word of the gate.  Threads that spin on one word can starve the
    // threads that still have to arrive.  The region scope door covers an
    // empty HeapArray, which holds no storage.
    auto const barrier_body = [&arrivals, &gate, &stuck_shards](auto shard, auto) noexcept {
        static_cast<void>(shard);
        ++barrier_shards_on_this_thread;
        if (is_main_thread || barrier_shards_on_this_thread > 1) {
            static_cast<void>(stuck_shards.fetch_add_acq_rel(1));
            return;
        }
        const eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block, eff::Effect::Nondet>> waiter{
            eff::testing::bg()};
        if (arrivals.fetch_add_acq_rel(1) + 1 == Shards) {
            gate.store_release(1);
            static_cast<void>(::fixy::futex::wake_all(waiter, gate).expect("the kernel wakes the shards"));
        }
        while (gate.load_acquire() == 0) {
            static_cast<void>(::fixy::futex::wait(waiter, gate, 0).expect("a shard waits on the gate"));
        }
    };
    static_cast<void>(fixy::with_region<RegionWhole>(
        fixy::HeapArray<std::uint32_t>{}, [&ctx, budget, &barrier_body](auto region) noexcept {
            return spawn::mint_parallel_for<Shards>(ctx, spawn::waiting_parts(), budget, std::move(region),
                                                    spawn::reads(), barrier_body);
        }));
    return stuck_shards.load_acquire();
}

// Runs Shards shards that wait on each other with worker options that the
// thread door refuses: the one CPU of the mask is past each CPU of the host,
// so no worker starts.  The region is empty, because the shards read no
// element.
template <std::size_t Shards>
void run_waiting_shards_with_refused_workers() noexcept {
    BgCtx ctx{eff::testing::bg()};
    const eff::Ctx<eff::Test, eff::Row<eff::Effect::Test>> test_ctx{eff::testing::test()};
    const fixy::thread::ThreadOptions refused_options{
        .affinity = ::foundation::algebra::lattices::AffinityMask::single(
            ::foundation::algebra::lattices::AffinityMask::kMaxCore),
    };
    static_cast<void>(fixy::with_region<RegionWhole>(
        fixy::HeapArray<std::uint32_t>{}, [&ctx, &test_ctx, &refused_options](auto region) noexcept {
            return spawn::mint_parallel_for<Shards>(ctx, spawn::waiting_parts_with_options(test_ctx, refused_options),
                                                    fixy::concurrent::WorkBudget{.read_bytes = 64}, std::move(region),
                                                    spawn::reads(),
                                                    [](auto shard, auto) noexcept { static_cast<void>(shard); });
        }));
}

// Shards that wait on each other cannot run one after another on the calling
// thread, so a thread door that starts no worker of theirs ends the process.
[[nodiscard]] int parallel_for_of_waiting_shards_dies_when_no_worker_starts() noexcept {
    const fixy::TestRunnerCtx test_ctx{eff::testing::test()};
    ::fixy::check::expect_dies(
        test_ctx, []() noexcept { run_waiting_shards_with_refused_workers<4>(); }, "no worker of the shards started");
    return 0;
}

// Shards that wait on each other end under each budget, because each shard
// gets a thread of its own.  The pure thread count gives one thread for each
// shard on each fake host, and the count of independent shards still follows
// the caches of the host.
[[nodiscard]] int parallel_for_barrier_ends_under_each_budget() noexcept {
    int failures = 0;
    ::fixy::FixedArray<fixy::concurrent::WorkBudget, 4> const budgets{
        fixy::concurrent::WorkBudget{.read_bytes = 64}, fixy::concurrent::WorkBudget{.read_bytes = 1 * MiB},
        l3_resident_budget(), dram_bound_budget()};
    ::fixy::FixedArray<fixy::concurrent::HostFacts, 3> const hosts{kTinyCaches, kHugeCaches, this_host()};
    for (fixy::concurrent::WorkBudget const budget : budgets) {
        if (int const stuck = run_barrier_shards<4>(budget); stuck != 0) {
            ::fixy::report(::fixy::Sink::Err,
                           "mint_parallel_for of four shards that wait on each other: {} shards ran on the calling "
                           "thread or after a different shard on one thread, so a wait would never end\n",
                           stuck);
            ++failures;
        }
        for (fixy::concurrent::HostFacts const& host : hosts) {
            if (spawn::choose_parallel_for_threads(spawn::BodyCoupling::WaitOnEachOther, host, budget, 4) != 4) {
                ::fixy::report(::fixy::Sink::Err, "four shards that wait on each other do not get a thread each\n");
                ++failures;
            }
        }
    }
    constexpr fixy::concurrent::WorkBudget one_mib{.read_bytes = 1 * MiB};
    if (spawn::choose_parallel_for_threads(spawn::BodyCoupling::Independent, kHugeCaches, one_mib, 4) != 1) {
        ::fixy::report(::fixy::Sink::Err, "independent shards in a private cache do not run on one thread\n");
        ++failures;
    }
    return failures;
}

// The host of the start cost of the rule: an L3 of 16 MiB for 8 cores, 9 CPUs,
// and the start of a thread at 2.25 MiB.
constexpr fixy::concurrent::HostFacts kStartCostHost{.l1d_bytes = 32 * KiB,
                                                     .l2_bytes = 1 * MiB,
                                                     .l3_bytes = 16 * MiB,
                                                     .process_cpus = 9,
                                                     .largest_l3_group_cores = 8,
                                                     .numa_nodes = 2,
                                                     .thread_start_bytes =
                                                         fixy::concurrent::parallelism_rule_detail::kThreadStartBytes};

// Independent shards run on the seats of a host, which started one time, so
// the rule prices each unit of their factor at the join of a worker of the
// pool.  A walk of 9 MiB in L3 then runs on each of the 8 cores of the group,
// where the start of a thread would keep it on one.  Shards that wait on each
// other still get a thread each.
[[nodiscard]] int parallel_for_prices_independent_units_at_a_pool_join() noexcept {
    constexpr fixy::concurrent::WorkBudget walk{.read_bytes = 6 * MiB, .write_bytes = 3 * MiB};
    int failures = 0;
    if (fixy::concurrent::ParallelismRule::recommend_for(kStartCostHost, walk).is_parallel()) {
        ::fixy::report(::fixy::Sink::Err, "the start of a thread does not keep a walk of 9 MiB on one thread\n");
        ++failures;
    }
    if (std::size_t const threads =
            spawn::choose_parallel_for_threads(spawn::BodyCoupling::Independent, kStartCostHost, walk, 16);
        threads != 8) {
        ::fixy::report(::fixy::Sink::Err,
                       "independent shards of a walk of 9 MiB in L3 run on {} threads, want 8 at the cost of a "
                       "pool join\n",
                       threads);
        ++failures;
    }
    if (spawn::choose_parallel_for_threads(spawn::BodyCoupling::WaitOnEachOther, kStartCostHost, walk, 8) != 8) {
        ::fixy::report(::fixy::Sink::Err, "eight shards that wait on each other do not get a thread each\n");
        ++failures;
    }
    return failures;
}

// A spawn of two independent children pays for the starts of two threads above 9 MiB on
// this host.  Up to that size both bodies run on the calling thread, and one byte more
// gives each body a thread.
[[nodiscard]] int spawn_prices_each_child_at_a_thread_start() noexcept {
    BgCtx const ctx{eff::testing::bg()};
    const eff::Ctx<eff::Test, eff::Row<eff::Effect::Test>> test_ctx{eff::testing::test()};
    auto const runs_on_main = [](auto const&, auto const&) noexcept { return is_main_thread ? 1 : 0; };
    int failures = 0;
    for (std::size_t const above : ::fixy::FixedArray<std::size_t, 2>{0, 1}) {
        auto started = spawn::mint_spawn_on_host<spawn::BodyCoupling::Independent, Left, Right>(
            ctx, test_ctx, kStartCostHost, fixy::concurrent::WorkBudget{.read_bytes = 9 * MiB + above},
            perm::mint_permission_root<Whole>(), runs_on_main, runs_on_main);
        auto [left_on_main, right_on_main, rebuilt] = std::move(started).expect("the spawn starts its bodies");
        ::foundation::linear::drop(std::move(rebuilt));
        int const want = above == 0 ? 1 : 0;
        if (left_on_main != want || right_on_main != want) {
            ::fixy::report(::fixy::Sink::Err, "a spawn of two children {} bytes above 9 MiB runs on the wrong arm\n",
                           above);
            ++failures;
        }
    }
    return failures;
}

// What a body that computes long on few bytes gives back.
struct Computed {
    std::uint64_t value = 0;
    bool is_on_main = false;
};

// The rule reads the bytes and not the time of a body.  So a spawn keeps two long
// bodies on 4 MiB on the calling thread, and the fork gives each of them a thread.
// The values are the same.
[[nodiscard]] int a_fork_starts_the_threads_of_long_bodies_on_few_bytes() noexcept {
    BgCtx const ctx{eff::testing::bg()};
    const eff::Ctx<eff::Test, eff::Row<eff::Effect::Test>> test_ctx{eff::testing::test()};
    auto const compute_from = [](std::uint64_t seed) noexcept {
        return [seed](auto const&, auto const&) noexcept {
            std::uint64_t value = seed;
            for (std::uint32_t step = 0; step < 100000; ++step) {
                value = value * 6364136223846793005U + 1442695040888963407U;
            }
            return Computed{value, is_main_thread};
        };
    };
    auto [spawned_left, spawned_right, after_spawn] =
        spawn::mint_spawn_on_host<spawn::BodyCoupling::Independent, Left, Right>(
            ctx, test_ctx, kStartCostHost, fixy::concurrent::WorkBudget{.read_bytes = 4 * MiB},
            perm::mint_permission_root<Whole>(), compute_from(1), compute_from(2))
            .expect("the spawn starts its bodies");
    auto forked = fixy::concurrent::mint_permission_fork<Left, Right>(ctx, std::move(after_spawn), compute_from(1),
                                                                      compute_from(2));
    auto [forked_left, forked_right, after_fork] = std::move(forked).expect("the fork starts its threads");
    ::foundation::linear::drop(std::move(after_fork));
    if (!spawned_left.is_on_main || !spawned_right.is_on_main || forked_left.is_on_main || forked_right.is_on_main) {
        ::fixy::report(::fixy::Sink::Err, "two long bodies on 4 MiB run on the wrong arm of a spawn or of a fork\n");
        return 1;
    }
    if (spawned_left.value != forked_left.value || spawned_right.value != forked_right.value) {
        ::fixy::report(::fixy::Sink::Err, "a long body gives another value on a thread of its own\n");
        return 1;
    }
    return 0;
}

// A working set in the private cache of one core is already hot there, so
// the parallelism rule keeps it on the calling thread.  A mint that
// started one thread per shard whatever the budget would fail here.
[[nodiscard]] int parallel_for_core_resident_runs_inline() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    ShardThreads<8> record{};
    record.run(spawn::independent_parts(*host), fixy::concurrent::ParallelismRule::budget_for_span<std::uint32_t>(8));
    if (!record.every_shard_ran_once()) {
        std::fprintf(stderr, "mint_parallel_for: a shard of the core-resident run did not run exactly once\n");
        return 1;
    }
    if (record.distinct_threads() != 1 || !record.ran_on(std::this_thread::get_id())) {
        std::fprintf(stderr,
                     "mint_parallel_for: a core-resident budget must run every shard on the calling thread, "
                     "but the shards ran on %zu threads\n",
                     record.distinct_threads());
        return 1;
    }
    return 0;
}

// Past L3 the rule goes parallel.  The mint runs no more workers than the
// factor of the decision, and runs each shard on exactly one thread.  The
// calling thread is a worker of the host for the call, so it can run shards.
[[nodiscard]] int parallel_for_dram_bound_caps_threads_at_the_factor() {
    const auto budget = dram_bound_budget();
    const auto decision =
        fixy::concurrent::ParallelismRule::recommend_for(fixy::concurrent::apply_pool_join_cost(this_host()), budget);
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    ShardThreads<16> record{};
    record.run(spawn::independent_parts(*host), budget);
    if (!record.every_shard_ran_once()) {
        std::fprintf(stderr, "mint_parallel_for: a shard of the DRAM-bound run did not run exactly once\n");
        return 1;
    }
    const std::size_t want_threads = decision.is_parallel() ? std::min<std::size_t>(16, decision.factor) : 1;
    if (record.distinct_threads() > want_threads) {
        std::fprintf(stderr, "mint_parallel_for: the shards ran on %zu threads, but the rule allows %zu\n",
                     record.distinct_threads(), want_threads);
        return 1;
    }
    return 0;
}

// Independent shards run on the threads of the host of their parts, and the
// loop starts no thread: on a host of one seat, sixteen shards of a run that
// the rule makes parallel run on the seat and on the calling thread, two
// threads at most, whatever the factor.
[[nodiscard]] int parallel_for_runs_on_the_threads_of_the_host() {
    using OneSeat = fixy::concurrent::PoolHost<1, 1>;
    ::fixy::Box<OneSeat> const host = fixy::concurrent::mint_pool_host<1, 1>(
                                          pool_host_rig::HostCtx{eff::testing::bg()}, fixy::thread::ThreadOptions{},
                                          fixy::concurrent::WorkerPlan<1>::flat(fixy::concurrent::WorkerCount{1}))
                                          .expect("the test starts the seat of its host");
    ShardThreads<16> record{};
    record.run(spawn::independent_parts(*host), dram_bound_budget());
    if (!record.every_shard_ran_once()) {
        ::fixy::report(::fixy::Sink::Err, "mint_parallel_for: a shard on a host of one seat did not run one time\n");
        return 1;
    }
    if (record.distinct_threads() > 2) {
        ::fixy::report(::fixy::Sink::Err,
                       "mint_parallel_for: the shards on a host of one seat ran on {} threads, want at most 2\n",
                       record.distinct_threads());
        return 1;
    }
    return 0;
}

// Inside the shared L3 the rule caps the factor below the shard count, so
// sixteen shards share a few threads.
[[nodiscard]] int parallel_for_l3_resident_shares_threads() {
    const fixy::concurrent::HostFacts host = this_host();
    const fixy::concurrent::WorkBudget budget{.read_bytes = (host.l2_bytes + host.l3_bytes) / 2};
    const auto decision =
        fixy::concurrent::ParallelismRule::recommend_for(fixy::concurrent::apply_pool_join_cost(host), budget);
    ::fixy::Box<pool_host_rig::Host> const pool = pool_host_rig::mint_host();
    ShardThreads<16> record{};
    record.run(spawn::independent_parts(*pool), budget);
    if (!record.every_shard_ran_once()) {
        std::fprintf(stderr, "mint_parallel_for: a shard of the L3-resident run did not run exactly once\n");
        return 1;
    }
    const std::size_t want_threads = decision.is_parallel() ? std::min<std::size_t>(16, decision.factor) : 1;
    if (record.distinct_threads() > want_threads || want_threads >= 16) {
        std::fprintf(stderr,
                     "mint_parallel_for: an L3-resident run used %zu threads for 16 shards, and the rule "
                     "allows %zu\n",
                     record.distinct_threads(), want_threads);
        return 1;
    }
    return 0;
}

}  // namespace

int main() {
    is_main_thread = true;
    // The cases read the host facts of this host, so the start loads them.
    const fixy::InitLoadCtx startup{eff::testing::init()};
    static_cast<void>(fixy::concurrent::ParallelismRule::load_host_facts(startup));
    if (const int rc = spawn_runs_every_child_and_returns_the_parent(); rc != 0) return rc;
    if (const int rc = spawn_arm_follows_the_budget(); rc != 0) return rc;
    if (const int rc = threads_begin_by_the_bytes_of_the_call(); rc != 0) return rc;
    if (const int rc = spawn_exchange_ends_under_each_budget(); rc != 0) return rc;
    if (const int rc = independent_bodies_share_only_what_nobody_writes(); rc != 0) return rc;
    if (const int rc = parallel_for_barrier_ends_under_each_budget(); rc != 0) return rc;
    if (const int rc = parallel_for_prices_independent_units_at_a_pool_join(); rc != 0) return rc;
    if (const int rc = spawn_prices_each_child_at_a_thread_start(); rc != 0) return rc;
    if (const int rc = a_fork_starts_the_threads_of_long_bodies_on_few_bytes(); rc != 0) return rc;
    if (const int rc = parallel_for_of_waiting_shards_dies_when_no_worker_starts(); rc != 0) return rc;
    if (const int rc = parallel_for_visits_every_element_once(); rc != 0) return rc;
    if (const int rc = parallel_for_with_one_shard_runs_inline(); rc != 0) return rc;
    if (const int rc = parallel_for_of_const_elements_reads_each_shard(); rc != 0) return rc;
    if (const int rc = parallel_for_core_resident_runs_inline(); rc != 0) return rc;
    if (const int rc = parallel_for_dram_bound_caps_threads_at_the_factor(); rc != 0) return rc;
    if (const int rc = parallel_for_l3_resident_shares_threads(); rc != 0) return rc;
    if (const int rc = parallel_for_runs_on_the_threads_of_the_host(); rc != 0) return rc;
    return 0;
}
