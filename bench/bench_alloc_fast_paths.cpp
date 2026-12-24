// The fast paths of the heap front of the allocator of the base
// (foundation/alloc/HeapFront.h, the fast paths) on one core, against the
// pinned mimalloc and jemalloc, with the speed of light of the core, and the
// two measures of the heap table that the owner asked for.
//
// Rows
//   Each row times blocks of 16 bytes, the class 1, and gives the mean of one
//   operation in a window of kBatch operations.
//   pair         allocate and release of one block on a warm bin: the two
//                fast paths, and no cold path
//   allocate     kBatch allocations in each window: the fast path of the
//                allocation, and the refill of half a bin from the bitmap of
//                a slab each 64 blocks.  Before each window, outside the
//                time, the row releases the blocks of the window before
//   release      kBatch releases in each window, in the order of their
//                allocation: the fast path of the release, and the flush of
//                half a bin into the bitmaps each 64 blocks.  Before each
//                window, outside the time, the row takes the blocks
//   pair, call   the pair of the base through two functions that the
//                compiler cannot see through, the form of each reference
//   local release, as taken and local release, shuffled
//                the ends of kBatch boxes in the place of a heap scope, in the
//                order of their mints and in one fixed random order: the
//                release with no read of the owner entry, and the flush of half
//                a bin each 64 ends.  Before each window, outside the time, the
//                row mints the boxes.  A shuffled flush changes the word of the
//                bitmap at almost each block
//   A reference row has the shape of its row, through mi_malloc and mi_free
//   of the pinned mimalloc 3.7.0, or je_malloc and je_free of the pinned
//   jemalloc 5.4.0.  Each call of a reference is a call.
//
// Windows
//   Each body runs its whole window in one call, with its calls and its sum
//   in locals, and per_operation divides the times of the window by its
//   operations.  The refill and the flush are calls on the unlikely branches
//   of the loop.  GCC then loads again in each turn each value that a body
//   holds in memory, also with integer words in the bins, because a call can
//   write an object whose address left its frame.
//   A body of one operation, which the harness calls by reference kBatch
//   times, thus loaded the heap in each turn.  A local keeps the heap in a
//   register, as a loop in the body of a heap scope does (the codegen row
//   heap_scope_pairs).  The row pair, scope opens its scope in each window,
//   so the read of the cell runs one time for each kBatch pairs.
//
// Speed of light
//   The clock is 64 dependent adds in one block of code, one cycle each, as
//   in bench_alloc_owner_lookup.cpp.  The floor row is the loop of the pair
//   with the work replaced by its minimum: the sum of the cursor in a
//   register, one cycle for the taken branch of the loop.  The memory word
//   row is the floor of a chain through one word of memory: a load, an add
//   and a store in each step.  The model floor of each row is the largest of
//   three counts of its timed loop in the Release code: its macro-ops over the
//   6 that the core dispatches in a cycle, its loads and stores over the 3
//   memory operations of a cycle, and its stores over the 2 stores of a
//   cycle, from the Software Optimization Guide for the AMD Zen4
//   Microarchitecture, AMD 57647 revision 1.00 (2023-01): section 2.9.8
//   (page 30) for the dispatch, section 2.12 (page 39) for the three memory
//   operations of the load-store unit, at most two of them stores, and
//   section 2.9.3 (page 28) for the fusion of a compare and its branch.
//   Section 2.9.8 also limits a window of six macro-ops to four ALU
//   operations and two branches, and neither limit binds on a row here.
//   luks-a is an EPYC 9754 (Zen 4c, the Zen 4 architecture).  The gaps below
//   give each count.
//
// Measures of the owner
//   claim        the first allocation of a new thread: the claim of its heap
//                in the heap table, the take of a chunk of the window, and the
//                refill of half a bin.  kClaimThreads threads run one after
//                the other, and the row gives the p50, the p99 and the maximum
//   resident     the resident bytes of the process after kClaimThreads threads
//                each claimed a heap and took one block, over the threads: the
//                pages of one heap after its first use.  A first thread warms
//                the cache of thread stacks of the C library before the first
//                reading.  The kernel of luks-a gives transparent huge pages
//                only on madvise, and the page source gives the heap table no
//                advice, so each page of a heap is a base page
//
// Gaps
//   The counts come from the timed loops of the Release code of this file,
//   the loop of the first window from rdtsc to rdtscp in each Run::measure,
//   with each compare and its branch as one macro-op:
//     pair           19 instructions, 16 macro-ops, 5 loads, 3 stores, with
//                    the and of the erased mark on each path and its or on
//                    the release: dispatch and memory give the floor, 2.67
//                    cycles
//     pair, scope    19 instructions, 15 macro-ops, 4 loads, 3 stores, with the
//                    test of the block at its release and the and of the
//                    erased mark on each path: dispatch gives the floor, 2.50
//                    cycles
//     warm allocate  11 instructions, 9 macro-ops, 3 loads, 2 stores: 1.67
//                    cycles
//     warm release   12 instructions, 10 macro-ops, 3 loads, 2 stores: 1.67
//                    cycles
//     floor          4 instructions, 3 macro-ops, no memory operation: the
//                    taken branch, 1 cycle
//   The loop of the pair stores head two times, because the flush, a call on
//   the unlikely branch between the two stores, can read it.  The store of
//   head and its load in the next turn are a chain through memory in each
//   pair.
//   The rows of the stream subtract their warm rows: the refill and the flush
//   of each block.  The refill loop is 9 instructions a block, with 6 ALU
//   operations at 4 a cycle (section 2.9.8): 1.5 cycles.  The rows release
//   through the erased release, so each flush checks each block: its loop is
//   22 instructions, 18 macro-ops a block (a bt and its jb do not fuse), 3.00
//   cycles of dispatch.  The flush of a bin of blocks of a scope skips the
//   checks of each block: 16 instructions, 13 macro-ops, 2.17 cycles.  The
//   fixed work of one refill or flush adds the rest.
//
// Command
//   python3 utils/bin/loop bench bench_alloc_fast_paths

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Root.h>
#include <foundation/core/Philox.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>
#include <foundation/os/File.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

