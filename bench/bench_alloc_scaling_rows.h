#pragma once

// The scaling rows of the allocation door of the base and of three pinned
// reference allocators, from one thread to many.
//
// Units
//   Each allocator compiles its rows in its own unit,
//   bench_alloc_scaling_ALLOCATOR.cpp, and the units compile in parallel.
//   The rows of one allocator are a large body of code under the sanitizers,
//   so no unit holds the rows of more than one allocator.
//   The rows run in three groups: run_block_rows(), run_mix_rows() and
//   run_round_and_span_rows().  Each change of the allocator compiles the
//   rows of the base again, so the base has a unit for each group:
//   bench_alloc_scaling_base_block.cpp, bench_alloc_scaling_base_mix.cpp and
//   bench_alloc_scaling_base.cpp.
//   bench_alloc_scaling.cpp reads the arguments, runs each unit, and prints
//   the time ratios.
//
// Allocators
//   base       the allocation door of foundation/core/Heap.h through the
//              owners of the base (the base adapter).  The door takes each
//              block from the allocator of the base
//   jemalloc   je_malloc, je_mallocx and je_sdallocx of the pinned jemalloc
//   mimalloc   mi_malloc, mi_malloc_aligned, mi_free_size and
//              mi_free_size_aligned of the pinned mimalloc
//   snmalloc   sn_malloc, sn_aligned_alloc, sn_free_sized and
//              sn_free_aligned_sized of the pinned snmalloc
//   glibc      malloc, aligned_alloc and free of the C library of the host,
//              with no owner of the base around them.  The base shares no
//              heap with it, so no row of the base changes a state of glibc.
//              A build with AddressSanitizer or ThreadSanitizer puts the
//              allocator of the sanitizer behind the base and behind glibc
//              (cmake/HeapDoor.cmake), and no time of such a build measures
//              one of the two
//   floor      no allocator: a take is the next bytes of a region of the
//              thread, and a release does nothing (the floors of a row)
//   own        the least allocator that uses a block again: a stack of
//              addresses for each class (the floors of a row)
//   Each pinned reference is a static library whose symbols take a prefix
//   (bench/CMakeLists.txt), so no reference interposes the allocator of the
//   process.  A build with no pin of a reference has no rows of it, and the
//   bench prints which references it holds.  tcmalloc has no row: its build
//   fetches six repositories at no pinned hash, and its library has no symbol
//   prefix (utils/pins.txt).  Each release gives the bytes and the alignment
//   of its request, as each release of the base does.
//
// Adapter
//   An allocator takes its place in each row through the concept
//   AllocatorAdapter.  An adapter gives two kinds of block, and each kind
//   takes the bytes of the request and an alignment of BlockAlignment:
//     Block<Align>      a block whose bytes hold no value.  No row reads it
//                       or writes it
//     Written<Align>    a block that the owner writes with the stamp of its
//                       thread in each byte.  Its release reads the first
//                       and the last byte, and a byte with no stamp ends the
//                       process
//   An adapter of the concept ConstantAdapter also gives a third kind:
//     Constant<Size>    a block of a size that the type gives, at the
//                       natural alignment
//   Only the base gives a Constant.  A call of a reference takes its size in
//   a register, and a size that the type gives makes no other code there.
//   So the class rows of a reference take a Block of a size that the run
//   gives, and they share one loop of the harness.
//   Each request is a multiple of 16 bytes, so no allocator rounds a request
//   that another one does not round.
//
// Base adapter
//   A bench has no door to the detail namespace of the base, so the base
//   goes through its owners.  Block is the block of mint_aligned_bytes,
//   which writes no byte.  Written is the AlignedBytes that its fill gives,
//   which writes each byte.  Constant is a Hole, the storage of a Box with no
//   object in it.  So each row measures what a caller of the base pays for the
//   same work.
//
// Shape of an op
//   The loops of a row differ between two allocators only in the calls of the
//   allocator, so a difference of two rows is a difference of the allocators:
//     - The block of each allocator is two words, the address and the bytes,
//       and an Option of it adds no word.  So the slots of a row hold the same
//       bytes for each allocator.
//     - A replace moves the new block into its slot and the old one out with
//       one exchange, and no body runs while the slot is open.
//     - The size of a request compiles into the loop from the type of its
//       distribution.
//     - Each phase of a row runs its ops through the one function run_ops.
//     - Each cycle of the draws has a word of its own (the draws), so the
//       branch predictor learns no sequence of sizes.
//   A row of a tree with another shape is not in one series with these rows.
//   So do not compare a time of this bench with a time from before run_ops:
//   the slots of a reference held 32 bytes there, the draws repeated after
//   4096 ops, and the consumer of xmalloc took one cell at a time.  Run both
//   trees with this bench instead.
//
// Floors of a row
//   The rows of the floor run the ops of larson, xmalloc and alloc-test with
//   no allocator.  Their time is the time of the workload: the draws, the
//   slots, the write of a block, and the cache lines that the hand-off moves
//   between two cores.  No allocator can make a row faster than its floor.
//   After the rows, the run prints for each row the time of one thread for
//   one item, the time of the floor, and the rest: the part of the row that
//   an allocator can change.  Two allocators that differ by a factor of two
//   in that part can look level in the whole row.
//
//   No allocator reaches the floor, because a program needs its blocks again.
//   The rows of own run larson and alloc-test over the least work that uses a
//   block again, and their time is one that a real allocator can come near.
//   They leave out the owner of a block, the return of a block to its slab
//   and to the system, the memory of a thread that ended, and each check.
//   A thread of own keeps each block that it releases, so a row where one
//   thread takes and another one releases has no row of own.
//
// Touch of a row
//   The allocator rows take Block, so they measure the allocator alone.  The
//   rows of a producer and a consumer, cache-scratch and the spans take
//   Written: the owner writes each byte, the consumer reads the stamp, and
//   the cost of the write is the same for each allocator.
//
// Rows
//   The eight workloads of mimalloc-bench are written again here for the
//   adapter.  No program of mimalloc-bench is copied.
//   larson         each thread replaces the block of a random slot of 1024
//                  slots, 16 to 1008 bytes.  Each 16th replaced block goes to
//                  the next thread, which releases it (the hand-off), as the
//                  objects of a server pass between its threads
//   xmalloc        pairs of threads: the even slot writes blocks of 16 to 128
//                  bytes and gives each to the odd slot, which releases it
//   cache-scratch  the main thread takes one block of 16 bytes for each
//                  thread, and each thread releases it.  Then each thread
//                  takes a block of 16 bytes, writes its first byte 64
//                  times and releases it.  An allocator that gives two
//                  threads one cache line shows the passive false sharing in
//                  the time.  Each write is one store for each allocator: a
//                  memset of a size that the compiler does not know is a
//                  call, and it would measure the compiler
//   sh6bench       each op takes 128 blocks of 16 to 2048 bytes and releases
//                  them in the order of a stack, then takes 128 again and
//                  releases them in the order of a queue
//   alloc-test     each thread replaces the block of a random slot of 4096
//                  slots, with sizes of a Pareto distribution of exponent 1
//                  to 1 KiB: each doubling of the size holds half the blocks
//                  of the one below
//   rptest         as larson, with 512 slots of 16 bytes to 16 KiB in a
//                  log-uniform distribution, and each second replaced block
//                  goes to the next thread
//   mstress        rounds of threads that start, replace 50000 blocks of 16
//                  to 1008 bytes in 1024 slots, give their 1024 live blocks
//                  to a thread of the next round, and end (the rounds)
//   mleak          rounds of threads that start, replace 50000 blocks in 1024
//                  slots, release each block and end.  The resident bytes
//                  after the rounds show the memory that ended threads keep
//   The rows of the base:
//   class          one thread takes and releases a block of each of the 64
//                  size classes of the base (foundation/alloc/Layout.h): 16
//                  to 128 bytes in steps of 16, then four classes for each
//                  doubling to 2 MiB.  The block is a Constant of the base, and a Block
//                  of a reference
//   pair           one producer and one consumer with blocks of 64 bytes,
//                  the consumer in the L3 group of the producer, in another
//                  L3 group, and on another socket.  A spread with no CPU of
//                  a place gives no row of that place
//   box channel    the base alone: a Box of 64 bytes across a
//                  PermissionedBoxChannel of the wire form, in the same two
//                  first places
//   span           one thread takes a Written of 2, 8, 64 and 256 MiB at the
//                  alignment of a huge page, writes each byte, and releases it
//   span-threads   each thread of a row takes a span of 2, 8, 64 or 256 MiB at
//                  the alignment of a huge page, writes each byte, and
//                  releases it.  The base takes a NodeSpan of the node stacks
//                  of foundation/alloc/Spans.h on the node of the CPU of the
//                  thread, and prints the fresh mappings, the takes from a
//                  stack and the unmaps of the rows of each size.  A reference
//                  takes a Written.  A row of threads on the CPUs of two
//                  sockets takes spans on two nodes.  An item is a page of
//                  4 KiB that an op writes
//   span-reuse     the base alone: one thread takes a span of 256 MiB from a
//                  stack, which writes zero over its bytes with one memset,
//                  against a fresh mapping of 256 MiB, each with and without a
//                  write of each byte after the take.  So the cost of the zero
//                  on the thread of the take is a number
//
// Hand-off
//   A row that moves blocks between threads moves them through a Mailbox: a
//   ring of cells of one producer thread and one consumer thread.  A cell
//   holds an owner of a block and an atomic flag.  The producer writes the
//   owner and then sets the flag with release order, and the consumer reads
//   the flag with acquire order and then takes the owner.  The rings of
//   fixy/concurrent/ hold only trivially copyable values, and the Box
//   channel holds only a Box, so the base has no channel of an owner of
//   bytes.  Each allocator goes through the same Mailbox.  The cells of a
//   Mailbox lie inline in it, and the Mailboxes of a row lie in one array on
//   the heap.  The slots of a row lie on the heap, one pointer away from
//   their owner.  So a row of a tree whose cells lie one pointer away from
//   their Mailbox is not in one series with these rows.
//
//   The consumer of xmalloc and of pair takes the blocks in runs of
//   kRunCells.  It reads the mark of the last cell of the next run and waits
//   until that cell is full.  A consumer that reads the mark of the next cell
//   takes that line from the producer just before the producer writes it.
//   Each cell then crosses between the two cores more than one time, and that
//   is a cost of the ring and of no allocator.  The original xmalloc-test
//   hands its blocks in batches of 4096, by recall.
//
// Threads of a row
//   A row of N threads runs on the CPUs of the slots 0 to N - 1 of the
//   spread of the run (the spread of a run of bench/bench_harness.h), with
//   the CPU of the consumer of a pair row as the place of the row gives it.
//   Slot 0 is the main thread.  Each other slot is a worker on a std::jthread
//   that pins itself to the CPU of its slot (the raw workers of
//   bench/bench_thread_scaling.cpp).
//
// Phases of a row
//   1. The start: each thread builds its own state and fills its live set.
//   2. The window: bench::kWindows windows of equal time, as in
//      bench/bench_thread_scaling.cpp.  The row gives the items of all
//      threads in one second, the median and the spread of the windows, and
//      the efficiency over the first row of the workload.
//   3. The latency: the workers go on, and the main thread runs the op under
//      Run::measure three times (the resolution).  The first report gives
//      p50, p99 and the maximum of one op.  The second and the third report
//      time 16 and 64 ops in each sample, and give the quantiles of the
//      mean of one op in a sample.  The main thread is slot 0 alone.  In a row
//      with a ring of threads, such as larson, the blocks of its inbox come
//      from the last slot, which can lie on another L3 group or on another
//      socket.  So a report of such a row measures one place of the ring, and
//      the window measures the mean of each place.  The row prints the CPU of
//      the last slot and its place.
//   4. The stop: each thread stops its ops and waits for each other thread.
//      Then no thread gives a block to another one, and each thread
//      releases each block that it holds or that its Mailbox holds.
//   The rounds and the rows of one thread have no window: Run::measure times
//   one round or one op.
//
// Resolution
//   The harness reads the TSC before and after each sample.  The TSC of the
//   bench VM counts in steps of 22 or 23 ticks at 2.2467 GHz: a step of
//   10 ns.  So each time of one op is a whole count of 10 ns, and a p50 of
//   30 ns against 40 ns can be one step.  A step falls at a random place in
//   an op, so the mean of many samples has no such step.  The reports of 16
//   and of 64 ops in a sample have a step of 0.6 and 0.16 ns.  The p99 of
//   such a report is the p99 of a mean of 16 or 64 ops, not the p99 of one
//   op: a slow op adds only its part of the mean.  So read the tail of one
//   op in the first report, and a change of the p50 below 10 ns in the
//   second and the third.
//
// Cycles of a report
//   The clock of a core moves with its load, and two cores of one host can run
//   at 2.2 and at 3.1 GHz at the same moment.  So each report reads the clock of
//   its own core just before and just after its samples (CoreClock::measure_now
//   of bench/bench_harness.h), and the mean of the two gives its cycles.  They
//   are the time of the core in cycles, not a count of the hardware.  A report
//   whose two readings differ by more than 5 % prints no cycles.  Compare two
//   runs on two cores by the cycles and not by the ns.
//
// Steal of a row
//   The steal column of /proc/stat counts, for each CPU, the time in which
//   the hypervisor ran other work while the CPU had work, in ticks of 10 ms.
//   A row with threads reads the column of the CPU of each slot at its start
//   and after its stop.  A row over its bound prints the steal and not valid:
//   other work of the host took a part of its time.  On CPUs with no timer
//   tick, such as the cores of a claim, the bound is zero.  A scale run takes
//   most CPUs of the host, and the host takes a tick of 10 ms from some of them
//   in most rows.  So on CPUs with the tick the bound is the share of the pause
//   check of the harness: 1 % of the time of all threads in the window.  A pause
//   below 10 ms reads as no steal, and the pause check measures it.
//
// Checks
//   Each thread counts its allocations, its releases and its live bytes.  At
//   the end of each row, the sums of the allocations and of the releases of
//   all threads must agree, and the live bytes must be zero, else the
//   process ends.  The release of each Written checks its stamp.
//
// Memory of a row
//   The resident bytes of the process come from /proc/self/statm: at the
//   start of the row, at the end of the window with the live bytes of all
//   threads, and after the stop.  A row gives the growth over the start for
//   each live byte.  The harness keeps the samples of each latency report
//   for the JSON tail, in storage of the C library, so the reading after the
//   stop takes their bytes off.  Each allocator keeps the pages that it got,
//   so the clean reading of one allocator comes from a run of that allocator
//   alone:
//       python3 utils/bin/loop bench --command -- BINARY jemalloc
//
// Arguments
//   An argument base, jemalloc, mimalloc, snmalloc, glibc, floor or own selects
//   that allocator, and with no such argument each allocator of the build runs.
//   An argument that names a row, such as larson or class, selects that row,
//   and with no such argument each row runs.  Each number is one more count of threads
//   after the rows of 1 and 2 threads.  With no count, the rows have 1, 2,
//   4, 8 and 16 threads, up to the count of the slots.
//
// Commands
//   1 to 8 threads, one L3 group:   python3 utils/bin/loop bench bench_alloc_scaling
//   16 threads, two L3 groups:      python3 utils/bin/loop bench --cores 16 bench_alloc_scaling
//   One allocator for the memory:   python3 utils/bin/loop bench --cores 9 --command -- BINARY mimalloc
//   32 to 192 threads, in a quiet window of the host, with a record for each
//   named row (one row of one allocator takes about 10 seconds):
//       python3 utils/bin/loop bench --scale 192 --rows larson,xmalloc bench_alloc_scaling --
//           base mimalloc floor own 32 64 128 192
//
// Time ratios
//   A run of more than one allocator ends with the time of the base over the
//   time of each reference for each row: the time of one item in a row with
//   a window, and the p50 of one op in a row with no window.  A ratio above
//   1.00 is a row where the base is slower.

#include <crucible/perf/ProcText.h>
#include <crucible/topology/TextFields.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/AlignedBytes.h>
#include <foundation/ByteSeal.h>
#include <foundation/ChannelBinding.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Philox.h>
#include <foundation/core/TypeParts.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <type_traits>
#include <utility>

#include "bench_harness.h"

