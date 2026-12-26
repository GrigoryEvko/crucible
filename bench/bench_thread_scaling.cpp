// The run of the thread scaling bench: it reads the arguments and runs the
// rows of each group of ops (bench_thread_scaling_rows.h).

#include <fixy/Core.h>
#include <fixy/os/Args.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"
#include "bench_thread_scaling_rows.h"

namespace bench_scaling {

namespace {

// The groups of ops of a run (the groups of ops).
enum class OpGroup : std::uint8_t {
    Add,
    Mpsc,
    Spsc,
    Mpmc,
};

// The group that an argument names, or none for an argument that names no
// group, such as a count of threads.
[[nodiscard]] ::fixy::Option<OpGroup> group_of(::fixy::TextView argument) noexcept {
    if (argument == ::fixy::TextView{"add"}) return ::fixy::some(OpGroup::Add);
    if (argument == ::fixy::TextView{"mpsc"}) return ::fixy::some(OpGroup::Mpsc);
    if (argument == ::fixy::TextView{"spsc"}) return ::fixy::some(OpGroup::Spsc);
    if (argument == ::fixy::TextView{"mpmc"}) return ::fixy::some(OpGroup::Mpmc);
    return ::fixy::none;
}

// The count of the groups of ops.
constexpr std::size_t kGroupCount = 4;

// The groups that the arguments name, or each group when no argument names
// one.  Complexity: linear in the arguments.
[[nodiscard]] ::fixy::FixedArray<bool, kGroupCount> groups_of(::fixy::os::Args const& arguments) noexcept {
    ::fixy::FixedArray<bool, kGroupCount> groups{};
    bool is_named = false;
    for (::fixy::CText const argument : arguments) {
        for (OpGroup const group : group_of(argument.view())) {
            groups.set(::fixy::Index<kGroupCount>::check(static_cast<std::size_t>(group))
                           .expect("a group is below the count of the groups"),
                       true);
            is_named = true;
        }
    }
    if (!is_named) {
        groups.fill(true);
    }
    return groups;
}

// Reads the counts of the rows (the counts of threads).  An argument that
// names a group of ops is no count.
[[nodiscard]] ::fixy::FixedList<ThreadCount, kMaxRows> counts_of(::fixy::os::Args const& arguments,
                                                                 bench::Spread const& spread) noexcept {
    ::fixy::FixedList<ThreadCount, kMaxRows> counts{};
    auto const add = [&counts, &spread](ThreadCount threads) noexcept {
        if (threads.raw() > spread.count() || threads.raw() > kMaxThreads) {
            ::fixy::fatal("a row of {} threads is larger than the {} slots of the run, or than {}", threads.raw(),
                          spread.count(), kMaxThreads);
        }
        static_cast<void>(counts.append(threads).expect("a run has at most kMaxRows counts"));
    };
    add(ThreadCount{1});
    if (spread.count() >= 2) add(ThreadCount{2});
    std::size_t groups = 0;
    for (::fixy::CText const argument : arguments) {
        if (group_of(argument.view()).is_some()) ++groups;
    }
    if (arguments.size() <= 1 + groups) {
        for (std::uint32_t threads = 4; threads <= 16 && threads <= spread.count(); threads *= 2)
            add(ThreadCount{threads});
        return counts;
    }
    bool is_program = true;
    for (::fixy::CText const argument : arguments) {
        if (is_program || group_of(argument.view()).is_some()) {
            is_program = false;
            continue;
        }
        std::uint32_t const threads =
            ::fixy::parse<std::uint32_t>(argument.view())
                .match([](std::uint32_t parsed) noexcept { return parsed; },
                       [&argument](::fixy::ParseError) noexcept -> std::uint32_t {
                           ::fixy::fatal("the argument '{}' is not a count of threads", argument.view());
                       });
        if (threads > 2) add(ThreadCount{threads});
    }
    return counts;
}

// The rows of each group of ops that the arguments name.
void run_groups(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts,
                ::fixy::FixedArray<bool, kGroupCount> const& groups, Reports& reports) noexcept {
    auto const has_group = [&groups](OpGroup group) noexcept {
        return *groups.get(static_cast<std::size_t>(group)).expect("a group is below the count of the groups");
    };
    if (has_group(OpGroup::Add)) {
        run_add_rows(spread, counts, reports);
        run_call_rows(spread, counts, reports);
    }
    if (has_group(OpGroup::Mpsc)) {
        run_mpsc_rows(spread, counts, reports);
        run_merge_rows(spread, counts, reports);
        run_merge_channel_rows(spread, counts, reports);
        run_lanes_channel_rows(spread, counts, reports);
    }
    if (has_group(OpGroup::Spsc)) {
        run_spsc_rows(spread, counts, reports);
    }
    if (has_group(OpGroup::Mpmc)) {
        run_mpmc_rows(spread, counts, reports);
    }
}

// The bench with the arguments of main (the counts of threads).
int run_bench(::fixy::os::Args const& arguments) {
    bench::print_system_info();
    bench::elevate_priority();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    ::fixy::FixedList<ThreadCount, kMaxRows> const counts = counts_of(arguments, spread);
    if (spread.source() == bench::SpreadSource::Claim) {
        bench::print("  slots: the {} claimed cores, slot k on core k, from cpu{}\n", spread.count(),
                     bench::printed_cpu(spread.of_slot(bench::kMeasuringSlot)));
        bench::print("  the rows stop at {} threads, the claimed cores: a row on cores outside the claim would "
                     "measure the work of the other programs on them, not the op\n",
                     spread.count());
    } else {
        bench::print("  NOTE: no claimed core.  The {} slots take one CPU of each core of the affinity, then the "
                     "SMT siblings, and other work can use them, so each row is noisy\n",
                     spread.count());
    }
    bench::print("  the consumer in another L3 group: cpu{}\n", bench::printed_cpu(other_l3_cpu_of(spread)));
    for (ThreadCount const threads : counts) {
        if (threads.raw() > bench::kPauseThreads) {
            bench::print("  NOTE: a row of {} threads has more threads than the {} that the pause check reads\n",
                         threads.raw(), bench::kPauseThreads);
        }
    }
    ::fixy::FixedArray<bool, kGroupCount> const groups = groups_of(arguments);
    // The reports of each row hold more than half a megabyte, so they live on
    // the heap and not on the stack of the main thread.
    ::fixy::Box<Reports> boxed = ::fixy::mint_box<Reports>(eff::testing::test().alloc);
    boxed = ::fixy::with_mut(std::move(boxed), [&spread, &counts, &groups](Reports& reports) noexcept {
        run_groups(spread, counts.view(), groups, reports);
        bench::emit_reports_json(reports.view(), bench::env_json());
    });
    return 0;
}

}  // namespace

}  // namespace bench_scaling

int main() { return bench_scaling::run_bench(::fixy::os::args()); }
