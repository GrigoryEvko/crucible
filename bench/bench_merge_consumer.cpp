// The consumer of a merge: the floor of the lines that it pulls from other
// cores, the logic of the merge ring on plain lanes, and the merge ring.
//
// Kinds of the rows
//   A row runs one reader on the core of slot 0, or on the CPU that an argument
//   names, and some writers, each on a core of its own.  Each reader takes runs
//   of kPop items and adds them into its sum, as a consumer that uses its items
//   does.  The kinds go from the least protocol to the merge ring:
//     line pull   each writer owns two buffers of kLinesPerBuffer lines.  It
//                 fills one while the reader reads the other, so two flags move
//                 for each kLinesPerBuffer lines: the floor of the pull.  The
//                 own row has no writer, and the reader reads one buffer of its
//                 own from its L1: the rate of the read loop
//     ring pull   each writer owns a ring of kRingCells cells and publishes its
//                 head after each push of kPush items.  The reader visits each
//                 ring in turn for at most kQuota items, and it publishes its
//                 tail after each 64 or 256 items.  Its indexes lie in its frame
//     lane pull   the logic of the batch receive of fixy/concurrent/MergeRing.h
//                 on plain lanes: the reader fills a run of kPop items across
//                 the lanes and stays on a lane for at most kQuota items.  The
//                 indexes of each side lie on the lane, as in an SPSC ring of
//                 fixy/concurrent/SpscRing.h
//     merge pull  the merge ring with pushes of kPush or kWidePush items through
//                 the lease of each writer and runs of 64 or 256 items
//     visit pull  the merge ring with the same pushes and the visit in place:
//                 the reader adds the items in the cells of the lane, with no
//                 copy into a run of its own
//
// Lines of a lane
//   The writer polls the tail, and the reader keeps its own indexes on a line of
//   the lane.  LaneLines gives the order of the lines: the order of the SPSC
//   ring, with the line of the reader beside the tail, the same order with one
//   empty line between the two, or the line of the reader before the head.  A
//   lane pull with the visit kept takes the items of its copy of the head first,
//   reads the head only when that copy gives no item, and publishes the tail
//   when the reader leaves the lane.
//
// Tiers of the writers
//   A VM can show a topology that the host does not have, so the rows take the
//   tiers from a measure.  Before the rows, the bench measures the round trip of
//   one line between the CPU of the reader and each other core of the run:
//   kTripBatches batches of kTripsPerBatch round trips, and their median.  Tier
//   1 holds each core within 3/2 of the least round trip, tier 2 each later core
//   within 3/2 of the least round trip that is left, and so on.  The run prints
//   each core with its round trip, its tier and the L3 group that the VM shows,
//   and it states first when a tier and the shown groups differ.
//
// Rows of each argument
//   floor    line pulls of 1, 2, 4 and 8 writers and of each core of a tier,
//            and each other kind with each core of the tier.  Then a line pull
//            and a merge pull take the cores of each tier together
//   scale    line pulls, merge pulls and visit pulls with 1, 2, 4 and each writer
//            of tier 1 and of tier 2, so a row reads as a multiple of the row of
//            one writer, and as a part of the floor of its line pull
//   lines    lane pulls with each order of the lines, with and without the visit
//            kept, on tier 1, and with the visit kept on tier 2
//   tails    lane pulls with one empty line and each rule of the tail (TailRule),
//            with runs of 64 and of 256 items, beside the merge ring
//   push     the latency of a push with its wait for room, while the reader and
//            the other writers of tier 1 run.  A sample puts a fenced clock around
//            one push, and that clock adds time of its own.  In a probe with such
//            a clock, p50 was 20 ns more with seven writers on one reader than
//            with one writer.  With no clock between the pushes, the period of a
//            push was the same with 1, 2, 4 and 7 writers.  So the row compares
//            two rings at one count of writers, and it gives no scale of a push
//   groups   one reader in each of two groups of cores with the writers of its
//            group: each group alone, and the two groups at the same time
//   cost     the batch pops on the core of slot 0 alone, so no line moves
//            between cores.  Each pop takes kPop items from a source of
//            kCostCells items, which the L2 of the core holds.  copy is the
//            least work of a pop, spsc pop adds the indexes of a ring, and merge
//            pop adds the visit of a lane
//   map      the round trip of one line between each pair of cores
//   hold-*   one reader that runs for kHoldNs, so a tool can count its thread
//   With no argument, the run gives the rows of floor and of cost.
//
// Advisory rows
//   A run on a claim of loop bench holds isolated cores.  A run with no claim
//   takes the cores of the affinity of the process, such as a run under
//   taskset on cores of another CCD, and other work can use those cores.  Its
//   rows have the word advisory in their names.
//
// Measures
//   The throughput of a row: the items that the reader takes in a window of
//   kWindowNs, as items of eight bytes and as lines in one second.  The latency
//   report of a row, with p50, p99 and the maximum: one sample for each take of
//   the reader, from its wait to its release.  The window and the report have a
//   reader each (run_row).
//
// Commands
//   python3 utils/bin/loop bench --cores 14 bench_merge_consumer
//   python3 utils/bin/loop bench --cores 14 bench_merge_consumer -- lines
//   python3 utils/bin/loop bench --cores 1 bench_merge_consumer -- cost
//   taskset -c CPUS build-bench/bench/bench_merge_consumer floor 176
//   The last command runs on cores that no claim holds, so it gives advisory
//   rows, with the reader on CPU 176.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/MergeRing.h>
#include <fixy/concurrent/SpscRing.h>
#include <fixy/os/Args.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/RingCells.h>
#include <foundation/effects/Effect.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

using Item = std::uint64_t;

// The writers of one row, at most.  A claim of 14 cores gives 13 of them, and
// a run with no claim can offer more cores for the round trips.
constexpr std::size_t kMaxWriters = 14;
constexpr std::size_t kMaxCores = 64;
// The batches of the round trips of one pair of cores, and the round trips
// of one batch.
constexpr std::size_t kTripBatches = 31;
constexpr std::size_t kTripsPerBatch = 1000;
// The items of one line, and the lines of one buffer of the line pull.
constexpr std::size_t kItemsPerLine = 8;
constexpr std::size_t kLinesPerBuffer = 64;
constexpr std::size_t kItemsPerBuffer = kLinesPerBuffer * kItemsPerLine;
// The cells of one ring and of one lane, the items of one push, the items of
// one run of a reader, and the items that a reader takes from one lane before
// it moves on, which is the quota of the merge ring.
constexpr std::size_t kRingCells = 1024;
constexpr std::size_t kPush = 16;
// The items of a wide push, eight whole lines.
constexpr std::size_t kWidePush = 64;
constexpr std::size_t kPop = 64;
constexpr std::size_t kQuota = 256;
static_assert(kQuota <= kRingCells / 4, "a visit that holds its tail leaves room for the writer");
static_assert(kRingCells % kPush == 0 && kQuota % kPop == 0, "a push and a pop of a ring pull cross no end");
// The takes of a window between two reads of the clock.
constexpr std::size_t kTakesPerClock = 64;
constexpr std::uint64_t kWindowNs = 500000000;
// The time of a held reader.
constexpr std::uint64_t kHoldNs = 8000000000;
// The cells of the source of each cost row, and the pops between two fills.
constexpr std::size_t kCostCells = 16384;
constexpr std::size_t kCostPops = kCostCells / kPop;
constexpr std::size_t kLatencySamples = 200000;
constexpr std::size_t kLatencyWarmup = 2000;
constexpr std::size_t kLatencyMs = 1000;
// The rows of one run, at most.
constexpr std::size_t kMaxRows = 64;

using Reports = ::fixy::FixedList<bench::Report, kMaxRows>;
using CpuList = ::fixy::FixedList<::fixy::CpuIndex, kMaxWriters>;
using RowName = ::fixy::FixedText<96>;
using WriterIndex = ::fixy::Index<kMaxWriters>;
using CellIndex = ::fixy::Index<kRingCells>;
using Cells = ::foundation::core::RingCells<Item, kRingCells>;
using PushItems = ::fixy::FixedArray<Item, kPush>;
using Counter = ::fixy::Atomic<std::uint64_t>;