namespace bench_alloc {

namespace eff = ::foundation::effects;
namespace topology = ::crucible::warden::detail;

using ::fixy::ByteCount;

// The threads of one row, at most.  The rows of the bench host run 384.
constexpr std::size_t kMaxThreads = 512;
constexpr std::size_t kMaxRows = 16;
// The reports and the summaries of one run, at most: each row of each
// allocator at kMaxRows counts of threads, with kLatencyReports reports of
// each row with a window.
constexpr std::size_t kMaxReports = 4096;
constexpr std::uint64_t kWindowNs = 500000000;
// The samples of one latency report.  The harness keeps them for the JSON
// tail of the run, so the count bounds the memory of the reports.
constexpr std::size_t kLatencySamples = 200000;
constexpr std::size_t kLatencyWarmup = 1000;
constexpr std::size_t kLatencyMs = 500;
// The ops of one sample of each latency report of a row with a window (THE
// RESOLUTION).
constexpr std::size_t kLatencyReports = 3;
inline constexpr ::fixy::FixedArray<std::size_t, kLatencyReports> kLatencyBatches{1, 16, 64};
constexpr std::size_t kRoundSamples = 10000;
constexpr std::size_t kRoundMs = 1000;
// The items of a worker between two reads of the phase, and of the main
// thread between two reads of the clock.
constexpr std::uint64_t kItemsPerCheck = 64;
constexpr std::uint64_t kItemsPerClock = 1024;
// The cells of one Mailbox (the hand-off).
constexpr std::size_t kMailboxCells = 256;
// The cells that the consumer of a producer row takes in one run (the
// hand-off).
constexpr std::uint64_t kRunCells = 64;
// The draws of one thread, which its ops read in a cycle.
constexpr std::size_t kDraws = 4096;
// The pages of /proc/self/statm.  The platform of the tree has pages of
// 4 KiB on x86-64 and on aarch64 (foundation/AlignedBytes.h).
constexpr std::size_t kPageBytes = 4096;
// The bytes of one MiB, for the text of a row.
constexpr std::size_t kMebibyte = std::size_t{1} << 20;
// The writes of the first byte of a block in each op of cache-scratch.
constexpr std::uint32_t kRewrites = 64;

// The alignment of a request.  natural is the alignment that each of the
// four allocators gives to each block.
enum class BlockAlignment : std::size_t {
    natural = 16,
    huge_page = std::size_t{2} << 20,
};

[[nodiscard]] constexpr std::size_t alignment_bytes(BlockAlignment alignment) noexcept {
    return static_cast<std::size_t>(alignment);
}

// The byte that a thread writes into each byte of a Written block.
enum class Stamp : std::uint8_t {
};

[[nodiscard]] constexpr std::uint8_t byte_of(Stamp stamp) noexcept { return static_cast<std::uint8_t>(stamp); }

// The stamp of the thread of a slot: never zero, so a byte that the kernel
// gave as zero holds no stamp.
[[nodiscard]] constexpr Stamp stamp_of(bench::ThreadSlot slot) noexcept {
    return Stamp{static_cast<std::uint8_t>(slot.raw() % 251 + 1)};
}

// The allocators of a run (the allocators).
enum class AllocatorKind : std::uint8_t {
    base,
    jemalloc,
    mimalloc,
    snmalloc,
    glibc,
    floor,
    own,
};

// True for a floor of a row, which is no allocator that a program can use
// (the floors of a row).
[[nodiscard]] constexpr bool is_floor(AllocatorKind kind) noexcept {
    return kind == AllocatorKind::floor || kind == AllocatorKind::own;
}

[[nodiscard]] constexpr ::fixy::TextView name_of(AllocatorKind kind) noexcept {
    switch (kind) {
        case AllocatorKind::base:
            return ::fixy::TextView{"base"};
        case AllocatorKind::jemalloc:
            return ::fixy::TextView{"jemalloc"};
        case AllocatorKind::mimalloc:
            return ::fixy::TextView{"mimalloc"};
        case AllocatorKind::snmalloc:
            return ::fixy::TextView{"snmalloc"};
        case AllocatorKind::glibc:
            return ::fixy::TextView{"glibc"};
        case AllocatorKind::floor:
            return ::fixy::TextView{"floor"};
        case AllocatorKind::own:
            return ::fixy::TextView{"own"};
        default:
            break;
    }
    ::fixy::unreachable();
}

constexpr std::size_t kAllocatorKinds = 7;

// The rows of a run (the rows).
enum class RowKind : std::uint8_t {
    larson,
    xmalloc,
    cache_scratch,
    sh6bench,
    alloc_test,
    rptest,
    mstress,
    mleak,
    size_class,
    pair,
    box_channel,
    span,
    span_threads,
    span_reuse,
};

constexpr std::size_t kRowKinds = 14;

[[nodiscard]] constexpr ::fixy::TextView name_of(RowKind kind) noexcept {
    switch (kind) {
        case RowKind::larson:
            return ::fixy::TextView{"larson"};
        case RowKind::xmalloc:
            return ::fixy::TextView{"xmalloc"};
        case RowKind::cache_scratch:
            return ::fixy::TextView{"cache-scratch"};
        case RowKind::sh6bench:
            return ::fixy::TextView{"sh6bench"};
        case RowKind::alloc_test:
            return ::fixy::TextView{"alloc-test"};
        case RowKind::rptest:
            return ::fixy::TextView{"rptest"};
        case RowKind::mstress:
            return ::fixy::TextView{"mstress"};
        case RowKind::mleak:
            return ::fixy::TextView{"mleak"};
        case RowKind::size_class:
            return ::fixy::TextView{"class"};
        case RowKind::pair:
            return ::fixy::TextView{"pair"};
        case RowKind::box_channel:
            return ::fixy::TextView{"box-channel"};
        case RowKind::span:
            return ::fixy::TextView{"span"};
        case RowKind::span_threads:
            return ::fixy::TextView{"span-threads"};
        case RowKind::span_reuse:
            return ::fixy::TextView{"span-reuse"};
        default:
            break;
    }
    ::fixy::unreachable();
}

// Where the consumer of a pair row runs, as against its producer.
enum class Placement : std::uint8_t {
    same_l3,
    other_l3,
    other_socket,
};

[[nodiscard]] constexpr ::fixy::TextView name_of(Placement placement) noexcept {
    switch (placement) {
        case Placement::same_l3:
            return ::fixy::TextView{"same L3"};
        case Placement::other_l3:
            return ::fixy::TextView{"other L3"};
        case Placement::other_socket:
            return ::fixy::TextView{"other socket"};
        default:
            break;
    }
    ::fixy::unreachable();
}

struct ThreadCountTag final {};
using ThreadCount = ::fixy::Id<ThreadCountTag, std::uint32_t>;

// The role of the thread of a slot.  The items of a row count the ops of
// its producers.
enum class Role : std::uint8_t {
    producer,
    consumer,
};

// The allocations, the releases and the live bytes of one thread.  A block
// that one thread takes and another one releases makes the live bytes of
// each thread wrap, and the sum of all threads is the live bytes of the row
// modulo 2^64.
//
// No two counters are adjacent: a word that no door writes lies between
// them.  With adjacent counters GCC joined the update of two counters into
// one 16-byte load and one 16-byte store.  Each door updates the live bytes,
// beside the allocations in a take and beside the releases in a give.  So the
// 8-byte store of the live bytes of a take could not forward to the 16-byte
// load of the give after it, and each op of each allocator waited for the
// store to reach the cache.  GCC joins no two stores with a gap between
// them, so each load and each store of a counter is one word, and the
// layout costs no instruction.  A volatile counter also holds one word, but
// GCC then keeps the dead stores of an op around it, and the workers of a
// row lost up to 22% of their items.  Each Tally holds its own cache line,
// so the tallies of two threads in one array share no line.
struct alignas(64) Tally {
    std::uint64_t allocations = 0;
    std::uint64_t gap_after_allocations = 0;
    std::uint64_t releases = 0;
    std::uint64_t gap_after_releases = 0;
    std::uint64_t live_bytes = 0;
    // The rest of the line, named, so the array of the tallies of the threads
    // holds no padding byte (PaddedListFits of foundation/core/Scalar.h).
    ::fixy::FixedArray<unsigned char, 64 - 5 * 8> gap_after_live_bytes{};
};

// ── The adapter ────────────────────────────────────────────────────────

// The concept of an allocator of a row (the adapter).  Each member is
// static: an allocator of this bench has one state for the process.
template <class A>
concept AllocatorAdapter =
    requires(ByteCount bytes, Stamp stamp, typename A::template Block<BlockAlignment::natural> block,
             typename A::template Written<BlockAlignment::natural> written) {
        { A::kind } -> std::convertible_to<AllocatorKind>;
        {
            A::template allocate<BlockAlignment::natural>(bytes)
        } noexcept -> std::same_as<typename A::template Block<BlockAlignment::natural>>;
        { A::bytes_of(std::as_const(block)) } noexcept -> std::same_as<ByteCount>;
        { A::template release<BlockAlignment::natural>(std::move(block)) } noexcept -> std::same_as<void>;
        {
            A::template allocate_written<BlockAlignment::natural>(bytes, stamp)
        } noexcept -> std::same_as<typename A::template Written<BlockAlignment::natural>>;
        { A::bytes_of(std::as_const(written)) } noexcept -> std::same_as<ByteCount>;
        { A::rewrite(written, stamp) } noexcept -> std::same_as<void>;
        {
            A::template release_written<BlockAlignment::natural>(std::move(written), stamp)
        } noexcept -> std::same_as<void>;
    };

// The concept of an adapter with a Constant of each size (the adapter).
template <class A>
concept ConstantAdapter = AllocatorAdapter<A> && requires(typename A::template Constant<16> constant) {
    { A::template allocate_constant<16>() } noexcept -> std::same_as<typename A::template Constant<16>>;
    { A::template release_constant<16>(std::move(constant)) } noexcept -> std::same_as<void>;
};

template <class A, BlockAlignment Align>
using BlockOf = typename A::template Block<Align>;

template <class A, BlockAlignment Align>
using WrittenOf = typename A::template Written<Align>;

// The fatal exit of a Written block whose first or last byte lost the stamp
// of its owner.
[[noreturn]] CRUCIBLE_COLD inline void refuse_lost_stamp(AllocatorKind kind, ByteCount bytes) noexcept {
    ::fixy::fatal("a block of {} bytes of {} lost the stamp of its owner: two owners got one block, or a write went "
                  "past the end of a block",
                  bytes.raw(), name_of(kind));
}

// ── The base adapter ───────────────────────────────────────────────────

// The allocation capability of the bench.
[[nodiscard]] inline auto bench_alloc() noexcept { return eff::testing::test().alloc; }

// The base through its owners (the base adapter).
struct BaseAdapter {
    static constexpr AllocatorKind kind = AllocatorKind::base;

    template <BlockAlignment Align>
    using Block = ::foundation::UnwrittenBytes<alignment_bytes(Align)>;

    template <BlockAlignment Align>
    using Written = ::foundation::AlignedBytes<alignment_bytes(Align)>;

    template <std::size_t Size>
    using Constant = ::fixy::Hole<Size, alignment_bytes(BlockAlignment::natural)>;

    // A request of a row is a number that the row draws, so it becomes a
    // count of bytes at its boundary, as a number from outside the program
    // does in product code: one compare of the check, and no test of a
    // layout.  The mint then tests nothing.
    template <BlockAlignment Align>
    [[nodiscard, gnu::always_inline]] static Block<Align> allocate(ByteCount bytes) noexcept {
        ::fixy::BlockBytes<alignment_bytes(Align)> const count =
            ::fixy::BlockBytes<alignment_bytes(Align)>::check(bytes.raw()).expect("each request of a row is a count");
        return ::foundation::mint_aligned_bytes(bench_alloc(), count);
    }

    template <class Owner>
    [[nodiscard, gnu::always_inline]] static ByteCount bytes_of(Owner const& owner) noexcept {
        return ByteCount{owner.size()};
    }

    template <BlockAlignment Align>
    [[gnu::always_inline]] static void release(Block<Align>&& block) noexcept {
        Block<Align> const ended{std::move(block)};
    }

    template <BlockAlignment Align>
    [[nodiscard, gnu::always_inline]] static Written<Align> allocate_written(ByteCount bytes, Stamp stamp) noexcept {
        return allocate<Align>(bytes).fill(byte_of(stamp));
    }

    // Writes the first byte of the block kRewrites times.  The View of the
    // byte comes one time, so the loop takes one check before its first
    // write.  The barrier after each write keeps each store in the code.
    // Only cache-scratch writes a block again, and its blocks have the natural
    // alignment.
    [[gnu::always_inline]] static void rewrite(Written<BlockAlignment::natural>& block, Stamp stamp) noexcept {
        ::fixy::View<std::uint8_t> const bytes = block.view();
        std::uint8_t& first = *bytes.get(0).expect("a Written block holds at least 16 bytes");
        for (std::uint32_t write = 0; write < kRewrites; ++write) {
            first = byte_of(stamp);
            bench::clobber_memory();
        }
    }

    template <BlockAlignment Align>
    [[gnu::always_inline]] static void release_written(Written<Align>&& block, Stamp stamp) noexcept {
        Written<Align> const ended{std::move(block)};
        ::fixy::View<std::uint8_t const> const bytes = ended.view();
        std::uint8_t const first = *bytes.get(0).expect("a Written block holds at least 16 bytes");
        std::uint8_t const last = *bytes.get(bytes.size() - 1).expect("a Written block holds its last byte");
        if (first != byte_of(stamp)) [[unlikely]]
            refuse_lost_stamp(kind, ByteCount{bytes.size()});
        if (last != byte_of(stamp)) [[unlikely]]
            refuse_lost_stamp(kind, ByteCount{bytes.size()});
    }

    template <std::size_t Size>
    [[nodiscard, gnu::always_inline]] static Constant<Size> allocate_constant() noexcept {
        return ::fixy::mint_hole<Size, alignment_bytes(BlockAlignment::natural)>(bench_alloc());
    }

    template <std::size_t Size>
    [[gnu::always_inline]] static void release_constant(Constant<Size>&& hole) noexcept {
        std::move(hole).consume();
    }
};

}  // namespace bench_alloc

// ── The reference adapters ─────────────────────────────────────────────

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[je-malloc-reference-allocator]: a reference allocator gives a raw address, which no type of the base holds")

#if defined(CRUCIBLE_BENCH_JEMALLOC)
// The calls of the pinned jemalloc with the prefix je_ (the generated
// include/jemalloc/jemalloc.h of its build).  That header is in the build
// directory, under the source root, and it holds a pragma that changes the
// system flag of the code after it, which the quarantine plugin refuses in a
// file under the root.  So the bench declares the three calls itself.
extern "C" {
void* je_malloc(std::size_t size);
void* je_mallocx(std::size_t size, int flags);
void je_sdallocx(void* ptr, std::size_t size, int flags);
}
#endif
#if defined(CRUCIBLE_BENCH_MIMALLOC)
#include <mimalloc.h>
#endif

#if defined(CRUCIBLE_BENCH_SNMALLOC)
// The calls of the shim of snmalloc with the prefix sn_
// (src/snmalloc/override/malloc.cc of the pin).  The shim has no header.
extern "C" {
void* sn_malloc(std::size_t size);
void* sn_aligned_alloc(std::size_t alignment, std::size_t size);
void sn_free_sized(void* ptr, std::size_t size);
void sn_free_aligned_sized(void* ptr, std::size_t alignment, std::size_t size);
}
#endif

namespace bench_alloc {

// The block of a reference allocator and of a floor: the address of its first
// byte and its bytes, the two words of a block of the base.  The type of the
// block gives the alignment.  The address zero is the empty value of an
// Option, so a slot of a row holds the same two words for each allocator
// (the shape of an op).  A block copies by its bytes and has no end of its
// own, so only the counts of the tally tell of a lost block or of a second
// release (the checks).  The block holds the address as an integer, which
// holds no borrow.  Each access to the bytes and each call of the allocator
// converts it back.
class RawBlock final {
public:
    RawBlock(void* first, ByteCount bytes) noexcept
        : first_{__builtin_bit_cast(std::uintptr_t, first)}, bytes_{bytes.raw()} {}

    // The block at an address that a floor gives as a number, above zero.
    RawBlock(std::uint64_t address, ByteCount bytes) noexcept : first_{address}, bytes_{bytes.raw()} {}

    // The niche of an Option of a block (the niche protocol of
    // foundation/core/Choice.h).
    [[nodiscard]] static constexpr RawBlock
    niche_empty(::foundation::core::niche_key<RawBlock> const& /*key*/) noexcept {
        return RawBlock{};
    }
    [[nodiscard]] constexpr bool is_niche_empty(::foundation::core::niche_key<RawBlock> const& /*key*/) const noexcept {
        return first_ == 0;
    }

    [[nodiscard]] ByteCount bytes() const noexcept { return ByteCount{bytes_}; }

    // The first byte of the block, for its release, and its address as a
    // number, for the release of a floor.
    [[nodiscard]] void* first() const noexcept { return __builtin_bit_cast(void*, first_); }
    [[nodiscard]] std::uint64_t address() const noexcept { return first_; }

    void write_each_byte(Stamp stamp) const noexcept { __builtin_memset(first_byte_(), byte_of(stamp), bytes_); }

    // Writes the first byte kRewrites times, with the barrier of the base
    // adapter after each write.
    void write_first_byte(Stamp stamp) const noexcept {
        for (std::uint32_t write = 0; write < kRewrites; ++write) {
            first_byte_()[0] = byte_of(stamp);
            bench::clobber_memory();
        }
    }

    [[nodiscard]] bool holds_stamp(Stamp stamp) const noexcept {
        return first_byte_()[0] == byte_of(stamp) && first_byte_()[bytes_ - 1] == byte_of(stamp);
    }

private:
    // The empty value, which only the storage of an Option holds.
    constexpr RawBlock() noexcept = default;

    // The first byte of the block, from its address.
    [[nodiscard]] std::uint8_t* first_byte_() const noexcept { return __builtin_bit_cast(std::uint8_t*, first_); }

    std::uintptr_t first_ = 0;
    std::size_t bytes_ = 0;
};

[[noreturn]] CRUCIBLE_COLD inline void refuse_no_storage(AllocatorKind kind, ByteCount bytes) noexcept {
    ::fixy::fatal("{} gave no storage for {} bytes", name_of(kind), bytes.raw());
}

// A reference allocator through the calls of Calls: allocate<Align>(bytes)
// and release<Align>(first, bytes).
template <class Calls>
struct ReferenceAdapter {
    static constexpr AllocatorKind kind = Calls::kind;

    template <BlockAlignment Align>
    using Block = RawBlock;
    template <BlockAlignment Align>
    using Written = RawBlock;

    template <BlockAlignment Align>
    [[nodiscard, gnu::always_inline]] static RawBlock allocate(ByteCount bytes) noexcept {
        void* const first = Calls::template allocate<Align>(bytes.raw());
        if (first == nullptr) [[unlikely]]
            refuse_no_storage(kind, bytes);
        return RawBlock{first, bytes};
    }

    [[nodiscard, gnu::always_inline]] static ByteCount bytes_of(RawBlock const& block) noexcept {
        return block.bytes();
    }

    template <BlockAlignment Align>
    [[gnu::always_inline]] static void release(RawBlock&& block) noexcept {
        Calls::template release<Align>(block.first(), block.bytes().raw());
    }

    template <BlockAlignment Align>
    [[nodiscard, gnu::always_inline]] static RawBlock allocate_written(ByteCount bytes, Stamp stamp) noexcept {
        RawBlock block = allocate<Align>(bytes);
        block.write_each_byte(stamp);
        return block;
    }

    [[gnu::always_inline]] static void rewrite(RawBlock& block, Stamp stamp) noexcept { block.write_first_byte(stamp); }

    template <BlockAlignment Align>
    [[gnu::always_inline]] static void release_written(RawBlock&& block, Stamp stamp) noexcept {
        if (!block.holds_stamp(stamp)) [[unlikely]]
            refuse_lost_stamp(kind, block.bytes());
        release<Align>(std::move(block));
    }
};

#if defined(CRUCIBLE_BENCH_JEMALLOC)
struct JemallocCalls {
    static constexpr AllocatorKind kind = AllocatorKind::jemalloc;

    // The flags of an alignment: MALLOCX_LG_ALIGN of the binary logarithm of
    // the alignment, the low bits of the word (jemalloc.h of the pin).
    template <BlockAlignment Align>
    static constexpr int kAlignFlags = ::fixy::countr_zero(alignment_bytes(Align));

    template <BlockAlignment Align>
    [[nodiscard, gnu::always_inline]] static void* allocate(std::size_t bytes) noexcept {
        if constexpr (Align == BlockAlignment::natural) {
            return je_malloc(bytes);
        } else {
            return je_mallocx(bytes, kAlignFlags<Align>);
        }
    }

    template <BlockAlignment Align>
    [[gnu::always_inline]] static void release(void* first, std::size_t bytes) noexcept {
        if constexpr (Align == BlockAlignment::natural) {
            je_sdallocx(first, bytes, 0);
        } else {
            je_sdallocx(first, bytes, kAlignFlags<Align>);
        }
    }
};
using JemallocAdapter = ReferenceAdapter<JemallocCalls>;
#endif

#if defined(CRUCIBLE_BENCH_MIMALLOC)
struct MimallocCalls {
    static constexpr AllocatorKind kind = AllocatorKind::mimalloc;

    template <BlockAlignment Align>
    [[nodiscard, gnu::always_inline]] static void* allocate(std::size_t bytes) noexcept {
        if constexpr (Align == BlockAlignment::natural) {
            return mi_malloc(bytes);
        } else {
            return mi_malloc_aligned(bytes, alignment_bytes(Align));
        }
    }

    template <BlockAlignment Align>
    [[gnu::always_inline]] static void release(void* first, std::size_t bytes) noexcept {
        if constexpr (Align == BlockAlignment::natural) {
            mi_free_size(first, bytes);
        } else {
            mi_free_size_aligned(first, bytes, alignment_bytes(Align));
        }
    }
};
using MimallocAdapter = ReferenceAdapter<MimallocCalls>;
#endif

#if defined(CRUCIBLE_BENCH_SNMALLOC)
struct SnmallocCalls {
    static constexpr AllocatorKind kind = AllocatorKind::snmalloc;

