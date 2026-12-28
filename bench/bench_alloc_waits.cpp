// How long a call of the allocator keeps its thread, at its longest: the waits of the slow paths, of the
// give-back of free pages and of the kernel.
//
// Rows
//   The takes and the frees go through the raw doors of the heap (foundation/heap/RawHeap.h), so a time holds
//   the call alone.  A write to each cache line of a block follows outside of the time.  Each time is of
//   CLOCK_MONOTONIC, and one read of the clock is a part of it.
//   pair     one thread takes a block of 320 KiB and gives it back.  Between two pairs, small blocks make 65
//            slow paths, so the bin of the large block can go home.  The time is the one of the pair
//   busy     8 threads take and give blocks of 64 bytes to 1 MiB with no pause for 5 s.  Each one holds 64
//            of them, after a phase of 256 MiB
//   paced    8 threads end a phase of 256 MiB, and each goes on with small work for 10 s: 100 takes a second
//            after blocks of 256 KiB, or 1,000 after blocks of 1 KiB
//   A busy row and a paced one are two reports, for the takes and for the frees.  The thread of slot 0 runs the
//   purger of the process beside them.
//
// Long waits
//   After each paced row, one line counts the takes and the frees of more than kLongWait, 3.7 ms, out of all
//   of them, and it gives the longest one.  Such a wait is rare, so the line of one run proves little: the base
//   of a comparison is the sum of the takes over many runs.  A long wait most often comes from the memory
//   compaction of the kernel, so a run beside much compaction says little about the allocator.
//
// Command
//   python3 utils/bin/loop bench bench_alloc_waits

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Root.h>
#include <foundation/core/Philox.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace alloc = ::foundation::alloc;
namespace eff = ::foundation::effects;
using ::foundation::heap::RawHeap;

constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

constexpr std::uint32_t kThreads = 8;
constexpr std::size_t kHeld = 64;
constexpr std::size_t kPhaseBytes = (std::size_t{256} << 20) / kThreads;
constexpr std::size_t kPhaseRounds = 4;
constexpr std::uint64_t kSecond = 1000000000;
constexpr std::uint64_t kLongWait = 3700000;
constexpr std::uint64_t kLineBytes = 64;

// The smallest class with a slot of the bytes.
[[nodiscard]] alloc::SizeClass class_of(std::uint64_t bytes) noexcept {
    for (alloc::SizeClassKey const key : ::fixy::IndexRange<alloc::kSizeClassCount>{}) {
        alloc::SizeClass const size_class = alloc::SizeClass::of_key(key);
        if (alloc::slot_bytes(size_class).raw() >= bytes) return size_class;
    }
    ::fixy::fatal("no class of a slot holds {} bytes", bytes);
}

// A live block, the time of its take, and its class.
struct Block final {
    alloc::AddressWord address{0};
    std::uint64_t nanoseconds = 0;
    alloc::SizeClass size_class = alloc::SizeClass::constant<1>();
    ::fixy::FixedArray<std::uint8_t, 7> spare{};
};

// The heap of the calling thread, which times its calls.
class TimedHeap final {
public:
    TimedHeap() noexcept : heap_{alloc::claim_thread_heap(eff::testing::test().alloc)} {}

    [[nodiscard]] Block take(alloc::SizeClass size_class) noexcept {
        std::uint64_t const start = bench::detail::read_monotonic_ns();
        alloc::AddressWord const address = RawHeap::allocate(eff::testing::test(), heap_, size_class);
        std::uint64_t const end = bench::detail::read_monotonic_ns();
        // The writes give each page a frame, so the give-back has work.
        std::uint64_t const bytes = alloc::slot_bytes(size_class).raw();
        for (std::uint64_t at = 0; at < bytes; at += kLineBytes) {
            RawHeap::write_first_word(eff::testing::test(),
                                      alloc::AddressWord{static_cast<std::uint64_t>(address) + at}, at + 1);
        }
        return Block{.address = address, .nanoseconds = end - start, .size_class = size_class};
    }

    // The time of the free of the block.
    [[nodiscard]] std::uint64_t free(Block const& block) noexcept {
        std::uint64_t const start = bench::detail::read_monotonic_ns();
        RawHeap::release(eff::testing::test(), heap_, block.size_class, block.address);
        return bench::detail::read_monotonic_ns() - start;
    }