#include "bench_harness.h"

// After the harness: the C headers of a reference must not come before the
// headers of the base that the harness includes.
#include "bench_alloc_reference_calls.h"

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

// The allocation capability of the bench, for each claim of a heap.
[[nodiscard]] core::Alloc grant_alloc() noexcept { return ::foundation::effects::testing::test().alloc; }

// The operations of one window and the windows of one row (the rows).
constexpr std::size_t kBatch = 1024;
constexpr std::size_t kSamples = 2048;
// The operations of one window of a warm row: half a bin of the class 1, so
// the window stays inside one bin.  The TSC steps in 10 ns, so the mean of
// one operation of such a window has a step of 0.16 ns.
constexpr std::size_t kWarmBatch = 64;
// The threads of the measures of the owner: more than the 102 slots of one
// step of the heap table, so the claims cross five steps.
constexpr std::size_t kClaimThreads = 512;

// The class of each row: 16 bytes.
constexpr alloc::SizeClass kClass = alloc::SizeClass::constant<1>();

// The model of the core of luks-a (the speed of light): the macro-ops that the
// core dispatches in one cycle (AMD 57647, section 2.9.8, page 30), and the
// three memory operations of the load-store unit in one cycle, at most two of
// them stores (AMD 57647, section 2.12, page 39).  A compare and
// the branch after it are one macro-op (section 2.9.3, page 28).
constexpr double kDispatchWidth = 6.0;
constexpr double kMemoryOpsPerCycle = 3.0;
constexpr double kStoresPerCycle = 2.0;
// A loop takes at least one cycle for its taken branch.
constexpr double kFloorRowCycles = 1.0;

// The work of one turn of a timed loop in the Release code (the gaps).
struct LoopShape {
    double macro_ops = 0.0;
    double loads = 0.0;
    double stores = 0.0;
};

// The cycles of one turn of a loop of this shape on the ports of the core:
// the largest of its dispatch, its memory operations and its stores, and one
// cycle for the taken branch.
[[nodiscard]] constexpr double floor_cycles(LoopShape shape) noexcept {
    double cycles = kFloorRowCycles;
    cycles = shape.macro_ops / kDispatchWidth > cycles ? shape.macro_ops / kDispatchWidth : cycles;
    double const memory = (shape.loads + shape.stores) / kMemoryOpsPerCycle;
    cycles = memory > cycles ? memory : cycles;
    cycles = shape.stores / kStoresPerCycle > cycles ? shape.stores / kStoresPerCycle : cycles;
    return cycles;
}

constexpr LoopShape kPairShape{.macro_ops = 16.0, .loads = 5.0, .stores = 3.0};
constexpr LoopShape kScopePairShape{.macro_ops = 15.0, .loads = 4.0, .stores = 3.0};
constexpr LoopShape kWarmAllocateShape{.macro_ops = 9.0, .loads = 3.0, .stores = 2.0};
constexpr LoopShape kWarmReleaseShape{.macro_ops = 10.0, .loads = 3.0, .stores = 2.0};
// The pair through two calls: four taken branches with a bubble for each call
// and each return (section 2.8.1.2, page 21).
constexpr double kCallPairFloorCycles = 8.0;