    template <BlockAlignment Align>
    [[nodiscard, gnu::always_inline]] static void* allocate(std::size_t bytes) noexcept {
        if constexpr (Align == BlockAlignment::natural) {
            return sn_malloc(bytes);
        } else {
            return sn_aligned_alloc(alignment_bytes(Align), bytes);
        }
    }

    template <BlockAlignment Align>
    [[gnu::always_inline]] static void release(void* first, std::size_t bytes) noexcept {
        if constexpr (Align == BlockAlignment::natural) {
            sn_free_sized(first, bytes);
        } else {
            sn_free_aligned_sized(first, alignment_bytes(Align), bytes);
        }
    }
};
using SnmallocAdapter = ReferenceAdapter<SnmallocCalls>;
#endif

// The C library of the host through the builtins of GCC, which compile to
// its malloc, aligned_alloc and free, as src/foundation/os/Heap.cpp does.
// free takes no size.  Each span of the rows is a whole count of its
// alignment, as aligned_alloc asks.
struct GlibcCalls {
    static constexpr AllocatorKind kind = AllocatorKind::glibc;

    // GCC removes a malloc of a builtin whose block the code frees and never
    // reads, as a class row does.  The empty asm takes the address as an
    // operand that it can change, so the compiler cannot pair the free with
    // the malloc, and the asm emits no instruction.
    template <BlockAlignment Align>
    [[nodiscard, gnu::always_inline]] static void* allocate(std::size_t bytes) noexcept {
        void* first = nullptr;
        if constexpr (Align == BlockAlignment::natural) {
            first = __builtin_malloc(bytes);
        } else {
            first = __builtin_aligned_alloc(alignment_bytes(Align), bytes);
        }
        asm volatile("" : "+r"(first));
        return first;
    }

