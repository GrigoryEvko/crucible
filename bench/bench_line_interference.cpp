// The distance in bytes at which the words of two cores stop to slow each
// other, for the patterns of the rings of the base.
//
// Patterns
//   write both   each core updates its own word in a loop.  Each word stays in
//                the cache of its core, unless a core fetches the line of the
//                other word
//   poll free    the owner updates its own word kOwnSteps times and then
//                stores a shared word, and the partner polls the shared word.
//                The owner does not wait, so the partner sees some of the stores
//   poll acked   as poll free, and the owner waits after each store until the
//                partner saw it.  So the partner fetches the shared line one
//                time in each round, before the owner updates its own word
//   run up       as poll acked, and the partner first writes kRunLines lines in
//                ascending order, which the owner then reads.  A producer has
//                this pattern when it writes the last cells of its ring
//   run down     as run up, in descending order
//
// Places
//   In a poll pattern the own word is some lines after or before the shared
//   word, from 64 to 256 bytes.  In a run pattern it is some lines beyond the
//   last line of the run, in the direction of the run, and the shared word is
//   far from both.  Place 0 is another word of the line that moves, the control
//   that must be slow.  The reference is kFarLines lines away.
//   The line that moves is the first or the second line of a pair of 128 bytes.
//   A prefetcher of the next line slows the own word at +64 bytes for each of
//   the two.  A prefetcher of the pair slows it at +64 bytes for the first line
//   and at -64 bytes for the second.  A prefetcher of a stream slows it beyond
//   the end of a run, as far as it runs ahead.
//
// Measures
//   The time of one round of the owner.  Each place gives the median of
//   kRepeats runs, and the ratio of its median to the median of the reference
//   in hundredths.  A row also gives the largest range of the runs of one
//   place, in hundredths of its median.  The runs of the places alternate, so
//   a drift of the host reaches each place.  Each place of a row is a report of
//   the harness with the samples of its runs (bench::report_of_samples).
//
// Partners
//   The near partner is on another core of the L3 group of the owner.  The far
//   partner is on a core of another group, when the run has one.
//
// Commands
//   python3 utils/bin/loop bench bench_line_interference

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/SpinHint.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The words of one line, and the lines and the words of the block.
constexpr std::size_t kWordsPerLine = 8;
constexpr std::size_t kBlockLines = 64;
constexpr std::size_t kBlockWords = kBlockLines * kWordsPerLine;
// The lines of a run, which the partner writes in each round.
constexpr std::size_t kRunLines = 8;
// The updates of the own word in one round, the rounds of one run, and the
// runs of each place.
constexpr std::size_t kOwnSteps = 16;
constexpr std::size_t kRounds = std::size_t{1} << 13;
constexpr std::size_t kRepeats = 15;
// The polls of the partner between two reads of the stop.
constexpr std::size_t kPollsPerCheck = 64;

// The lines from the shared word to the own word in a poll pattern, and the
// lines from the end of the run in a run pattern.  The last one is the
// reference.
constexpr std::int32_t kFarLines = 24;
constexpr std::size_t kPlaces = 10;
constexpr ::fixy::FixedArray<std::int32_t, kPlaces> kLinesFromPoll{-4, -3, -2, -1, 0, 1, 2, 3, 4, kFarLines};
constexpr ::fixy::FixedArray<std::int32_t, kPlaces> kLinesFromRun{0, 1, 2, 3, 4, 5, 6, 8, 12, kFarLines};
using PlaceIndex = ::fixy::Index<kPlaces>;

using Word = ::fixy::Atomic<std::uint64_t>;
using WordIndex = ::fixy::Index<kBlockWords>;
using Samples = ::fixy::FixedArray<std::uint64_t, kRepeats>;

// The lines of the two words and of the run, one page.
struct alignas(4096) LineBlock {
    ::fixy::FixedArray<Word, kBlockWords> words{};
};

enum class Pattern : std::uint8_t {
    write_both,
    poll_free,
    poll_acked,
    run_up,
    run_down,
};

// The line of the shared word in its pair of 128 bytes.
enum class PairLine : std::uint8_t {
    first,
    second,
};

[[nodiscard]] ::fixy::TextView name_of(Pattern pattern) noexcept {
    switch (pattern) {
        case Pattern::write_both:
            return "write both";
        case Pattern::poll_free:
            return "poll free ";
        case Pattern::poll_acked:
            return "poll acked";
        case Pattern::run_up:
            return "run up    ";
        case Pattern::run_down:
            return "run down  ";
        default:
            ::fixy::unreachable();
    }
}

