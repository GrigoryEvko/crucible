// The two arms of a spawn of independent children, beside each other and around the size
// at which the parallelism rule goes from one arm to the other.
//
// Work
//   Each child adds two runs of floats into its own part of a third run.  A part is an
//   equal share of the set, and the set counts the three runs.  The add is the walk that
//   gives the unit of kThreadStartBytes of fixy/concurrent/ParallelismRule.h.
//
// Rows
//   Two and four children, at sizes below, at and above the limit of the shape
//   child_threads.  Each size has a row of the arm on the calling thread and a row of the
//   arm with a thread for each child.  The facts of a stated host force the arm, so a row
//   does not depend on the rule.  A line for each size gives the p50 of both arms, the arm of
//   the rule on this host and the faster arm.
//
// Cores
//   A fork gives its threads the affinity of its caller.  So no row pins the measuring
//   thread, and the kernel gives each thread a core of the claim.  Run the bench with
//   loop bench --scale 5, on cores that the kernel balances.  The reserved cores of loop bench
//   are an isolated partition.  The kernel moves no thread there, so all threads of a fork
//   stay on the CPU of the caller, and the threads look slower at each size.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/Linear.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;
namespace spawn = ::fixy::spawn;

using ::fixy::concurrent::HostFacts;
using ::fixy::concurrent::WorkBudget;
using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using Storage = ::fixy::HeapArray<float, ::foundation::core::Alloc, 64>;

constexpr std::size_t kMiB = std::size_t{1} << 20;
constexpr std::size_t kWallMs = 1500;
constexpr std::size_t kSizes = 5;
constexpr std::size_t kRows = 4 * kSizes;

// The children of a spawn of Count children.
template <std::size_t Count>
struct Whole;
template <std::size_t Count, std::size_t Index>
struct Child {
    using permission_row = eff::Row<>;
    using permission_parent = Whole<Count>;
};
template <>
struct Whole<2> {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<Child<2, 0>, Child<2, 1>>;
};
template <>
struct Whole<4> {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<Child<4, 0>, Child<4, 1>, Child<4, 2>, Child<4, 3>>;
};

// A host whose private cache holds each set, and a host whose caches hold none and whose
// threads cost nothing.
constexpr HostFacts kInlineHost{.l1d_bytes = std::size_t{1} << 40,
                                .l2_bytes = std::size_t{1} << 40,
                                .l3_bytes = std::size_t{1} << 40,
                                .process_cpus = 64,
                                .largest_l3_group_cores = 8};
constexpr HostFacts kThreadHost{
    .l1d_bytes = 1, .l2_bytes = 2, .l3_bytes = 4, .process_cpus = 64, .largest_l3_group_cores = 8};

// The add of two runs into a third one of the same count.
template <class Run>
[[gnu::noipa, gnu::hot]] void add_runs(Run& out, ::fixy::View<float const> left,
                                       ::fixy::View<float const> right) noexcept {
    auto first = left.begin();
    auto second = right.begin();
    for (float& element : out) {
        element = *first + *second;
        ++first;
        ++second;
    }
}

// The three runs of one size, whose set has the stated bytes.
struct Runs {
    Storage out;
    Storage left;
    Storage right;

    [[nodiscard]] std::size_t set_bytes() const noexcept { return 3 * sizeof(float) * left.size(); }
};

[[nodiscard]] Storage fill_run(std::size_t count) {
    return ::fixy::mint_heap_array_with<float, 64>(
        eff::testing::test().alloc, ::fixy::HeapCount<float, 64>::expect_fits(count, "the run of the bench fits"),
        [](std::size_t position) noexcept { return static_cast<float>(position % 1021) * 0.25f + 0.5f; });
}

// The runs of a set of the bytes.  Each run has a multiple of 16 floats for each child.
[[nodiscard]] Runs runs_of(std::size_t set_bytes) {
    std::size_t const count = set_bytes / (3 * sizeof(float)) / 64 * 64;
    return Runs{.out = fill_run(count), .left = fill_run(count), .right = fill_run(count)};
}