    template <BlockAlignment Align>
    [[gnu::always_inline]] static void release(void* first, std::size_t /*bytes*/) noexcept {
        __builtin_free(first);
    }
};
using GlibcAdapter = ReferenceAdapter<GlibcCalls>;

}  // namespace bench_alloc

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace bench_alloc {

// ── The floors ─────────────────────────────────────────────────────────

// The blocks of the floor for one thread (the floors of a row): each block is
// the next run of bytes of a region of the thread, and the region starts
// again at its first byte after its last one.  A take is one add and one
// mask, and a release does nothing.  So a row of the floor has the time of
// the workload, with no allocator.
//
// The region is larger than the blocks of a thread that a Mailbox and the op
// of a row hold at one time, so no two live blocks of the row xmalloc share a
// byte.  A row with slots can hold a block longer than one turn of the
// region.  Such a row writes no byte of a block, so its blocks are addresses
// alone.
class FloorThread final {
public:
    static constexpr AllocatorKind kind = AllocatorKind::floor;

    FloorThread() noexcept
        : region_{static_cast<std::uint64_t>(::foundation::heap::RawHeap::allocate(
              eff::testing::test(), ::foundation::alloc::thread_heap(eff::testing::test().alloc), kRegionClass))} {}
    ~FloorThread() {
        ::foundation::heap::RawHeap::release_any(eff::testing::test(), ::foundation::alloc::current_heap(),
                                                 kRegionClass, ::foundation::alloc::AddressWord{region_});
    }
    FloorThread(FloorThread const&) = delete("a region of the floor has one thread");
    FloorThread& operator=(FloorThread const&) = delete("a region of the floor has one thread");

    [[nodiscard, gnu::always_inline]] RawBlock take(ByteCount bytes) noexcept {
        RawBlock const block{region_ + offset_, bytes};
        offset_ = (offset_ + bytes.raw()) & (kRegionBytes - 1);
        return block;
    }

    // The two sinks read the two words that each release of an allocator
    // takes, so the row loads them, and they emit no instruction.
    [[gnu::always_inline]] void give(RawBlock block) noexcept {
        bench::do_not_optimize(block.address());
        bench::do_not_optimize(block.bytes().raw());
    }

private:
    // The bytes of the starts of the blocks, a power of two, and the bytes of
    // the largest block of a row of the floor after them.
    static constexpr std::size_t kRegionBytes = std::size_t{64} << 10;
    static constexpr std::size_t kTailBytes = 1024;
    static constexpr ::foundation::alloc::SizeClass kRegionClass =
        ::foundation::alloc::class_for(::foundation::alloc::Layout::of_bytes<kRegionBytes + kTailBytes, 16>())
            .expect("a region of the floor has a class");

    std::uint64_t region_ = 0;
    std::uint64_t offset_ = 0;
};

// The blocks of the row own for one thread (the floors of a row): a stack of
// addresses for each class.  A take computes the class, compares the stack
// with empty and takes its top.  A release computes the class, compares the
// stack with full and puts the address on it.  An empty stack makes an
// address that no block had, and a full stack drops one.  No row of own reads
// or writes a byte of a block, so its addresses are numbers alone.  The two
// functions are calls, as the calls of each allocator are.
class OwnThread final {
public:
    static constexpr AllocatorKind kind = AllocatorKind::own;

    OwnThread() noexcept = default;
    OwnThread(OwnThread const&) = delete("the stacks of the row own have one thread");
    OwnThread& operator=(OwnThread const&) = delete("the stacks of the row own have one thread");

    [[nodiscard, gnu::noipa]] RawBlock take(ByteCount bytes) noexcept {
        ClassIndex const size_class = class_of_(bytes);
        std::uint64_t const depth = depths_.at(size_class);
        if (depth == 0) [[unlikely]] {
            next_address_ += kLargestBytes;
            return RawBlock{next_address_, bytes};
        }
        depths_.set(size_class, depth - 1);
        return RawBlock{words_.at(word_of_(size_class, depth - 1)), bytes};
    }

    [[gnu::noipa]] void give(RawBlock block) noexcept {
        ClassIndex const size_class = class_of_(block.bytes());
        std::uint64_t const depth = depths_.at(size_class);
        if (depth == kDepth) [[unlikely]]
            return;
        words_.set(word_of_(size_class, depth), block.address());
        depths_.set(size_class, depth + 1);
    }

private:
    // The classes of the blocks to kLargestBytes, in a table of a power of
    // two of rows, and the addresses of one stack.
    static constexpr std::size_t kClassRows = 32;
    static constexpr std::size_t kDepth = 2048;
    static constexpr std::uint64_t kLargestBytes = 1024;
    using ClassIndex = ::fixy::Index<kClassRows>;
    using WordIndex = ::fixy::Index<kClassRows * kDepth>;

    // The class of the bytes in the classes of the base, by one formula with
    // no branch and no table: 16 bytes apart to 128, then four classes for
    // each doubling.
    [[nodiscard, gnu::always_inline]] static ClassIndex class_of_(ByteCount bytes) noexcept {
        std::uint64_t const last = bytes.raw() - 1;
        // The width is at least 7, so the shift is at least 4.
        std::uint64_t const shift = ::fixy::bit_cast<std::uint32_t>(::fixy::bit_width(last | 64) - 3);
        return ClassIndex::mask(shift * 4 + (last >> shift) - 15);
    }

    [[nodiscard, gnu::always_inline]] static WordIndex word_of_(ClassIndex size_class, std::uint64_t depth) noexcept {
        return WordIndex::mask(size_class.raw() * kDepth + depth);
    }

    ::fixy::FixedArray<std::uint64_t, kClassRows> depths_{};
    std::uint64_t next_address_ = kLargestBytes;
    ::foundation::core::FixedHeapArray<std::uint64_t, kClassRows * kDepth> words_ =
        ::foundation::core::mint_fixed_heap_array<std::uint64_t, kClassRows * kDepth>(bench_alloc(), std::uint64_t{0});
};

// The adapter of a floor: its blocks come from a state of each thread, which
// lives beside the tally of the thread.
template <class State>
struct FloorAdapter {
    static constexpr AllocatorKind kind = State::kind;
    using Thread = State;

    template <BlockAlignment Align>
    using Block = RawBlock;
    template <BlockAlignment Align>
    using Written = RawBlock;

    [[nodiscard, gnu::always_inline]] static ByteCount bytes_of(RawBlock const& block) noexcept {
        return block.bytes();
    }
};

// The concept of an adapter whose blocks come from a state of each thread.
template <class A>
concept ThreadAdapter = requires(typename A::Thread& thread, ByteCount bytes, RawBlock block) {
    { A::kind } -> std::convertible_to<AllocatorKind>;
    { thread.take(bytes) } noexcept -> std::same_as<RawBlock>;
    { thread.give(block) } noexcept -> std::same_as<void>;
};

// An allocator of a row with a window: an adapter with one state for the
// process, or a floor.
template <class A>
concept RowAdapter = AllocatorAdapter<A> || ThreadAdapter<A>;

// The tally of a thread, with the state of a floor beside it.
template <class State>
struct FloorTally : Tally {
    State thread{};
};

template <class A>
struct TallyOfAdapter {
    using type = Tally;
};
template <ThreadAdapter A>
struct TallyOfAdapter<A> {
    using type = FloorTally<typename A::Thread>;
};
template <RowAdapter A>
using TallyOf = typename TallyOfAdapter<A>::type;

// ── The tallied calls ──────────────────────────────────────────────────

// Each call of an adapter in a row goes through these doors, which keep the
// Tally of the thread (the checks).
[[gnu::always_inline]] inline void count_take(Tally& tally, ByteCount bytes) noexcept {
    ++tally.allocations;
    tally.live_bytes += bytes.raw();
}

[[gnu::always_inline]] inline void count_give(Tally& tally, ByteCount bytes) noexcept {
    ++tally.releases;
    tally.live_bytes -= bytes.raw();
}

template <RowAdapter A, BlockAlignment Align = BlockAlignment::natural>
[[nodiscard, gnu::always_inline]] inline BlockOf<A, Align> take_block(TallyOf<A>& tally, ByteCount bytes) noexcept {
    count_take(tally, bytes);
    if constexpr (ThreadAdapter<A>) {
        return tally.thread.take(bytes);
    } else {
        return A::template allocate<Align>(bytes);
    }
}

template <RowAdapter A, BlockAlignment Align = BlockAlignment::natural>
[[gnu::always_inline]] inline void give_block(TallyOf<A>& tally, BlockOf<A, Align>&& block) noexcept {
    count_give(tally, A::bytes_of(block));
    if constexpr (ThreadAdapter<A>) {
        tally.thread.give(block);
    } else {
        A::template release<Align>(std::move(block));
    }
}

template <RowAdapter A, BlockAlignment Align = BlockAlignment::natural>
[[nodiscard, gnu::always_inline]] inline WrittenOf<A, Align> take_written(TallyOf<A>& tally, ByteCount bytes,
                                                                          Stamp stamp) noexcept {
    count_take(tally, bytes);
    if constexpr (ThreadAdapter<A>) {
        RawBlock const block = tally.thread.take(bytes);
        block.write_each_byte(stamp);
        return block;
    } else {
        return A::template allocate_written<Align>(bytes, stamp);
    }
}

template <RowAdapter A, BlockAlignment Align = BlockAlignment::natural>
[[gnu::always_inline]] inline void give_written(TallyOf<A>& tally, WrittenOf<A, Align>&& block, Stamp stamp) noexcept {
    count_give(tally, A::bytes_of(block));
    if constexpr (ThreadAdapter<A>) {
        if (!block.holds_stamp(stamp)) [[unlikely]]
            refuse_lost_stamp(A::kind, block.bytes());
        tally.thread.give(block);
    } else {
        A::template release_written<Align>(std::move(block), stamp);
    }
}

// ── The draws ──────────────────────────────────────────────────────────

// The draws of one thread: kDraws words of Philox4x32 with the key of the
// row and of the slot.  The ops of the thread read them in a cycle, and each
// cycle has one more word of Philox, which the read joins to each draw with
// an exclusive or.  So no two cycles give one sequence of slots and sizes.
// With the same draws in each cycle, the branch predictor of the core learns
// the sizes of a cycle, and a branch on a size costs nothing in the row that
// costs much in a program.  An op computes no random number, apart from the
// first op of a cycle.
class Draws {
public:
    Draws(RowKind kind, bench::ThreadSlot slot) noexcept
        : key_{(std::uint64_t{static_cast<std::uint8_t>(kind)} << 32) | slot.raw()} {
        for (std::size_t block = 0; block < kDraws / 4; ++block) {
            ::foundation::core::Philox4x32::Counter const words =
                ::foundation::core::Philox4x32::generate(std::uint64_t{block}, key_);
            for (::fixy::Index<4> const word : words.indices()) {
                draws_.set(::fixy::Index<kDraws>::check(::fixy::strict_add(block * 4, word.raw()))
                               .expect("a draw lies below kDraws"),
                           words.at(word));
            }
        }
    }

    [[nodiscard, gnu::always_inline]] std::uint32_t next() noexcept {
        std::uint64_t const place = cursor_ & (kDraws - 1);
        if (place == 0) [[unlikely]]
            start_cycle_();
        std::uint32_t const draw =
            draws_.at(::fixy::Index<kDraws>::check(place).expect("a masked cursor lies below kDraws")) ^ cycle_word_;
        ++cursor_;
        return draw;
    }

private:
    // The word of the cycle that starts at the cursor.  Its counter lies past
    // the counters of the draws.
    [[gnu::cold, gnu::noinline]] void start_cycle_() noexcept {
        ::foundation::core::Philox4x32::Counter const words =
            ::foundation::core::Philox4x32::generate(std::uint64_t{kDraws} + cursor_ / kDraws, key_);
        cycle_word_ = words.at(::foundation::core::index<0>());
    }

    ::fixy::FixedArray<std::uint32_t, kDraws> draws_{};
    std::uint64_t cursor_ = 0;
    std::uint64_t key_ = 0;
    std::uint32_t cycle_word_ = 0;
    std::uint32_t padding_ = 0;
};

// The size of a request from one draw.  Each distribution is a type, so the
// size compiles into the loop of its row and no op calls a function for it.

// A size of Low to High bytes in steps of 16, from one draw.
template <std::size_t Low, std::size_t High>
    requires(Low % 16 == 0 && High % 16 == 0 && Low <= High && Low >= 16)
struct UniformBytes {
    [[nodiscard, gnu::always_inline]] static ByteCount of(std::uint32_t draw) noexcept {
        return ByteCount{Low + 16 * (draw % ((High - Low) / 16 + 1))};
    }
};

// A size of the Pareto distribution of exponent 1 to 1 KiB (alloc-test):
// the count of trailing zeros of the draw picks a doubling from 16 bytes, so
// each doubling holds half the blocks of the one below.
struct ParetoBytes {
    [[nodiscard, gnu::always_inline]] static ByteCount of(std::uint32_t draw) noexcept {
        std::uint32_t const doubling = static_cast<std::uint32_t>(::fixy::countr_zero(draw | (std::uint32_t{1} << 6)));
        if (doubling == 6) return ByteCount{1024};
        std::size_t const low = std::size_t{16} << doubling;
        std::size_t const step = (draw >> 8) % (std::uint32_t{1} << doubling);
        return ByteCount{::fixy::strict_add(low, ::fixy::strict_mul(std::size_t{16}, step))};
    }
};

// A size of a log-uniform distribution of 16 bytes to 16 KiB (rptest).
struct LogUniformBytes {
    [[nodiscard, gnu::always_inline]] static ByteCount of(std::uint32_t draw) noexcept {
        std::uint32_t const doubling = draw % 10;
        std::size_t const low = std::size_t{16} << doubling;
        std::size_t const step = (draw >> 8) % (std::uint32_t{1} << doubling);
        return ByteCount{::fixy::strict_add(low, ::fixy::strict_mul(std::size_t{16}, step))};
    }
};

// ── The hand-off ───────────────────────────────────────────────────────

// A value that the protocol of its holder hands from one thread to another:
// the mark of a cell of a Mailbox, or the claim of a cell of a bank.  One
// thread at a time holds the value, and an acquire and a release of the
// holder order each hand-off.  So the steps of the value are plain, such as
// the lend count of an owning Option, and the class states handoff_cell{} of
// foundation/Transfer.h.  The check of the plain state of a synchronized
// holder then asks that the value is Sendable.
template <class T>
class[[= ::foundation::transfer::handoff_cell{}]] Handed {
public:
    Handed() noexcept = default;
    explicit Handed(T value) noexcept : value_{std::move(value)} {}

    Handed(Handed const&) = delete("a handed value stays in the cell of its holder");
    Handed& operator=(Handed const&) = delete("a handed value stays in the cell of its holder");

    // Gives the value to body, in place, for the thread that holds it now.
    template <class Body>
    [[gnu::always_inline]] decltype(auto) with(Body&& body) noexcept {
        return static_cast<Body&&>(body)(value_);
    }

private:
    T value_{};
};

}  // namespace bench_alloc

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[mailbox-moves-owner]: the Mailbox moves an owner of a block from one thread to another")
namespace bench_alloc {

// The ring of one producer thread and one consumer thread that moves owners
// of blocks (the hand-off).  The producer owns head_ and the consumer owns
// tail_, each on its own cache line.  Each part of a Mailbox is a part that
// two threads can write at the same time: the cells, the two cursors of one
// writer each, and the two tokens, which hold no byte.  So the threads of a
// row lend one Mailbox to its producer and to its consumer at the same time.
// A Mailbox does not move, and its end ends its two tokens, so the end of its
// scope is the door of the tokens (scope_end_door of foundation/Linear.h).
template <class Item>
class[[= ::foundation::linear::scope_end_door{}]] Mailbox {
    // The roles of the one writer of each cursor.
    struct push_role_ final {};
    struct pop_role_ final {};

public:
    // One cell of the ring.  The producer claims an empty cell: it reads the
    // mark with acquire, writes the item, and gives the cell to the consumer
    // with a release store of the mark.  The consumer claims a full cell in
    // the same way and gives it back.  So the item of a cell has one writer at
    // each time, the holder of the claim, and the acquire of the mark orders
    // the write of the last holder before it.  The doors that write the item
    // take the token of their role, which only the Mailbox holds, so the
    // class states synchronized{} (foundation/Transfer.h).  No door keeps a
    // borrow that a caller gives it, so it states synchronized_by_proof{}
    // too (foundation/core/TypeParts.h).
    class[[= ::foundation::transfer::synchronized{}]][[= ::foundation::core::synchronized_by_proof{}]] alignas(64)
        Cell {
    public:
        // The token of the one producer and of the one consumer of the cells
        // of a Mailbox.  A token holds no byte, and only the Mailbox builds
        // one, with the Mailbox.  A token has the shape of a linear class of
        // foundation/Linear.h: it can move and it cannot copy.  Its two
        // tokens are private members of the Mailbox, so no other code moves
        // one.
        class[[= ::foundation::linear::authority{}]][[= ::foundation::linear::linear{}]] Producer final {
            constexpr Producer() noexcept = default;
            friend class Mailbox;

            [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        public:
            Producer(Producer const&) = delete("a Mailbox has one producer");
            Producer& operator=(Producer const&) = delete("a Mailbox has one producer");
            constexpr Producer(Producer&&) noexcept = default;
            constexpr Producer& operator=(Producer&&) noexcept { return *this; }
            ~Producer() = default;
        };
        class[[= ::foundation::linear::authority{}]][[= ::foundation::linear::linear{}]] Consumer final {
            constexpr Consumer() noexcept = default;
            friend class Mailbox;

            [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        public:
            Consumer(Consumer const&) = delete("a Mailbox has one consumer");
            Consumer& operator=(Consumer const&) = delete("a Mailbox has one consumer");
            constexpr Consumer(Consumer&&) noexcept = default;
            constexpr Consumer& operator=(Consumer&&) noexcept { return *this; }
            ~Consumer() = default;
        };

        // Claims the cell when it is empty and puts item in it, or gives item
        // back when the cell is full.
        [[nodiscard, gnu::always_inline]] ::fixy::Option<Item> try_claim_empty(Producer& /*producer*/,
                                                                               Item&& item) noexcept {
            if (is_full_.load_acquire()) return ::fixy::Option<Item>::some(std::move(item));
            item_.with(
                [&item](::fixy::Option<Item>& slot) noexcept { slot = ::fixy::Option<Item>::some(std::move(item)); });
            is_full_.store_release(true);
            return ::fixy::none;
        }

        // Claims the cell when it is full and takes its item, or gives none
        // when the cell is empty.
        [[nodiscard, gnu::always_inline]] ::fixy::Option<Item> try_claim_full(Consumer& /*consumer*/) noexcept {
            if (!is_full_.load_acquire()) return ::fixy::none;
            ::fixy::Option<Item> taken = item_.with([](::fixy::Option<Item>& slot) noexcept {
                return ::fixy::Option<Item>::some(std::move(slot).expect("a full cell of a Mailbox holds an item"));
            });
            is_full_.store_release(false);
            return taken;
        }

        // True while the producer gave the cell and the consumer did not take
        // it.
        [[nodiscard, gnu::always_inline]] bool is_full() const noexcept { return is_full_.load_acquire(); }

    private:
        ::fixy::Atomic<bool> is_full_{false};
        // The bytes from the mark to the item, and from the item to the end of
        // the line, named, so the ring of cells holds no padding byte
        // (PaddedListFits of foundation/core/Scalar.h).  The members are
        // const, as the bytes after the flag of a ThreadLine.
        const ::fixy::FixedArray<unsigned char, alignof(Handed<::fixy::Option<Item>>) - sizeof(::fixy::Atomic<bool>)>
            pad_after_is_full{};
        // The mark hands the item from the producer to the consumer and back.
        Handed<::fixy::Option<Item>> item_{};
        const ::fixy::FixedArray<unsigned char,
                                 64 - alignof(Handed<::fixy::Option<Item>>) - sizeof(Handed<::fixy::Option<Item>>)>
            pad_after_item{};
    };

    // Puts the item into the next cell, or gives it back when that cell is
    // full.
    [[nodiscard, gnu::always_inline]] ::fixy::Option<Item> try_push(Item&& item) noexcept {
        ::foundation::SoleWriterProof<Mailbox, push_role_> const proof{};
        std::uint64_t const head = head_.load_owned(proof);
        // The arm captures the item alone and gets the token as an argument,
        // so it reaches no writer of the cells.
        ::fixy::Option<Item> rest = cells_.with_element(
            cell_of_(head),
            [&item] [[gnu::always_inline]] (Cell & cell, typename Cell::Producer & producer) noexcept {
                return cell.try_claim_empty(producer, std::move(item));
            },
            producer_);
        if (rest.is_none()) head_.store_release(proof, head + 1);
        return rest;
    }

    // The oldest item, or none when the ring is empty.
    [[nodiscard, gnu::always_inline]] ::fixy::Option<Item> try_pop() noexcept {
        ::foundation::SoleWriterProof<Mailbox, pop_role_> const proof{};
        std::uint64_t const tail = tail_.load_owned(proof);
        ::fixy::Option<Item> taken = cells_.with_element(
            cell_of_(tail),
            [] [[gnu::always_inline]] (Cell & cell, typename Cell::Consumer & consumer) noexcept {
                return cell.try_claim_full(consumer);
            },
            consumer_);
        if (taken.is_some()) tail_.store_release(proof, tail + 1);
        return taken;
    }

    // True when the next kRunCells cells are full, so the next kRunCells pops
    // each give an item.  The producer fills the cells in order, so a full
    // cell at the end of the run comes after a full run.  The consumer reads
    // the mark of that cell alone, which the producer writes last.
    [[nodiscard, gnu::always_inline]] bool has_run() noexcept {
        ::foundation::SoleWriterProof<Mailbox, pop_role_> const proof{};
        return cells_.with_element(cell_of_(tail_.load_owned(proof) + (kRunCells - 1)),
                                   [] [[gnu::always_inline]] (Cell & cell) noexcept { return cell.is_full(); });
    }

private:
    // The cell of a cursor: the count of the cells is a power of two.
    [[nodiscard, gnu::always_inline]] static ::fixy::Index<kMailboxCells> cell_of_(std::uint64_t cursor) noexcept {
        static_assert(::fixy::has_single_bit(kMailboxCells), "the cursor of a Mailbox wraps by a mask");
        return ::fixy::Index<kMailboxCells>::check(cursor & (kMailboxCells - 1))
            .expect("a masked cursor is below the count of the cells");
    }

    ::fixy::FixedArray<Cell, kMailboxCells> cells_{};
    alignas(64)::fixy::Atomic<std::uint64_t, ::foundation::SoleWriterProof<Mailbox, push_role_>> head_{0};
    alignas(64)::fixy::Atomic<std::uint64_t, ::foundation::SoleWriterProof<Mailbox, pop_role_>> tail_{0};
    [[no_unique_address]] typename Cell::Producer producer_{};
    [[no_unique_address]] typename Cell::Consumer consumer_{};
};

}  // namespace bench_alloc
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace bench_alloc {

// The Mailboxes of a row, one for each thread: the Mailbox of slot k is the
// inbox of slot k.
template <class Item>
using Mailboxes = ::fixy::HeapArray<Mailbox<Item>, ::foundation::core::Alloc, 64>;

template <class Item>
[[nodiscard]] Mailboxes<Item> mint_mailboxes(ThreadCount threads) noexcept {
    return ::fixy::mint_heap_array_with<Mailbox<Item>, 64>(
        bench_alloc(),
        ::fixy::HeapCount<Mailbox<Item>, 64>::expect_fits(threads.raw(), "the count of the test fits a layout"),
        [](std::size_t /*position*/) noexcept { return Mailbox<Item>{}; });
}

// Gives the Mailbox of slot to body, in place, through the element door of
// the array.  Two threads use one Mailbox at the same time: its producer
// writes head_ and the empty cells, and its consumer writes tail_ and the
// full cells.  Each part of a Mailbox is a part that two threads can write
// at the same time, so the element is Synchronized.  The door writes no
// state of the array, so the threads of a row call it on one array at the
// same time.
template <class Item, class Body>
[[gnu::always_inline]] inline void with_mailbox_of(Mailboxes<Item>& boxes, bench::ThreadSlot slot,
                                                   Body&& body) noexcept {
    static_assert(::foundation::transfer::Synchronized<Mailbox<Item>>,
                  "the threads of a row lend one Mailbox to its producer and to its consumer at the same time");
    boxes.with_element(slot.raw(), static_cast<Body&&>(body),
                       [] noexcept { ::fixy::fatal("a slot of a row has a Mailbox"); });
}

// The slot after slot in a ring of the threads of a row.
[[nodiscard, gnu::always_inline]] inline bench::ThreadSlot next_slot(bench::ThreadSlot slot,
                                                                     ThreadCount threads) noexcept {
    return bench::ThreadSlot{slot.raw() + 1 == threads.raw() ? 0 : slot.raw() + 1};
}

// ── The control of a row ───────────────────────────────────────────────

// The phase of a row (the phases of a row).  The main thread writes it.  The
// window has one phase for each of its windows.
enum class Phase : std::uint32_t {
    Wait,
    Window0,
    Window1,
    Window2,
    Window3,
    Window4,
    Latency,
    Stop,
};

using WindowIndex = ::fixy::Index<bench::kWindows>;

[[nodiscard]] inline ::fixy::Option<WindowIndex> window_of(Phase phase) noexcept {
    std::uint32_t const raw = static_cast<std::uint32_t>(phase);
    std::uint32_t const first = static_cast<std::uint32_t>(Phase::Window0);
    if (raw < first) return ::fixy::none;
    return WindowIndex::check(raw - first);
}

[[nodiscard]] inline Phase phase_of(WindowIndex window) noexcept {
    return ::fixy::enum_at<Phase>(static_cast<std::size_t>(Phase::Window0) + window.raw())
        .expect("the phases count up from zero, and each window index names a phase");
}

// The line that one thread writes: its items in each window, its live bytes
// at the end of the window, and its tally after the stop.
struct alignas(64) ThreadLine {
    ::fixy::FixedArray<::fixy::Atomic<std::uint64_t>, bench::kWindows> window_items{};
    ::fixy::Atomic<std::uint64_t> window_live_bytes{};
    ::fixy::Atomic<std::uint64_t> allocations{};
    ::fixy::Atomic<std::uint64_t> releases{};
    ::fixy::Atomic<std::uint64_t> live_bytes{};
    ::fixy::Atomic<bool> is_published{false};
    // The bytes from the flag to the end of the line, named, so the table of
    // lines holds no padding byte (PaddedListFits of foundation/core/Scalar.h).
    // The member is const, so each part of the line stays Synchronized or
    // const, and the element door of the table lends a line to a body.
    const ::fixy::FixedArray<unsigned char, 63 - (bench::kWindows * 8 + 32) % 64> pad_after_is_published{};
};

struct alignas(64) PhaseLine {
    ::fixy::Atomic<Phase> phase{Phase::Wait};
};

struct alignas(64) CountLine {
    ::fixy::Atomic<std::uint64_t> value{};
};

// The atomics of one row.  The main thread owns it, and it outlives each
// worker of the row.
struct RowControl {
    PhaseLine phase{};
    // The threads that built their state, and the threads that stopped.
    CountLine ready{};
    CountLine stopped{};
    ::fixy::FixedArray<ThreadLine, kMaxThreads> lines{};
};

[[nodiscard]] inline Phase read_phase(RowControl const& control) noexcept { return control.phase.phase.load_acquire(); }

[[nodiscard]] inline ThreadLine const& line_of(RowControl const& control CRUCIBLE_LIFETIMEBOUND,
                                               bench::ThreadSlot slot) noexcept {
    return *control.lines.get(slot.raw()).expect("a slot of a row is below kMaxThreads");
}
void line_of(RowControl const&&, bench::ThreadSlot) =
    delete("the reference names a line of the control, and a temporary ends with the full expression");

// One push into a Mailbox that waits while the Mailbox is full, and that
// stops when the row stops.  The result holds the item that no push took.
template <class Item>
[[nodiscard, gnu::always_inline]] inline ::fixy::Option<Item>
push_waiting(RowControl const& control, Mailbox<Item>& mailbox, Item&& item) noexcept {
    ::fixy::Option<Item> rest = mailbox.try_push(std::move(item));
    while (rest.is_some()) {
        if (read_phase(control) == Phase::Stop) return rest;
        CRUCIBLE_SPIN_PAUSE;
        rest = mailbox.try_push(std::move(rest).expect("the test above found an item"));
    }
    return rest;
}

// ── The workloads with a window ────────────────────────────────────────
//
// Each workload W of a row with a window gives:
//   Shared                 the state that the threads of the row share
//   Local                  the state of one thread, on its own stack
//   mint_shared(threads)   the Shared of a row, which the main thread builds
//   start(shared, slot, threads)   the Local of a thread, with its live set
//   role_of(slot)          the role of a thread
//   op(shared, local, control)     one op, or
//   run(shared, local, control, ops)   a count of ops, for a workload that
//                          opens the frames of its Mailboxes one time for
//                          all of them
//   finish(shared, local)  the release of each block of the thread, after
//                          each thread of the row stopped
//   kItemsPerOp            the items of one op of a producer
//   kRow                   its RowKind

// The slots of a thread that replaces random blocks, with its draws.  The
// count of the slots is a power of two.  A replace moves a block into a slot
// and the old block out of it through exchange_masked of a MaskedArray, so no
// body runs while a slot is open.
template <RowAdapter A, std::size_t Slots>
struct SlotState {
    using Block = BlockOf<A, BlockAlignment::natural>;
    static_assert(sizeof(::fixy::Option<Block>) == 2 * sizeof(std::uint64_t),
                  "a slot holds the address and the bytes of a block for each allocator (the shape of an op)");

    // The state of a thread with its draws, its slot and the count of the
    // threads.  fill runs on the built state, so the first fill writes the
    // slots in place.
    template <class Fill>
        requires std::is_nothrow_invocable_v<Fill&, SlotState&>
    SlotState(Draws draws_of_thread, bench::ThreadSlot own_slot, ThreadCount thread_count, Fill&& fill) noexcept
        : draws{draws_of_thread}, slot{own_slot}, threads{thread_count} {
        fill(*this);
    }

    SlotState(SlotState const&) = delete("the slots of a thread do not move");
    SlotState& operator=(SlotState const&) = delete("the slots of a thread do not move");

    ::fixy::MaskedArray<::fixy::Option<Block>> slots =
        ::fixy::mint_masked_array<::fixy::Option<Block>>(bench_alloc(), ::fixy::MaskedCount::constant<Slots>());
    Draws draws;
    TallyOf<A> tally{};
    bench::ThreadSlot slot{0};
    ThreadCount threads{1};
};

// The replace of a random slot: a new block goes into the slot, and
// give_old(draw, block) takes the old block of the slot, when it held one.
// Sizes gives the bytes of the block from the draw.
template <RowAdapter A, class Sizes, std::size_t Slots, class GiveOld>
[[gnu::always_inline]] inline void replace_random_slot(SlotState<A, Slots>& state, GiveOld const& give_old) noexcept {
    using Block = BlockOf<A, BlockAlignment::natural>;
    std::uint32_t const draw = state.draws.next();
    ::fixy::Option<Block> old = state.slots.exchange_masked(
        draw, ::fixy::Option<Block>::some(take_block<A>(state.tally, Sizes::of(draw >> 8))));
    if (old.is_some()) give_old(draw, std::move(old).expect("the test above found a block"));
}

// The replace of a random slot whose old block goes back at once.
template <RowAdapter A, class Sizes, std::size_t Slots>
[[gnu::always_inline]] inline void replace_and_give(SlotState<A, Slots>& state) noexcept {
    replace_random_slot<A, Sizes>(
        state, [&tally = state.tally] [[gnu::always_inline]] (std::uint32_t /*draw*/,
                                                              BlockOf<A, BlockAlignment::natural>&& block) noexcept {
            give_block<A>(tally, std::move(block));
        });
}

// The release of each block of the slots and of the inbox of a thread.  It
// runs after the stop, so its loop is outside each window that a row times.
// The storage of the slots ends with the state.  Complexity: O(Slots).
template <RowAdapter A, std::size_t Slots>
void release_slots(Mailboxes<BlockOf<A, BlockAlignment::natural>>& inboxes, SlotState<A, Slots>& state) noexcept {
    using Block = BlockOf<A, BlockAlignment::natural>;
    for (std::uint64_t position = 0; position < Slots; ++position) {
        ::fixy::Option<Block> held = state.slots.exchange_masked(position, ::fixy::Option<Block>{});
        if (held.is_some()) give_block<A>(state.tally, std::move(held).expect("the test above found a block"));
    }
    with_mailbox_of(inboxes, state.slot, [&state](Mailbox<Block>& own) noexcept {
        for (::fixy::Option<Block> received = own.try_pop(); received.is_some(); received = own.try_pop())
            give_block<A>(state.tally, std::move(received).expect("the loop test found a block"));
    });
}

// larson and rptest: the replace of a random slot with a hand-off.
template <RowAdapter A, RowKind Kind, std::size_t Slots, std::uint32_t HandOff>
struct ReplaceWorkload {
    using Block = BlockOf<A, BlockAlignment::natural>;
    static constexpr RowKind kRow = Kind;
    static constexpr std::uint64_t kItemsPerOp = 1;

    struct Shared {
        Mailboxes<Block> inboxes;
    };
    using Local = SlotState<A, Slots>;

    [[nodiscard]] static Shared mint_shared(ThreadCount threads) noexcept {
        return Shared{.inboxes = mint_mailboxes<Block>(threads)};
    }

    using Sizes = std::conditional_t<Kind == RowKind::rptest, LogUniformBytes, UniformBytes<16, 1008>>;

    [[nodiscard]] static Local start(Shared& shared, bench::ThreadSlot slot, ThreadCount threads) noexcept {
        return Local{Draws{Kind, slot}, slot, threads, [&shared](Local& local) noexcept {
                         for (std::size_t filled = 0; filled < Slots; ++filled)
                             replace_and_give<A, Sizes>(local);
                     }};
    }

    [[nodiscard]] static Role role_of(bench::ThreadSlot /*slot*/) noexcept { return Role::producer; }

    // Each HandOff-th op gives the old block of its slot to the next thread,
    // or back when the Mailbox of that thread is full.  Each op also gives
    // back at most four blocks of the inbox of its thread.  A row of one
    // thread has no hand-off.
    [[gnu::always_inline]] static void op(Shared& shared, Local& local, RowControl const& /*control*/) noexcept {
        replace_random_slot<A, Sizes>(local, [&inboxes = shared.inboxes, &local] [[gnu::always_inline]] (
                                                 std::uint32_t draw, Block&& block) noexcept {
            if (local.threads.raw() == 1 || (draw >> 20) % HandOff != 0) {
                give_block<A>(local.tally, std::move(block));
                return;
            }
            with_mailbox_of(inboxes, next_slot(local.slot, local.threads),
                            [&tally = local.tally, &block] [[gnu::always_inline]] (Mailbox<Block> & next) noexcept {
                                ::fixy::Option<Block> rest = next.try_push(std::move(block));
                                if (rest.is_some())
                                    give_block<A>(tally, std::move(rest).expect("the test above found a block"));
                            });
        });
        with_mailbox_of(shared.inboxes, local.slot,
                        [&tally = local.tally] [[gnu::always_inline]] (Mailbox<Block> & own) noexcept {
                            for (std::uint32_t taken = 0; taken < 4; ++taken) {
                                ::fixy::Option<Block> received = own.try_pop();
                                if (received.is_none()) break;
                                give_block<A>(tally, std::move(received).expect("the test above found a block"));
                            }
                        });
    }

    static void finish(Shared& shared, Local& local) noexcept { release_slots<A, Slots>(shared.inboxes, local); }
};

template <RowAdapter A>
using Larson = ReplaceWorkload<A, RowKind::larson, 1024, 16>;
template <AllocatorAdapter A>
using Rptest = ReplaceWorkload<A, RowKind::rptest, 512, 2>;

// alloc-test: the replace of a random slot of 4096, with no hand-off.
template <RowAdapter A>
struct AllocTest {
    using Block = BlockOf<A, BlockAlignment::natural>;
    static constexpr RowKind kRow = RowKind::alloc_test;
    static constexpr std::uint64_t kItemsPerOp = 1;
    static constexpr std::size_t kSlots = 4096;

    struct Shared {
        Mailboxes<Block> inboxes;
    };
    using Local = SlotState<A, kSlots>;

    [[nodiscard]] static Shared mint_shared(ThreadCount threads) noexcept {
        return Shared{.inboxes = mint_mailboxes<Block>(threads)};
    }

    [[nodiscard]] static Local start(Shared& shared, bench::ThreadSlot slot, ThreadCount threads) noexcept {
        return Local{Draws{kRow, slot}, slot, threads, [&shared](Local& local) noexcept {
                         for (std::size_t filled = 0; filled < kSlots; ++filled)
                             replace_and_give<A, ParetoBytes>(local);
                     }};
    }

    [[nodiscard]] static Role role_of(bench::ThreadSlot /*slot*/) noexcept { return Role::producer; }

    [[gnu::always_inline]] static void op(Shared& /*shared*/, Local& local, RowControl const& /*control*/) noexcept {
        replace_and_give<A, ParetoBytes>(local);
    }

    static void finish(Shared& shared, Local& local) noexcept { release_slots<A, kSlots>(shared.inboxes, local); }
};

// sh6bench: 128 blocks released in the order of a stack, then 128 blocks
// released in the order of a queue.
template <AllocatorAdapter A>
struct Sh6bench {
    using Block = BlockOf<A, BlockAlignment::natural>;
    static constexpr RowKind kRow = RowKind::sh6bench;
    static constexpr std::size_t kBlocks = 128;
    static constexpr std::uint64_t kItemsPerOp = 2 * kBlocks;

    struct Shared {};
    struct Local {
        ::fixy::HeapArray<::fixy::Option<Block>> blocks = ::fixy::mint_heap_array_with<::fixy::Option<Block>>(
            bench_alloc(), ::fixy::HeapCount<::fixy::Option<Block>>::template constant<kBlocks>(),
            [](std::size_t /*position*/) noexcept { return ::fixy::Option<Block>{}; });
        Tally tally{};
    };

    [[nodiscard]] static Shared mint_shared(ThreadCount /*threads*/) noexcept { return Shared{}; }

    [[nodiscard]] static Local start(Shared& /*shared*/, bench::ThreadSlot /*slot*/, ThreadCount /*threads*/) noexcept {
        return Local{};
    }

    [[nodiscard]] static Role role_of(bench::ThreadSlot /*slot*/) noexcept { return Role::producer; }

    // The sizes cycle over 16 to 2048 bytes: 16 times the position plus 16.
    [[gnu::always_inline]] static void fill(Local& local) noexcept {
        local.blocks = ::fixy::with_mut(
            std::move(local.blocks), [&tally = local.tally] [[gnu::always_inline]] (auto run) noexcept {
                std::size_t bytes = 0;
                for (::fixy::Option<Block>& held : run) {
                    bytes += 16;
                    held = ::fixy::Option<Block>::some(take_block<A>(tally, ByteCount{bytes}));
                }
            });
    }

    [[gnu::always_inline]] static void op(Shared& /*shared*/, Local& local, RowControl const& /*control*/) noexcept {
        fill(local);
        local.blocks = ::fixy::with_mut(
            std::move(local.blocks), [&tally = local.tally] [[gnu::always_inline]] (auto run) noexcept {
                for (std::size_t position = run.size(); position > 0; --position) {
                    auto held = run.get_mut(position - 1).expect("a position below the count of the blocks");
                    give_block<A>(tally, std::move(*held).expect("the fill above gave each position a block"));
                }
            });
        fill(local);
        local.blocks = ::fixy::with_mut(
            std::move(local.blocks), [&tally = local.tally] [[gnu::always_inline]] (auto run) noexcept {
                for (::fixy::Option<Block>& held : run)
                    give_block<A>(tally, std::move(held).expect("the fill above gave each position a block"));
            });
    }

    static void finish(Shared& /*shared*/, Local& /*local*/) noexcept {}
};

// cache-scratch: one block of the main thread for each thread, then the
// rewrite of an own block (the rows).
template <AllocatorAdapter A>
struct CacheScratch {
    using Written = WrittenOf<A, BlockAlignment::natural>;
    static constexpr RowKind kRow = RowKind::cache_scratch;
    static constexpr std::uint64_t kItemsPerOp = 1;
    static constexpr ByteCount kBytes{16};

    struct Shared {
        Mailboxes<Written> given;
        Tally main_tally{};
    };
    struct Local {
        Tally tally{};
        Stamp stamp{};
    };

    // The main thread takes the block of each thread one after the other, so
    // an allocator gives them adjacent addresses, and it puts each into the
    // inbox of its thread.
    [[nodiscard]] static Shared mint_shared(ThreadCount threads) noexcept {
        Shared shared{.given = mint_mailboxes<Written>(threads)};
        for (std::uint32_t slot = 0; slot < threads.raw(); ++slot) {
            Written block = take_written<A>(shared.main_tally, kBytes, stamp_of(bench::kMeasuringSlot));
            with_mailbox_of(shared.given, bench::ThreadSlot{slot}, [&block](Mailbox<Written>& inbox) noexcept {
                ::fixy::Option<Written> rest = inbox.try_push(std::move(block));
                if (rest.is_some()) ::fixy::fatal("an empty Mailbox took no block");
            });
        }
        return shared;
    }

    [[nodiscard]] static Local start(Shared& shared, bench::ThreadSlot slot, ThreadCount /*threads*/) noexcept {
        Local local{.stamp = stamp_of(slot)};
        with_mailbox_of(shared.given, slot, [&local](Mailbox<Written>& inbox) noexcept {
            ::fixy::Option<Written> given = inbox.try_pop();
            give_written<A>(local.tally, std::move(given).expect("the main thread gave each thread a block"),
                            stamp_of(bench::kMeasuringSlot));
        });
        return local;
    }

    [[nodiscard]] static Role role_of(bench::ThreadSlot /*slot*/) noexcept { return Role::producer; }

    [[gnu::always_inline]] static void op(Shared& /*shared*/, Local& local, RowControl const& /*control*/) noexcept {
        Written block = take_written<A>(local.tally, kBytes, local.stamp);
        A::rewrite(block, local.stamp);
        give_written<A>(local.tally, std::move(block), local.stamp);
    }

    static void finish(Shared& /*shared*/, Local& /*local*/) noexcept {}
};

// The item of a span-threads row: one page of 4 KiB that the op writes.  One
// op of a span writes many pages, so a row counts pages, and its items in one
// second read as a number for each size.
constexpr std::uint64_t kSpanItemBytes = 4096;

// span-threads of a reference: each thread takes a Written of the bytes at
// the alignment of a huge page, which writes each byte, and releases it (the
// rows).
template <AllocatorAdapter A, std::size_t Mebibytes>
struct SpanThreads {
    using Written = WrittenOf<A, BlockAlignment::huge_page>;
    static constexpr RowKind kRow = RowKind::span_threads;
    static constexpr std::uint64_t kRowBytes = Mebibytes * kMebibyte;
    static constexpr std::uint64_t kItemsPerOp = kRowBytes / kSpanItemBytes;

    struct Shared {};
    struct Local {
        Tally tally{};
        Stamp stamp{};
    };

    [[nodiscard]] static Shared mint_shared(ThreadCount /*threads*/) noexcept { return Shared{}; }

    [[nodiscard]] static Local start(Shared& /*shared*/, bench::ThreadSlot slot, ThreadCount /*threads*/) noexcept {
        return Local{.stamp = stamp_of(slot)};
    }

    [[nodiscard]] static Role role_of(bench::ThreadSlot /*slot*/) noexcept { return Role::producer; }

    [[gnu::always_inline]] static void op(Shared& /*shared*/, Local& local, RowControl const& /*control*/) noexcept {
        give_written<A, BlockAlignment::huge_page>(
            local.tally, take_written<A, BlockAlignment::huge_page>(local.tally, ByteCount{kRowBytes}, local.stamp),
            local.stamp);
    }

    static void finish(Shared& /*shared*/, Local& /*local*/) noexcept {}
};

// xmalloc and pair: the even slot writes blocks and gives each to the odd
// slot after it, which releases it.
template <RowAdapter A, RowKind Kind>
struct ProducerConsumer {
    using Written = WrittenOf<A, BlockAlignment::natural>;
    static constexpr RowKind kRow = Kind;
    static constexpr std::uint64_t kItemsPerOp = 1;

    struct Shared {
        Mailboxes<Written> inboxes;
    };
    struct Local {
        Draws draws;
        TallyOf<A> tally{};
        bench::ThreadSlot slot{0};
    };

    [[nodiscard]] static Shared mint_shared(ThreadCount threads) noexcept {
        return Shared{.inboxes = mint_mailboxes<Written>(threads)};
    }

    [[nodiscard]] static Local start(Shared& /*shared*/, bench::ThreadSlot slot, ThreadCount /*threads*/) noexcept {
        return Local{.draws = Draws{Kind, slot}, .slot = slot};
    }

    [[nodiscard]] static Role role_of(bench::ThreadSlot slot) noexcept {
        return slot.raw() % 2 == 0 ? Role::producer : Role::consumer;
    }

    // The sizes of the blocks: 64 bytes for a pair row, and 16 to 128 bytes
    // for xmalloc.
    using Sizes = std::conditional_t<Kind == RowKind::pair, UniformBytes<64, 64>, UniformBytes<16, 128>>;

    // An op of a producer takes one block, writes it and pushes it.  An op of
    // a consumer releases one run of the Mailbox, or waits one pause for it
    // (the hand-off).
    static void run(Shared& shared, Local& local, RowControl const& control, std::uint64_t ops) noexcept {
        if (role_of(local.slot) == Role::producer) {
            with_mailbox_of(shared.inboxes, bench::ThreadSlot{local.slot.raw() + 1},
                            [&control, &local, ops](Mailbox<Written>& inbox) noexcept {
                                for (std::uint64_t count = 0; count < ops; ++count)
                                    push_block(inbox, local, control);
                            });
            return;
        }
        with_mailbox_of(shared.inboxes, local.slot, [&local, ops](Mailbox<Written>& own) noexcept {
            for (std::uint64_t count = 0; count < ops; ++count)
                release_run(own, local);
        });
    }

    static void finish(Shared& shared, Local& local) noexcept {
        if (role_of(local.slot) == Role::producer) return;
        Stamp const stamp = stamp_of(bench::ThreadSlot{local.slot.raw() - 1});
        with_mailbox_of(shared.inboxes, local.slot, [&local, stamp](Mailbox<Written>& own) noexcept {
            for (::fixy::Option<Written> received = own.try_pop(); received.is_some(); received = own.try_pop())
                give_written<A>(local.tally, std::move(received).expect("the loop test found a block"), stamp);
        });
    }

private:
    // One op of a producer.  A block that no push took before the stop of the
    // row goes back at once.
    [[gnu::always_inline]] static void push_block(Mailbox<Written>& inbox, Local& local,
                                                  RowControl const& control) noexcept {
        Stamp const stamp = stamp_of(local.slot);
        ::fixy::Option<Written> rest =
            push_waiting(control, inbox, take_written<A>(local.tally, Sizes::of(local.draws.next()), stamp));
        if (rest.is_some()) give_written<A>(local.tally, std::move(rest).expect("the test above found a block"), stamp);
    }

    // One op of a consumer.
    [[gnu::always_inline]] static void release_run(Mailbox<Written>& own, Local& local) noexcept {
        if (!own.has_run()) {
            CRUCIBLE_SPIN_PAUSE;
            return;
        }
        Stamp const stamp = stamp_of(bench::ThreadSlot{local.slot.raw() - 1});
        for (std::uint64_t taken = 0; taken < kRunCells; ++taken)
            give_written<A>(local.tally, own.try_pop().expect("the test above found a full run"), stamp);
    }
};

template <RowAdapter A>
using Xmalloc = ProducerConsumer<A, RowKind::xmalloc>;
template <AllocatorAdapter A>
using Pair = ProducerConsumer<A, RowKind::pair>;

// ── The memory of the process ──────────────────────────────────────────

// The resident bytes of the process: the second field of /proc/self/statm,
// a count of pages, or zero when the file does not read (the memory of a
// row).
[[nodiscard]] inline ByteCount read_resident() noexcept {
    ::fixy::FixedText<128> text{};
    if (::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block,
                                    "/proc/self/statm", text)
            .is_err())
        return ByteCount{0};
    ::fixy::TextView const all = text.view();
    ::fixy::TextView const rest = topology::text_suffix(all, ::fixy::find(all, ' ').value_or(all.size()) + 1);
    return ByteCount{bench::detail::leading_number(rest).value_or(0) * kPageBytes};
}

// The resident bytes of a row: at its start, at the end of its window with
// the live bytes of all threads, and after its stop.  The harness keeps the
// samples of the latency report of the row after the stop, in storage of
// the C library, so the reading after the stop holds them, and harness gives
// their bytes.
struct MemoryReading {
    ByteCount start{0};
    ByteCount steady{0};
    ByteCount live{0};
    ByteCount end{0};
    ByteCount harness{0};
};

// The bytes of the samples that a report keeps.
[[nodiscard]] inline ByteCount sample_bytes_of(bench::Report const& report) noexcept {
    return ByteCount{report.samples.size() * sizeof(double)};
}

// A count of bytes as MiB with one decimal, for the text of a row.
struct MebibyteText {
    std::uint64_t whole = 0;
    std::uint64_t tenth = 0;
    bool is_negative = false;
};

[[nodiscard]] inline MebibyteText mebibytes_of(::fixy::Side<bench::side::ReadingAfter, ByteCount> after,
                                               ::fixy::Side<bench::side::ReadingBefore, ByteCount> before) noexcept {
    bool const is_negative = after.value() < before.value();
    std::size_t const grown =
        is_negative ? before.value().raw() - after.value().raw() : after.value().raw() - before.value().raw();
    std::uint64_t const tenths = (grown * 10 + kMebibyte / 2) / kMebibyte;
    return MebibyteText{.whole = tenths / 10, .tenth = tenths % 10, .is_negative = is_negative};
}

// Prints the memory of a row: the growth of the resident bytes at the end of
// the window for its live bytes, and after the stop with no count of the
// samples that the harness keeps.
inline void print_memory(MemoryReading const& memory) noexcept {
    MebibyteText const steady = mebibytes_of(::fixy::side_as<bench::side::ReadingAfter>(memory.steady),
                                             ::fixy::side_as<bench::side::ReadingBefore>(memory.start));
    MebibyteText const live = mebibytes_of(::fixy::side_as<bench::side::ReadingAfter>(memory.live),
                                           ::fixy::side_as<bench::side::ReadingBefore>(ByteCount{0}));
    MebibyteText const end = mebibytes_of(::fixy::side_as<bench::side::ReadingAfter>(memory.end),
                                          ::fixy::side_as<bench::side::ReadingBefore>(
                                              ByteCount{::fixy::strict_add(memory.start.raw(), memory.harness.raw())}));
    std::size_t const live_raw = memory.live.raw();
    std::size_t const growth = memory.steady.raw() > memory.start.raw() ? memory.steady.raw() - memory.start.raw() : 0;
    std::uint64_t const centi_ratio = live_raw == 0 ? 0 : (growth * 100 + live_raw / 2) / live_raw;
    ::fixy::report(::fixy::Sink::Out,
                   "    resident: {} MiB at the start, {}{}.{} MiB at the end of the window for {}.{} MiB live "
                   "({}.{}{} resident bytes for each live byte), {}{}.{} MiB after the stop with no count of the "
                   "samples of the harness\n",
                   memory.start.raw() / kMebibyte, steady.is_negative ? ::fixy::TextView{"-"} : ::fixy::TextView{"+"},
                   steady.whole, steady.tenth, live.whole, live.tenth, centi_ratio / 100, centi_ratio % 100 / 10,
                   centi_ratio % 10, end.is_negative ? ::fixy::TextView{"-"} : ::fixy::TextView{"+"}, end.whole,
                   end.tenth);
}

// ── The results ────────────────────────────────────────────────────────

// The time of one item of a row, for the time ratios of the end of a run
// (the time ratios).
struct Summary {
    AllocatorKind allocator = AllocatorKind::base;
    RowKind row = RowKind::larson;
    ThreadCount threads{1};
    Placement placement = Placement::same_l3;
    std::uint64_t size = 0;
    double item_ns = 0.0;
};

struct RunRecord {
    ::fixy::FixedList<bench::Report, kMaxReports> reports{};
    ::fixy::FixedList<Summary, kMaxReports> summaries{};
};

inline void add_summary(RunRecord& record, Summary const& summary) noexcept {
    static_cast<void>(record.summaries.append(summary).expect("a run has at most kMaxReports rows"));
}

// The result of one row with a window.
struct RowResult {
    ThreadCount threads{1};
    Placement placement = Placement::same_l3;
    // The items of all threads in one second, in hundredths of a million.
    std::uint64_t centi_mops = 0;
    bench::WindowSpread windows{};
    std::size_t paused_windows = 0;
    bench::Pause window_pause{};
    // The steal of the CPUs of the row from its start to its stop (the steal
    // of a row).
    std::uint64_t steal_ms = 0;
    MemoryReading memory{};
    // The CPU that feeds slot 0 in a row with a ring of threads, or none.
    ::fixy::Option<::fixy::CpuIndex> feeder_cpu{};
    Placement feeder_place = Placement::same_l3;
    // One report for each batch of kLatencyBatches (the resolution).
    ::fixy::FixedArray<bench::Report, kLatencyReports> latency{};
};

// The fatal exit of a row whose tallies do not agree (the checks).
[[noreturn]] CRUCIBLE_COLD inline void refuse_tally(RowKind row, AllocatorKind allocator, Tally const& total) noexcept {
    ::fixy::fatal("the {} row of {} took {} blocks and released {}, and {} bytes stay live: a block was lost or "
                  "released two times",
                  name_of(row), name_of(allocator), total.allocations, total.releases, total.live_bytes);
}

inline void check_tally(RowKind row, AllocatorKind allocator, Tally const& total) noexcept {
    if (total.allocations != total.releases) [[unlikely]]
        refuse_tally(row, allocator, total);
    if (total.live_bytes != 0) [[unlikely]]
        refuse_tally(row, allocator, total);
}

inline void add_tally(Tally& total, Tally const& part) noexcept {
    total.allocations += part.allocations;
    total.releases += part.releases;
    total.live_bytes += part.live_bytes;
}

// ── The places of the threads ──────────────────────────────────────────

// The first CPU of the spread outside the L3 group of the CPU of slot 0, or
// none.  Complexity: linear in the slots of the spread.
[[nodiscard]] inline ::fixy::Option<::fixy::CpuIndex> other_l3_cpu_of(bench::Spread const& spread) noexcept {
    CRUCIBLE_LET_ELSE(main_cpu, spread.of_slot(bench::kMeasuringSlot), ::fixy::none);
    ::fixy::AffinityMask const group = bench::read_l3_group(main_cpu);
    if (group.is_empty()) return ::fixy::none;
    for (std::uint32_t slot = 1; slot < spread.count(); ++slot) {
        for (::fixy::CpuIndex const cpu : spread.of_slot(bench::ThreadSlot{slot})) {
            if (!group.holds(cpu)) return ::fixy::some(cpu);
        }
    }
    return ::fixy::none;
}

// The package of a CPU from sysfs, or none.
[[nodiscard]] inline ::fixy::Option<std::uint64_t> package_of(::fixy::Option<::fixy::CpuIndex> cpu) noexcept {
    CRUCIBLE_LET_ELSE(held, std::move(cpu), ::fixy::none);
    ::foundation::os::AbsolutePathText<96> path{"/sys/devices/system/cpu/cpu"};
    bool const is_built = path.append_decimal(std::uint64_t{held.raw()}).is_ok()
                       && path.append(::fixy::TextView{"/topology/physical_package_id"}).is_ok();
    ::fixy::FixedText<32> text{};
    if (!is_built
        || ::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block, path.c_text(),
                                       text)
               .is_err())
        return ::fixy::none;
    return bench::detail::leading_number(text.view());
}

// The first CPU of the spread on another package than the CPU of slot 0, or
// none.  Complexity: linear in the slots of the spread.
[[nodiscard]] inline ::fixy::Option<::fixy::CpuIndex> other_socket_cpu_of(bench::Spread const& spread) noexcept {
    CRUCIBLE_LET_ELSE(main, package_of(spread.of_slot(bench::kMeasuringSlot)), ::fixy::none);
    for (std::uint32_t slot = 1; slot < spread.count(); ++slot) {
        for (::fixy::CpuIndex const cpu : spread.of_slot(bench::ThreadSlot{slot})) {
            bool const is_other_package =
                package_of(::fixy::some(cpu)).is_some_and([main](std::uint64_t package) noexcept {
                    return package != main;
                });
            if (is_other_package) return ::fixy::some(cpu);
        }
    }
    return ::fixy::none;
}

// The place of a CPU as against the CPU of slot 0.  A host that tells no L3
// group and no package gives other_socket.  Complexity: some reads of sysfs.
[[nodiscard]] inline Placement place_beside(::fixy::CpuIndex main_cpu, ::fixy::CpuIndex cpu) noexcept {
    if (bench::read_l3_group(main_cpu).holds(cpu)) return Placement::same_l3;
    ::fixy::Option<std::uint64_t> const main_package = package_of(::fixy::some(main_cpu));
    ::fixy::Option<std::uint64_t> const package = package_of(::fixy::some(cpu));
    if (main_package.is_some() && main_package == package) return Placement::other_l3;
    return Placement::other_socket;
}

// The CPU of the consumer of a pair row at a place, or none.
[[nodiscard]] inline ::fixy::Option<::fixy::CpuIndex> consumer_cpu_of(bench::Spread const& spread,
                                                                      Placement placement) noexcept {
    switch (placement) {
        case Placement::same_l3: {
            if (spread.count() < 2) return ::fixy::none;
            CRUCIBLE_LET_ELSE(main_cpu, spread.of_slot(bench::kMeasuringSlot), ::fixy::none);
            CRUCIBLE_LET_ELSE(next, spread.of_slot(bench::ThreadSlot{1}), ::fixy::none);
            ::fixy::AffinityMask const group = bench::read_l3_group(main_cpu);
            if (!group.is_empty() && !group.holds(next)) return ::fixy::none;
            return ::fixy::some(next);
        }
        case Placement::other_l3:
            return other_l3_cpu_of(spread);
        case Placement::other_socket:
            return other_socket_cpu_of(spread);
        default:
            break;
    }
    ::fixy::unreachable();
}

// The CPU of each slot of a row: slot k of the spread, and the CPU of the
// place for the consumer of a pair row.
struct RowPlaces {
    bench::Spread const& spread;
    ::fixy::Option<::fixy::CpuIndex> consumer{};