using BatchIndex = core::Index<kBatch>;

// The blocks of one window of a stream row.
struct Blocks {
    core::FixedArray<alloc::AddressWord, kBatch> words{};
};

[[nodiscard]] BatchIndex batch_at(std::size_t raw) noexcept {
    return BatchIndex::check(raw & (kBatch - 1)).expect("a masked position lies below kBatch");
}

// The calls of the base: the fast paths of the heap of the thread, inline.
struct HearthCalls {
    alloc::HeapState& heap;

    [[nodiscard, gnu::always_inline]] alloc::AddressWord allocate() const noexcept {
        return ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), heap, kClass);
    }
    [[gnu::always_inline]] void release(alloc::AddressWord block) const noexcept {
        ::foundation::heap::RawHeap::release(::foundation::effects::testing::test(), heap, kClass, block);
    }
};

// The two fast paths in functions that the compiler cannot see through, for
// the row pair, call.
[[nodiscard, gnu::noipa]] alloc::AddressWord allocate_through_call(alloc::HeapState& heap) noexcept {
    return ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), heap, kClass);
}

[[gnu::noipa]] void release_through_call(alloc::HeapState& heap, alloc::AddressWord block) noexcept {
    ::foundation::heap::RawHeap::release(::foundation::effects::testing::test(), heap, kClass, block);
}

struct HearthCallCalls {
    alloc::HeapState& heap;

    [[nodiscard, gnu::always_inline]] alloc::AddressWord allocate() const noexcept {
        return allocate_through_call(heap);
    }
    [[gnu::always_inline]] void release(alloc::AddressWord block) const noexcept { release_through_call(heap, block); }
};

// The body of the row pair: one window of kBatch allocations, each with its
// release, and the low word of each block in the sum (the windows).
template <class Calls>
struct PairLoop {
    Calls calls;
    std::uint32_t sum = 0;

    [[gnu::always_inline]] void operator()() noexcept {
        Calls const local = calls;
        std::uint32_t total = sum;
        for (std::size_t turn = 0; turn < kBatch; ++turn) {
            alloc::AddressWord const block = local.allocate();
            total += static_cast<std::uint32_t>(static_cast<std::uint64_t>(block));
            local.release(block);
        }
        sum = total;
    }
};

// Allocates the blocks of one window of COUNT operations into the blocks,
// with the calls and the blocks in locals (the windows).
template <class Calls>
[[gnu::always_inline]] inline void allocate_window(Calls const calls, Blocks& blocks,
                                                   core::ElementCount count) noexcept {
    for (std::size_t position = 0; position < count.raw(); ++position) {
        alloc::AddressWord const block = calls.allocate();
        blocks.words.set(batch_at(position), block);
    }
}

// Releases the blocks of one window of COUNT operations, in the order of
// their allocation, with the calls and the blocks in locals.
template <class Calls>
[[gnu::always_inline]] inline void release_window(Calls const calls, Blocks const& blocks,
                                                  core::ElementCount count) noexcept {
    for (std::size_t position = 0; position < count.raw(); ++position) {
        calls.release(blocks.words.at(batch_at(position)));
    }
}

// The body of the row allocate: one window of kBatch allocations into the
// blocks.  Before each window it releases the blocks of the window before.
template <class Calls>
struct AllocateLoop {
    Calls calls;
    Blocks& blocks;
    std::size_t count = 0;

    void before_sample() noexcept {
        release_window(calls, blocks, core::ElementCount{count});
        count = 0;
    }

    [[gnu::always_inline]] void operator()() noexcept {
        allocate_window(calls, blocks, core::ElementCount{kBatch});
        count = kBatch;
    }

    void release_all() noexcept { before_sample(); }
};

// The body of the row release: one window of kBatch releases of the blocks,
// in the order of their allocation.  Before each window it takes the blocks.
template <class Calls>
struct ReleaseLoop {
    Calls calls;
    Blocks& blocks;

    void before_sample() noexcept { allocate_window(calls, blocks, core::ElementCount{kBatch}); }

    [[gnu::always_inline]] void operator()() noexcept { release_window(calls, blocks, core::ElementCount{kBatch}); }
};