// The body of the child at the index: the add of its share.
template <std::size_t Count, class Run>
[[nodiscard]] auto add_share(Run run, std::size_t index, ::fixy::View<float const> left,
                             ::fixy::View<float const> right) noexcept {
    std::size_t const share = left.size() / Count;
    return [out = std::move(run), first = left.window(index * share, share).expect("the share is in the run"),
            second = right.window(index * share, share).expect("the share is in the run")](
               auto const&, auto const&) mutable noexcept { add_runs(out, first, second); };
}

[[nodiscard]] auto split_in_half(auto run) noexcept {
    std::size_t const half = run.size() / 2;
    return split_at(std::move(run), half).expect("the half is in the run");
}

// One spawn of Count children over the runs on the arm of the host.
template <std::size_t Count>
void add_with_children(HostFacts const& host, Runs& runs) noexcept {
    BgCtx const ctx{eff::testing::bg()};
    ::fixy::TestRunnerCtx const test{eff::testing::test()};
    WorkBudget const budget{.read_bytes = runs.set_bytes()};
    ::fixy::View<float const> const left = runs.left.view();
    ::fixy::View<float const> const right = runs.right.view();
    runs.out = ::fixy::with_mut(std::move(runs.out), [&](auto whole) noexcept {
        auto [low, high] = split_in_half(std::move(whole));
        if constexpr (Count == 2) {
            ::foundation::linear::drop(
                spawn::mint_spawn_on_host<spawn::BodyCoupling::Independent, Child<2, 0>, Child<2, 1>>(
                    ctx, test, host, budget, perm::mint_permission_root<Whole<2>>(),
                    add_share<2>(std::move(low), 0, left, right), add_share<2>(std::move(high), 1, left, right))
                    .expect("the spawn starts its children"));
        } else {
            auto [run0, run1] = split_in_half(std::move(low));
            auto [run2, run3] = split_in_half(std::move(high));
            ::foundation::linear::drop(
                spawn::mint_spawn_on_host<spawn::BodyCoupling::Independent, Child<4, 0>, Child<4, 1>, Child<4, 2>,
                                          Child<4, 3>>(
                    ctx, test, host, budget, perm::mint_permission_root<Whole<4>>(),
                    add_share<4>(std::move(run0), 0, left, right), add_share<4>(std::move(run1), 1, left, right),
                    add_share<4>(std::move(run2), 2, left, right), add_share<4>(std::move(run3), 3, left, right))
                    .expect("the spawn starts its children"));
        }
    });
}

// Prints the CPU of the caller and the CPU of each child of one spawn on threads.  Children
// that share one CPU run in turns, so such a run measures no spawn (the cores).
template <std::size_t... Index>
void print_cpus_of_children(std::index_sequence<Index...> /*children*/) noexcept {
    constexpr std::size_t count = sizeof...(Index);
    BgCtx const ctx{eff::testing::bg()};
    ::fixy::TestRunnerCtx const test{eff::testing::test()};
    auto const read_cpu = [](auto const&, auto const&) noexcept {
        return bench::printed_cpu(bench::detail::calling_cpu());
    };
    auto cpus = spawn::mint_spawn_on_host<spawn::BodyCoupling::Independent, Child<count, Index>...>(
                    ctx, test, kThreadHost, WorkBudget{.read_bytes = kMiB}, perm::mint_permission_root<Whole<count>>(),
                    ((void)Index, read_cpu)...)
                    .expect("the spawn starts its children");
    bench::print("  {} children on threads: the caller runs on cpu{}, and the children on", count,
                 bench::printed_cpu(bench::detail::calling_cpu()));
    (bench::print(" cpu{}", cpus.at(::fixy::index<Index>())), ...);
    bench::print("\n");
    ::foundation::linear::drop(std::move(cpus.at(::fixy::index<count>())));
}

template <std::size_t Count>
[[nodiscard]] bench::Report measure_arm(bench::Run run, HostFacts const& host, Runs& runs) {
    return run.no_pin().batch(1).warmup(16).max_wall_ms(kWallMs).measure(
        [&host, &runs] { add_with_children<Count>(host, runs); });
}