    [[nodiscard]] ::fixy::CpuIndex cpu_of(bench::ThreadSlot slot) const noexcept {
        if (slot.raw() == 1) {
            for (::fixy::CpuIndex const placed : consumer)
                return placed;
        }
        return spread.of_slot(slot).expect("a row has at most the slots of the spread");
    }
};

// ── The steal of a row ─────────────────────────────────────────────────

// The bytes of /proc/stat that a reading of the steal takes.  The line of
// each CPU comes before the lines of the interrupts, and the lines of 512
// CPUs take less than 64 KiB.
constexpr std::size_t kStatBytes = 65536;
// The steal column counts in ticks of USER_HZ, which is 100 for each second.
constexpr std::uint64_t kMsPerStealTick = 10;
// The columns of the line of a CPU before its steal column: user, nice,
// system, idle, iowait, irq and softirq.
constexpr std::size_t kColumnsBeforeSteal = 7;

// The steal ticks of the CPU of each slot of a row, or none for a slot whose
// CPU has no line (the steal of a row).
using StealTicks = ::fixy::FixedArray<::fixy::Option<std::uint64_t>, kMaxThreads>;

// The CPU and the steal ticks of one line of /proc/stat.
struct CpuSteal {
    std::uint64_t cpu = 0;
    std::uint64_t ticks = 0;
};

// The CPU and the steal ticks of a line "cpuN user nice ...", or none for
// each other line, such as the line "cpu" of the sum of all CPUs.
[[nodiscard]] inline ::fixy::Option<CpuSteal> cpu_steal_of(::fixy::TextView line) noexcept {
    namespace text = ::crucible::topology::text;
    namespace proc = ::crucible::perf::proc_text;
    ::fixy::TextView const word = text::first_word(line);
    if (word.size() <= 3 || text::head(word, 3) != ::fixy::TextView{"cpu"}) return ::fixy::none;
    ::fixy::Option<std::uint64_t> const cpu = text::leading_u64(text::tail(word, 3));
    if (cpu.is_none()) return ::fixy::none;
    ::fixy::TextView rest = text::tail(line, ::fixy::find(line, ' ').value_or(line.size()));
    for (std::size_t column = 0; column < kColumnsBeforeSteal; ++column)
        static_cast<void>(proc::take_decimal(rest));
    ::fixy::Option<std::uint64_t> const ticks = proc::take_decimal(rest);
    if (ticks.is_none()) return ::fixy::none;
    return ::fixy::some(CpuSteal{.cpu = ::fixy::Option<std::uint64_t>{cpu}.value_or(0),
                                 .ticks = ::fixy::Option<std::uint64_t>{ticks}.value_or(0)});
}

// The steal ticks of the CPU of each slot of the first threads slots of a
// row, or none for each slot when /proc/stat does not read.  Complexity:
// O(the CPUs of the host * threads).
[[nodiscard]] inline StealTicks read_steal(RowPlaces const& places, ThreadCount threads) noexcept {
    namespace text = ::crucible::topology::text;
    StealTicks steal{};
    // The text of /proc/stat lives on the heap, and the read and the scan run
    // in the frame of its Box.
    ::fixy::Box<::fixy::FixedText<kStatBytes>> stat = ::fixy::mint_box<::fixy::FixedText<kStatBytes>>(bench_alloc());
    stat = ::fixy::with_mut(std::move(stat), [&places, threads, &steal](::fixy::FixedText<kStatBytes>& read) noexcept {
        if (::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block, "/proc/stat",
                                        read)
                .is_err())
            return;
        ::fixy::TextView rest = read.view();
        while (rest.size() > 0) {
            ::fixy::Option<CpuSteal> const line = cpu_steal_of(text::take_line(rest));
            if (line.is_none()) continue;
            CpuSteal const found = ::fixy::Option<CpuSteal>{line}.value_or(CpuSteal{});
            for (std::uint32_t slot = 0; slot < threads.raw(); ++slot) {
                ::fixy::CpuIndex const cpu = places.cpu_of(bench::ThreadSlot{slot});
                if (std::uint64_t{cpu.raw()} == found.cpu)
                    steal.set(::fixy::Index<kMaxThreads>::check(slot).expect("a slot of a row is below kMaxThreads"),
                              ::fixy::some(found.ticks));
            }
        }
    });
    return steal;
}