// The body of the row warm allocate: kWarmBatch allocations from a bin that
// holds at least kWarmBatch blocks, so no refill runs.  Before each window it
// releases the blocks of the window before into the same bin, so no flush
// runs.
template <class Calls>
struct WarmAllocateLoop {
    Calls calls;
    Blocks& blocks;
    std::size_t count = 0;

    void before_sample() noexcept {
        release_window(calls, blocks, core::ElementCount{count});
        count = 0;
    }

    [[gnu::always_inline]] void operator()() noexcept {
        allocate_window(calls, blocks, core::ElementCount{kWarmBatch});
        count = kWarmBatch;
    }
};

// The body of the row warm release: kWarmBatch releases into a bin with room
// for them, so no flush runs.  Before each window it takes kWarmBatch blocks
// from the same bin, so no refill runs.
template <class Calls>
struct WarmReleaseLoop {
    Calls calls;
    Blocks& blocks;

    void before_sample() noexcept { allocate_window(calls, blocks, core::ElementCount{kWarmBatch}); }

    [[gnu::always_inline]] void operator()() noexcept { release_window(calls, blocks, core::ElementCount{kWarmBatch}); }
};

// Leaves at least kWarmBatch and at most twice kWarmBatch blocks in the bin of
// the class: kWarmBatch allocations, which refill an emptier bin, and their
// releases.
template <class Calls>
void warm_the_bin(Calls calls, Blocks& blocks) noexcept {
    allocate_window(calls, blocks, core::ElementCount{kWarmBatch});
    release_window(calls, blocks, core::ElementCount{kWarmBatch});
}

// The body of the row pair, scope: one window of kBatch pairs through the
// typed testing door of foundation/heap/HeapScope.h, each a LocalBlock of the
// class 1, in the body of a scope that the window opens (the windows).  The
// sum of the body names no brand.
struct ScopePairLoop {
    std::uint32_t sum = 0;

    [[gnu::always_inline]] void operator()() noexcept {
        sum +=
            ::foundation::heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept {
                std::uint32_t total = 0;
                for (std::size_t turn = 0; turn < kBatch; ++turn) {
                    auto block = scope.template allocate<kClass>();
                    total += static_cast<std::uint32_t>(static_cast<std::uint64_t>(block.address()));
                    scope.release(std::move(block));
                }
                return total;
            });
    }
};

// An object of a block of the class 1, for the rows of the local boxes.
struct BlockObject final {
    core::FixedArray<std::uint64_t, 2> words{};
};

// The order in which a row releases the blocks of a window (the rows).
enum class ReleaseOrder : std::uint8_t {
    as_taken,
    shuffled,
};

// The positions of a window, in the order of their releases.
struct WindowOrder {
    core::FixedArray<std::uint32_t, kBatch> positions{};
};

// The seed of the shuffled order, so each run releases in the same order.
constexpr std::uint64_t kOrderSeed = 0xA110C0DE5;

// The positions as they are, or shuffled: each position from the last one down
// changes its place with a random one at or below it.  Complexity: O(kBatch).
[[nodiscard]] WindowOrder order_window(ReleaseOrder order) noexcept {
    WindowOrder window{};
    for (std::uint32_t position = 0; position < kBatch; ++position) {
        window.positions.set(batch_at(position), position);
    }
    if (order == ReleaseOrder::as_taken) return window;
    for (std::uint32_t last = kBatch - 1; last > 0; --last) {
        ::fixy::Philox4x32::Counter const draw = ::fixy::Philox4x32::generate(last, kOrderSeed);
        BatchIndex const from = batch_at(draw.at(core::index<0>()) % (last + 1));
        std::uint32_t const moved = window.positions.at(from);
        window.positions.set(from, window.positions.at(batch_at(last)));
        window.positions.set(batch_at(last), moved);
    }
    return window;
}

// The body of a row of local releases: one window of kBatch ends of a Box in the
// place of a scope, in the order of the row.  Before each window it mints the
// boxes.  So a flush gives half a bin back each 64 ends, as in the row release.
template <class Scope>
struct LocalReleaseLoop {
    using LocalBox = decltype(core::mint_box<BlockObject>(std::declval<Scope&>().place()));

    Scope& scope;
    WindowOrder const& order;
    core::FixedArray<core::Option<LocalBox>, kBatch> boxes{};

    void before_sample() noexcept {
        for (BatchIndex const position : core::IndexRange<kBatch>{}) {
            static_cast<void>(boxes.exchange(position, core::some(core::mint_box<BlockObject>(scope.place()))));
        }
    }

