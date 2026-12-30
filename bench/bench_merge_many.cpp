// Seven producers and one consumer over a merge channel (fixy/concurrent/MergeChannel.h), each
// on a thread and a core of its own, inside one L3 group.
//
// Row
//   merge of 7 producers, 4096 pops   the main thread pops from seven full lanes.  One op is all
//                                     the pops, so the report gives the rate of the merge and not
//                                     the time of one call
//
//   The producers push more than one consumer takes, so each lane stays full and the row shows the
//   pop.  A single thread hides most of the cost of a pop: with one more jump in the pop, this row
//   goes from 10.4 to 12.9 us on an EPYC 9754, and the row "merge full lane, 256 pops" of
//   bench_merge_pair loses only 3.5 %.
//
// Places of the row
//   The row runs three times, each time with a new channel and new threads.  The ring of the
//   channel stands in the frame of its mint, so each run puts it at another place of the stack.
//   The bench keeps the report with the middle p50 (bench_places.h).
//
// Command
//   python3 utils/bin/loop bench bench_merge_many

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Effect.h>

#include "bench_harness.h"
#include "bench_places.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;

// The context that starts the producers: Bg for the threads, Alloc for their frames.
using Starter = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using Item = std::uint64_t;
constexpr std::uint32_t kProducers = 7;
using Merge = cc::MergeOf<Item, cc::LaneCells{1024}, cc::LaneCount{kProducers}>;

// The pops of one sample: some visits of each lane.
constexpr std::size_t kPops = 4096;

// True when the row is over.  The main thread writes it.
struct alignas(64) EndLine {
    ::fixy::Atomic<bool> is_over{false};
};

// The pops of one sample.  A pop with no item counts too, and it pauses, so a consumer that waits for
// its producers shows as a slower row.
//
// The loop is a function of its own, and it keeps only a sum and a count.  In a loop with more values
// around the pop, such as the one of the harness, the compiler moves registers on the shortest path of
// the pop.  Each pop then takes 3 ns, and a slower pop does not show.
template <class Consumer>
[[nodiscard, gnu::noinline, gnu::aligned(64)]] Item pop_full_lanes(Consumer& source, eff::cap::Nondet merge) noexcept {
    Item sum = 0;
    for (std::size_t count = 0; count < kPops; ++count) {
        ::fixy::Option<Item> item = source.try_pop(merge);
        bool const has_item = item.is_some();
        sum += std::move(item).value_or(0);
        if (!has_item) CRUCIBLE_SPIN_PAUSE;
    }
    return sum;
}

// The threads of the producers, each on the core of one slot after the one of the main thread.
[[nodiscard]] ::fixy::thread::ThreadOptions place_producers(bench::Spread const& spread) noexcept {
    ::fixy::AffinityMask mask{};
    for (std::uint32_t slot = 1; slot <= kProducers; ++slot) {
        ::fixy::CpuIndex const cpu =
            spread.of_slot(bench::ThreadSlot{slot}).expect("the run has a slot for each thread");
        mask = ::fixy::AffinityLattice::join(
            mask, ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a spread has a mask"));
    }
    return ::fixy::thread::ThreadOptions{
        .name = "merge-many", .affinity = mask, .placement = ::fixy::thread::ThreadPlacement::OneCpuEach};
}

// The row at one place: the frame of the mint, and thus the ring, lies Shift bytes farther down the
// stack.
template <std::size_t Shift>
[[nodiscard, gnu::noinline]] bench::Report run_place(bench::Spread const& spread) noexcept {
    ::fixy::FixedArray<std::uint8_t, Shift> shift{};
    bench::do_not_optimize(shift);
    bench::Run const timed = bench::Run{"merge of 7 producers, 4096 pops"}
                                 .core(spread.of_slot(bench::kMeasuringSlot).expect("the run has a first slot"))
                                 .batch(1)
                                 .samples(5000)
                                 .warmup(500)
                                 .max_wall_ms(1000);
    EndLine end{};
    bench::Report report{};
    eff::cap::Nondet const merge = eff::testing::test().nondet;
    auto body = [&end, &spread, &timed, &report, merge](auto&, auto consumer, auto producers) noexcept {
        auto const push_to_the_end = [&end](::fixy::thread::BesideIndex, auto producer, auto const&) noexcept {
            // A push of a full lane reads the tail that the consumer publishes, so it pauses before
            // the next one.
            for (Item next = 0; !end.is_over.load_acquire(); ++next) {
                while (!producer.try_push(next) && !end.is_over.load_acquire())
                    CRUCIBLE_SPIN_PAUSE;
            }
            return std::move(producer).close();
        };
        auto measure = [&end, &timed, merge, owned = std::move(consumer)]() mutable noexcept {
            auto last = std::move(owned);
            bench::Report measured = timed.measure([source = ::fixy::to(last), merge]() noexcept {
                Item const sum = pop_full_lanes(*source, merge);
                bench::do_not_optimize(sum);
            });
            end.is_over.store_release(true);
            static_cast<void>(std::move(last).close());
            return measured;
        };
        report = ::fixy::thread::run_beside_rights(Starter{eff::testing::bg()}, place_producers(spread),
                                                   std::move(producers), push_to_the_end, std::move(measure))
                     .expect("the thread door starts a thread for each producer");
    };
    static_cast<void>(
        cc::mint_merge<Merge>(eff::testing::test().alloc, Merge::producer_count::constant<kProducers>(), body));
    return report;
}

int run_bench() {
    bench::print_system_info();
    bench::elevate_priority();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    if (spread.source() != bench::SpreadSource::Claim) {
        bench::print("  no claimed core: other work can use the CPUs of the slots, so the row is noisy\n");
    }
    if (spread.count() <= kProducers) {
        bench::print("  the bench needs {} slots at least, and the run has {}\n", kProducers + 1, spread.count());
        return 1;
    }
    bench::Report first = run_place<64>(spread);
    bench::Report second = run_place<1344>(spread);
    bench::Report third = run_place<2688>(spread);
    ::fixy::FixedList<bench::Report, 1> reports{};
    bench::add_report(reports, bench::middle_of(std::move(first), std::move(second), std::move(third)));
    bench::emit_reports(reports.view(), bench::env_json());
    return 0;
}

}  // namespace

int main() { return run_bench(); }