// The steal of all CPUs of a row in milliseconds, from its two readings.  A
// slot with no line in one reading adds no steal.
[[nodiscard]] inline std::uint64_t
steal_ms_between(::fixy::Side<bench::side::ReadingBefore, StealTicks> before,
                 ::fixy::Side<bench::side::ReadingAfter, StealTicks> after) noexcept {
    std::uint64_t ticks = 0;
    for (::fixy::Index<kMaxThreads> const slot : before.value().indices()) {
        ::fixy::Option<std::uint64_t> const first = before.value().at(slot);
        ::fixy::Option<std::uint64_t> const last = after.value().at(slot);
        if (first.is_none() || last.is_none()) continue;
        std::uint64_t const start = ::fixy::Option<std::uint64_t>{first}.value_or(0);
        std::uint64_t const end = ::fixy::Option<std::uint64_t>{last}.value_or(0);
        ticks += end > start ? end - start : 0;
    }
    return ticks * kMsPerStealTick;
}

// True when the steal of a row of threads refuses it (the steal of a row).  The
// window and the tick are those of the pause check of its loop.
[[nodiscard]] constexpr bool is_steal_over_bound(std::uint64_t steal_ms, ThreadCount threads,
                                                 bench::Pause const& pause) noexcept {
    if (pause.tick == bench::Tick::NohzFull) return steal_ms > 0;
    std::uint64_t const time_ms = threads.raw() * (pause.wall_ns / 1000000);
    return steal_ms * bench::kTickLostShareDivisor > time_ms;
}

// ── The engine of a row with a window ──────────────────────────────────

// What the window of the main thread measured: its items, its wall time and
// the time that it lost in each window, and the pause of the whole window.
struct Window {
    ::fixy::FixedArray<std::uint64_t, bench::kWindows> items{};
    ::fixy::FixedArray<std::uint64_t, bench::kWindows> wall_ns{};
    ::fixy::FixedArray<std::uint64_t, bench::kWindows> lost_ns{};
    bench::Pause pause{};
};

// The ops of a worker between two reads of the phase, and of the main
// thread between two reads of the clock: at least one op.
template <class W>
inline constexpr std::uint64_t kWorkerOps = W::kItemsPerOp >= kItemsPerCheck ? 1 : kItemsPerCheck / W::kItemsPerOp;
template <class W>
inline constexpr std::uint64_t kClockOps = W::kItemsPerOp >= kItemsPerClock ? 1 : kItemsPerClock / W::kItemsPerOp;

// The stop of a thread (the phases of a row): it waits for each thread of
// the row to stop, releases each of its blocks, and publishes its tally.
template <class W>
void stop_thread(RowControl& control, typename W::Shared& shared, typename W::Local& local, ThreadCount threads,
                 bench::ThreadSlot slot) noexcept {
    static_cast<void>(control.stopped.value.fetch_add_acq_rel(1));
    while (control.stopped.value.load_acquire() < threads.raw())
        CRUCIBLE_SPIN_PAUSE;
    W::finish(shared, local);
    // Each thread writes only the line of its own slot, and each field of a line is an Atomic.
    control.lines.with_element(
        ::fixy::Index<kMaxThreads>::check(slot.raw()).expect("a slot of a row is below kMaxThreads"),
        [&local](ThreadLine& line) noexcept {
            line.allocations.store_release(local.tally.allocations);
            line.releases.store_release(local.tally.releases);
            line.live_bytes.store_release(local.tally.live_bytes);
        });
}

// The ops of a workload, a count of them in one loop.  Each loop that a row
// times calls this one function: the loop of a worker, the window of the main
// thread and each sample of a latency report.  So each phase of a row runs the
// same code, and no phase of one allocator gets another inlining than a phase
// of another one (the shape of an op).  The attribute noipa keeps the function
// one: with noinline alone, GCC makes a copy of it for each constant count.
template <class W>
[[gnu::noipa]] void run_ops(typename W::Shared& shared, typename W::Local& local, RowControl const& control,
                            std::uint64_t ops) noexcept {
    if constexpr (requires { W::run(shared, local, control, ops); }) {
        W::run(shared, local, control, ops);
    } else {
        for (std::uint64_t count = 0; count < ops; ++count)
            W::op(shared, local, control);
    }
}

// The loop of a worker: the items of each window, which it publishes with
// its live bytes, then the ops of the latency phase until the stop.
template <class W>
void run_worker(RowControl& control, typename W::Shared& shared, bench::ThreadSlot slot, ThreadCount threads) noexcept {
    typename W::Local local = W::start(shared, slot, threads);
    static_cast<void>(control.ready.value.fetch_add_acq_rel(1));
    while (read_phase(control) == Phase::Wait)
        CRUCIBLE_SPIN_PAUSE;
    std::uint64_t const counted = W::role_of(slot) == Role::producer ? kWorkerOps<W> * W::kItemsPerOp : 0;
    ::fixy::FixedArray<std::uint64_t, bench::kWindows> items{};
    for (::fixy::Option<WindowIndex> window = window_of(read_phase(control)); window.is_some();
         window = window_of(read_phase(control))) {
        run_ops<W>(shared, local, control, kWorkerOps<W>);
        for (WindowIndex const index : window)
            items.set(index, items.at(index) + counted);
    }
    std::uint64_t const live_bytes = local.tally.live_bytes;
    // Each worker writes only the line of its own slot, and each field of a line is an Atomic.
    control.lines.with_element(
        ::fixy::Index<kMaxThreads>::check(slot.raw()).expect("a slot of a row is below kMaxThreads"),
        [&items, live_bytes](ThreadLine& line) noexcept {
            for (WindowIndex const index : items.indices()) {
                std::uint64_t const value = items.at(index);
                // The main thread reads this Atomic only after is_published, and no other thread writes it.
                line.window_items.with_element(
                    index, [value](::fixy::Atomic<std::uint64_t>& cell) noexcept { cell.store_release(value); });
            }
            line.window_live_bytes.store_release(live_bytes);
            line.is_published.store_release(true);
        });
    while (read_phase(control) != Phase::Stop)
        run_ops<W>(shared, local, control, kWorkerOps<W>);
    stop_thread<W>(control, shared, local, threads, slot);
}

// The window of the main thread (the phases of a row of
// bench/bench_thread_scaling.cpp): it starts each window, runs the ops for
// its part of kWindowNs, and then starts the latency phase.  ops(count) runs
// count ops.
template <class W, class Ops>
[[nodiscard]] Window run_window_loop(RowControl& control, Ops const& ops, ::fixy::CpuIndex cpu) noexcept {
    bench::CoreHold const hold{cpu};
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    eff::cap::Nondet const nondet = eff::testing::test().nondet;
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(startup);
    auto const now = [&clock, &nondet]() noexcept {
        return clock.read(nondet).expect("a read of the monotonic clock").peek();
    };
    bench::detail::PauseFiles const pause_files = bench::detail::open_pause_files();
    auto const before = bench::detail::read_pause_before(pause_files);
    Window window{};
    bench::WindowClock window_clock = bench::detail::read_window_clock();
    std::uint64_t start = now();
    for (WindowIndex const index : ::fixy::IndexRange<bench::kWindows>{}) {
        control.phase.phase.store_release(phase_of(index));
        std::uint64_t end = start;
        std::uint64_t done = 0;
        while (end - start < kWindowNs / bench::kWindows) {
            ops(kClockOps<W>);
            done += kClockOps<W>;
            end = now();
        }
        bench::WindowClock const window_end = bench::detail::read_window_clock();
        window.items.set(index, done * W::kItemsPerOp);
        window.wall_ns.set(index, end - start);
        window.lost_ns.set(index, bench::detail::lost_between(::fixy::side_as<bench::side::ReadingBefore>(window_clock),
                                                              ::fixy::side_as<bench::side::ReadingAfter>(window_end)));
        window_clock = window_end;
        start = end;
    }
    control.phase.phase.store_release(Phase::Latency);
    auto const after = bench::detail::read_pause_after(pause_files);
    window.pause = bench::detail::pause_between(before, after);
    return window;
}

// The name of a report: the allocator, the row, its size or its threads and
// its place, such as "jemalloc larson [latency of one op, 4 threads]".
[[nodiscard]] inline bench::Run run_of(AllocatorKind allocator, RowKind row, ::fixy::TextView detail) {
    ::fixy::FixedText<96> name{};
    static_cast<void>(::fixy::format(name, "{} {} [{}]", name_of(allocator), name_of(row), detail)
                          .expect("the name of a report fits in 96 characters"));
    return bench::Run{name};
}

// The clock of the core cpu at this moment, in cycles of the core in one ns.
[[nodiscard]] inline double clock_of(::fixy::CpuIndex cpu) {
    bench::CoreHold const hold{cpu};
    return bench::CoreClock::measure_now();
}

// The largest part by which the two clocks of a report can differ.
inline constexpr double kMostClockChange = 0.05;

// The report of measure, whose samples run on the core cpu, with the cycles of
// its mean call from two readings of the clock of that core, before and after
// the samples (the cycles of a report).  A report whose readings differ by more
// than kMostClockChange has no cycles.  Complexity: the measure, and about
// 0.4 ms for each reading.
template <class Measure>
[[nodiscard]] bench::Report measure_beside_clock(::fixy::CpuIndex cpu, Measure const& measure) {
    double const before = clock_of(cpu);
    bench::Report report = measure();
    double const after = clock_of(cpu);
    double const fast = ::fixy::max(before, after);
    double const slow = ::fixy::min(before, after);
    bool const is_steady = slow > 0.0 && fast - slow <= fast * kMostClockChange;
    report.cycles_per_op = is_steady ? report.pct.mean * (before + after) / 2 : 0.0;
    return report;
}

}  // namespace bench_alloc

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[rows-allocators-run]: the rows of the allocators run their workers on std::jthread")
namespace bench_alloc {

// The workers of one row, one std::jthread for each slot from slot 1 on (the
// threads of a row).  The object owns the body of its workers until the join,
// and each worker calls the body through a const reference.  So a caller can
// give a temporary body, and the body lives as long as each worker.  A worker
// pins itself to the CPU of its slot.  The join waits for each worker.
template <class Body>
    requires std::is_nothrow_invocable_v<Body const&, bench::ThreadSlot>
class RawWorkers {
public:
    explicit RawWorkers(Body body) noexcept : body_{std::move(body)} {}

    RawWorkers(RawWorkers const&) = delete("each worker reads the body at the address of this object");
    RawWorkers& operator=(RawWorkers const&) = delete("each worker reads the body at the address of this object");

    void start(RowPlaces const& places, ThreadCount threads) {
        Body const& body = body_;
        for (std::uint32_t slot = 1; slot < threads.raw(); ++slot) {
            ::fixy::CpuIndex const cpu = places.cpu_of(bench::ThreadSlot{slot});
            threads_[slot] = std::jthread{[&body, cpu, slot]() noexcept {
                bench::pin_calling_thread_to(cpu).expect("the pin of a worker to the CPU of its slot");
                body(bench::ThreadSlot{slot});
            }};
        }
    }