    // The window is a function of its own, with each end in place.  The end of an
    // Option of a box is else a call, and the row would measure that call.
    [[gnu::noinline, gnu::flatten]] void operator()() noexcept {
        for (BatchIndex const turn : core::IndexRange<kBatch>{}) {
            static_cast<void>(boxes.exchange(batch_at(order.positions.at(turn)), core::none));
        }
    }
};

// The report of the local releases of a window in the order.  The scope is open
// for the whole row, so its windows hold no mint of a scope.
[[nodiscard]] bench::Report run_local_release(fixy::TextView name, ReleaseOrder order) noexcept {
    WindowOrder const window = order_window(order);
    return ::foundation::heap::mint_heap_scope(
        ::foundation::effects::testing::test().alloc, [name, &window](auto& scope) noexcept {
            LocalReleaseLoop<std::remove_reference_t<decltype(scope)>> release{scope, window};
            return per_operation(bench::Run(bench::name_of(name)).batch(1).samples(kSamples).warmup(0).measure(release),
                                 core::ElementCount{kBatch});
        });
}

// The floor of a word that stays in memory: a load, an add and a store of one
// word in each step, so each load takes the data of the store before it.  The
// guide gives no latency of such a load (the speed of light).
struct MemoryWordLoop {
    std::uint64_t word = 0;

    [[gnu::always_inline]] void operator()() noexcept {
        bench::keep_in_memory(word);
        word += 8;
    }
};

// The floor of the pair: one window of kBatch sums of the cursor, with no
// allocation and no chain through memory.  The sink takes the cursor of each
// step in a register, so the loop does not fold the sums into one product,
// and it keeps the cursor and the sum in registers.
struct FloorLoop {
    std::uint32_t cursor = 0;
    std::uint32_t sum = 0;

    [[gnu::always_inline]] void operator()() noexcept {
        std::uint32_t step = cursor;
        std::uint32_t total = sum;
        for (std::size_t turn = 0; turn < kBatch; ++turn) {
            bench::do_not_optimize(step);
            total += step;
            ++step;
        }
        cursor = step;
        sum = total;
    }
};

// A time in nanoseconds, as the nearest integer of picoseconds.
[[nodiscard]] std::uint64_t picoseconds(double nanoseconds) noexcept {
    return static_cast<std::uint64_t>(nanoseconds * 1000.0 + 0.5);
}

void print_row(fixy::TextView name, bench::Report const& measured) noexcept {
    bench::print("  {}  p50={} ps  p99={} ps  max={} ps  cv={} permille\n", name, picoseconds(measured.pct.p50),
                 picoseconds(measured.pct.p99), picoseconds(measured.pct.max),
                 static_cast<std::uint64_t>(measured.pct.cv * 1000.0 + 0.5));
}

void print_ratio(fixy::TextView name, bench::Report const& base, bench::Report const& reference) noexcept {
    if (reference.pct.p50 <= 0.0) return;
    auto const centi = static_cast<std::uint64_t>(base.pct.p50 / reference.pct.p50 * 100.0 + 0.5);
    bench::print("  {}: {}.{}{}\n", name, centi / 100, centi % 100 / 10, centi % 10);
}

void print_light(fixy::TextView name, bench::Report const& measured, double cycles_per_ns, double floor) noexcept {
    auto const centi = [](double value) noexcept { return static_cast<std::uint64_t>(value * 100.0 + 0.5); };
    std::uint64_t const p50 = centi(measured.pct.p50 * cycles_per_ns);
    std::uint64_t const p99 = centi(measured.pct.p99 * cycles_per_ns);
    std::uint64_t const ratio = floor > 0.0 ? centi(measured.pct.p50 * cycles_per_ns / floor) : 0;
    bench::print("  {}  p50={}.{}{} cycles  p99={}.{}{} cycles  floor={}.{}{}  ratio={}.{}{}\n", name, p50 / 100,
                 p50 % 100 / 10, p50 % 10, p99 / 100, p99 % 100 / 10, p99 % 10, centi(floor) / 100,
                 centi(floor) % 100 / 10, centi(floor) % 10, ratio / 100, ratio % 100 / 10, ratio % 10);
}

// The five rows of one allocator.
struct RowSet {
    bench::Report pair{};
    bench::Report allocate{};
    bench::Report release{};
    bench::Report warm_allocate{};
    bench::Report warm_release{};
};