// True for a pattern whose owner waits until the partner saw its store.
[[nodiscard]] constexpr bool is_acked(Pattern pattern) noexcept {
    return pattern == Pattern::poll_acked || pattern == Pattern::run_up || pattern == Pattern::run_down;
}

// True for a pattern whose partner writes a run.
[[nodiscard]] constexpr bool has_run(Pattern pattern) noexcept {
    return pattern == Pattern::run_up || pattern == Pattern::run_down;
}

// A word of a line of the block.
[[nodiscard]] WordIndex word_of_line(std::size_t line, std::size_t word) noexcept {
    return WordIndex::check(::fixy::strict_add(::fixy::strict_mul(line, kWordsPerLine), word))
        .expect("each line of a place is in the block");
}

// The line that moves when it is the first line of its pair: the line of the
// shared word, or the last line that a run writes.  A run leaves room for the
// own word beyond its end.
[[nodiscard]] constexpr std::size_t moving_line_of(Pattern pattern) noexcept {
    if (pattern == Pattern::run_up) return 16;
    if (pattern == Pattern::run_down) return 48;
    return 32;
}

// The line of the shared word of a run pattern, far from the run and from the
// own word.
[[nodiscard]] constexpr std::size_t far_shared_line_of(Pattern pattern) noexcept {
    return pattern == Pattern::run_up ? 60 : 4;
}