    void join() noexcept {
        for (std::jthread& thread : threads_) {
            if (thread.joinable()) thread.join();
        }
    }

private:
    Body body_;
    // The last member, so its end joins each worker before the body ends.
    std::array<std::jthread, kMaxThreads> threads_{};
};

}  // namespace bench_alloc
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace bench_alloc {

// One row of a workload with a window on the first threads.count slots
// (the phases of a row), on the control of the row.  Each worker joins
// before the return.
template <RowAdapter A, class W>
[[nodiscard]] RowResult run_window_row_on(RowControl& control, RowPlaces const& places, ThreadCount threads,
                                          Placement placement) {
    StealTicks const steal_before = read_steal(places, threads);
    MemoryReading memory{.start = read_resident()};
    typename W::Shared shared = W::mint_shared(threads);
    RawWorkers workers{[&control, &shared, threads](bench::ThreadSlot slot) noexcept {
        run_worker<W>(control, shared, slot, threads);
    }};
    workers.start(places, threads);
    ::fixy::CpuIndex const main_cpu = places.cpu_of(bench::kMeasuringSlot);
    typename W::Local local = [&] {
        bench::CoreHold const hold{main_cpu};
        return W::start(shared, bench::kMeasuringSlot, threads);
    }();
    while (control.ready.value.load_acquire() + 1 < threads.raw())
        CRUCIBLE_SPIN_PAUSE;

    auto const ops = [&shared, &local, &control] [[gnu::always_inline]] (std::uint64_t count) noexcept {
        run_ops<W>(shared, local, control, count);
    };
    Window const window = run_window_loop<W>(control, ops, main_cpu);
    ::fixy::FixedArray<std::uint64_t, bench::kWindows> items = window.items;
    std::uint64_t live_bytes = local.tally.live_bytes;
    for (std::uint32_t slot = 1; slot < threads.raw(); ++slot) {
        ThreadLine const& line = line_of(control, bench::ThreadSlot{slot});
        while (!line.is_published.load_acquire())
            ops(1);
        for (WindowIndex const index : items.indices()) {
            items.set(index, items.at(index) + line.window_items.at(index).load_acquire());
        }
        live_bytes += line.window_live_bytes.load_acquire();
    }
    memory.steady = read_resident();
    memory.live = ByteCount{live_bytes};

    std::uint64_t all_items = 0;
    std::uint64_t all_wall_ns = 0;
    ::fixy::FixedArray<double, bench::kWindows> window_mops{};
    for (WindowIndex const index : items.indices()) {
        std::uint64_t const wall_ns = window.wall_ns.at(index);
        all_items += items.at(index);
        all_wall_ns += wall_ns;
        double const mops =
            wall_ns == 0 ? 0.0 : static_cast<double>(items.at(index)) * 1000.0 / static_cast<double>(wall_ns);
        window_mops.set(index, mops);
    }
    RowResult result{.threads = threads,
                     .placement = placement,
                     .centi_mops = all_wall_ns == 0 ? 0 : all_items * 100000 / all_wall_ns,
                     .windows = bench::spread_of_windows(window_mops.view()),
                     .paused_windows = bench::detail::paused_windows_of(window.lost_ns.view(), window.pause.basis),
                     .window_pause = window.pause};
    if constexpr (W::kRow == RowKind::larson || W::kRow == RowKind::rptest) {
        if (threads.raw() > 1) {
            ::fixy::CpuIndex const feeder = places.cpu_of(bench::ThreadSlot{threads.raw() - 1});
            result.feeder_cpu = ::fixy::some(feeder);
            result.feeder_place = place_beside(main_cpu, feeder);
        }
    }
    for (::fixy::Index<kLatencyReports> const report : kLatencyBatches.indices()) {
        std::size_t const batch = kLatencyBatches.at(report);
        ::fixy::FixedText<24> batch_text{};
        if (batch == 1) {
            static_cast<void>(
                ::fixy::format(batch_text, "latency of one op").expect("the ops of a report fit in 24 characters"));
        } else {
            static_cast<void>(
                ::fixy::format(batch_text, "mean of {} ops", batch).expect("the ops of a report fit in 24 characters"));
        }
        ::fixy::FixedText<64> detail{};
        static_cast<void>(::fixy::format(detail, "{}, {} threads{}{}", batch_text.view(), threads.raw(),
                                         W::kRow == RowKind::pair ? ::fixy::TextView{", "} : ::fixy::TextView{},
                                         W::kRow == RowKind::pair ? name_of(placement) : ::fixy::TextView{})
                              .expect("the detail of a report fits in 64 characters"));
        bench::Report measured = measure_beside_clock(main_cpu, [&] {
            return run_of(A::kind, W::kRow, detail.view())
                .core(main_cpu)
                .batch(1)
                .samples(kLatencySamples)
                .warmup(kLatencyWarmup)
                .max_wall_ms(kLatencyMs)
                .measure([&ops, batch] { ops(batch); });
        });
        result.latency.set(report, bench::per_operation(std::move(measured), ::fixy::ElementCount{batch}));
    }
    control.phase.phase.store_release(Phase::Stop);
    {
        bench::CoreHold const hold{main_cpu};
        stop_thread<W>(control, shared, local, threads, bench::kMeasuringSlot);
    }
    workers.join();
    result.steal_ms = steal_ms_between(::fixy::side_as<bench::side::ReadingBefore>(steal_before),
                                       ::fixy::side_as<bench::side::ReadingAfter>(read_steal(places, threads)));

    Tally total{};
    for (std::uint32_t slot = 0; slot < threads.raw(); ++slot) {
        ThreadLine const& line = line_of(control, bench::ThreadSlot{slot});
        add_tally(total, Tally{.allocations = line.allocations.load_acquire(),
                               .releases = line.releases.load_acquire(),
                               .live_bytes = line.live_bytes.load_acquire()});
    }
    if constexpr (W::kRow == RowKind::cache_scratch) add_tally(total, shared.main_tally);
    check_tally(W::kRow, A::kind, total);
    // The Mailboxes of the row end before the last reading of the memory.
    { [[maybe_unused]] typename W::Shared const ended{std::move(shared)}; }
    memory.end = read_resident();
    std::size_t harness = 0;
    for (bench::Report const& report : result.latency)
        harness += sample_bytes_of(report).raw();
    memory.harness = ByteCount{harness};
    result.memory = memory;
    return result;
}

// One row of a workload with a window on the first threads.count slots.  The
// control of the row lives on the heap, and the row runs in the frame of its
// Box.  The result owns its reports, so it is no result of a frame: the body
// moves it into result.
template <RowAdapter A, class W>
[[nodiscard]] RowResult run_window_row(RowPlaces const& places, ThreadCount threads, Placement placement) {
    ::fixy::Box<RowControl> boxed = ::fixy::mint_box<RowControl>(bench_alloc());
    RowResult result{};
    boxed = ::fixy::with_mut(std::move(boxed), [&places, threads, placement, &result](RowControl& control) noexcept {
        result = run_window_row_on<A, W>(control, places, threads, placement);
    });
    return result;
}

// The efficiency base of a workload: the producers and the throughput of its
// first row.
struct EfficiencyBase {
    std::uint64_t producers = 1;
    std::uint64_t centi_mops = 0;
};

template <class W>
[[nodiscard]] std::uint64_t producers_of(ThreadCount threads) noexcept {
    if constexpr (W::kRow == RowKind::xmalloc || W::kRow == RowKind::pair) {
        return threads.raw() / 2;
    } else {
        return threads.raw();
    }
}

// Prints one row: its threads, its throughput, its efficiency, the median
// and the spread of its windows, its pause, its memory and its latency.
template <class W>
void print_row(RowResult const& row, EfficiencyBase const& base) noexcept {
    std::uint64_t const ideal = base.centi_mops * producers_of<W>(row.threads) / base.producers;
    std::uint64_t const efficiency = ideal == 0 ? 0 : row.centi_mops * 100 / ideal;
    auto const median = static_cast<std::uint64_t>(row.windows.median * 100.0 + 0.5);
    auto const spread = static_cast<std::uint64_t>(row.windows.spread * 1000.0 + 0.5);
    std::uint64_t const lost_ppm = row.window_pause.lost_share_ppm();
    bool const is_paused = row.window_pause.is_over_bound() || row.paused_windows > 0
                        || is_steal_over_bound(row.steal_ms, row.threads, row.window_pause);
    ::fixy::report(::fixy::Sink::Out, "  {} threads{}{}: {}.{}{} Mitems/s, efficiency {}.{}{}", row.threads.raw(),
                   W::kRow == RowKind::pair ? ::fixy::TextView{", consumer in the "} : ::fixy::TextView{},
                   W::kRow == RowKind::pair ? name_of(row.placement) : ::fixy::TextView{}, row.centi_mops / 100,
                   row.centi_mops % 100 / 10, row.centi_mops % 10, efficiency / 100, efficiency % 100 / 10,
                   efficiency % 10);
    ::fixy::report(::fixy::Sink::Out, ", {} windows: median {}.{}{} Mitems/s, spread {}.{}%", row.windows.windows,
                   median / 100, median % 100 / 10, median % 10, spread / 10, spread % 10);
    ::fixy::report(::fixy::Sink::Out,
                   ", window pause {} us, lost {}.{}{} % of the window, {} paused windows, steal {} ms{}\n",
                   row.window_pause.own_ns() / 1000, lost_ppm / 10000, lost_ppm % 10000 / 1000, lost_ppm % 1000 / 100,
                   row.paused_windows, row.steal_ms, is_paused ? ::fixy::TextView{"  NOT VALID"} : ::fixy::TextView{});
    print_memory(row.memory);
    for (::fixy::CpuIndex const feeder : row.feeder_cpu) {
        ::fixy::report(::fixy::Sink::Out,
                       "    the reports measure slot 0, whose inbox gets its blocks from cpu{}, {}\n", feeder.raw(),
                       name_of(row.feeder_place));
    }
    for (bench::Report const& report : row.latency)
        report.print_text();
}

// The counts of threads of a workload: an xmalloc row has pairs, so it takes
// the even counts, and a pair row has two threads.
template <class W>
[[nodiscard]] bool is_count_of(ThreadCount threads) noexcept {
    if constexpr (W::kRow == RowKind::xmalloc) {
        return threads.raw() >= 2 && threads.raw() % 2 == 0;
    } else if constexpr (W::kRow == RowKind::pair) {
        return threads.raw() == 2;
    } else {
        return true;
    }
}

// The bytes of each op of a workload of one size, such as a span row, or
// zero for a workload of many sizes.
template <class W>
[[nodiscard]] constexpr std::uint64_t row_bytes_of() noexcept {
    if constexpr (requires { W::kRowBytes; }) {
        return W::kRowBytes;
    } else {
        return 0;
    }
}

// The rows of one workload with a window: one row for each count, or the
// three places of a pair row.  Then the line of each row.
template <RowAdapter A, class W>
void run_workload_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, RunRecord& record) {
    if constexpr (row_bytes_of<W>() != 0) {
        ::fixy::report(::fixy::Sink::Out, "\n=== {} {} of {} MiB ===\n", name_of(A::kind), name_of(W::kRow),
                       row_bytes_of<W>() / kMebibyte);
    } else {
        ::fixy::report(::fixy::Sink::Out, "\n=== {} {} ===\n", name_of(A::kind), name_of(W::kRow));
    }
    ::fixy::FixedList<RowResult, kMaxRows> rows{};
    if constexpr (W::kRow == RowKind::pair) {
        ::fixy::FixedArray<Placement, 3> const placements{Placement::same_l3, Placement::other_l3,
                                                          Placement::other_socket};
        for (Placement const placement : placements) {
            ::fixy::Option<::fixy::CpuIndex> const consumer = consumer_cpu_of(spread, placement);
            if (consumer.is_none()) {
                ::fixy::report(::fixy::Sink::Out, "  no CPU of the spread is in the place {}, so that row is absent\n",
                               name_of(placement));
                continue;
            }
            RowPlaces const places{.spread = spread, .consumer = consumer};
            static_cast<void>(rows.append(run_window_row<A, W>(places, ThreadCount{2}, placement))
                                  .expect("a workload has at most kMaxRows rows"));
        }
    } else {
        for (ThreadCount const threads : counts) {
            if (!is_count_of<W>(threads)) continue;
            RowPlaces const places{.spread = spread};
            static_cast<void>(rows.append(run_window_row<A, W>(places, threads, Placement::same_l3))
                                  .expect("a workload has at most kMaxRows rows"));
        }
    }
    if (rows.size() == 0) return;
    RowResult const& first = *rows.get(0).expect("the test above found a row");
    EfficiencyBase const base{.producers = producers_of<W>(first.threads), .centi_mops = first.centi_mops};
    std::move(rows).drain([&base, &record](RowResult&& row) noexcept {
        print_row<W>(row, base);
        double const item_ns = row.windows.median > 0.0 ? 1000.0 / row.windows.median : 0.0;
        add_summary(record, Summary{.allocator = A::kind,
                                    .row = W::kRow,
                                    .threads = row.threads,
                                    .placement = row.placement,
                                    .size = row_bytes_of<W>(),
                                    .item_ns = item_ns});
        for (auto const index : row.latency.indices())
            bench::add_report(record.reports, row.latency.exchange(index, bench::Report{}));
    });
}

// ── The rounds ─────────────────────────────────────────────────────────

// mstress and mleak: rounds of threads that start, replace blocks, and end
// (the rounds).  A thread of an mstress round gives its live blocks to bank
// round % 2 at its own slot, and releases the blocks of bank (round + 1) % 2
// at the slot (slot + round) % threads, so no two threads of a round touch
// one array.  Each array of a slot of a bank is owned by one thread of a
// round, and the join of the round orders it before the next round.
template <AllocatorAdapter A, RowKind Kind>
struct RoundWorkload {
    using Block = BlockOf<A, BlockAlignment::natural>;
    static constexpr std::size_t kSlots = 1024;
    static constexpr std::uint32_t kReplaces = 50000;
    using Blocks = ::fixy::MaskedArray<::fixy::Option<Block>>;

    // The array of kSlots empty slots.
    [[nodiscard]] static Blocks make_blocks() noexcept {
        return ::fixy::mint_masked_array<::fixy::Option<Block>>(bench_alloc(), ::fixy::MaskedCount::constant<kSlots>());
    }

    // The blocks of one slot of one bank (the rounds).  In one round, the
    // thread of a slot takes the blocks of one cell of one bank and gives its
    // own blocks to its cell of the other bank, so no two threads of a round
    // name one cell, and the join of the round orders each write before the
    // next round.  A thread claims a cell at that step of its round, with one
    // atomic exchange of the mark of the cell, and the end of the claim gives
    // the mark back with a release store.  A second claim of a held cell ends
    // the process.  Only the holder of a claim writes the blocks, so the
    // class states synchronized{} (foundation/Transfer.h).
    class[[= ::foundation::transfer::synchronized{}]] BankCell {
    public:
        // The claim of a cell: the proof of its one writer, from the claim
        // door to the end of the claim.
        class[[= ::foundation::linear::authority{}]] Claim final {
            Claim(BankCell& cell, ::foundation::BindingKey<BankCell> key) noexcept : cell_{cell, key} {}
            friend class BankCell;

            ::foundation::ChannelBinding<BankCell> cell_;

        public:
            Claim(Claim const&) = delete("a claim of a cell of a bank is the one writer of the cell");
            Claim& operator=(Claim const&) = delete("a claim of a cell of a bank is the one writer of the cell");
            Claim(Claim&&) = delete("a claim of a cell of a bank lives in the step of its round");
            Claim& operator=(Claim&&) = delete("a claim of a cell of a bank lives in the step of its round");
            ~Claim() { cell_->is_claimed_.store_release(false); }
        };

        BankCell() noexcept = default;

        BankCell(BankCell const&) = delete("a cell of a bank stays in its bank");
        BankCell& operator=(BankCell const&) = delete("a cell of a bank stays in its bank");

        // The claim door of the cell: one exchange of the mark takes the
        // cell, and the writes of the blocks happen only on the thread of the
        // claim, through with_blocks, until the claim ends.
        [[nodiscard]] Claim claim() noexcept {
            if (is_claimed_.exchange_acq_rel(true)) [[unlikely]] {
                ::fixy::fatal("two threads of a round claimed one cell of a bank");
            }
            return Claim{*this, ::foundation::BindingKey<BankCell>{}};
        }

        // Gives the blocks of the cell to body, in place, for the holder of a
        // claim.
        template <class Body>
        auto with_blocks(Claim& /*claim*/, Body&& body) noexcept {
            return blocks_.with(static_cast<Body&&>(body));
        }

    private:
        ::fixy::Atomic<bool> is_claimed_{false};
        // The claim hands the blocks from the thread of one round to the
        // thread of the next.
        Handed<Blocks> blocks_{make_blocks()};
    };

    struct Shared {
        // The two banks of the live blocks that one round gives to the next.
        ::fixy::HeapArray<BankCell> banks;
        ::fixy::FixedArray<Tally, kMaxThreads> tallies{};
        std::uint64_t round = 0;
        ThreadCount threads{1};
    };

    [[nodiscard]] static ::fixy::Box<Shared> mint_shared(ThreadCount threads) noexcept {
        ::fixy::Box<Shared> shared = ::fixy::mint_box<Shared>(bench_alloc());
        return ::fixy::with_mut(std::move(shared), [threads](Shared& held) noexcept {
            held.banks = ::fixy::mint_heap_array_with<BankCell>(
                bench_alloc(),
                ::fixy::HeapCount<BankCell>::expect_fits(2 * std::size_t{threads.raw()},
                                                         "the count of the test fits a layout"),
                [](std::size_t /*position*/) noexcept { return BankCell{}; });
            held.threads = threads;
        });
    }

    // The release of each block of blocks.
    static void give_each(Blocks& blocks, Tally& tally) noexcept {
        blocks = ::fixy::with_mut(std::move(blocks), [&tally](auto run) noexcept {
            for (::fixy::Option<Block>& held : run) {
                if (held.is_some()) give_block<A>(tally, std::move(held).expect("the test above found a block"));
            }
        });
    }

    // Gives the array of slot in bank to body, in place, through the element
    // door of the banks and a claim of the cell.  The threads of one round
    // call the door on the one array of the banks at the same time, and the
    // door writes no state of that array.  Each thread of a round names other
    // cells (the rounds), so no two claims of a round meet, and the join of
    // the round orders its writes before the next round.
    template <class Body>
    static void with_bank_of(Shared& shared, ::fixy::Index<2> bank, bench::ThreadSlot slot, Body&& body) noexcept {
        shared.banks.with_element(
            bank.raw() * shared.threads.raw() + slot.raw(),
            [&body](BankCell& cell) noexcept {
                typename BankCell::Claim claim = cell.claim();
                cell.with_blocks(claim, static_cast<Body&&>(body));
            },
            [] noexcept { ::fixy::fatal("a bank holds each slot"); });
    }

    // The body of the thread of a slot in a round.  Each thread of a round
    // writes only the tally of its own slot.
    static void run_round_body(Shared& shared, bench::ThreadSlot slot) noexcept {
        auto const own = ::fixy::Index<kMaxThreads>::check(slot.raw()).expect("a slot of a round is below kMaxThreads");
        Tally tally = shared.tallies.at(own);
        run_round_with(shared, slot, tally);
        shared.tallies.set(own, tally);
    }