// The two rows of one size, and its line.
template <std::size_t Count>
void run_size(std::size_t mebibytes, bench::Run inline_run, bench::Run thread_run, HostFacts const& this_host,
              ::fixy::FixedList<bench::Report, kRows>& all) {
    Runs runs = runs_of(mebibytes * kMiB);
    bench::Report on_caller = measure_arm<Count>(std::move(inline_run), kInlineHost, runs);
    bench::Report on_threads = measure_arm<Count>(std::move(thread_run), kThreadHost, runs);
    on_caller.print_text();
    on_threads.print_text();
    bool const takes_threads = spawn::choose_spawn_arm(spawn::BodyCoupling::Independent, this_host,
                                                       WorkBudget{.read_bytes = runs.set_bytes()}, Count)
                            == spawn::SpawnArm::ThreadPerChild;
    auto const name_arm = [](bool is_on_threads) noexcept {
        return is_on_threads ? ::fixy::TextView{"threads"} : ::fixy::TextView{"the caller"};
    };
    bench::print("  {} children, {} MiB: p50 {} ns on the caller and {} ns on threads.  The rule takes {}, and {} is "
                 "faster\n",
                 Count, mebibytes, ::fixy::Fixed<0>{on_caller.pct.p50}, ::fixy::Fixed<0>{on_threads.pct.p50},
                 name_arm(takes_threads), name_arm(on_threads.pct.p50 < on_caller.pct.p50));
    bench::add_report(all, std::move(on_caller));
    bench::add_report(all, std::move(on_threads));
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    const ::fixy::InitLoadCtx startup{eff::testing::init()};
    static_cast<void>(::fixy::concurrent::ParallelismRule::load_host_facts(startup));
    HostFacts const host = ::fixy::concurrent::ParallelismRule::host_facts(eff::testing::test().nondet);
    bench::print("  this host: L2 {} bytes, {} CPUs of the process, the start of a thread {} bytes\n", host.l2_bytes,
                 host.process_cpus, host.thread_start_bytes);
    print_cpus_of_children(std::make_index_sequence<2>{});
    print_cpus_of_children(std::make_index_sequence<4>{});
    ::fixy::FixedList<bench::Report, kRows> reports{};
    run_size<2>(7, bench::Run{"2 children, 7 MiB [caller]"}, bench::Run{"2 children, 7 MiB [threads]"}, host, reports);
    run_size<2>(9, bench::Run{"2 children, 9 MiB [caller]"}, bench::Run{"2 children, 9 MiB [threads]"}, host, reports);
    run_size<2>(10, bench::Run{"2 children, 10 MiB [caller]"}, bench::Run{"2 children, 10 MiB [threads]"}, host,
                reports);
    run_size<2>(12, bench::Run{"2 children, 12 MiB [caller]"}, bench::Run{"2 children, 12 MiB [threads]"}, host,
                reports);
    run_size<2>(18, bench::Run{"2 children, 18 MiB [caller]"}, bench::Run{"2 children, 18 MiB [threads]"}, host,
                reports);
    run_size<4>(9, bench::Run{"4 children, 9 MiB [caller]"}, bench::Run{"4 children, 9 MiB [threads]"}, host, reports);
    run_size<4>(11, bench::Run{"4 children, 11 MiB [caller]"}, bench::Run{"4 children, 11 MiB [threads]"}, host,
                reports);
    run_size<4>(12, bench::Run{"4 children, 12 MiB [caller]"}, bench::Run{"4 children, 12 MiB [threads]"}, host,
                reports);
    run_size<4>(16, bench::Run{"4 children, 16 MiB [caller]"}, bench::Run{"4 children, 16 MiB [threads]"}, host,
                reports);
    run_size<4>(24, bench::Run{"4 children, 24 MiB [caller]"}, bench::Run{"4 children, 24 MiB [threads]"}, host,
                reports);
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
