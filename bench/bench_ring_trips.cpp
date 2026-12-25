// The trip of one item over the stream ring and over the SPSC ring, in one run, with a budget for
// their ratio.
//
// Trip
//   The thread of slot 0 pushes a number into one ring and waits for its answer in a second
//   ring of the same kind.  The other thread works on the number and pushes the result back.
//   Its work is 1 to 32 steps of a linear congruential generator, and the high bits of the
//   number give their count, so the work starts from the item and its length changes from trip
//   to trip.  Each side holds its two positions in its frame, and it spins with
//   CRUCIBLE_SPIN_PAUSE after an empty pop.  So each ring holds one item at most: the trip
//   shows what a ring adds to an item that stands alone.
//
// Rows
//   A row has one size of item, one count of cells and one place of the other thread: in the L3
//   group of slot 0, or in another group.  Each row measures the two rings kRounds times in
//   turn, and each second round starts with the other ring.  A line gives p50, the mean, p99
//   and the maximum of each round.  The last line of a row gives the stream ring divided by the
//   SPSC ring, for the mean and for p99.
//
// Mean
//   The mean judges a row, because p50 hides a longer trip.  A side that waits finds its item
//   only after a whole pause, about 30 ns on an EPYC 9754, and the clock of that host steps by
//   10 ns.  So p50 stays at one value and then jumps by a pause.  With 10 more multiplies in
//   each push of the stream ring, the mean of the rows of one L3 group grew by 7 to 14 ns, and
//   p50 grew by 0 to 10 ns.  With 20 more multiplies the mean grew by 25 to 41 ns, and p50 by
//   30 to 50 ns.
//
// Budget
//   The stream ring wins the rate, and this bench holds its answer time.  A row fails when the
//   ratio of the means is over its budget in more than half of its rounds (budget_of).  So two
//   disturbed rounds fail no row, and a slower push or pop lengthens each round.
//
//   Each budget is about 0.03 above the largest middle round of two builds on an EPYC 9754, on
//   more than fifteen pairs of cores for each place.  The middle rounds:
//     - One L3 group: 0.90 to 0.98 for 8 bytes, 1.17 to 1.22 for 16 and 1.11 to 1.21 for 24.
//     - Two L3 groups: 0.76 to 0.89 for 8 bytes, 1.11 to 1.24 for 16 and 1.10 to 1.17 for 24.
//   With the 20 multiplies above, each row of one group is over its budget, and no row of two
//   groups is.  With the 10 multiplies no row is over.  So the budget finds a large loss, and
//   an A/B of two builds on the same cores must find a small one.  No other processor has a
//   measure, and its ratios can differ.
//
//   A run with no claim of loop bench shares its cores with other work, so it prints its rows
//   and gives no verdict.
//
// Cores
//   The bench states CORES 9 in bench/CMakeLists.txt.  On a host with eight cores in an L3
//   group, the ninth core is in another group.  A claim inside one group gives no rows of the
//   other place.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/SpscRing.h>
#include <fixy/concurrent/StreamRing.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace core = ::foundation::core;
namespace eff = ::foundation::effects;

constexpr eff::Alloc kAlloc = eff::testing::test().alloc;

// The rounds of each row.
constexpr std::size_t kRounds = 5;

// The timed trips of one round of one ring, and the trips before them.
constexpr std::size_t kSamples = 20000;
constexpr std::size_t kWarmups = 2000;

// The rows of a run: three sizes of item, two counts of cells and two places.
constexpr std::size_t kMostRows = 12;

// The reports of a run: one for each round of each of the two rings of a row.
using Reports = ::fixy::FixedList<bench::Report, kMostRows * kRounds * 2>;

// An item of Words words of 8 bytes, whose first word is its number.
template <std::size_t Words>
struct Item final {
    ::fixy::FixedArray<std::uint64_t, Words> words{};
};

template <std::size_t Words>
[[nodiscard]] [[gnu::always_inline]] inline Item<Words> item_of(std::uint64_t number) noexcept {
    Item<Words> item{};
    item.words.set(::fixy::index<0>(), number);
    return item;
}

// The owners of the two kinds of ring.  A row runs one producer and one consumer of each ring,
// so the bench makes the proof of each side, as the channel of a wire makes it for its handles.
template <std::size_t Words, std::size_t Cells>
struct SpscOwner final {
    using Ring = ::fixy::concurrent::SpscRing<Item<Words>, Cells, SpscOwner>;

    [[nodiscard]] static constexpr auto producer() noexcept { return typename Ring::producer_proof{}; }
    [[nodiscard]] static constexpr auto consumer() noexcept { return typename Ring::consumer_proof{}; }
};
template <std::size_t Words, std::size_t Cells>
struct StreamOwner final {
    using Ring = ::fixy::concurrent::StreamRing<Item<Words>, Cells, StreamOwner>;