template <class Calls>
[[nodiscard]] RowSet run_rows(fixy::TextView label, Calls calls, Blocks& blocks) {
    RowSet rows{};
    core::ElementCount const window{kBatch};
    core::ElementCount const warm_window{kWarmBatch};
    // The run of one row of the allocator.  The name of a report is the key of
    // loop bench, so each row has a name of its own.
    auto const run_of = [label](fixy::TextView row) noexcept {
        bench::Run run{bench::format_name("{} {}", label, row)};
        static_cast<void>(run.batch(1).samples(kSamples));
        return run;
    };
    PairLoop<Calls> pair{calls};
    rows.pair = per_operation(run_of("pair").measure(pair), window);
    bench::do_not_optimize(pair.sum);
    AllocateLoop<Calls> allocate{calls, blocks};
    rows.allocate = per_operation(run_of("allocate, with refills").warmup(0).measure(allocate), window);
    allocate.release_all();
    ReleaseLoop<Calls> release{calls, blocks};
    rows.release = per_operation(run_of("release, with flushes").warmup(0).measure(release), window);
    warm_the_bin(calls, blocks);
    WarmAllocateLoop<Calls> warm_allocate{calls, blocks};
    rows.warm_allocate = per_operation(run_of("warm allocate").warmup(0).measure(warm_allocate), warm_window);
    warm_allocate.before_sample();
    warm_the_bin(calls, blocks);
    WarmReleaseLoop<Calls> warm_release{calls, blocks};
    rows.warm_release = per_operation(run_of("warm release").warmup(0).measure(warm_release), warm_window);
    return rows;
}

// The reports of the five rows of each of the three allocators, of the two
// other pairs of the base, of the two rows of local releases, of the two rows of
// the floor and of the claim.
using RowReports = ::fixy::FixedList<bench::Report, 3 * 5 + 7>;

// Keeps the reports of the rows of one allocator for the JSON tail.
void keep_rows(RowReports& reports, RowSet rows) noexcept {
    bench::add_report(reports, std::move(rows.pair));
    bench::add_report(reports, std::move(rows.allocate));
    bench::add_report(reports, std::move(rows.release));
    bench::add_report(reports, std::move(rows.warm_allocate));
    bench::add_report(reports, std::move(rows.warm_release));
}

// The rows of one allocator on the blocks of the Box blocks, in a frame of the
// Box.  make_calls gives the calls of the allocator in the body, because the
// calls of the hearth hold the heap of the thread, and a frame body captures
// no such reference.  A row set owns its reports, so it is no result of a
// frame: the body moves it into rows.
template <class MakeCalls>
[[nodiscard]] RowSet run_rows_in(fixy::TextView label, MakeCalls const& make_calls, core::Box<Blocks>& blocks) {
    RowSet rows{};
    blocks = core::with_mut(std::move(blocks), [label, &make_calls, &rows](Blocks& held) noexcept {
        rows = run_rows(label, make_calls(), held);
    });
    return rows;
}

// The rows of one allocator, with its name at the start of each line.
void print_rows(fixy::TextView name, RowSet const& rows) noexcept {
    bench::print("  {}:\n", name);
    print_row("pair                   ", rows.pair);
    print_row("allocate, with refills ", rows.allocate);
    print_row("release, with flushes  ", rows.release);
    print_row("warm allocate          ", rows.warm_allocate);
    print_row("warm release           ", rows.warm_release);
}

// The ratios of the base over one reference, row by row.
void print_ratios(fixy::TextView name, RowSet const& base, RowSet const& reference) noexcept {
    bench::print("  over {}:\n", name);
    print_ratio("pair                   ", base.pair, reference.pair);
    print_ratio("allocate, with refills ", base.allocate, reference.allocate);
    print_ratio("release, with flushes  ", base.release, reference.release);
    print_ratio("warm allocate          ", base.warm_allocate, reference.warm_allocate);
    print_ratio("warm release           ", base.warm_release, reference.warm_release);
}

// The cycles of one nanosecond of the core in this run (bench::CoreClock).
[[nodiscard]] double measure_cycles_per_ns() { return bench::CoreClock::cycles_per_ns(); }

// The resident bytes of the process: the second field of /proc/self/statm, a
// count of pages of 4 KiB, or zero when the file does not read.
[[nodiscard]] std::uint64_t resident_bytes() noexcept {
    core::FixedText<128> text{};
    if (os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block, "/proc/self/statm", text)
            .is_err())
        return 0;
    core::TextView const all = text.view();
    std::size_t const space = core::find(all, ' ').value_or(all.size());
    if (space + 1 >= all.size()) return 0;
    core::TextView const pages = all.window(space + 1, all.size() - space - 1).value_or(core::TextView{});
    return bench::detail::leading_number(pages).value_or(0) * 4096;
}