    // The ops of the thread of a slot in a round, with the tally of the slot.
    static void run_round_with(Shared& shared, bench::ThreadSlot slot, Tally& tally) noexcept {
        Draws draws{Kind, bench::ThreadSlot{static_cast<std::uint32_t>(slot.raw() + shared.round * kMaxThreads)}};
        Blocks live = make_blocks();
        if constexpr (Kind == RowKind::mstress) {
            std::uint32_t const from = static_cast<std::uint32_t>((slot.raw() + shared.round) % shared.threads.raw());
            const ::fixy::Index<2> taken_bank =
                ::fixy::Index<2>::check((shared.round + 1) % 2).expect("a round modulo two is below two");
            with_bank_of(shared, taken_bank, bench::ThreadSlot{from},
                         [&tally](Blocks& taken) noexcept { give_each(taken, tally); });
        }
        for (std::uint32_t replace = 0; replace < kReplaces; ++replace) {
            std::uint32_t const draw = draws.next();
            ::fixy::Option<Block> old = live.exchange_masked(
                draw, ::fixy::Option<Block>::some(take_block<A>(tally, UniformBytes<16, 1008>::of(draw >> 8))));
            if (old.is_some()) give_block<A>(tally, std::move(old).expect("the test above found a block"));
        }
        if constexpr (Kind == RowKind::mstress) {
            const ::fixy::Index<2> given_bank =
                ::fixy::Index<2>::check(shared.round % 2).expect("a round modulo two is below two");
            with_bank_of(shared, given_bank, slot, [&live](Blocks& given) noexcept { given = std::move(live); });
        } else {
            give_each(live, tally);
        }
    }

    // The release of each block of the two banks.
    static void finish(Shared& shared) noexcept {
        auto const first = ::fixy::Index<kMaxThreads>::check(0).expect("a round has slot 0");
        Tally tally = shared.tallies.at(first);
        shared.banks = ::fixy::with_mut(std::move(shared.banks), [&tally](auto banks) noexcept {
            for (BankCell& cell : banks) {
                typename BankCell::Claim claim = cell.claim();
                cell.with_blocks(claim, [&tally](Blocks& blocks) noexcept { give_each(blocks, tally); });
            }
        });
        shared.tallies.set(first, tally);
    }
};

}  // namespace bench_alloc

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[round-mstress-mleak]: each round of mstress and mleak starts and joins its workers on std::jthread")
namespace bench_alloc {

// One round: a std::jthread for each slot from slot 1 on, pinned to the CPU
// of its slot, and the body of slot 0 on the main thread.
template <class Round>
void run_one_round(typename Round::Shared& shared, bench::Spread const& spread) noexcept {
    std::array<std::jthread, kMaxThreads> threads{};
    for (std::uint32_t slot = 1; slot < shared.threads.raw(); ++slot) {
        ::fixy::CpuIndex const cpu = spread.of_slot(bench::ThreadSlot{slot}).expect("a round has at most the slots");
        threads[slot] = std::jthread{[&shared, cpu, slot]() noexcept {
            bench::pin_calling_thread_to(cpu).expect("the pin of a worker to the CPU of its slot");
            Round::run_round_body(shared, bench::ThreadSlot{slot});
        }};
    }
    Round::run_round_body(shared, bench::kMeasuringSlot);
    for (std::jthread& thread : threads) {
        if (thread.joinable()) thread.join();
    }
    ++shared.round;
}

}  // namespace bench_alloc
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace bench_alloc {

// The sum of the tallies of the first threads slots of the shared state of a
// round, read in a frame of its Box.  Complexity: linear in threads.
template <class Shared>
[[nodiscard]] Tally sum_tallies(::fixy::Box<Shared> const& shared, ThreadCount threads) noexcept {
    return ::foundation::core::with_view(shared, [threads](Shared const& held) noexcept {
        Tally sum{};
        for (std::uint32_t slot = 0; slot < threads.raw(); ++slot)
            add_tally(sum, *held.tallies.get(slot).expect("a slot of a round is below kMaxThreads"));
        return sum;
    });
}

// The rows of a round workload: one row for each count.  The latency report
// times one round.
template <AllocatorAdapter A, RowKind Kind>
void run_round_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, RunRecord& record) {
    using Round = RoundWorkload<A, Kind>;
    ::fixy::report(::fixy::Sink::Out, "\n=== {} {} ===\n", name_of(A::kind), name_of(Kind));
    ::fixy::CpuIndex const main_cpu =
        spread.of_slot(bench::kMeasuringSlot).expect("a run has the slot of the main thread");
    RowPlaces const places{.spread = spread};
    for (ThreadCount const threads : counts) {
        StealTicks const steal_before = read_steal(places, threads);
        MemoryReading memory{.start = read_resident()};
        // The shared state of the rounds lives on the heap, and each step
        // reads or writes it in a frame of its Box.  A report owns its
        // samples, so it is no result of a frame: the body moves it into
        // report.
        ::fixy::Box<typename Round::Shared> shared = Round::mint_shared(threads);
        ::fixy::FixedText<64> detail{};
        static_cast<void>(::fixy::format(detail, "one round of {} threads", threads.raw())
                              .expect("the detail of a report fits in 64 characters"));
        bench::Report report{};
        auto const measure_rounds = [&report, &detail, &spread, main_cpu](typename Round::Shared& held) noexcept {
            report = measure_beside_clock(main_cpu, [&] {
                return run_of(A::kind, Kind, detail.view())
                    .core(main_cpu)
                    .batch(1)
                    .samples(kRoundSamples)
                    .warmup(1)
                    .max_wall_ms(kRoundMs)
                    .measure([&held, &spread] { run_one_round<Round>(held, spread); });
            });
        };
        shared = ::fixy::with_mut(std::move(shared), measure_rounds);
        memory.steady = read_resident();
        Tally const live = sum_tallies(shared, threads);
        memory.live = ByteCount{live.live_bytes};
        shared =
            ::fixy::with_mut(std::move(shared), [](typename Round::Shared& held) noexcept { Round::finish(held); });
        Tally const total = sum_tallies(shared, threads);
        check_tally(Kind, A::kind, total);
        { ::fixy::Box<typename Round::Shared> const ended{std::move(shared)}; }
        memory.end = read_resident();
        memory.harness = sample_bytes_of(report);
        std::uint64_t const items = std::uint64_t{threads.raw()} * Round::kReplaces;
        double const item_ns = report.pct.p50 / static_cast<double>(items);
        auto const centi_ns = static_cast<std::uint64_t>(item_ns * 100.0 + 0.5);
        std::uint64_t const steal_ms =
            steal_ms_between(::fixy::side_as<bench::side::ReadingBefore>(steal_before),
                             ::fixy::side_as<bench::side::ReadingAfter>(read_steal(places, threads)));
        ::fixy::report(::fixy::Sink::Out,
                       "  {} threads: {}.{}{} ns for each replace at the p50 of a round, steal {} ms{}\n",
                       threads.raw(), centi_ns / 100, centi_ns % 100 / 10, centi_ns % 10, steal_ms,
                       is_steal_over_bound(steal_ms, threads, report.pause) ? ::fixy::TextView{"  NOT VALID"}
                                                                            : ::fixy::TextView{});
        print_memory(memory);
        report.print_text();
        add_summary(record, Summary{.allocator = A::kind, .row = Kind, .threads = threads, .item_ns = item_ns});
        bench::add_report(record.reports, std::move(report));
    }
}

// ── The rows of one thread ─────────────────────────────────────────────

// The bytes of the slot of the size class at the position position of the
// classes of the base, from 0 (the size classes of foundation/alloc/Layout.h):
// 16 to 128 bytes in steps of 16, then four classes for each doubling to
// 2 MiB.
[[nodiscard]] consteval std::size_t class_bytes(std::size_t position) noexcept {
    return ::fixy::slot_bytes(
               ::fixy::SizeClass::of_key(::fixy::SizeClassKey::check(position).expect("a position lies below 64")))
        .raw();
}

constexpr std::size_t kSizeClasses = ::fixy::kSizeClassCount;

// The run of the row of one size class on the CPU cpu.  One take and release
// of a small block is shorter than the resolution of the clock, so the
// harness picks a batch of calls for each sample, and each percentile is over
// the means of the batches.
[[nodiscard]] inline bench::Run class_run_of(AllocatorKind allocator, ByteCount bytes, ::fixy::CpuIndex cpu) {
    ::fixy::FixedText<64> detail{};
    static_cast<void>(::fixy::format(detail, "take and release {} bytes", bytes.raw())
                          .expect("the detail of a report fits in 64 characters"));
    bench::Run run = run_of(allocator, RowKind::size_class, detail.view());
    // The builder gives the same run back, and the measure is the call of the row.
    static_cast<void>(run.core(cpu).samples(kLatencySamples).warmup(kLatencyWarmup).max_wall_ms(kLatencyMs / 4));
    return run;
}

// Prints the report of the row of one size class and keeps it in the record.
// Gives the bytes of the samples of the report.
[[nodiscard]] inline ByteCount keep_class_report(AllocatorKind allocator, ByteCount bytes, bench::Report&& report,
                                                 RunRecord& record) {
    report.print_text();
    add_summary(
        record,
        Summary{.allocator = allocator, .row = RowKind::size_class, .size = bytes.raw(), .item_ns = report.pct.p50});
    ByteCount const samples = sample_bytes_of(report);
    bench::add_report(record.reports, std::move(report));
    return samples;
}

// The row of one size class of an adapter with a Constant: one thread takes
// and releases a Constant of the size Size.
template <ConstantAdapter A, std::size_t Size>
[[nodiscard]] ByteCount run_class_row(::fixy::CpuIndex cpu, RunRecord& record) {
    bench::Report report = measure_beside_clock(cpu, [cpu] {
        return class_run_of(A::kind, ByteCount{Size}, cpu).measure([] {
            A::template release_constant<Size>(A::template allocate_constant<Size>());
        });
    });
    return keep_class_report(A::kind, ByteCount{Size}, std::move(report), record);
}

// The row of one size class of an adapter with no Constant: one thread takes
// and releases a Block of bytes bytes.  The rows of each size share this one
// body of the harness.
template <AllocatorAdapter A>
[[nodiscard]] ByteCount run_class_row(::fixy::CpuIndex cpu, RunRecord& record, ByteCount bytes) {
    bench::Report report = measure_beside_clock(cpu, [bytes, cpu] {
        return class_run_of(A::kind, bytes, cpu).measure([bytes] {
            A::template release<BlockAlignment::natural>(A::template allocate<BlockAlignment::natural>(bytes));
        });
    });
    return keep_class_report(A::kind, bytes, std::move(report), record);
}

template <AllocatorAdapter A, std::size_t... Classes>
void run_class_rows(::fixy::CpuIndex cpu, RunRecord& record, std::index_sequence<Classes...> /*classes*/) {
    ::fixy::report(::fixy::Sink::Out, "\n=== {} class: a block of each size class on one thread ===\n",
                   name_of(A::kind));
    MemoryReading memory{.start = read_resident()};
    std::size_t harness = 0;
    if constexpr (ConstantAdapter<A>) {
        ((harness += run_class_row<A, class_bytes(Classes)>(cpu, record).raw()), ...);
    } else {
        ((harness += run_class_row<A>(cpu, record, ByteCount{class_bytes(Classes)}).raw()), ...);
    }
    memory.steady = read_resident();
    memory.end = memory.steady;
    memory.harness = ByteCount{harness};
    print_memory(memory);
}

// The span rows: one thread takes a Written of each size at the alignment of
// a huge page, which writes each byte, and releases it.
template <AllocatorAdapter A>
void run_span_rows(::fixy::CpuIndex cpu, RunRecord& record) {
    ::fixy::report(::fixy::Sink::Out, "\n=== {} span: take, write and release a span on one thread ===\n",
                   name_of(A::kind));
    ::fixy::FixedArray<std::size_t, 4> const spans{2, 8, 64, 256};
    for (std::size_t const mebibytes : spans) {
        MemoryReading memory{.start = read_resident()};
        ByteCount const bytes{mebibytes * kMebibyte};
        Stamp const stamp = stamp_of(bench::kMeasuringSlot);
        Tally tally{};
        ::fixy::FixedText<64> detail{};
        static_cast<void>(::fixy::format(detail, "take, write and release {} MiB", mebibytes)
                              .expect("the detail of a report fits in 64 characters"));
        bench::Report report = measure_beside_clock(cpu, [&] {
            return run_of(A::kind, RowKind::span, detail.view())
                .core(cpu)
                .batch(1)
                .samples(kRoundSamples)
                .warmup(1)
                .max_wall_ms(kRoundMs)
                .measure([&tally, bytes, stamp] {
                    give_written<A, BlockAlignment::huge_page>(
                        tally, take_written<A, BlockAlignment::huge_page>(tally, bytes, stamp), stamp);
                });
        });
        check_tally(RowKind::span, A::kind, tally);
        memory.steady = read_resident();
        memory.end = memory.steady;
        memory.harness = sample_bytes_of(report);
        print_memory(memory);
        report.print_text();
        add_summary(
            record,
            Summary{.allocator = A::kind, .row = RowKind::span, .size = bytes.raw(), .item_ns = report.pct.p50});
        bench::add_report(record.reports, std::move(report));
    }
}

// ── The box channel ────────────────────────────────────────────────────

// The rows of a Box across a PermissionedBoxChannel, which only the base
// has.  bench_alloc_scaling_base.cpp holds them.
void run_box_channel_rows(bench::Spread const& spread, RunRecord& record);

// The span-threads rows of the base over the node stacks, and the span-reuse
// rows, which only the base has.  bench_alloc_scaling_base.cpp holds them.
void run_node_span_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, RunRecord& record);
void run_span_reuse_rows(::fixy::CpuIndex cpu, RunRecord& record);

// The span-threads rows of one allocator: the node stacks for the base, and
// a Written of each size for a reference.
template <AllocatorAdapter A>
void run_span_thread_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, RunRecord& record) {
    if constexpr (A::kind == AllocatorKind::base) {
        run_node_span_rows(spread, counts, record);
    } else {
        run_workload_rows<A, SpanThreads<A, 2>>(spread, counts, record);
        run_workload_rows<A, SpanThreads<A, 8>>(spread, counts, record);
        run_workload_rows<A, SpanThreads<A, 64>>(spread, counts, record);
        run_workload_rows<A, SpanThreads<A, 256>>(spread, counts, record);
    }
}

// ── The run ────────────────────────────────────────────────────────────

// The allocators and the rows that the arguments select (the arguments).
struct Selection {
    ::fixy::FixedArray<bool, kAllocatorKinds> allocators{};
    ::fixy::FixedArray<bool, kRowKinds> rows{};

    [[nodiscard]] bool has(AllocatorKind kind) const noexcept {
        return *allocators.get(static_cast<std::size_t>(kind)).expect("an allocator kind is below kAllocatorKinds");
    }
    [[nodiscard]] bool has(RowKind kind) const noexcept {
        return *rows.get(static_cast<std::size_t>(kind)).expect("a row kind is below kRowKinds");
    }
};

// The selection of the arguments, and each count of threads (the arguments).
struct Arguments {
    Selection selection{};
    ::fixy::FixedList<ThreadCount, kMaxRows> counts{};
};

// The CPU of the main thread, on which the rows with one thread run.
[[nodiscard]] inline ::fixy::CpuIndex main_cpu_of(bench::Spread const& spread) {
    return spread.of_slot(bench::kMeasuringSlot).expect("a run has the slot of the main thread");
}

// The first group of the rows of one allocator that the selection holds: the
// size classes, larson, xmalloc and cache-scratch (the units).
template <AllocatorAdapter A>
void run_block_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record) {
    ::fixy::View<ThreadCount const> const counts = arguments.counts.view();
    Selection const& rows = arguments.selection;
    if (rows.has(RowKind::size_class))
        run_class_rows<A>(main_cpu_of(spread), record, std::make_index_sequence<kSizeClasses>{});
    if (rows.has(RowKind::larson)) run_workload_rows<A, Larson<A>>(spread, counts, record);
    if (rows.has(RowKind::xmalloc)) run_workload_rows<A, Xmalloc<A>>(spread, counts, record);
    if (rows.has(RowKind::cache_scratch)) run_workload_rows<A, CacheScratch<A>>(spread, counts, record);
}

// The second group: sh6bench, alloc-test, rptest and the pair rows.
template <AllocatorAdapter A>
void run_mix_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record) {
    ::fixy::View<ThreadCount const> const counts = arguments.counts.view();
    Selection const& rows = arguments.selection;
    if (rows.has(RowKind::sh6bench)) run_workload_rows<A, Sh6bench<A>>(spread, counts, record);
    if (rows.has(RowKind::alloc_test)) run_workload_rows<A, AllocTest<A>>(spread, counts, record);
    if (rows.has(RowKind::rptest)) run_workload_rows<A, Rptest<A>>(spread, counts, record);
    if (rows.has(RowKind::pair)) run_workload_rows<A, Pair<A>>(spread, counts, record);
}

// The last group: the rows of a round, the span rows, and the rows that only
// the base has.
template <AllocatorAdapter A>
void run_round_and_span_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record) {
    ::fixy::View<ThreadCount const> const counts = arguments.counts.view();
    Selection const& rows = arguments.selection;
    ::fixy::CpuIndex const main_cpu = main_cpu_of(spread);
    if (rows.has(RowKind::mstress)) run_round_rows<A, RowKind::mstress>(spread, counts, record);
    if (rows.has(RowKind::mleak)) run_round_rows<A, RowKind::mleak>(spread, counts, record);
    if (rows.has(RowKind::span)) run_span_rows<A>(main_cpu, record);
    if (rows.has(RowKind::span_threads)) run_span_thread_rows<A>(spread, counts, record);
    if constexpr (A::kind == AllocatorKind::base) {
        if (rows.has(RowKind::box_channel)) run_box_channel_rows(spread, record);
        if (rows.has(RowKind::span_reuse)) run_span_reuse_rows(main_cpu, record);
    }
}

// Each row of one allocator that the selection holds, in the sequence of the
// three groups.
template <AllocatorAdapter A>
void run_allocator(bench::Spread const& spread, Arguments const& arguments, RunRecord& record) {
    if (!arguments.selection.has(A::kind)) return;
    run_block_rows<A>(spread, arguments, record);
    run_mix_rows<A>(spread, arguments, record);
    run_round_and_span_rows<A>(spread, arguments, record);
}

// The rows of each allocator of the build, each in its own unit
// bench_alloc_scaling_ALLOCATOR.cpp (the units).
void run_base_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record);
// The first two groups of the base, each in a unit of its own.
void run_base_block_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record);
void run_base_mix_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record);
void run_glibc_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record);
void run_floor_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record);
#if defined(CRUCIBLE_BENCH_JEMALLOC)
void run_jemalloc_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record);
#endif
#if defined(CRUCIBLE_BENCH_MIMALLOC)
void run_mimalloc_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record);
#endif
#if defined(CRUCIBLE_BENCH_SNMALLOC)
void run_snmalloc_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record);
#endif

}  // namespace bench_alloc
