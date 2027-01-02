// The free of a block on another thread: the remote free of the heap state of
// the allocator of the base (foundation/alloc/HeapState.h, the remote free)
// against the pinned mimalloc and jemalloc.
//
// Rows
//   Two threads take turns for kRounds rounds, on the cores of the slots 0
//   and 1 of the run.  In each round the owner allocates a window of kBatch
//   blocks of 16 bytes, and the freeing thread then frees them.  Each thread
//   times its own window, and a row gives the mean of one block.  Each row
//   with samples is a report of the harness (bench::report_of_samples), and
//   the round trip is a line of text.
//   owner allocate   the allocations of the owner after the frees of the
//                    other thread.  The base drains its inbox at its first
//                    refill: the words of one envelope fill the bin, and the
//                    others go back to their slabs.  A reference collects the
//                    frees of the other thread its own way
//   remote release   the frees of the window on the other thread.  The base
//                    writes each block into an envelope of its outbox, posts
//                    each full envelope with one exchange, and posts the last
//                    one through flush_outbox in the time.  A reference frees
//                    each block to the page of the owner
//   round trip       the sum of the two
//   A reference row has the shape of its row, through mi_malloc and mi_free
//   of the pinned mimalloc 3.7.0, or je_malloc and je_free of the pinned
//   jemalloc 5.4.0.  Each call of a reference is a call.
//
// Unit
//   The rows have a unit of their own, apart from the one-core rows of
//   bench_alloc_fast_paths.cpp.  In that unit, the code of these rows moved
//   the timed loops of the one-core rows, and their pair took one cycle more.
//
// Command
//   python3 utils/bin/loop bench bench_alloc_remote_free

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

// After the harness: the C headers of a reference must not come before the
// headers of the base that the harness includes.
#include "bench_alloc_reference_calls.h"

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

// The allocation capability of the bench, for each claim of a heap.
[[nodiscard]] core::Alloc grant_alloc() noexcept { return ::foundation::effects::testing::test().alloc; }

// The blocks of one window, the rounds of one row, and the class of each
// block: 16 bytes (the rows).
constexpr std::size_t kBatch = 1024;
constexpr std::size_t kRounds = 1024;
constexpr alloc::SizeClass kClass = alloc::SizeClass::constant<1>();

using BatchIndex = core::Index<kBatch>;
using RoundIndex = core::Index<kRounds>;

[[nodiscard]] BatchIndex batch_at(std::size_t raw) noexcept {
    return BatchIndex::check(raw).expect("a block of a window lies below kBatch");
}

[[nodiscard]] RoundIndex round_at(std::size_t raw) noexcept {
    return RoundIndex::check(raw).expect("a round lies below kRounds");
}

// The blocks of one window.
struct Blocks {
    core::FixedArray<alloc::AddressWord, kBatch> words{};
};

// The thread whose turn it is.
enum class Turn : std::uint32_t {
    owner,
    freeing,
};

// The mean of one block in each window of each thread.
struct Samples {
    core::FixedArray<double, kRounds> owner{};
    core::FixedArray<double, kRounds> freeing{};
};

// The calls of the base: the allocation of the owner, the ambient free of the
// freeing thread, and the post of its last envelope.
struct HearthCalls {
    [[nodiscard, gnu::always_inline]] static alloc::AddressWord allocate(alloc::HeapState& heap) noexcept {
        return ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), heap, kClass);
    }
    [[gnu::always_inline]] static void release(alloc::HeapState& heap, alloc::AddressWord block) noexcept {
        ::foundation::heap::RawHeap::release_any(::foundation::effects::testing::test(), heap, kClass, block);
    }
    static void flush(alloc::HeapState& heap) noexcept { heap.flush_outbox(); }
};

// The calls of a reference, which holds no heap of the base and posts nothing.
template <class Calls>
struct ReferenceCalls {
    [[nodiscard, gnu::always_inline]] static alloc::AddressWord allocate(alloc::HeapState& /*heap*/) noexcept {
        return bench::reference::WordCallsOf<Calls>::allocate();
    }
    [[gnu::always_inline]] static void release(alloc::HeapState& /*heap*/, alloc::AddressWord block) noexcept {
        bench::reference::WordCallsOf<Calls>::release(block);
    }
    static void flush(alloc::HeapState& /*heap*/) noexcept {}
};

// Waits for the turn of a thread with a spin.
void wait_for_turn(core::Atomic<Turn> const& turn, Turn mine) noexcept {
    while (turn.load_acquire() != mine) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The cores of the two threads: the slots 0 and 1 of the run, or none under
// ctest.
struct RowCores {
    ::fixy::Option<::fixy::CpuIndex> owner{};
    ::fixy::Option<::fixy::CpuIndex> freeing{};
};

// The kRounds rounds of one allocator into the samples, each thread on its
// own core.
template <class Calls>
void run_rounds(Blocks& blocks, Samples& samples, RowCores cores) {
    core::Atomic<Turn> turn{Turn::owner};
    double const ns_per_block = bench::Timer::ns_per_cycle() / static_cast<double>(kBatch);
    auto owner = [&blocks, &samples, &turn, ns_per_block, cores] noexcept {
        bench::CoreHold const hold{cores.owner};
        alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
        for (std::size_t round = 0; round < kRounds; ++round) {
            wait_for_turn(turn, Turn::owner);
            std::uint64_t const start = bench::rdtsc_start();
            for (std::size_t position = 0; position < kBatch; ++position) {
                blocks.words.set(batch_at(position), Calls::allocate(heap));
            }
            std::uint64_t const end = bench::rdtsc_end();
            samples.owner.set(round_at(round), static_cast<double>(end - start) * ns_per_block);
            turn.store_release(Turn::freeing);
        }
    };
    auto freeing = [&blocks, &samples, &turn, ns_per_block, cores] noexcept {
        bench::CoreHold const hold{cores.freeing};
        alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
        for (std::size_t round = 0; round < kRounds; ++round) {
            wait_for_turn(turn, Turn::freeing);
            std::uint64_t const start = bench::rdtsc_start();
            for (std::size_t position = 0; position < kBatch; ++position) {
                Calls::release(heap, blocks.words.at(batch_at(position)));
            }
            Calls::flush(heap);
            std::uint64_t const end = bench::rdtsc_end();
            samples.freeing.set(round_at(round), static_cast<double>(end - start) * ns_per_block);
            turn.store_release(Turn::owner);
        }
    };
    ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                         ::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                                         "the blocks, the samples and the turn of the bench are the state of the run",
                                         ::fixy::thread::ThreadOptions{}, std::move(owner), std::move(freeing))
        .expect("the host starts the owner and the freeing thread of the bench");
}