    // Takes and frees blocks of 16 bytes until the heap counted count more slow paths.
    void run_slow_paths(std::uint64_t count) noexcept {
        constexpr std::size_t kBlocks = 3 * std::size_t{alloc::bin_capacity(alloc::SizeClass::constant<1>())};
        std::uint64_t const target = heap_.ticks().word() + count;
        ::fixy::FixedArray<alloc::AddressWord, kBlocks> blocks{};
        while (heap_.ticks().word() < target) {
            for (::fixy::Index<kBlocks> const index : ::fixy::IndexRange<kBlocks>{})
                blocks.set(index, RawHeap::allocate(eff::testing::test(), heap_, alloc::SizeClass::constant<1>()));
            for (alloc::AddressWord const block : blocks)
                RawHeap::release(eff::testing::test(), heap_, alloc::SizeClass::constant<1>(), block);
        }
    }

private:
    alloc::HeapState& heap_;
};

// A Philox order of sizes: a power of two from 64 bytes on, and a rest below it.
class Draws final {
public:
    explicit Draws(std::uint64_t key) noexcept : key_{key} {}

    [[nodiscard]] alloc::SizeClass next_class(std::uint32_t powers) noexcept {
        std::uint64_t const power = std::uint64_t{64} << (next_() % powers);
        return class_of(power + next_() % power);
    }

private:
    [[nodiscard]] std::uint32_t next_() noexcept {
        ::foundation::core::Philox4x32::Counter const words =
            ::foundation::core::Philox4x32::generate(position_ / 4, key_);
        ::fixy::Index<4> const word = ::fixy::Index<4>::mask(static_cast<std::size_t>(position_));
        ++position_;
        return words.at(word);
    }

    std::uint64_t key_;
    std::uint64_t position_ = 0;
};

// The two calls of a pair.
enum class CallKind : std::uint8_t {
    take,
    free,
};

[[nodiscard]] ::fixy::TextView name_of_kind(CallKind kind) noexcept {
    return kind == CallKind::take ? ::fixy::TextView{"take"} : ::fixy::TextView{"free"};
}

// The times of the calls of one thread in nanoseconds.
struct CallTimes final {
    ::fixy::HeapArray<double> takes;
    ::fixy::HeapArray<double> frees;
    std::size_t count = 0;

    // Room for the calls.  Each page of the storage gets its frame here, and the storage is a span, so it
    // lies in no chunk of the heap.
    [[nodiscard]] static CallTimes with_room(std::size_t calls) noexcept {
        auto const make_room = [calls]() noexcept {
            return ::fixy::mint_heap_array(eff::testing::test().alloc,
                                           ::fixy::HeapCount<double>::check(calls).expect("a row has some calls"), 0.0);
        };
        return CallTimes{.takes = make_room(), .frees = make_room()};
    }

    void note(std::uint64_t take, std::uint64_t free) noexcept {
        if (count == takes.size()) return;
        takes.set(count, static_cast<double>(take));
        frees.set(count, static_cast<double>(free));
        ++count;
    }

    [[nodiscard]] ::fixy::View<double const> view_of(CallKind kind) const& noexcept {
        return (kind == CallKind::take ? takes : frees).view().prefix_up_to(count);
    }
    void view_of(CallKind kind) const&& = delete("a View of the times of a temporary points into an ended array");
};

// The work of a row of 8 threads.
struct Work final {
    // The bytes of a block of the phase before.
    std::uint64_t phase_block = 0;
    // The powers of two of the sizes of the small work, from 64 bytes on.
    std::uint32_t powers = 0;
    // The takes of each thread in a second, or 0 for no pause.
    std::uint64_t rate = 0;
    std::uint64_t seconds = 0;
    // The most calls of one thread that the row keeps.
    std::size_t most_calls = 0;
};

// Four phases of the share of a thread.
void run_phases(TimedHeap& heap, std::uint64_t block_bytes) noexcept {
    alloc::SizeClass const size_class = class_of(block_bytes);
    std::size_t const count = kPhaseBytes / block_bytes;
    ::fixy::HeapArray<Block> blocks = ::fixy::mint_heap_array(
        eff::testing::test().alloc, ::fixy::HeapCount<Block>::check(count).expect("a phase has some blocks"), Block{});
    for (std::size_t round = 0; round < kPhaseRounds; ++round) {
        for (std::size_t index = 0; index < count; ++index)
            blocks.set(index, heap.take(size_class));
        for (Block const& block : blocks)
            static_cast<void>(heap.free(block));
    }
}