// The TSC ticks of the first allocation of a new thread: the claim of its
// heap, the take of a chunk and the refill of half a bin.  The thread keeps
// its block, so its heap stays in use.
[[nodiscard]] std::uint64_t claim_ticks() noexcept {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto first_allocation = [] noexcept {
        std::uint64_t const start = bench::rdtsc_start();
        alloc::AddressWord const block = ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(),
                                                                               alloc::current_heap(), kClass);
        std::uint64_t const end = bench::rdtsc_end();
        bench::do_not_optimize(block);
        return end - start;
    };
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(first_allocation))
                            .expect("the host starts the thread of the bench");
    return values.at(::fixy::index<0>());
}

// The measures of the owner (the measures of the owner).  The claim is a
// report, and the resident bytes are a line of text.
void run_owner_measures(RowReports& reports) {
    static_cast<void>(claim_ticks());
    std::uint64_t const before = resident_bytes();
    std::uint32_t const claimed_before = alloc::alloc_root_.claimed_heaps();
    // The mint starts the threads one after the other, in the order of the samples.
    ::fixy::HeapArray<double> samples = ::fixy::mint_heap_array_with<double>(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<double>::constant<kClaimThreads>(),
        [](std::size_t) noexcept { return static_cast<double>(claim_ticks()) * bench::Timer::ns_per_cycle(); });
    std::uint64_t const after = resident_bytes();
    std::uint32_t const claimed = alloc::alloc_root_.claimed_heaps() - claimed_before;
    bench::Report claim_report =
        bench::report_of_samples(bench::name_of("hearth claim of a heap"), core::ElementCount{1}, samples);
    bench::Percentiles const claim = claim_report.pct;
    bench::add_report(reports, std::move(claim_report));
    bench::print("=== the measures of the owner: {} threads, one after the other, each claims a heap and takes one "
                 "block of 16 bytes\n",
                 kClaimThreads);
    bench::print("  claim: the first allocation of a thread  p50={} ns  p99={} ns  max={} ns  min={} ns\n",
                 static_cast<std::uint64_t>(claim.p50 + 0.5), static_cast<std::uint64_t>(claim.p99 + 0.5),
                 static_cast<std::uint64_t>(claim.max + 0.5), static_cast<std::uint64_t>(claim.min + 0.5));
    std::uint64_t const grown = after > before ? after - before : 0;
    bench::print("  resident: {} bytes over {} heaps, {} bytes for each heap after its first use (transparent huge "
                 "pages: madvise only, so base pages)\n",
                 grown, claimed, claimed != 0 ? grown / claimed : 0);
}