// The reports of the two rows of each of the three allocators.
using RowReports = ::fixy::FixedList<bench::Report, 6>;

// Keeps the report of the samples of one thread, and gives its percentiles.
[[nodiscard]] bench::Percentiles keep_row(RowReports& reports, bench::RunName const& name,
                                          core::FixedArray<double, kRounds> const& values) noexcept {
    ::fixy::HeapArray<double> samples = ::fixy::mint_heap_array_with<double>(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<double>::constant<kRounds>(),
        [&values](std::size_t index) noexcept { return values.at(round_at(index)); });
    bench::Report report = bench::report_of_samples(name, ::fixy::ElementCount{kBatch}, samples);
    bench::Percentiles const measured = report.pct;
    bench::add_report(reports, std::move(report));
    return measured;
}

// A time in nanoseconds, as the nearest integer of picoseconds.
[[nodiscard]] std::uint64_t picoseconds(double nanoseconds) noexcept {
    return ::fixy::saturating_narrow<std::uint64_t>(nanoseconds * 1000.0 + 0.5);
}

// The two rows of one allocator.
struct Rows {
    bench::Percentiles owner{};
    bench::Percentiles freeing{};
};

template <class Calls>
[[nodiscard]] Rows run_rows(fixy::TextView name, RowReports& reports, Blocks& blocks, RowCores cores) {
    core::Box<Samples> held = core::mint_box<Samples>(::foundation::effects::testing::test().alloc);
    Rows rows{};
    held = core::with_mut(std::move(held), [name, &reports, &blocks, &rows, cores](Samples& samples) noexcept {
        run_rounds<Calls>(blocks, samples, cores);
        rows.owner = keep_row(reports, bench::format_name("{} owner allocate", name), samples.owner);
        rows.freeing = keep_row(reports, bench::format_name("{} remote release", name), samples.freeing);
    });
    auto const print_one = [name](fixy::TextView row, bench::Percentiles const& measured) noexcept {
        bench::print("  {} {}  p50={} ps  p99={} ps  max={} ps\n", name, row, picoseconds(measured.p50),
                     picoseconds(measured.p99), picoseconds(measured.max));
    };
    print_one("owner allocate", rows.owner);
    print_one("remote release", rows.freeing);
    return rows;
}

// The p50 of the base over the p50 of one reference, row by row.  A build with no reference has no
// caller.
[[maybe_unused]] void print_ratios(fixy::TextView name, Rows const& base, Rows const& reference) noexcept {
    auto const print_one = [name](fixy::TextView row, double base_p50, double reference_p50) noexcept {
        if (reference_p50 <= 0.0) return;
        auto const centi = ::fixy::saturating_narrow<std::uint64_t>(base_p50 / reference_p50 * 100.0 + 0.5);
        bench::print("  over {}, {}: {}.{}{}\n", name, row, centi / 100, centi % 100 / 10, centi % 10);
    };
    print_one("owner allocate", base.owner.p50, reference.owner.p50);
    print_one("remote release", base.freeing.p50, reference.freeing.p50);
    print_one("round trip    ", base.owner.p50 + base.freeing.p50, reference.owner.p50 + reference.freeing.p50);
}

int run_bench() {
    bench::Cores const cores = bench::Cores::of_calling_thread();
    RowCores const row_cores{.owner = cores.of_slot(bench::kMeasuringSlot),
                             .freeing = cores.of_slot(bench::ThreadSlot{1})};
    bench::elevate_priority();
    core::Box<Blocks> blocks = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
    bench::print("=== alloc_remote_free: {} rounds of a window of {} blocks of 16 bytes, the mean of one block\n",
                 kRounds, kBatch);
    RowReports reports{};
    blocks = core::with_mut(std::move(blocks), [row_cores, &reports](Blocks& held) noexcept {
        Rows const hearth = run_rows<HearthCalls>("hearth", reports, held, row_cores);
#if defined(CRUCIBLE_BENCH_MIMALLOC)
        Rows const mimalloc =
            run_rows<ReferenceCalls<bench::reference::MimallocCalls>>("mimalloc", reports, held, row_cores);
        print_ratios("mimalloc", hearth, mimalloc);
#else
        bench::print("  mimalloc: the pin is not installed, so the bench has no row of it\n");
#endif
#if defined(CRUCIBLE_BENCH_JEMALLOC)
        Rows const jemalloc =
            run_rows<ReferenceCalls<bench::reference::JemallocCalls>>("jemalloc", reports, held, row_cores);
        print_ratios("jemalloc", hearth, jemalloc);
#else
        bench::print("  jemalloc: the pin is not installed, so the bench has no row of it\n");
#endif
        bench::do_not_optimize(hearth.owner.p50);
    });
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}

}  // namespace

int main() { return run_bench(); }