// The small work of a thread up to the end of the row.
void run_small_work(TimedHeap& heap, Work const& work, std::uint64_t key, std::uint64_t end,
                    CallTimes& times) noexcept {
    Draws draws{key};
    ::fixy::FixedArray<Block, kHeld> held{};
    for (::fixy::Index<kHeld> const place : ::fixy::IndexRange<kHeld>{})
        held.set(place, heap.take(draws.next_class(work.powers)));
    auto const sleeper = ::fixy::time::mint_bounded_sleep<kSecond>(kCtx);
    std::uint64_t const start = bench::detail::read_monotonic_ns();
    std::uint64_t pairs = 0;
    for (std::uint64_t now = start; now < end; now = bench::detail::read_monotonic_ns()) {
        std::uint64_t const due = work.rate == 0 ? pairs + 256 : (now - start) * work.rate / kSecond;
        for (; pairs < due; ++pairs) {
            ::fixy::Index<kHeld> const place = ::fixy::Index<kHeld>::mask(static_cast<std::size_t>(pairs));
            std::uint64_t const free = heap.free(held.at(place));
            held.set(place, heap.take(draws.next_class(work.powers)));
            times.note(held.at(place).nanoseconds, free);
        }
        if (work.rate != 0) static_cast<void>(sleeper.sleep_for(kSecond / work.rate));
    }
    for (Block const& block : held)
        static_cast<void>(heap.free(block));
}

// The purger of the process on the calling thread, up to the end of the row.  It parks up to its next work.
void purge_until(std::uint64_t end) noexcept {
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(kCtx);
    ::fixy::Box<::fixy::pages::HostChunkPurger> purger =
        ::fixy::pages::mint_host_chunk_purger(kCtx, ::fixy::pages::kHostChunkDecay)
            .expect("no other purger lives in the bench");
    auto const sleeper = ::fixy::time::mint_bounded_sleep<kSecond>(kCtx);
    for (std::uint64_t left = 1; left != 0;) {
        ::fixy::pages::MonotonicReading const now =
            clock.read(kCtx.cap().nondet).expect("the kernel gives a reading of CLOCK_MONOTONIC");
        static_cast<void>(purger->purge(kCtx, now));
        std::uint64_t const time = bench::detail::read_monotonic_ns();
        left = time < end ? end - time : 0;
        std::uint64_t const pause = ::fixy::min(::fixy::min(purger->time_to_next_step(now).raw(), left), kSecond);
        if (pause != 0) static_cast<void>(sleeper.sleep_for(pause));
    }
}

using Reports = ::fixy::FixedList<bench::Report, 8>;

// Prints the line of a report, and keeps the report for the JSON tail.
void keep_report(Reports& reports, ::fixy::TextView name, ::fixy::HeapArray<double>& samples) noexcept {
    bench::Report report = bench::report_of_samples(bench::name_of(name), ::fixy::ElementCount{1}, samples);
    bench::print("{}  p50={} ns  p99={} ns  p99.9={} ns  max={} ns  calls={}\n", name, ::fixy::Fixed<0>{report.pct.p50},
                 ::fixy::Fixed<0>{report.pct.p99}, ::fixy::Fixed<0>{report.pct.p99_9}, ::fixy::Fixed<0>{report.pct.max},
                 std::uint64_t{samples.size()});
    bench::add_report(reports, std::move(report));
}

// The report of the calls of one kind of each thread.  A paced row gets the line of its long waits too.
template <class... Times>
void keep_calls(Reports& reports, ::fixy::TextView row, Work const& work, CallKind kind,
                Times const&... threads) noexcept {
    std::size_t const calls = (threads.count + ...);
    ::fixy::HeapArray<double> samples = ::fixy::mint_heap_array(
        eff::testing::test().alloc, ::fixy::HeapCount<double>::check(calls).expect("a row has some calls"), 0.0);
    std::size_t next = 0;
    std::uint64_t long_waits = 0;
    double longest = 0;
    auto const add_calls = [&samples, &next, &long_waits, &longest](::fixy::View<double const> view) noexcept {
        for (double const sample : view) {
            samples.set(next++, sample);
            if (sample > static_cast<double>(kLongWait)) ++long_waits;
            if (sample > longest) longest = sample;
        }
    };
    (add_calls(threads.view_of(kind)), ...);
    ::fixy::FixedText<64> name{};
    static_cast<void>(::fixy::format(name, "{} {}", row, name_of_kind(kind)));
    keep_report(reports, name.view(), samples);
    if (work.rate == 0) return;
    bench::print("  {}: {} of {} calls over 3.7 ms, the longest {} us\n", name.view(), long_waits, std::uint64_t{calls},
                 ::fixy::Fixed<0>{longest / 1000.0});
}