int run_bench() {
    bench::elevate_priority();
    core::Box<Blocks> blocks = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
    alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
    bench::print("=== alloc_fast_paths: blocks of 16 bytes, the mean of one operation in a window of {} operations\n",
                 kBatch);
    RowSet hearth =
        run_rows_in("hearth", [] noexcept { return HearthCalls{alloc::claim_thread_heap(grant_alloc())}; }, blocks);
    print_rows("hearth", hearth);
    core::ElementCount const window{kBatch};
    PairLoop<HearthCallCalls> call_pair{HearthCallCalls{heap}};
    bench::Report hearth_call =
        per_operation(bench::Run("hearth pair, call").batch(1).samples(kSamples).measure(call_pair), window);
    bench::do_not_optimize(call_pair.sum);
    print_row("hearth pair, call      ", hearth_call);
    ScopePairLoop scope_pair{};
    bench::Report hearth_scope =
        per_operation(bench::Run("hearth pair, scope").batch(1).samples(kSamples).measure(scope_pair), window);
    bench::do_not_optimize(scope_pair.sum);
    print_row("hearth pair, scope     ", hearth_scope);
    bench::Report local_in_order = run_local_release("hearth local release, as taken", ReleaseOrder::as_taken);
    print_row("local release, as taken", local_in_order);
    bench::Report local_shuffled = run_local_release("hearth local release, shuffled", ReleaseOrder::shuffled);
    print_row("local release, shuffled", local_shuffled);
#if defined(CRUCIBLE_BENCH_MIMALLOC)
    using MimallocWords = bench::reference::WordCallsOf<bench::reference::MimallocCalls>;
    RowSet mimalloc = run_rows_in("mimalloc", [] noexcept { return MimallocWords{}; }, blocks);
    print_rows("mimalloc 3.7.0", mimalloc);
#else
    bench::print("  mimalloc: the pin is not installed, so the bench has no row of it\n");
#endif
#if defined(CRUCIBLE_BENCH_JEMALLOC)
    using JemallocWords = bench::reference::WordCallsOf<bench::reference::JemallocCalls>;
    RowSet jemalloc = run_rows_in("jemalloc", [] noexcept { return JemallocWords{}; }, blocks);
    print_rows("jemalloc 5.4.0", jemalloc);
#else
    bench::print("  jemalloc: the pin is not installed, so the bench has no row of it\n");
#endif
    bench::print("=== the p50 of the base over the p50 of each reference: below 1.00 the base is faster\n");
#if defined(CRUCIBLE_BENCH_MIMALLOC)
    print_ratios("mimalloc", hearth, mimalloc);
    print_ratio("pair, call             ", hearth_call, mimalloc.pair);
#endif
#if defined(CRUCIBLE_BENCH_JEMALLOC)
    print_ratios("jemalloc", hearth, jemalloc);
    print_ratio("pair, call             ", hearth_call, jemalloc.pair);
#endif
    double const cycles_per_ns = measure_cycles_per_ns();
    bench::print("=== the speed of light: {}.{}{} cycles of the core in one ns (the TSC counts 2.2466 GHz)\n",
                 static_cast<std::uint64_t>(cycles_per_ns), static_cast<std::uint64_t>(cycles_per_ns * 10.0) % 10,
                 static_cast<std::uint64_t>(cycles_per_ns * 100.0) % 10);
    FloorLoop floor{};
    bench::Report floor_row = per_operation(bench::Run("floor").batch(1).samples(kSamples).measure(floor), window);
    bench::do_not_optimize(floor.sum);
    MemoryWordLoop memory_word{};
    bench::Report memory_row = bench::Run("memory word").batch(kBatch).samples(kSamples).measure(memory_word);
    bench::do_not_optimize(memory_word.word);
    print_light("floor row              ", floor_row, cycles_per_ns, kFloorRowCycles);
    print_light("memory word, measured  ", memory_row, cycles_per_ns, kFloorRowCycles);
    print_light("hearth pair            ", hearth.pair, cycles_per_ns, floor_cycles(kPairShape));
    print_light("hearth pair, scope     ", hearth_scope, cycles_per_ns, floor_cycles(kScopePairShape));
    print_light("hearth warm allocate   ", hearth.warm_allocate, cycles_per_ns, floor_cycles(kWarmAllocateShape));
    print_light("hearth warm release    ", hearth.warm_release, cycles_per_ns, floor_cycles(kWarmReleaseShape));
    print_light("hearth pair, call      ", hearth_call, cycles_per_ns, kCallPairFloorCycles);
    // The refill and the flush of each block: the stream row less its warm
    // row, in cycles of the core.
    auto const centi_cycles = [cycles_per_ns](double nanoseconds) noexcept {
        return static_cast<std::uint64_t>((nanoseconds > 0.0 ? nanoseconds : 0.0) * cycles_per_ns * 100.0 + 0.5);
    };
    std::uint64_t const refill = centi_cycles(hearth.allocate.pct.p50 - hearth.warm_allocate.pct.p50);
    std::uint64_t const flush = centi_cycles(hearth.release.pct.p50 - hearth.warm_release.pct.p50);
    bench::print("  refill for each block: {}.{}{} cycles (allocate less warm allocate, a step of 0.16 ns)\n",
                 refill / 100, refill % 100 / 10, refill % 10);
    bench::print("  flush for each block:  {}.{}{} cycles (release less warm release, a step of 0.16 ns)\n",
                 flush / 100, flush % 100 / 10, flush % 10);
    RowReports reports{};
    run_owner_measures(reports);
    keep_rows(reports, std::move(hearth));
    bench::add_report(reports, std::move(hearth_call));
    bench::add_report(reports, std::move(hearth_scope));
    bench::add_report(reports, std::move(local_in_order));
    bench::add_report(reports, std::move(local_shuffled));
#if defined(CRUCIBLE_BENCH_MIMALLOC)
    keep_rows(reports, std::move(mimalloc));
#endif
#if defined(CRUCIBLE_BENCH_JEMALLOC)
    keep_rows(reports, std::move(jemalloc));
#endif
    bench::add_report(reports, std::move(floor_row));
    bench::add_report(reports, std::move(memory_row));
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}

}  // namespace

int main() { return run_bench(); }