// Waits until count threads arrived.
void arrive(Word& arrivals, std::uint64_t count) noexcept {
    static_cast<void>(arrivals.fetch_add_acq_rel(1));
    while (arrivals.load_acquire() < count) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The two words of a run of the bench, and the CPUs of its two threads.
struct Pair {
    Pattern pattern = Pattern::write_both;
    ::fixy::CpuIndex owner;
    ::fixy::CpuIndex partner;
    WordIndex shared{word_of_line(0, 0)};
    WordIndex own{word_of_line(0, 0)};
    // The last line that a run writes.
    std::size_t run_end = 0;
};

// The word of a run at a step from 0 to kRunLines - 1, in the order of the
// writes.  The last step is the end of the run.
[[nodiscard]] WordIndex word_of_run(Pair const& pair, std::size_t step) noexcept {
    std::size_t const to_end = kRunLines - 1 - step;
    return word_of_line(pair.pattern == Pattern::run_up ? pair.run_end - to_end : pair.run_end + to_end, 0);
}

// The words of the threads outside the block, each on a line of its own.
struct Signals {
    ::fixy::CacheLine<Word> arrivals{std::uint64_t{0}};
    ::fixy::CacheLine<Word> seen{std::uint64_t{0}};
    ::fixy::CacheLine<::fixy::Atomic<bool>> is_stopped{false};
};

// The rounds of the owner, in nanoseconds.
[[nodiscard]] std::uint64_t run_owner(Pair const& pair, LineBlock& block, Signals const& signals) noexcept {
    std::uint64_t sum = 0;
    std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
    for (std::uint64_t round = 1; round <= kRounds; ++round) {
        if (pair.pattern != Pattern::write_both) {
            block.words.with_element(
                pair.shared, [round] [[gnu::always_inline]] (Word & shared) noexcept { shared.store_release(round); });
        }
        if (is_acked(pair.pattern)) {
            while (signals.seen->load_acquire() != round) {}
        }
        if (has_run(pair.pattern)) {
            for (std::size_t step = 0; step < kRunLines; ++step)
                sum += block.words.at(word_of_run(pair, step)).load_acquire();
        }
        block.words.with_element(pair.own, [] [[gnu::always_inline]] (Word & own) noexcept {
            for (std::size_t step = 0; step < kOwnSteps; ++step)
                own.store_release(own.load_acquire() + 1);
        });
    }
    std::uint64_t const elapsed = bench::detail::read_monotonic_ns() - started_ns;
    bench::do_not_optimize(sum);
    return elapsed;
}

// The work of the partner until the owner ends: updates of the shared word, or
// polls of it, with the lines of the run and the word of each new value.  It
// gives the last value that it saw.
[[nodiscard]] std::uint64_t run_partner(Pair const& pair, LineBlock& block, Signals& signals) noexcept {
    std::uint64_t last = 0;
    while (!signals.is_stopped->load_acquire()) {
        for (std::size_t poll = 0; poll < kPollsPerCheck; ++poll) {
            if (pair.pattern == Pattern::write_both) {
                block.words.with_element(pair.shared, [] [[gnu::always_inline]] (Word & shared) noexcept {
                    shared.store_release(shared.load_acquire() + 1);
                });
                continue;
            }
            std::uint64_t const value = block.words.at(pair.shared).load_acquire();
            if (value == last) {
                CRUCIBLE_SPIN_PAUSE;
                continue;
            }
            last = value;
            if (has_run(pair.pattern)) {
                for (std::size_t step = 0; step < kRunLines; ++step) {
                    block.words.with_element(
                        word_of_run(pair, step),
                        [value] [[gnu::always_inline]] (Word & cell) noexcept { cell.store_release(value); });
                }
            }
            if (is_acked(pair.pattern)) signals.seen->store_release(value);
        }
    }
    return last;
}

// One run of a place: the time of one round of the owner, in hundredths of a
// nanosecond.
[[nodiscard]] std::uint64_t measure_pair(Pair const& pair) noexcept {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    LineBlock block{};
    Signals signals{};
    auto const results =
        ::fixy::thread::run_joined_raw_probe(
            ctx, kTest, "the owner and its partner share the block of their words", ::fixy::thread::ThreadOptions{},
            [&block, &signals, &pair]() noexcept {
                bench::pin_calling_thread_to(pair.owner).expect("the pin of the owner");
                arrive(*signals.arrivals, 2);
                std::uint64_t const elapsed = run_owner(pair, block, signals);
                signals.is_stopped->store_release(true);
                return elapsed;
            },
            [&block, &signals, &pair]() noexcept {
                bench::pin_calling_thread_to(pair.partner).expect("the pin of the partner");
                arrive(*signals.arrivals, 2);
                return run_partner(pair, block, signals);
            })
            .expect("the owner and its partner start and join");
    return results.at(::foundation::core::index<0>()) * 100 / kRounds;
}

// The value of a rank of the samples in their order.  Complexity: quadratic in
// the samples.
[[nodiscard]] std::uint64_t sample_of_rank(Samples const& samples, std::size_t rank) noexcept {
    for (std::uint64_t const value : samples) {
        std::size_t below = 0;
        std::size_t at_or_below = 0;
        for (std::uint64_t const other : samples) {
            below += other < value ? 1 : 0;
            at_or_below += other <= value ? 1 : 0;
        }
        if (below <= rank && at_or_below > rank) return value;
    }
    ::fixy::unreachable();
}

void print_hundredths(std::uint64_t value) noexcept {
    bench::print("{}.{}{}", value / 100, value / 10 % 10, value % 10);
}

// The line at a count of lines from another line.  A negative count goes down.
[[nodiscard]] std::size_t line_from(std::size_t line, std::int32_t lines) noexcept {
    std::int32_t const from = ::fixy::narrow<std::int32_t>(line).expect("a line of the block fits an int");
    return ::fixy::narrow<std::size_t>(from + lines).expect("each place is a line of the block");
}

// The reports of each place, for two partners, five patterns and the two lines
// of a pair.
using PlaceReports = ::fixy::FixedList<bench::Report, 2 * 5 * 2 * kPlaces>;

// Keeps the report of the runs of one place, whose times are in hundredths of
// a nanosecond.
void keep_place(PlaceReports& reports, bench::RunName const& name, Samples const& samples) noexcept {
    ::fixy::HeapArray<double> times = ::fixy::mint_heap_array_with<double>(
        eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<kRepeats>(),
        [&samples](std::size_t index) noexcept {
            return static_cast<double>(
                       samples.at(::fixy::Index<kRepeats>::check(index).expect("a run lies below kRepeats")))
                 / 100.0;
        });
    bench::add_report(reports, bench::report_of_samples(name, ::fixy::ElementCount{kRounds}, times));
}

// The row of one pattern with one partner and one place in a pair of the line
// that moves.
void run_places(PlaceReports& reports, Pattern pattern, ::fixy::CpuIndex owner, ::fixy::CpuIndex partner,
                ::fixy::TextView partner_name, PairLine pair_line) noexcept {
    ::fixy::TextView const line_name =
        pair_line == PairLine::first ? ::fixy::TextView{"first"} : ::fixy::TextView{"second"};
    std::size_t const moving_line = moving_line_of(pattern) + (pair_line == PairLine::second ? 1 : 0);
    std::size_t const shared_line = has_run(pattern) ? far_shared_line_of(pattern) : moving_line;
    ::fixy::FixedArray<std::int32_t, kPlaces> const& lines_to_own = has_run(pattern) ? kLinesFromRun : kLinesFromPoll;
    ::fixy::FixedArray<Samples, kPlaces> samples{};
    for (::fixy::Index<kRepeats> const repeat : ::fixy::IndexRange<kRepeats>{}) {
        for (PlaceIndex const place : ::fixy::IndexRange<kPlaces>{}) {
            std::int32_t const lines = lines_to_own.at(place);
            std::size_t const own_line = line_from(moving_line, pattern == Pattern::run_down ? -lines : lines);
            std::uint64_t const time = measure_pair(Pair{.pattern = pattern,
                                                         .owner = owner,
                                                         .partner = partner,
                                                         .shared = word_of_line(shared_line, 0),
                                                         .own = word_of_line(own_line, lines == 0 ? 1 : 0),
                                                         .run_end = moving_line});
            samples.update(place, [repeat, time](Samples& of_place) noexcept { of_place.set(repeat, time); });
        }
    }
    std::uint64_t const reference = sample_of_rank(samples.at(::foundation::core::index<kPlaces - 1>()), kRepeats / 2);
    std::uint64_t widest = 0;
    bench::print("  {}, {} line of a pair: reference ", name_of(pattern), line_name);
    print_hundredths(reference);
    bench::print(" ns, ratios");
    for (PlaceIndex const place : ::fixy::IndexRange<kPlaces>{}) {
        Samples const& of_place = samples.at(place);
        std::uint64_t const median = ::fixy::max(sample_of_rank(of_place, kRepeats / 2), std::uint64_t{1});
        widest =
            ::fixy::max(widest, (sample_of_rank(of_place, kRepeats - 1) - sample_of_rank(of_place, 0)) * 100 / median);
        bench::print(" [{}] ", lines_to_own.at(place) * 64);
        print_hundredths(median * 100 / ::fixy::max(reference, std::uint64_t{1}));
        keep_place(reports,
                   bench::format_name("{} {} partner, {} line, {} B", name_of(pattern), partner_name, line_name,
                                      lines_to_own.at(place) * 64),
                   of_place);
    }
    bench::print(", widest range ");
    print_hundredths(widest);
    bench::print("\n");
}

// The rows of each pattern with one partner.
void run_partner_rows(PlaceReports& reports, ::fixy::CpuIndex owner, ::fixy::CpuIndex partner,
                      ::fixy::TextView partner_name) noexcept {
    bench::print("\n=== the owner on cpu{}, the {} partner on cpu{}, places in bytes ===\n",
                 bench::printed_cpu(::fixy::some(owner)), partner_name, bench::printed_cpu(::fixy::some(partner)));
    for (Pattern const pattern : ::fixy::FixedArray<Pattern, 5>{
             Pattern::write_both, Pattern::poll_free, Pattern::poll_acked, Pattern::run_up, Pattern::run_down}) {
        run_places(reports, pattern, owner, partner, partner_name, PairLine::first);
        run_places(reports, pattern, owner, partner, partner_name, PairLine::second);
    }
}

// The CPU of the first slot after slot 0 in the L3 group of the owner, or
// outside it.
[[nodiscard]] ::fixy::Option<::fixy::CpuIndex> find_partner(bench::Spread const& spread, ::fixy::CpuIndex owner,
                                                            bool is_near) noexcept {
    ::fixy::AffinityMask const group = bench::read_l3_group(owner);
    for (std::uint32_t slot = 1; slot < spread.count(); ++slot) {
        for (::fixy::CpuIndex const cpu : spread.of_slot(bench::ThreadSlot{slot})) {
            if (group.holds(cpu) == is_near) return ::fixy::some(cpu);
        }
    }
    return ::fixy::none;
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    ::fixy::CpuIndex const owner =
        spread.of_slot(bench::kMeasuringSlot).expect("a run has the slot of the main thread");
    ::fixy::Box<PlaceReports> reports = ::fixy::mint_box<PlaceReports>(eff::testing::test().alloc);
    for (::fixy::CpuIndex const partner : find_partner(spread, owner, true))
        run_partner_rows(*reports, owner, partner, "near");
    for (::fixy::CpuIndex const partner : find_partner(spread, owner, false))
        run_partner_rows(*reports, owner, partner, "far");
    bench::emit_reports_json((*reports).view(), bench::env_json());
    return 0;
}