// One row of 8 threads beside the purger.
void run_threads(Reports& reports, ::fixy::TextView name, Work const& work, bench::Spread const& spread) noexcept {
    ::fixy::Atomic<std::uint32_t> ended_phases{0};
    ::fixy::Atomic<std::uint64_t> end{0};
    auto const make_worker = [&ended_phases, &end, &work, &spread](std::uint32_t slot) noexcept {
        ::fixy::CpuIndex const cpu =
            spread.of_slot(bench::ThreadSlot{slot}).expect("the row has a slot for each of its threads");
        return [&ended_phases, &end, work, cpu, slot]() noexcept {
            bench::pin_calling_thread_to(cpu).expect("the pin of a worker to the CPU of its slot");
            CallTimes times = CallTimes::with_room(work.most_calls);
            TimedHeap heap{};
            run_phases(heap, work.phase_block);
            static_cast<void>(ended_phases.fetch_add_acq_rel(1));
            while (end.load_acquire() == 0)
                CRUCIBLE_SPIN_PAUSE;
            run_small_work(heap, work, std::uint64_t{slot} + 1000, end.load_acquire(), times);
            return times;
        };
    };
    ::fixy::CpuIndex const cpu_of_purger =
        spread.of_slot(bench::kMeasuringSlot).expect("the row has a slot for the purger");
    auto run_purger = [&ended_phases, &end, work, cpu_of_purger]() noexcept {
        bench::pin_calling_thread_to(cpu_of_purger).expect("the pin of the purger to slot 0");
        while (ended_phases.load_acquire() != kThreads)
            CRUCIBLE_SPIN_PAUSE;
        std::uint64_t const last = bench::detail::read_monotonic_ns() + work.seconds * kSecond;
        end.store_release(last);
        purge_until(last);
        return true;
    };
    auto const values =
        ::fixy::thread::run_joined(::fixy::BgLoadCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                   make_worker(1), make_worker(2), make_worker(3), make_worker(4), make_worker(5),
                                   make_worker(6), make_worker(7), make_worker(8), std::move(run_purger))
            .expect("the bench starts the threads of the row");
    for (CallKind const kind : ::fixy::FixedArray<CallKind, 2>{CallKind::take, CallKind::free}) {
        keep_calls(reports, name, work, kind, values.at(::fixy::index<0>()), values.at(::fixy::index<1>()),
                   values.at(::fixy::index<2>()), values.at(::fixy::index<3>()), values.at(::fixy::index<4>()),
                   values.at(::fixy::index<5>()), values.at(::fixy::index<6>()), values.at(::fixy::index<7>()));
    }
}

// The pair of a large block on a thread of its own, so the heap of the row is a fresh one.
void run_pair(Reports& reports, bench::Spread const& spread) noexcept {
    constexpr std::size_t kPairs = 20000;
    ::fixy::CpuIndex const cpu = spread.of_slot(bench::kMeasuringSlot).expect("the row has a slot");
    auto run_pairs = [cpu]() noexcept {
        bench::pin_calling_thread_to(cpu).expect("the pin of the pair to slot 0");
        CallTimes times = CallTimes::with_room(kPairs);
        TimedHeap heap{};
        alloc::SizeClass const size_class = class_of(std::uint64_t{320} << 10);
        for (std::size_t pair = 0; pair < kPairs; ++pair) {
            heap.run_slow_paths(65);
            Block const block = heap.take(size_class);
            times.note(block.nanoseconds + heap.free(block), 0);
        }
        return times;
    };
    auto values = ::fixy::thread::run_joined(::fixy::BgLoadCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                             std::move(run_pairs))
                      .expect("the bench starts the thread of the pair");
    keep_report(reports, "pair of 320 KiB, 65 slow paths between", values.at(::fixy::index<0>()).takes);
}

}  // namespace

int main() {
    bench::Spread const spread = bench::Spread::of_calling_thread();
    if (spread.source() != bench::SpreadSource::Claim) {
        bench::print("  no claimed core: other work can use the CPUs of the threads, so each row is noisy\n");
    }
    if (spread.count() < kThreads + 1) ::fixy::fatal("the rows need {} cores", kThreads + 1);
    Reports reports{};
    run_pair(reports, spread);
    constexpr std::uint64_t kKiB = 1024;
    constexpr std::size_t kMostCalls = std::size_t{1} << 19;
    run_threads(reports, "busy to 1 MiB",
                Work{.phase_block = kKiB, .powers = 14, .seconds = 5, .most_calls = kMostCalls}, spread);
    run_threads(reports, "paced 100/s after 256 KiB",
                Work{.phase_block = 256 * kKiB, .powers = 10, .rate = 100, .seconds = 10, .most_calls = kMostCalls},
                spread);
    run_threads(reports, "paced 1000/s after 1 KiB",
                Work{.phase_block = kKiB, .powers = 10, .rate = 1000, .seconds = 10, .most_calls = kMostCalls}, spread);
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