    [[nodiscard]] static constexpr auto producer() noexcept { return typename Ring::producer_proof{}; }
    [[nodiscard]] static constexpr auto consumer() noexcept { return typename Ring::consumer_proof{}; }
};

// The two rings of a trip: the numbers go through there, and the answers come through back.
template <class Owner>
struct RingPair final {
    typename Owner::Ring there{};
    typename Owner::Ring back{};
};

// The cores of the two threads of a row, or no core for a run with no claim.
struct RowCores final {
    ::fixy::Option<::fixy::CpuIndex> asking{};
    ::fixy::Option<::fixy::CpuIndex> answering{};
};

// Pins the calling thread to its core, when the run has one.
void pin_to(::fixy::Option<::fixy::CpuIndex> const& cpu) noexcept {
    cpu.match(
        [](::fixy::CpuIndex held) noexcept {
            bench::pin_calling_thread_to(held).expect("the pin of a thread of the bench to a core of its claim");
        },
        []() noexcept {});
}

// The next item of a ring of one item, after a spin with a pause at each empty pop.
template <class Owner, class Position>
[[nodiscard]] [[gnu::always_inline]] inline std::uint64_t wait_for_number(typename Owner::Ring& ring,
                                                                          Position& own) noexcept {
    while (true) {
        for (auto const& item : ring.try_pop_proven(Owner::consumer(), own))
            return item.words.at(::fixy::index<0>());
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The push of one item into a ring that holds no other item, so the ring has room.
template <class Owner, std::size_t Words, class Position>
[[gnu::always_inline]] inline void push_number(typename Owner::Ring& ring, Position& own,
                                               std::uint64_t number) noexcept {
    CRUCIBLE_FATAL_INVARIANT(ring.try_push_proven(Owner::producer(), own, item_of<Words>(number)));
}

// The answer to a number: 1 to 32 steps of a linear congruential generator.
[[nodiscard]] [[gnu::always_inline]] inline std::uint64_t answer_of(std::uint64_t question) noexcept {
    std::uint64_t number = question;
    for (std::uint64_t left = (question >> 59) + 1; left != 0; --left)
        number = number * 6364136223846793005U + 1442695040888963407U;
    return number;
}

// The thread that asks: it writes the ticks of each trip after the warmups into the run of the
// caller.  Each loop starts at 64 bytes, so the other code of the bench moves no row.
template <class Owner, std::size_t Words, class Ticks>
[[gnu::noinline, gnu::aligned(64)]] void ask_each(RingPair<Owner>& rings, Ticks& ticks) noexcept {
    auto out = rings.there.open_producer(Owner::producer());
    auto in = rings.back.open_consumer(Owner::consumer());
    std::uint64_t number = 1;
    for (std::size_t warmup = 0; warmup < kWarmups; ++warmup) {
        push_number<Owner, Words>(rings.there, out, number);
        number = wait_for_number<Owner>(rings.back, in);
    }
    for (std::uint64_t& trip : ticks) {
        std::uint64_t const start = bench::rdtsc_start();
        push_number<Owner, Words>(rings.there, out, number);
        number = wait_for_number<Owner>(rings.back, in);
        trip = core::saturating_sub(bench::rdtsc_end(), start);
    }
    rings.back.end_consumer_proven(Owner::consumer(), std::move(in));
}

// The thread that answers each trip of a round.
template <class Owner, std::size_t Words>
[[gnu::noinline, gnu::aligned(64)]] void answer_each(RingPair<Owner>& rings) noexcept {
    auto in = rings.there.open_consumer(Owner::consumer());
    auto out = rings.back.open_producer(Owner::producer());
    for (std::size_t trip = 0; trip < kWarmups + kSamples; ++trip)
        push_number<Owner, Words>(rings.back, out, answer_of(wait_for_number<Owner>(rings.there, in)));
    rings.there.end_consumer_proven(Owner::consumer(), std::move(in));
}

// One round of one ring: the report of its trips.
template <class Owner, std::size_t Words>
[[nodiscard]] bench::Report measure_round(::fixy::BgLoadCtx const& ctx, RowCores const& cores,
                                          bench::RunName const& name) noexcept {
    ::fixy::Box<RingPair<Owner>> boxed = ::fixy::mint_box<RingPair<Owner>>(kAlloc);
    RingPair<Owner>& rings = *boxed;
    ::fixy::HeapArray<std::uint64_t> ticks =
        ::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<std::uint64_t>::constant<kSamples>(), std::uint64_t{0});
    auto asking = [&rings, &cores, &ticks]() noexcept {
        pin_to(cores.asking);
        ticks = ::fixy::with_mut(std::move(ticks), [&rings](auto run) noexcept { ask_each<Owner, Words>(rings, run); });
    };
    auto answering = [&rings, &cores]() noexcept {
        pin_to(cores.answering);
        answer_each<Owner, Words>(rings);
    };
    ::fixy::thread::run_joined_raw_probe(ctx, ::fixy::TestRunnerCtx{eff::testing::test()},
                                         "the asking thread writes the ticks of the caller on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(asking), std::move(answering))
        .expect("the two threads of a round start and join");
    ::fixy::HeapArray<double> times = ::fixy::mint_heap_array_with<double>(
        kAlloc, ::fixy::HeapCount<double>::constant<kSamples>(), [&ticks](std::size_t trip) noexcept {
            return static_cast<double>(*ticks.view().get(trip).expect("a trip of the round"))
                 * bench::Timer::ns_per_cycle();
        });
    return bench::report_of_samples(name, ::fixy::ElementCount{1}, times);
}

// The place of the two threads of a row.
enum class Place : std::uint8_t {
    one_group,
    two_groups,
    no_claim,
};

[[nodiscard]] ::fixy::TextView name_of(Place place) noexcept {
    if (place == Place::one_group) return "one L3 group";
    if (place == Place::two_groups) return "two L3 groups";
    return "no claimed core";
}

// A time of the stream ring divided by the same time of the SPSC ring.
struct TripRatio final {
    double value = 0.0;

    [[nodiscard]] constexpr bool is_over(TripRatio other) const noexcept { return value > other.value; }
};

// The largest ratio of the means of a row of items of Words words (the budget).  A row with no
// claim gets no verdict, and it prints the budget of one group.
template <std::size_t Words>
[[nodiscard]] TripRatio budget_of(Place place) noexcept {
    static_assert(Words >= 1 && Words <= 3);
    if (place == Place::two_groups) return TripRatio{Words == 1 ? 0.92 : Words == 2 ? 1.27 : 1.20};
    return TripRatio{Words == 1 ? 1.01 : Words == 2 ? 1.25 : 1.24};
}

[[nodiscard]] TripRatio ratio_of(double stream_ns, double spsc_ns) noexcept {
    CRUCIBLE_PRE(spsc_ns > 0.0);
    return TripRatio{stream_ns / spsc_ns};
}

// The ratios of the rounds of a row, and the least and the largest of them.
using RoundRatios = ::fixy::FixedArray<TripRatio, kRounds>;
struct RatioRange final {
    TripRatio least{};
    TripRatio largest{};
};

[[nodiscard]] RatioRange range_of(RoundRatios const& ratios) noexcept {
    TripRatio const first = ratios.at(::fixy::index<0>());
    RatioRange range{.least = first, .largest = first};
    for (TripRatio const ratio : ratios) {
        if (range.least.is_over(ratio)) range.least = ratio;
        if (ratio.is_over(range.largest)) range.largest = ratio;
    }
    return range;
}

// Prints the p50, the mean, the p99 and the maximum of one round of one ring.
void print_round(bench::Report const& report) noexcept {
    bench::print("  {}: p50={} ns  mean={} ns  p99={} ns  max={} ns\n", report.name.view(),
                 ::fixy::Fixed<1>{report.pct.p50}, ::fixy::Fixed<1>{report.pct.mean}, ::fixy::Fixed<1>{report.pct.p99},
                 ::fixy::Fixed<1>{report.pct.max});
}

// What a row says about its budget.
enum class RowVerdict : std::uint8_t {
    within,
    over,
};

// The rounds of one row, and its verdict: over when the run has a claim and more than half of
// the rounds are over the budget.
template <std::size_t Words, std::size_t Cells>
[[nodiscard]] RowVerdict run_row(::fixy::BgLoadCtx const& ctx, RowCores const& cores, Place place,
                                 Reports& reports) noexcept {
    TripRatio const budget = budget_of<Words>(place);
    RoundRatios means{};
    RoundRatios tails{};
    std::size_t rounds_over = 0;
    for (auto const round : means.indices()) {
        auto const measure = [&]<class Owner>(::fixy::TextView ring) noexcept {
            return measure_round<Owner, Words>(ctx, cores,
                                               bench::format_name("trip, {} ring, {} bytes, {} cells, {}, round {}",
                                                                  ring, Words * 8, Cells, name_of(place),
                                                                  round.raw() + 1));
        };
        auto const of_stream = [&measure]() noexcept {
            return measure.template operator()<StreamOwner<Words, Cells>>("stream");
        };
        auto const of_spsc = [&measure]() noexcept {
            return measure.template operator()<SpscOwner<Words, Cells>>("SPSC");
        };
        bench::Report stream{};
        bench::Report spsc{};
        if (round.raw() % 2 == 0) {
            stream = of_stream();
            spsc = of_spsc();
        } else {
            spsc = of_spsc();
            stream = of_stream();
        }
        print_round(stream);
        print_round(spsc);
        TripRatio const mean = ratio_of(stream.pct.mean, spsc.pct.mean);
        means.set(round, mean);
        tails.set(round, ratio_of(stream.pct.p99, spsc.pct.p99));
        if (mean.is_over(budget)) ++rounds_over;
        bench::add_report(reports, std::move(stream));
        bench::add_report(reports, std::move(spsc));
    }
    bool const is_judged = place != Place::no_claim;
    RowVerdict const verdict = is_judged && rounds_over * 2 > kRounds ? RowVerdict::over : RowVerdict::within;
    RatioRange const mean = range_of(means);
    RatioRange const tail = range_of(tails);
    bench::print("ratio, {} bytes, {} cells, {}: mean {} to {}, p99 {} to {}, budget {}, {} of {} rounds over it{}\n",
                 Words * 8, Cells, name_of(place), ::fixy::Fixed<3>{mean.least.value},
                 ::fixy::Fixed<3>{mean.largest.value}, ::fixy::Fixed<3>{tail.least.value},
                 ::fixy::Fixed<3>{tail.largest.value}, ::fixy::Fixed<2>{budget.value}, rounds_over, kRounds,
                 verdict == RowVerdict::over ? ::fixy::TextView{"  OVER"} : ::fixy::TextView{});
    return verdict;
}

// The rows of one place, and the count of those over their budget.
[[nodiscard]] std::size_t run_place(::fixy::BgLoadCtx const& ctx, RowCores const& cores, Place place,
                                    Reports& reports) noexcept {
    std::size_t over = 0;
    auto const count = [&over](RowVerdict verdict) noexcept { over += verdict == RowVerdict::over ? 1U : 0U; };
    count(run_row<1, 1024>(ctx, cores, place, reports));
    count(run_row<1, 4096>(ctx, cores, place, reports));
    count(run_row<2, 1024>(ctx, cores, place, reports));
    count(run_row<2, 4096>(ctx, cores, place, reports));
    count(run_row<3, 1024>(ctx, cores, place, reports));
    count(run_row<3, 4096>(ctx, cores, place, reports));
    return over;
}

// The first core of the claim in the L3 group of slot 0 and the first one outside it.
struct Partners final {
    ::fixy::Option<::fixy::CpuIndex> same_group{};
    ::fixy::Option<::fixy::CpuIndex> other_group{};
};

// The partners of slot 0.  A host whose sysfs gives no L3 group counts each core as one of the
// group of slot 0.  Complexity: linear in the slots.
[[nodiscard]] Partners partners_of(bench::Cores const& cores) noexcept {
    Partners partners{};
    for (::fixy::CpuIndex const first : cores.of_slot(bench::kMeasuringSlot)) {
        ::fixy::AffinityMask const group = bench::read_l3_group(first);
        for (::fixy::CpuIndex const cpu : cores.slots()) {
            if (cpu == first) continue;
            auto& partner = group.is_empty() || group.holds(cpu) ? partners.same_group : partners.other_group;
            if (partner.is_none()) partner = ::fixy::some(cpu);
        }
    }
    return partners;
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    bench::Cores const cores = bench::Cores::of_calling_thread();
    ::fixy::Option<::fixy::CpuIndex> const asking = cores.of_slot(bench::kMeasuringSlot);
    Partners const partners = partners_of(cores);
    ::fixy::Box<Reports> kept = ::fixy::mint_box<Reports>(kAlloc);
    Reports& reports = *kept;

    bool const is_claimed = partners.same_group.is_some() || partners.other_group.is_some();
    std::size_t over = 0;
    if (!is_claimed) {
        over += run_place(ctx, RowCores{}, Place::no_claim, reports);
    }
    for (::fixy::CpuIndex const cpu : partners.same_group) {
        bench::print("one L3 group: cpu{} and cpu{}\n", bench::printed_cpu(asking), cpu.raw());
        over += run_place(ctx, RowCores{.asking = asking, .answering = ::fixy::some(cpu)}, Place::one_group, reports);
    }
    for (::fixy::CpuIndex const cpu : partners.other_group) {
        bench::print("two L3 groups: cpu{} and cpu{}\n", bench::printed_cpu(asking), cpu.raw());
        over += run_place(ctx, RowCores{.asking = asking, .answering = ::fixy::some(cpu)}, Place::two_groups, reports);
    }
    // Only a run with a claim counts a row as over.
    bool const is_refused = over != 0;
    if (is_claimed) {
        bench::print("{}: {} rows over the budget of the trip\n",
                     is_refused ? ::fixy::TextView{"FAIL"} : ::fixy::TextView{"PASS"}, over);
    } else {
        bench::print("no verdict: the run has no two claimed cores.  Run it through loop bench.\n");
    }
    // loop bench reads the JSON tail, so no text comes after it.
    bench::emit_reports_json(reports.view(), bench::env_json());
    return is_refused ? 1 : 0;
}