// One core of the run that is not the core of the reader: the round trip of
// one line with the reader, whether the VM shows it in the L3 group of the
// reader, and its tier from 1, or 0 before the tiers are assigned.
struct WriterCore {
    ::fixy::CpuIndex cpu;
    std::uint64_t round_trip_ns = 0;
    bool is_shown_near = false;
    std::size_t tier = 0;
};
using CoreList = ::fixy::FixedList<WriterCore, kMaxCores>;

// ── The threads ────────────────────────────────────────────────────────

// The slots of the threads of one row: the reader and each possible writer.
template <std::size_t... Slots>
struct SlotList {};
using EverySlot = SlotList<0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14>;

template <class Body, std::size_t... Slots>
void start_slots(Body const& body, SlotList<Slots...> /*slots*/) noexcept {
    static_assert(sizeof...(Slots) == kMaxWriters + 1, "a row has a slot for its reader and for each writer");
    ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{eff::testing::bg()}, kTest,
                                         "an index hands the plain lines of a lane from one thread to another",
                                         ::fixy::thread::ThreadOptions{}, [&body]() noexcept { body(Slots); }...)
        .expect("the threads of a row start and join");
}

// Runs body(slot) on a thread for each slot, and joins the threads.  A body
// returns at once for a slot that its row does not use.
template <class Body>
void run_slots(Body const& body) noexcept {
    start_slots(body, EverySlot{});
}

// The CPU at a position of a list of CPUs that holds it.
[[nodiscard]] ::fixy::CpuIndex cpu_at(::fixy::View<::fixy::CpuIndex const> cpus, std::size_t position) noexcept {
    return *cpus.get(position).expect("the list holds the position");
}

// The next writer in the turn of a row of some writers.
[[nodiscard, gnu::always_inline]] inline WriterIndex next_writer(WriterIndex writer, std::size_t writers) noexcept {
    if (writer.raw() + 1 == writers) return ::fixy::index<0>();
    return writer.next_cyclic();
}

// The words that each row shares between its threads: the stop of the row and
// the count of the threads that started, each on a line of its own.
struct RowControl {
    alignas(64)::fixy::Atomic<bool> is_stopped{false};
    alignas(64) Counter ready{0};
};

// Waits until count threads of a row started.
void wait_until_ready(RowControl const& control, std::size_t count) noexcept {
    while (control.ready.load_acquire() < count) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The median of a list of samples.  Complexity: O(n^2) for n samples.
[[nodiscard]] std::uint64_t median_of(::fixy::View<std::uint64_t const> samples) noexcept {
    std::size_t const rank = samples.size() / 2;
    for (std::uint64_t const value : samples) {
        std::size_t below = 0;
        std::size_t at_or_below = 0;
        for (std::uint64_t const other : samples) {
            below += other < value ? 1 : 0;
            at_or_below += other <= value ? 1 : 0;
        }
        if (below <= rank && at_or_below > rank) return value;
    }
    return 0;
}

// The median round trip of one line between two CPUs in nanoseconds.  The
// first thread moves the word to an odd value, and the second thread moves it
// to the next even value.  Each side waits with the spin hint, so a round trip
// holds two moves of the line and the end of two spin hints.  The first batch
// is the warm-up.  Complexity: linear in the round trips.
[[nodiscard]] std::uint64_t measure_round_trip(::fixy::CpuIndex first, ::fixy::CpuIndex second) noexcept {
    constexpr std::uint64_t trips = (kTripBatches + 1) * kTripsPerBatch;
    ::fixy::CacheLine<Counter> word{std::uint64_t{0}};
    auto const results =
        ::fixy::thread::run_joined_raw_probe(
            ::fixy::BgLoadCtx{eff::testing::bg()}, kTest, "the two threads move one word",
            ::fixy::thread::ThreadOptions{},
            [&word, first]() noexcept {
                bench::pin_calling_thread_to(first).expect("the pin of the first thread of a round trip");
                ::fixy::FixedList<std::uint64_t, kTripBatches> batches{};
                std::uint64_t value = 0;
                for (std::size_t batch = 0; batch <= kTripBatches; ++batch) {
                    std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
                    for (std::size_t trip = 0; trip < kTripsPerBatch; ++trip) {
                        word->store_release(value + 1);
                        value += 2;
                        while (word->load_acquire() != value) {
                            CRUCIBLE_SPIN_PAUSE;
                        }
                    }
                    std::uint64_t const ended_ns = bench::detail::read_monotonic_ns();
                    if (batch == 0) continue;
                    static_cast<void>(
                        batches.append((ended_ns - started_ns) / kTripsPerBatch).expect("a list holds each batch"));
                }
                return median_of(batches.view());
            },
            [&word, second]() noexcept {
                bench::pin_calling_thread_to(second).expect("the pin of the second thread of a round trip");
                for (std::uint64_t trip = 0; trip < trips; ++trip) {
                    std::uint64_t const expected = 2 * trip + 1;
                    while (word->load_acquire() != expected) {
                        CRUCIBLE_SPIN_PAUSE;
                    }
                    word->store_release(expected + 1);
                }
                return trips;
            })
            .expect("the two threads of a round trip start and join");
    return results.at(::fixy::index<0>());
}

// The sum of the items of a run.
[[nodiscard, gnu::always_inline]] inline std::uint64_t sum_of(::fixy::View<Item const> items) noexcept {
    std::uint64_t sum = 0;
    for (Item const item : items)
        sum += item;
    return sum;
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[merge-floor-raw-lines]: a lane holds plain lines that one writer and one reader use at the same time, and no array of the base lends such an element")
namespace {

// The lanes of a row.  Each lane has one writer and one reader, and an index of
// the lane hands its plain lines from one to the other.
template <class Lane>
class LaneTable {
public:
    [[nodiscard, gnu::always_inline]] Lane& at(this LaneTable& self CRUCIBLE_LIFETIMEBOUND,
                                               WriterIndex index) noexcept {
        return self.lanes_[index.raw()];
    }
    void at(this LaneTable const&&, WriterIndex) =
        delete("the reference names a lane of the table, and a temporary ends with the full expression");

private:
    std::array<Lane, kMaxWriters> lanes_{};
};

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// ── The line pull ──────────────────────────────────────────────────────

// The lines of one writer: its two buffers, the count of the buffers that it
// published, and the count of the buffers that the reader gave back.  Each
// part starts on a line of its own.
struct alignas(64) BufferPair {
    alignas(64)::fixy::FixedArray<Item, kItemsPerBuffer> even{};
    alignas(64)::fixy::FixedArray<Item, kItemsPerBuffer> odd{};
    alignas(64) Counter published{};
    alignas(64) Counter released{};
};

struct LinePull {
    struct State {
        RowControl control{};
        LaneTable<BufferPair> writers{};
        alignas(64)::fixy::FixedArray<Item, kItemsPerBuffer> own{};
    };

    // The buffer of round r is free when the reader gave back the buffer of
    // round r - 2, the last round that used it.
    static void write(State& state, WriterIndex writer) noexcept {
        BufferPair& pair = state.writers.at(writer);
        static_cast<void>(state.control.ready.fetch_add_acq_rel(1));
        for (std::uint64_t round = 0;; ++round) {
            while (round >= pair.released.load_acquire() + 2) {
                if (state.control.is_stopped.load_acquire()) return;
                CRUCIBLE_SPIN_PAUSE;
            }
            (round % 2 == 0 ? pair.even : pair.odd).fill(round);
            pair.published.store_release(round + 1);
            if (state.control.is_stopped.load_acquire()) return;
        }
    }

    // Gives body the take of a reader: the next buffer of each writer in turn,
    // or the buffer of the reader when the row has no writer.
    template <class Body>
    static void read(State& state, std::size_t writers, Body const& body) noexcept {
        ::fixy::FixedArray<std::uint64_t, kMaxWriters> next{};
        WriterIndex turn = ::fixy::index<0>();
        std::uint64_t sum = 0;
        body([&state, &next, &turn, &sum, writers] [[gnu::always_inline]] () noexcept {
            if (writers == 0) {
                sum += sum_of(state.own.view());
                return kItemsPerBuffer;
            }
            BufferPair& pair = state.writers.at(turn);
            std::uint64_t const round = next.at(turn);
            while (pair.published.load_acquire() <= round) {
                CRUCIBLE_SPIN_PAUSE;
            }
            sum += sum_of((round % 2 == 0 ? pair.even : pair.odd).view());
            pair.released.store_release(round + 1);
            next.set(turn, round + 1);
            turn = next_writer(turn, writers);
            return kItemsPerBuffer;
        });
        bench::do_not_optimize(sum);
    }
};

// ── The ring pull ──────────────────────────────────────────────────────

// The ring of one writer: its cells, the count of the items that it
// published and the count of the items that the reader released.
struct alignas(64) WriterRing {
    alignas(64) Cells cells{};
    alignas(64) Counter head{};
    alignas(64) Counter tail{};
};

// The kind of the ring pull with a publish of the tail after each TailEvery
// items.
template <std::size_t TailEvery>
struct RingPull {
    static_assert(TailEvery % kPop == 0 && TailEvery <= kQuota, "a visit publishes its tail at the end of a pop");

    struct State {
        RowControl control{};
        LaneTable<WriterRing> rings{};
    };

    class Writer {
    public:
        Writer(State& state, WriterIndex writer) noexcept : control_{state.control}, ring_{state.rings.at(writer)} {}

        // Pushes kPush items, after a wait for room.  It gives false when the
        // row stopped.
        [[nodiscard, gnu::always_inline]] bool push() noexcept {
            while (kRingCells - (head_ - cached_tail_) < kPush) {
                cached_tail_ = ring_.tail.load_acquire();
                if (kRingCells - (head_ - cached_tail_) >= kPush) break;
                if (control_.is_stopped.load_acquire()) return false;
                CRUCIBLE_SPIN_PAUSE;
            }
            ring_.cells.store_run(CellIndex::mask(head_), items_.view());
            head_ += kPush;
            ring_.head.store_release(head_);
            return true;
        }

    private:
        RowControl& control_;
        WriterRing& ring_;
        std::uint64_t head_ = 0;
        std::uint64_t cached_tail_ = 0;
        PushItems items_{};
    };

    static void write(State& state, WriterIndex writer) noexcept {
        Writer own{state, writer};
        static_cast<void>(state.control.ready.fetch_add_acq_rel(1));
        while (own.push()) {
            if (state.control.is_stopped.load_acquire()) return;
        }
    }

    // Gives body the take of a reader: one visit of the ring of the turn, in
    // pops of kPop items.  A pop of fewer items finds the ring empty, so it
    // ends the visit.
    template <class Body>
    static void read(State& state, std::size_t writers, Body const& body) noexcept {
        auto out = ::fixy::mint_keyed(::fixy::fixed_array_owner<Item, kPop>);
        ::fixy::FixedArray<std::uint64_t, kMaxWriters> tails{};
        ::fixy::FixedArray<std::uint64_t, kMaxWriters> heads{};
        WriterIndex turn = ::fixy::index<0>();
        std::uint64_t sum = 0;
        out.with_mut([&state, &tails, &heads, &turn, &sum, &body, writers](auto run) noexcept {
            body([&state, &tails, &heads, &turn, &sum, &run, writers] [[gnu::always_inline]] () noexcept {
                WriterRing& ring = state.rings.at(turn);
                std::uint64_t const started = tails.at(turn);
                std::uint64_t tail = started;
                std::uint64_t published = started;
                std::uint64_t head = heads.at(turn);
                while (tail - started < kQuota) {
                    if (head - tail < kPop) head = ring.head.load_acquire();
                    std::size_t const count = head - tail < kPop ? head - tail : kPop;
                    run = ::fixy::reborrow(std::move(run), [&ring, tail, count](auto lent) noexcept {
                        if (count == kPop) [[likely]] {
                            ring.cells.load_run(CellIndex::mask(tail), lent);
                        } else {
                            ring.cells.load_run(CellIndex::mask(tail),
                                                ::fixy::take_prefix_up_to(std::move(lent), count));
                        }
                    });
                    sum += sum_of(run.view().prefix_up_to(count));
                    tail += count;
                    if (tail - published >= TailEvery) {
                        ring.tail.store_release(tail);
                        published = tail;
                    }
                    if (count < kPop) break;
                }
                if (published != tail) ring.tail.store_release(tail);
                tails.set(turn, tail);
                heads.set(turn, head);
                turn = next_writer(turn, writers);
                return tail - started;
            });
        });
        bench::do_not_optimize(sum);
    }
};

// ── The lane pull ──────────────────────────────────────────────────────

// The indexes that one side of a lane keeps: its own index, and its copy of
// the index of the other side.
struct alignas(64) IndexLine {
    std::uint64_t own = 0;
    std::uint64_t cached = 0;
};

// The parts of a lane, each on lines of its own: the published indexes with the
// indexes of the writer between them, the indexes of the reader, one empty
// line, and the cells.
struct SharedLines {
    alignas(64) Counter head{};
    IndexLine writer{};
    alignas(64) Counter tail{};
};
struct ReaderLine {
    IndexLine reader{};
};
struct EmptyLine {
    alignas(64)::fixy::FixedArray<std::uint8_t, 64> empty{};
};
struct CellLines {
    alignas(64) Cells cells{};
};

// The order of the lines of a lane (the lines of a lane).
enum class LaneLines : std::uint8_t {
    spsc,
    spaced,
    reader_first,
};
template <LaneLines Lines>
struct PlainLane;
template <>
struct alignas(64) PlainLane<LaneLines::spsc> : SharedLines, ReaderLine, CellLines {};
template <>
struct alignas(64) PlainLane<LaneLines::spaced> : SharedLines, EmptyLine, ReaderLine, CellLines {};
template <>
struct alignas(64) PlainLane<LaneLines::reader_first> : ReaderLine, SharedLines, CellLines {};

// When the reader publishes the tail of a lane, and when it reads the head.
//   each_pop      it publishes after each pop, and it reads the head when its
//                 copy gives fewer items than the pop asks for
//   each_receive  it publishes when it leaves the lane and at the end of the
//                 run, so no run returns with a cell that the writer cannot
//                 see.  It reads the head when its copy gives no item
//   each_visit    as each_receive, with no publish at the end of a run, so a
//                 run can return with hidden cells
enum class TailRule : std::uint8_t {
    each_pop,
    each_receive,
    each_visit,
};

// The kind of the lane pull with runs of RunItems items.
template <LaneLines Lines, TailRule Rule, std::size_t RunItems = kPop>
struct LanePull {
    using Lane = PlainLane<Lines>;
    static constexpr bool is_visit_kept = Rule != TailRule::each_pop;

    struct State {
        RowControl control{};
        LaneTable<Lane> lanes{};
    };

    // The place of the reader: its lane, and the items that it took in the
    // visit of the lane.
    struct Cursor {
        WriterIndex lane = ::fixy::index<0>();
        std::size_t taken = 0;
    };

    static void write(State& state, WriterIndex writer) noexcept {
        Lane& lane = state.lanes.at(writer);
        PushItems const items{};
        static_cast<void>(state.control.ready.fetch_add_acq_rel(1));
        while (!state.control.is_stopped.load_acquire()) {
            if (kRingCells - (lane.writer.own - lane.writer.cached) < kPush) {
                lane.writer.cached = lane.tail.load_acquire();
                if (kRingCells - (lane.writer.own - lane.writer.cached) < kPush) {
                    CRUCIBLE_SPIN_PAUSE;
                    continue;
                }
            }
            lane.cells.store_run(CellIndex::mask(lane.writer.own), items.view());
            lane.writer.own += kPush;
            lane.head.store_release(lane.writer.own);
        }
    }

    // Fills the front of the run across the lanes, and gives the count of the
    // items.  Each lane gets at most one visit.  A visit ends when the lane
    // gives fewer items than a pop asks for (each_pop) or no item (the other
    // rules), when the quota is used, or when the run is full.  Complexity:
    // linear in the items and in the lanes.
    template <::foundation::brand::IsBrand Brand, std::size_t Extent>
    [[nodiscard, gnu::always_inline]] static std::size_t fill_run(State& state, Cursor& cursor,
                                                                  ::fixy::ViewMut<Item, Brand, Extent> out) noexcept {
        using Run = ::fixy::ViewMut<Item, Brand>;
        Run rest{std::move(out)};
        std::size_t written = 0;
        // The items of the lane of the cursor whose cells the writer cannot see.
        std::size_t hidden = Rule == TailRule::each_visit ? cursor.taken : 0;
        for (std::size_t visit = 0; visit < kMaxWriters && rest.size() != 0; ++visit) {
            Lane& lane = state.lanes.at(cursor.lane);
            bool is_left = false;
            while (!is_left && rest.size() != 0) {
                std::size_t const room = ::fixy::min(kQuota - cursor.taken, rest.size());
                std::uint64_t const cached = lane.reader.cached - lane.reader.own;
                if (is_visit_kept ? cached == 0 : cached < room) lane.reader.cached = lane.head.load_acquire();
                std::uint64_t const available = lane.reader.cached - lane.reader.own;
                std::size_t const count = available < room ? available : room;
                if (count != 0) {
                    Run back = ::fixy::reborrow(std::move(rest), [&lane, count](Run lent) noexcept {
                        lane.cells.load_run(CellIndex::mask(lane.reader.own),
                                            ::fixy::take_prefix_up_to(std::move(lent), count));
                    });
                    std::size_t const left = back.size() - count;
                    rest = ::fixy::take_window(std::move(back), count, left).expect("a lane writes at most its room");
                    lane.reader.own += count;
                    hidden += count;
                }
                written += count;
                cursor.taken += count;
                is_left = (is_visit_kept ? count == 0 : count < room) || cursor.taken == kQuota;
            }
            // The run is full here when the reader stays on the lane.
            if (hidden != 0 && (is_left || Rule != TailRule::each_visit)) {
                lane.tail.store_release(lane.reader.own);
                hidden = 0;
            }
            if (is_left) cursor = Cursor{.lane = cursor.lane.next_cyclic()};
        }
        return written;
    }

    template <class Body>
    static void read(State& state, std::size_t /*writers*/, Body const& body) noexcept {
        auto out = ::fixy::mint_keyed(::fixy::fixed_array_owner<Item, RunItems>);
        Cursor cursor{};
        std::uint64_t sum = 0;
        out.with_mut([&state, &cursor, &sum, &body](auto run) noexcept {
            body([&state, &cursor, &sum, &run] [[gnu::always_inline]] () noexcept {
                auto [count, back] = ::fixy::reborrow(std::move(run), [&state, &cursor](auto lent) noexcept {
                    return fill_run(state, cursor, std::move(lent));
                });
                run = std::move(back);
                sum += sum_of(run.view().prefix_up_to(count));
                return count;
            });
        });
        bench::do_not_optimize(sum);
    }
};

// ── The merge pull ─────────────────────────────────────────────────────

// The owner of the merge ring of the merge pull.  One thread reads the ring,
// so the owner mints the proof of the consumer for it.
struct MergeOwner final {
    using Ring = ::fixy::concurrent::MergeRing<Item, ::fixy::concurrent::LaneCells{kRingCells},
                                               ::fixy::concurrent::LaneCount{kMaxWriters}, MergeOwner>;

    [[nodiscard]] static Ring::ConsumerProof consumer() noexcept { return Ring::ConsumerProof{}; }
};

// The kind of the merge pull with runs of at most Pop items and pushes of Push
// items.
template <std::size_t Pop, std::size_t Push = kPush>
struct MergePull {
    struct State {
        RowControl control{};
        MergeOwner::Ring ring{};
        ::fixy::FixedArray<Item, Push> batch{};
    };

    // The writer of one lane, which claims it for its life.
    class Writer {
    public:
        Writer(State& state, WriterIndex /*writer*/) noexcept
            : state_{state},
              lease_{state.ring.claim_lane(eff::testing::test().nondet).expect("the ring has a lane for each writer")} {
        }

        // Pushes one batch, after a wait for room.  It gives false when the
        // row stopped.
        [[nodiscard, gnu::always_inline]] bool push() noexcept {
            ::fixy::View<Item const> rest = state_.batch.view();
            while (true) {
                static_cast<void>(lease_.try_push_batch(rest));
                if (rest.size() == 0) return true;
                if (state_.control.is_stopped.load_acquire()) return false;
                CRUCIBLE_SPIN_PAUSE;
            }
        }

    private:
        State& state_;
        MergeOwner::Ring::LaneLease lease_;
    };

    static void write(State& state, WriterIndex writer) noexcept {
        Writer own{state, writer};
        static_cast<void>(state.control.ready.fetch_add_acq_rel(1));
        while (own.push()) {
            if (state.control.is_stopped.load_acquire()) return;
        }
    }

    template <class Body>
    static void read(State& state, std::size_t /*writers*/, Body const& body) noexcept {
        eff::cap::Nondet const nondet = eff::testing::test().nondet;
        auto out = ::fixy::mint_keyed(::fixy::fixed_array_owner<Item, Pop>);
        std::uint64_t sum = 0;
        out.with_mut([&state, &body, &sum, nondet](auto run) noexcept {
            body([&state, &run, &sum, nondet] [[gnu::always_inline]] () noexcept {
                auto [count, back] = ::fixy::reborrow(std::move(run), [&state, nondet](auto lent) noexcept {
                    return state.ring.try_pop_batch(MergeOwner::consumer(), nondet, std::move(lent));
                });
                run = std::move(back);
                sum += sum_of(run.view().prefix_up_to(count));
                return count;
            });
        });
        bench::do_not_optimize(sum);
    }
};

// The kind of the visit pull with pushes of Push items: the writers of the merge
// pull, and a reader that adds each run in the cells of its lane.
template <std::size_t Push = kPush>
struct VisitPull : MergePull<kPop, Push> {
    using State = typename MergePull<kPop, Push>::State;

    template <class Body>
    static void read(State& state, std::size_t /*writers*/, Body const& body) noexcept {
        eff::cap::Nondet const nondet = eff::testing::test().nondet;
        std::uint64_t sum = 0;
        body([&state, &sum, nondet] [[gnu::always_inline]] () noexcept {
            return state.ring.try_visit(
                MergeOwner::consumer(), nondet,
                [&sum] [[gnu::always_inline]] (::fixy::View<Item const> items) noexcept { sum += sum_of(items); });
        });
        bench::do_not_optimize(sum);
    }
};

// The logic of the merge ring, and the logic with the visit kept on lanes with
// one empty line.
using RingLogicPull = LanePull<LaneLines::spsc, TailRule::each_pop>;
using KeptPull = LanePull<LaneLines::spaced, TailRule::each_visit>;

// ── The rows ───────────────────────────────────────────────────────────

// The items that the reader takes in one second of a window of WindowNs, in
// thousands.  take gives the count of the items that it took.
template <std::uint64_t WindowNs = kWindowNs, class Take>
[[nodiscard, gnu::always_inline]] inline std::uint64_t measure_window(Take const& take) noexcept {
    std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
    std::uint64_t ended_ns = started_ns;
    std::uint64_t items = 0;
    while (ended_ns - started_ns < WindowNs) {
        for (std::size_t count = 0; count < kTakesPerClock; ++count)
            items += take();
        ended_ns = bench::detail::read_monotonic_ns();
    }
    return items * 1000000 / (ended_ns - started_ns);
}

// Runs one reader of a kind on its core, against a writer on each CPU of the
// list, and ends the writers after it.  measure takes the call that takes
// items.  The state of a row holds more than 100 KiB, so it lives on the heap.
template <class Kind, class Measure>
void run_reader(::fixy::CpuIndex reader_cpu, ::fixy::View<::fixy::CpuIndex const> writer_cpus, Measure const& measure) {
    using State = typename Kind::State;
    ::fixy::Box<State> boxed = ::fixy::mint_box<State>(eff::testing::test().alloc);
    boxed = ::fixy::with_mut(std::move(boxed), [reader_cpu, writer_cpus, &measure](State& state) noexcept {
        run_slots([reader_cpu, writer_cpus, &measure, &state](std::size_t slot) noexcept {
            if (slot > writer_cpus.size()) return;
            if (slot != 0) {
                bench::pin_calling_thread_to(cpu_at(writer_cpus, slot - 1)).expect("the pin of a writer");
                Kind::write(state, WriterIndex::check(slot - 1).expect("a row has at most kMaxWriters writers"));
                return;
            }
            bench::pin_calling_thread_to(reader_cpu).expect("the pin of the reader");
            wait_until_ready(state.control, writer_cpus.size());
            Kind::read(state, writer_cpus.size(), measure);
            state.control.is_stopped.store_release(true);
        });
    });
}

// Runs one row of a kind: the writers on the first count CPUs of the list,
// and the reader on its core.  It prints the row and keeps its report.  The
// window and the latency report have a reader each, so the code of each
// reader has one place that takes items.  With one reader for both, the
// compiler keeps the values of the reader in memory between two takes, and
// the merge ring then loses about a quarter of its rate.
template <class Kind>
void run_row(::fixy::CpuIndex reader_cpu, RowName const& name, CpuList const& cpus, std::size_t count,
             Reports& reports) {
    ::fixy::View<::fixy::CpuIndex const> const writer_cpus =
        cpus.view().window(0, count).expect("a row takes CPUs of its list");
    std::uint64_t kilo_items_per_s = 0;
    run_reader<Kind>(reader_cpu, writer_cpus,
                     [&kilo_items_per_s](auto const& take) noexcept { kilo_items_per_s = measure_window(take); });
    bench::print("  {}: {} M items/s, {} M lines/s\n", name.view(), kilo_items_per_s / 1000,
                 kilo_items_per_s / 1000 / kItemsPerLine);
    bench::Report latency{};
    run_reader<Kind>(reader_cpu, writer_cpus, [reader_cpu, &name, &latency](auto const& take) noexcept {
        latency = bench::Run{name}
                      .core(reader_cpu)
                      .batch(1)
                      .samples(kLatencySamples)
                      .warmup(kLatencyWarmup)
                      .max_wall_ms(kLatencyMs)
                      .measure([&take] { bench::do_not_optimize(take()); });
    });
    latency.print_text();
    bench::add_report(reports, std::move(latency));
}

// Runs one producer row: the writer 0 runs on the CPU of the row, the reader
// on the first CPU of the list, and a writer on each other CPU.  A sample is
// one push with its wait for room.
template <class Kind>
void run_push_row(::fixy::CpuIndex producer_cpu, RowName const& name, CpuList const& cpus, Reports& reports) {
    using State = typename Kind::State;
    ::fixy::Box<State> boxed = ::fixy::mint_box<State>(eff::testing::test().alloc);
    bench::Report report{};
    boxed = ::fixy::with_mut(std::move(boxed), [producer_cpu, &name, &cpus, &report](State& state) noexcept {
        run_slots([producer_cpu, &name, &cpus, &report, &state](std::size_t slot) noexcept {
            if (slot > cpus.size()) return;
            if (slot == 0) {
                typename Kind::Writer own{state, ::fixy::index<0>()};
                wait_until_ready(state.control, cpus.size());
                report = bench::Run{name}
                             .core(producer_cpu)
                             .batch(1)
                             .samples(kLatencySamples)
                             .warmup(kLatencyWarmup)
                             .max_wall_ms(kLatencyMs)
                             .measure([&own] { bench::do_not_optimize(own.push()); });
                state.control.is_stopped.store_release(true);
                return;
            }
            bench::pin_calling_thread_to(cpu_at(cpus.view(), slot - 1)).expect("the pin of a thread of a push row");
            if (slot != 1) {
                Kind::write(state, WriterIndex::check(slot - 1).expect("a row has at most kMaxWriters writers"));
                return;
            }
            Kind::read(state, cpus.size(), [&state](auto const& take) noexcept {
                static_cast<void>(state.control.ready.fetch_add_acq_rel(1));
                while (!state.control.is_stopped.load_acquire())
                    bench::do_not_optimize(take());
            });
        });
    });
    report.print_text();
    bench::add_report(reports, std::move(report));
}

// A group of cores with its own reader: the CPU of the reader and the CPUs of
// the writers.
struct Group {
    ::fixy::CpuIndex reader;
    CpuList writers{};
};

// Runs a reader in each of two groups of cores at the same time, each with its
// own writers and its own state, and prints the items that each took in one
// second and their sum.  Each reader waits for the other before its window.
template <class Kind>
void run_pair_row(RowName const& name, Group const& first, Group const& second) {
    Counter ready{0};
    auto const measure_group = [&ready](Group const& group) noexcept {
        std::uint64_t rate = 0;
        run_reader<Kind>(group.reader, group.writers.view(), [&ready, &rate](auto const& take) noexcept {
            static_cast<void>(ready.fetch_add_acq_rel(1));
            while (ready.load_acquire() < 2) {
                CRUCIBLE_SPIN_PAUSE;
            }
            rate = measure_window(take) / 1000;
        });
        return rate;
    };
    auto const rates =
        ::fixy::thread::run_joined_raw_probe(
            ::fixy::BgLoadCtx{eff::testing::bg()}, kTest, "the two groups start their windows together",
            ::fixy::thread::ThreadOptions{}, [&measure_group, &first]() noexcept { return measure_group(first); },
            [&measure_group, &second]() noexcept { return measure_group(second); })
            .expect("the readers of the two groups start and join");
    std::uint64_t const first_rate = rates.at(::fixy::index<0>());
    std::uint64_t const second_rate = rates.at(::fixy::index<1>());
    bench::print("  {}: {} M items/s\n", name.view(), first_rate + second_rate);
    bench::print("    the first group {}, the second group {}\n", first_rate, second_rate);
}

// The name of a row: its kind, the tier and the count of its writers, and
// more words of its kind.
[[nodiscard]] RowName name_row(::fixy::TextView prefix, ::fixy::TextView kind, ::fixy::TextView scope,
                               std::size_t writers, ::fixy::TextView words) noexcept {
    RowName name{};
    static_cast<void>(::fixy::format(name, "{}{} [{}, {} writers{}]", prefix, kind, scope, writers, words)
                          .expect("the name of a latency report fits in 96 characters"));
    return name;
}

// ── The tiers ──────────────────────────────────────────────────────────

// Gives each core its tier, and gives the count of the tiers (the tiers of
// the writers).  Complexity: quadratic in the cores.
[[nodiscard]] std::size_t assign_tiers(CoreList& cores) noexcept {
    std::size_t tier = 0;
    while (true) {
        std::uint64_t least = 0;
        for (WriterCore const& core : cores) {
            if (core.tier != 0) continue;
            least = least == 0 ? core.round_trip_ns : ::fixy::min(least, core.round_trip_ns);
        }
        if (least == 0) return tier;
        ++tier;
        for (::fixy::Index<kMaxCores> const index : ::fixy::IndexRange<kMaxCores>{}) {
            if (index.raw() >= cores.size()) break;
            cores.update(index, [least, tier](WriterCore& core) noexcept {
                if (core.tier == 0 && core.round_trip_ns * 2 <= least * 3) core.tier = tier;
            });
        }
    }
}

// The cores of the run, each with the measured round trip of one line with
// the reader (the tiers of the writers).
[[nodiscard]] CoreList measure_cores(bench::Spread const& spread, ::fixy::CpuIndex reader_cpu) {
    ::fixy::AffinityMask const group = bench::read_l3_group(reader_cpu);
    CoreList cores{};
    for (std::uint32_t slot = 0; slot < spread.count() && cores.size() < kMaxCores; ++slot) {
        for (::fixy::CpuIndex const cpu : spread.of_slot(bench::ThreadSlot{slot})) {
            if (cpu == reader_cpu) continue;
            // A round trip takes at least one nanosecond, so 0 marks no core.
            std::uint64_t const round_trip_ns = ::fixy::max(measure_round_trip(reader_cpu, cpu), std::uint64_t{1});
            static_cast<void>(
                cores.append(WriterCore{.cpu = cpu, .round_trip_ns = round_trip_ns, .is_shown_near = group.holds(cpu)})
                    .expect("a run offers at most kMaxCores cores"));
        }
    }
    return cores;
}

// Prints the tier of each core, and first whether the tiers differ from the L3
// groups that the VM shows.
void print_tiers(CoreList const& cores, std::size_t tiers, ::fixy::CpuIndex reader_cpu, ::fixy::TextView prefix) {
    std::size_t differing = 0;
    for (WriterCore const& core : cores)
        differing += core.is_shown_near == (core.tier == 1) ? 0 : 1;
    bench::print("\n=== {}rows: the reader on cpu{}, and {} cores in {} measured tiers ===\n", prefix,
                 bench::printed_cpu(::fixy::some(reader_cpu)), cores.size(), tiers);
    if (differing != 0) {
        bench::print("  the measured tiers and the L3 groups that the VM shows differ for {} cores\n", differing);
    } else {
        bench::print("  tier 1 holds the cores that the VM shows in the L3 group of the reader, and no other\n");
    }
    for (WriterCore const& core : cores) {
        bench::print("  cpu{}: round trip {} ns, tier {}, {} in the L3 group of the reader\n",
                     bench::printed_cpu(::fixy::some(core.cpu)), core.round_trip_ns, core.tier,
                     core.is_shown_near ? ::fixy::TextView{"shown"} : ::fixy::TextView{"not shown"});
    }
}

// The cores of one measured tier, at most kMaxWriters of them.
[[nodiscard]] CpuList cores_of_tier(CoreList const& cores, std::size_t tier) noexcept {
    CpuList cpus{};
    for (WriterCore const& core : cores) {
        if (core.tier != tier || cpus.size() == kMaxWriters) continue;
        static_cast<void>(cpus.append(core.cpu).expect("a tier gives at most kMaxWriters writers"));
    }
    return cpus;
}

// The place of the rows of one argument: the prefix of their names, the CPU of
// the reader, the cores of the run and the count of their tiers.
struct RowPlace {
    ::fixy::TextView prefix{};
    ::fixy::CpuIndex reader;
    CoreList cores{};
    std::size_t tiers = 0;
};

// Runs one row of a kind with each core of a list.
template <class Kind>
void run_full_row(RowPlace const& place, ::fixy::TextView kind, ::fixy::TextView scope, CpuList const& cpus,
                  ::fixy::TextView words, Reports& reports) {
    run_row<Kind>(place.reader, name_row(place.prefix, kind, scope, cpus.size(), words), cpus, cpus.size(), reports);
}

// The rows of floor: each kind with each measured tier, and the rows of cores
// of each tier together.  Complexity: quadratic in the cores of the run.
void run_floor_rows(RowPlace const& place, Reports& reports) {
    CpuList every{};
    run_full_row<LinePull>(place, "line pull", "own", every, "", reports);
    for (std::size_t tier = 1; tier <= place.tiers; ++tier) {
        CpuList const cpus = cores_of_tier(place.cores, tier);
        RowName scope{};
        static_cast<void>(::fixy::format(scope, "tier {}", tier).expect("a scope is short"));
        for (std::size_t const count : ::fixy::FixedArray<std::size_t, 4>{1, 2, 4, 8}) {
            if (count >= cpus.size()) break;
            run_row<LinePull>(place.reader, name_row(place.prefix, "line pull", scope.view(), count, ""), cpus, count,
                              reports);
        }
        run_full_row<LinePull>(place, "line pull", scope.view(), cpus, "", reports);
        run_full_row<RingPull<64>>(place, "ring pull", scope.view(), cpus, ", tail 64", reports);
        run_full_row<RingPull<256>>(place, "ring pull", scope.view(), cpus, ", tail 256", reports);
        run_full_row<RingLogicPull>(place, "lane pull", scope.view(), cpus, "", reports);
        run_full_row<KeptPull>(place, "lane pull", scope.view(), cpus, ", spaced, visit kept", reports);
        run_full_row<MergePull<kPop>>(place, "merge pull", scope.view(), cpus, ", pop 64", reports);
        run_full_row<MergePull<256>>(place, "merge pull", scope.view(), cpus, ", pop 256", reports);
        for (::fixy::CpuIndex const cpu : cpus) {
            if (every.size() >= tier * (kMaxWriters / place.tiers)) break;
            static_cast<void>(every.append(cpu).expect("a row holds at most kMaxWriters writers"));
        }
    }
    if (place.tiers < 2) return;
    run_full_row<LinePull>(place, "line pull", "each tier", every, "", reports);
    run_full_row<MergePull<kPop>>(place, "merge pull", "each tier", every, ", pop 64", reports);
}

// The rows of scale: the floor, the merge ring with its runs and the visit in
// place, over the count of the writers of tier 1 and of tier 2.
void run_scale_rows(RowPlace const& place, Reports& reports) {
    for (std::size_t tier = 1; tier <= ::fixy::min(place.tiers, std::size_t{2}); ++tier) {
        CpuList const cpus = cores_of_tier(place.cores, tier);
        ::fixy::TextView const scope = tier == 1 ? ::fixy::TextView{"tier 1"} : ::fixy::TextView{"tier 2"};
        for (std::size_t const asked : ::fixy::FixedArray<std::size_t, 4>{1, 2, 4, kMaxWriters}) {
            std::size_t const count = ::fixy::min(asked, cpus.size());
            auto const name = [&place, scope, count](::fixy::TextView kind, ::fixy::TextView words) noexcept {
                return name_row(place.prefix, kind, scope, count, words);
            };
            run_row<LinePull>(place.reader, name("line pull", ""), cpus, count, reports);
            run_row<MergePull<kPop>>(place.reader, name("merge pull", ", push 16, run 64"), cpus, count, reports);
            run_row<MergePull<kQuota>>(place.reader, name("merge pull", ", push 16, run 256"), cpus, count, reports);
            run_row<MergePull<kQuota, kWidePush>>(place.reader, name("merge pull", ", push 64, run 256"), cpus, count,
                                                  reports);
            run_row<VisitPull<>>(place.reader, name("visit pull", ", push 16"), cpus, count, reports);
            run_row<VisitPull<kWidePush>>(place.reader, name("visit pull", ", push 64"), cpus, count, reports);
            if (count == cpus.size()) break;
        }
    }
}

// The rows of lines: each order of the lines of a lane.
void run_line_rows(RowPlace const& place, Reports& reports) {
    CpuList const near = cores_of_tier(place.cores, 1);
    constexpr TailRule each_pop = TailRule::each_pop;
    constexpr TailRule each_visit = TailRule::each_visit;
    run_full_row<LanePull<LaneLines::spsc, each_pop>>(place, "lane pull", "tier 1", near, ", spsc order", reports);
    run_full_row<LanePull<LaneLines::spaced, each_pop>>(place, "lane pull", "tier 1", near, ", spaced", reports);
    run_full_row<LanePull<LaneLines::reader_first, each_pop>>(place, "lane pull", "tier 1", near, ", reader first",
                                                              reports);
    for (std::size_t tier = 1; tier <= ::fixy::min(place.tiers, std::size_t{2}); ++tier) {
        CpuList const cpus = cores_of_tier(place.cores, tier);
        ::fixy::TextView const scope = tier == 1 ? ::fixy::TextView{"tier 1"} : ::fixy::TextView{"tier 2"};
        run_full_row<LanePull<LaneLines::spsc, each_visit>>(place, "kept pull", scope, cpus, ", spsc order", reports);
        run_full_row<LanePull<LaneLines::spaced, each_visit>>(place, "kept pull", scope, cpus, ", spaced", reports);
        run_full_row<LanePull<LaneLines::reader_first, each_visit>>(place, "kept pull", scope, cpus, ", reader first",
                                                                    reports);
    }
}

// The rows of tails: each rule of the tail on lanes with one empty line, with
// runs of 64 and of 256 items, beside the merge ring with the same runs.
void run_tail_rows(RowPlace const& place, Reports& reports) {
    constexpr LaneLines spaced = LaneLines::spaced;
    for (std::size_t tier = 1; tier <= ::fixy::min(place.tiers, std::size_t{2}); ++tier) {
        CpuList const cpus = cores_of_tier(place.cores, tier);
        ::fixy::TextView const scope = tier == 1 ? ::fixy::TextView{"tier 1"} : ::fixy::TextView{"tier 2"};
        run_full_row<LanePull<spaced, TailRule::each_pop>>(place, "tail each pop", scope, cpus, ", run 64", reports);
        run_full_row<LanePull<spaced, TailRule::each_receive>>(place, "tail each receive", scope, cpus, ", run 64",
                                                               reports);
        run_full_row<LanePull<spaced, TailRule::each_visit>>(place, "tail each visit", scope, cpus, ", run 64",
                                                             reports);
        run_full_row<LanePull<spaced, TailRule::each_pop, kQuota>>(place, "tail each pop", scope, cpus, ", run 256",
                                                                   reports);
        run_full_row<LanePull<spaced, TailRule::each_receive, kQuota>>(place, "tail each receive", scope, cpus,
                                                                       ", run 256", reports);
        run_full_row<LanePull<spaced, TailRule::each_visit, kQuota>>(place, "tail each visit", scope, cpus, ", run 256",
                                                                     reports);
        run_full_row<MergePull<kPop>>(place, "merge pull", scope, cpus, ", run 64", reports);
        run_full_row<MergePull<kQuota>>(place, "merge pull", scope, cpus, ", run 256", reports);
    }
}

// The rows of push: the latency of a push of the raw ring with each publish of
// the tail, and of the merge ring.
void run_push_rows(RowPlace const& place, Reports& reports) {
    CpuList const near = cores_of_tier(place.cores, 1);
    auto const name = [&place, &near](::fixy::TextView words) noexcept {
        return name_row(place.prefix, "push", "tier 1", near.size(), words);
    };
    run_push_row<RingPull<64>>(place.reader, name(", ring, tail 64"), near, reports);
    run_push_row<RingPull<256>>(place.reader, name(", ring, tail 256"), near, reports);
    run_push_row<MergePull<kPop>>(place.reader, name(", merge ring, pop 64"), near, reports);
    run_push_row<MergePull<kQuota>>(place.reader, name(", merge ring, pop 256"), near, reports);
    run_push_row<VisitPull<>>(place.reader, name(", merge ring, visit"), near, reports);
}

// The rows of one kind with one reader in each of two groups: each group alone,
// and the two groups at the same time.
template <class Kind>
void run_group_kind(::fixy::TextView prefix, ::fixy::TextView kind, Group const& first, Group const& second,
                    Reports& reports) {
    run_row<Kind>(first.reader, name_row(prefix, kind, "first group alone", first.writers.size(), ""), first.writers,
                  first.writers.size(), reports);
    run_row<Kind>(second.reader, name_row(prefix, kind, "second group alone", second.writers.size(), ""),
                  second.writers, second.writers.size(), reports);
    run_pair_row<Kind>(name_row(prefix, kind, "two groups at once", first.writers.size() + second.writers.size(), ""),
                       first, second);
}

// The rows of groups: tier 1 with its reader, and tier 2 with its first core as
// the reader.  A run with one tier gives no row.
void run_group_rows(RowPlace const& place, Reports& reports) {
    if (place.tiers < 2) return;
    Group const first{.reader = place.reader, .writers = cores_of_tier(place.cores, 1)};
    CpuList const far = cores_of_tier(place.cores, 2);
    if (far.size() < 2) return;
    Group second{.reader = cpu_at(far.view(), 0)};
    for (std::size_t position = 1; position < far.size(); ++position)
        static_cast<void>(second.writers.append(cpu_at(far.view(), position)).expect("a tier fits a list"));
    run_group_kind<RingPull<256>>(place.prefix, "ring pull", first, second, reports);
    run_group_kind<KeptPull>(place.prefix, "kept pull", first, second, reports);
    run_group_kind<MergePull<kPop>>(place.prefix, "merge pull", first, second, reports);
    run_group_kind<VisitPull<>>(place.prefix, "visit pull", first, second, reports);
}

// Keeps the reader of one kind on tier 1 busy for kHoldNs, so a tool can count
// the thread that has only the CPU of the reader in its affinity.
template <class Kind>
void hold_kind(RowPlace const& place) {
    CpuList const near = cores_of_tier(place.cores, 1);
    run_reader<Kind>(place.reader, near.view(), [](auto const& take) noexcept {
        bench::print("  held for {} ms: {} M items/s\n", kHoldNs / 1000000, measure_window<kHoldNs>(take) / 1000);
    });
}

// ── The cost rows ──────────────────────────────────────────────────────

// The owner of the rings of the cost rows.  One thread runs each side, so it
// mints the proof of each side of each ring.
struct CostOwner final {
    using Spsc = ::fixy::concurrent::SpscRing<Item, kCostCells, CostOwner>;
    using Merge = ::fixy::concurrent::MergeRing<Item, ::fixy::concurrent::LaneCells{kCostCells},
                                                ::fixy::concurrent::LaneCount{1}, CostOwner>;

    [[nodiscard]] static constexpr auto spsc_producer() noexcept { return Spsc::producer_proof{}; }
    [[nodiscard]] static constexpr auto spsc_consumer() noexcept { return Spsc::consumer_proof{}; }
    [[nodiscard]] static Merge::ConsumerProof merge_consumer() noexcept { return Merge::ConsumerProof{}; }
};

// The state of the cost rows: the source of the copies and of the fills, and
// the two rings.
struct CostState {
    ::fixy::FixedArray<Item, kCostCells> source{};
    CostOwner::Spsc spsc{};
    CostOwner::Merge merge{};
};

// The report of a cost row: one sample for each kCostPops / 4 pops.  fill
// runs before the first pop and after each kCostPops pops, so one sample of
// four holds a fill, and the median holds none.
template <class Fill, class Pop>
[[nodiscard]] bench::Report measure_cost(::fixy::CpuIndex cpu, ::fixy::TextView part, Fill const& fill,
                                         Pop const& pop) {
    RowName name{};
    static_cast<void>(::fixy::format(name, "consumer cost [{} of {} items]", part, kPop)
                          .expect("the name of a latency report fits in 96 characters"));
    std::size_t left = 0;
    return bench::Run{name}
        .core(cpu)
        .batch(kCostPops / 4)
        .samples(kLatencySamples)
        .warmup(kLatencyWarmup)
        .max_wall_ms(kLatencyMs)
        .measure([&fill, &pop, &left] {
            if (left == 0) {
                fill();
                left = kCostPops;
            }
            pop();
            --left;
        });
}

// Runs the three cost rows on one state, and keeps their reports.  Each pop
// writes into the run of one keyed array, as the consumer of a batch does.
void run_cost_rows(::fixy::CpuIndex cpu, Reports& reports) {
    bench::print("\n=== cost: one core, a pop of {} items from {} cells ===\n", kPop, kCostCells);
    ::fixy::Box<CostState> boxed = ::fixy::mint_box<CostState>(eff::testing::test().alloc);
    boxed = ::fixy::with_mut(std::move(boxed), [cpu, &reports](CostState& state) noexcept {
        for (::fixy::Index<kCostCells> const index : state.source.indices())
            state.source.set(index, Item{index.raw() + 1});
        bench::CoreHold const hold{cpu};
        eff::cap::Nondet const nondet = eff::testing::test().nondet;
        auto out = ::fixy::mint_keyed(::fixy::fixed_array_owner<Item, kPop>);
        std::size_t offset = 0;
        ::fixy::FixedList<bench::Report, 3> rows{};
        // The lease borrows the ring, so it lives inside the frame of the run.
        out.with_mut([&state, &offset, &rows, cpu, nondet](auto run) noexcept {
            auto lease = state.merge.claim_lane(nondet).expect("a merge ring of one lane has a free lane");
            CostOwner::Spsc::ProducerPosition producer = state.spsc.open_producer(CostOwner::spsc_producer());
            CostOwner::Spsc::ConsumerPosition consumer = state.spsc.open_consumer(CostOwner::spsc_consumer());
            auto const keep = [&rows](bench::Report&& report) noexcept {
                static_cast<void>(rows.append(std::move(report)).expect("the cost rows are three"));
            };
            keep(measure_cost(
                cpu, "copy", [] {},
                [&state, &offset, &run] {
                    run = ::fixy::reborrow(std::move(run), [&state, &offset](auto lent) noexcept {
                        static_cast<void>(
                            ::fixy::copy(::fixy::take_prefix_up_to(std::move(lent), kPop),
                                         state.source.view().window(offset, kPop).expect("the source has a batch"))
                                .expect("the run and the window hold one batch each"));
                    });
                    offset = offset + kPop == kCostCells ? 0 : offset + kPop;
                }));
            keep(measure_cost(
                cpu, "spsc pop",
                [&state, &producer] {
                    std::size_t const pushed =
                        state.spsc.try_push_batch_proven(CostOwner::spsc_producer(), producer, state.source.view());
                    bench::do_not_optimize(pushed);
                },
                [&state, &run, &consumer] {
                    auto [count, back] = ::fixy::reborrow(std::move(run), [&state, &consumer](auto lent) noexcept {
                        return state.spsc.try_pop_batch_proven(CostOwner::spsc_consumer(), consumer, std::move(lent));
                    });
                    run = std::move(back);
                    bench::do_not_optimize(count);
                }));
            keep(measure_cost(
                cpu, "merge pop",
                [&state, &lease] {
                    ::fixy::View<Item const> rest = state.source.view();
                    std::size_t const pushed = lease.try_push_batch(rest);
                    bench::do_not_optimize(pushed);
                },
                [&state, &run, nondet] {
                    auto [count, back] = ::fixy::reborrow(std::move(run), [&state, nondet](auto lent) noexcept {
                        return state.merge.try_pop_batch(CostOwner::merge_consumer(), nondet, std::move(lent));
                    });
                    run = std::move(back);
                    bench::do_not_optimize(count);
                }));
            std::move(lease).release();
        });
        std::move(rows).drain([&reports](bench::Report&& report) noexcept {
            report.print_text();
            bench::add_report(reports, std::move(report));
        });
    });
}

// ── The arguments ──────────────────────────────────────────────────────

// Prints the median round trip of one line between each pair of the cores of
// the run, one line for each core.  Complexity: quadratic in the cores.
void print_round_trip_map(bench::Spread const& spread) {
    CpuList cpus{};
    for (std::uint32_t slot = 0; slot < spread.count() && cpus.size() < kMaxWriters; ++slot) {
        for (::fixy::CpuIndex const cpu : spread.of_slot(bench::ThreadSlot{slot}))
            static_cast<void>(cpus.append(cpu).expect("a map holds at most kMaxWriters cores"));
    }
    bench::print("\n=== map: the round trip of one line between {} cores in ns ===\n", cpus.size());
    for (::fixy::CpuIndex const row : cpus) {
        bench::print("  cpu{}:", bench::printed_cpu(::fixy::some(row)));
        for (::fixy::CpuIndex const column : cpus)
            bench::print(" {}", column == row ? std::uint64_t{0} : measure_round_trip(row, column));
        bench::print("\n");
    }
}

// The rows that the arguments name, or the rows of floor and of cost when no
// argument names one.
enum class Rows : std::uint8_t {
    floor_and_cost,
    floor,
    scale,
    lines,
    tails,
    push,
    groups,
    cost,
    map,
    hold_line,
    hold_ring,
    hold_lane,
    hold_kept,
    hold_merge,
    hold_visit,
};

// The names of the arguments of the rows.
struct RowsName {
    ::fixy::TextView name{};
    Rows rows = Rows::floor_and_cost;
};

[[nodiscard]] Rows rows_of(::fixy::os::Args const& arguments) noexcept {
    ::fixy::FixedArray<RowsName, 14> const names{
        RowsName{"floor", Rows::floor},
        RowsName{"scale", Rows::scale},
        RowsName{"lines", Rows::lines},
        RowsName{"tails", Rows::tails},
        RowsName{"push", Rows::push},
        RowsName{"groups", Rows::groups},
        RowsName{"cost", Rows::cost},
        RowsName{"map", Rows::map},
        RowsName{"hold-line", Rows::hold_line},
        RowsName{"hold-ring", Rows::hold_ring},
        RowsName{"hold-lane", Rows::hold_lane},
        RowsName{"hold-kept", Rows::hold_kept},
        RowsName{"hold-merge", Rows::hold_merge},
        RowsName{"hold-visit", Rows::hold_visit},
    };
    Rows rows = Rows::floor_and_cost;
    for (::fixy::CText const argument : arguments) {
        for (RowsName const& each : names) {
            if (argument.view() == each.name) rows = each.rows;
        }
    }
    return rows;
}

// The CPU of the reader: the CPU that an argument names, which must be a slot
// of the run, or the CPU of slot 0 when no argument names one.  Complexity:
// linear in the slots.
[[nodiscard]] ::fixy::CpuIndex reader_of(::fixy::os::Args const& arguments, bench::Spread const& spread) noexcept {
    ::fixy::CpuIndex reader = spread.of_slot(bench::kMeasuringSlot).expect("a run has the slot of the main thread");
    for (::fixy::CText const argument : arguments) {
        std::uint32_t const number = ::fixy::parse<std::uint32_t>(argument.view()).value_or(0xFFFFFFFF);
        for (std::uint32_t slot = 0; slot < spread.count(); ++slot) {
            for (::fixy::CpuIndex const cpu : spread.of_slot(bench::ThreadSlot{slot})) {
                if (cpu.raw() == number) reader = cpu;
            }
        }
    }
    return reader;
}

// Runs the rows that take writers, after the measure of the tiers.
void run_writer_rows(Rows rows, bench::Spread const& spread, ::fixy::CpuIndex reader_cpu, Reports& reports) {
    bool const is_claim = spread.source() == bench::SpreadSource::Claim;
    RowPlace place{.prefix = is_claim ? ::fixy::TextView{} : ::fixy::TextView{"advisory "},
                   .reader = reader_cpu,
                   .cores = measure_cores(spread, reader_cpu)};
    place.tiers = assign_tiers(place.cores);
    print_tiers(place.cores, place.tiers, reader_cpu, place.prefix);
    switch (rows) {
        case Rows::floor_and_cost:
        case Rows::floor:
            run_floor_rows(place, reports);
            break;
        case Rows::scale:
            run_scale_rows(place, reports);
            break;
        case Rows::lines:
            run_line_rows(place, reports);
            break;
        case Rows::tails:
            run_tail_rows(place, reports);
            break;
        case Rows::push:
            run_push_rows(place, reports);
            break;
        case Rows::groups:
            run_group_rows(place, reports);
            break;
        case Rows::hold_line:
            hold_kind<LinePull>(place);
            break;
        case Rows::hold_ring:
            hold_kind<RingPull<256>>(place);
            break;
        case Rows::hold_lane:
            hold_kind<RingLogicPull>(place);
            break;
        case Rows::hold_kept:
            hold_kind<KeptPull>(place);
            break;
        case Rows::hold_merge:
            hold_kind<MergePull<kPop>>(place);
            break;
        case Rows::hold_visit:
            hold_kind<VisitPull<>>(place);
            break;
        case Rows::cost:
        case Rows::map:
        default:
            break;
    }
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    ::fixy::CpuIndex const reader_cpu = reader_of(::fixy::os::args(), spread);
    Rows const rows = rows_of(::fixy::os::args());
    if (rows == Rows::map) {
        print_round_trip_map(spread);
        return 0;
    }
    Reports reports{};
    if (rows != Rows::cost) run_writer_rows(rows, spread, reader_cpu, reports);
    if (rows == Rows::cost || rows == Rows::floor_and_cost) run_cost_rows(reader_cpu, reports);
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
