// The scaling rows of the primitives of the base, from one thread to many.
//
// Ops
//   shared add         fetch_add_acq_rel of foundation/core/Atomic.h on one
//                      cell that each thread of the row writes
//   own add            the same add on a cell of each thread, each cell on a
//                      cache line of its own: the control with no shared line
//   sharded add        add of a ShardedTally of foundation/Sharded.h: a load,
//                      an add and a store of the shard of the thread, with
//                      no locked instruction
//   sharded max        add of a ShardedMonotonic: a load, a maximum and a
//                      store of the shard of the thread
//   hdr record         record of one HdrHistogram of
//                      crucible/observe/HdrHistogram.h that each thread of
//                      the row writes: two fetch_add_acq_rel, on a bucket
//                      and on the total
//   sharded hdr record record of a ShardedHdrHistogram: a load and a store
//                      of the bucket in the shard of the thread, with no
//                      total.  Each thread records its own value in both rows
//   pool lend         a reader frame (with_reader) of one SwmrSession of
//                      fixy/channels/SwmrSession.h, with an empty body: a
//                      lend of the SharedPermissionPool of its readers
//                      (foundation/permissions/SharedPermission.h) and the end
//                      of the share, the read side of a reader-writer lock
//   pool upgrade       the withdraw of the reader root of that session, the
//                      upgrade of the pool, and its deposit when the withdraw
//                      gives it: the write side.  A withdraw that finds the
//                      root out counts as an op
//   identity mint      mint_identity of foundation/core/Identity.h: the next
//                      id of the process
//   fp scope           with_fp_scope of foundation/os/FpControl.h in the mode
//                      that the register holds, with an empty body: the epoch
//                      of the scope and no write of the register
//   clock read         the mint of a MonotonicClock of fixy/os/Time.h and one
//                      read of it: the read of the clock of the vDSO and the
//                      clamp of the floor of the reader of the thread
//   region register    register_hot_region of crucible/warden/Registry.h for a
//                      region of the stack of the thread, and the withdrawal
//                      of its key: the fill and the empty of one slot of the
//                      table of the hot regions
//   mpsc push         try_push of fixy/concurrent/MpscRing.h from each thread
//                      of the row but the last, and try_pop on the last
//                      thread, the one consumer
//   mpsc packed push   the same calls on the ring with packed cells
//                      (CellSpacing::packed), whose cache line holds the cells
//                      of some adjacent tickets
//   merge permissioned try_push of a producer handle of the merge channel of
//   push               fixy/concurrent/PermissionedChannel.h on each producer,
//                      into the lane that its claim took, and try_pop of its
//                      consumer handle on the last thread (the permissioned
//                      rows)
//   mpsc batch push    try_push_batch of kBatch items from each producer, and
//                      try_pop_batch of up to kPopBatch items on the consumer
//   mpsc reference     try_push and try_pop of the pinned MPMCQueue of Erik
//                      Rigtorp (utils/pins.txt), a queue with a turn word in
//                      each slot in the form of Dmitry Vyukov
//   merge reference    try_enqueue with the producer token of the slot, and
//   push               try_dequeue with the consumer token on the last
//                      thread, of the pinned ConcurrentQueue of Cameron
//                      Desrochers (utils/pins.txt): one sub-queue for each
//                      producer token, which the consumer reads in turn, the
//                      reference of the merge form.  On 2026-12-25, a row of
//                      16 threads on CPUs that other work used did not end:
//                      the push of the main thread found no room in the queue
//   merge batch push   try_push_batch of kBatch items through the lease of
//                      the lane of each producer of fixy/concurrent/
//                      MergeRing.h, and try_pop_batch of up to kMergePopBatch
//                      items on the consumer: the greedy batch of the merge
//                      (the merge ring)
//   merge reference    try_enqueue_bulk of kBatch items with the producer
//   batch push         token of the slot, and try_dequeue_bulk of up to
//                      kMergePopBatch items with the consumer token, of the
//                      pinned ConcurrentQueue: the reference of the merge batch
//   merge permissioned try_push_batch of kBatch items of a producer handle of
//   batch push         the merge channel, and try_receive_batch of its consumer
//                      handle, which adds the items in their cells (the
//                      permissioned rows)
//   lanes push         try_push of fixy/concurrent/LaneRing.h into the lane
//                      of each producer, and try_pop on the last thread, which
//                      takes one item of each lane in turn (the lanes)
//   lanes permissioned try_push of a producer handle of a lane of the lanes
//   push               channel of fixy/concurrent/PermissionedChannel.h, and
//                      try_pop of its consumer handle (the permissioned rows)
//   mpsc slow push     the mpsc push, with one slow producer (the slow producer)
//   lanes slow push    the lanes push, with one slow producer
//   spsc push          try_push_proven of fixy/concurrent/SpscRing.h on the
//                      main thread, and try_pop_proven on one consumer, with
//                      the proofs that the bench owns, as the handles of a
//                      wire channel call them
//   spsc batch push    try_push_batch_proven of kBatch items on the main
//                      thread, and try_pop_batch_proven of up to kPopBatch
//                      items on the consumer
//   spsc reference     try_push and try_pop of the pinned SPSCQueue of Erik
//                      Rigtorp (utils/pins.txt)
//   spsc trip          one number to the other thread and its answer back, over
//                      two rings of fixy/concurrent/SpscRing.h (the trip)
//   stream push, stream batch push, stream trip
//                      the same three over fixy/concurrent/StreamRing.h, the
//                      ring that a wire channel takes when its tag states a
//                      stream (fixy/concurrent/WireRing.h)
//   mpmc push          try_push of fixy/concurrent/MpmcRing.h from the first
//                      half of the threads of the row, and try_pop on the last
//                      half (the mpmc rows)
//   mpmc packed push   the same calls on the ring with packed cells
//   mpmc batch push    try_push_batch of kBatch items from each producer, and
//                      try_pop_batch of up to kPopBatch items on each consumer
//   mpmc fan-in push   the mpmc push with the last thread the one consumer
//   mpmc reference     try_push and try_pop of the pinned MPMCQueue of Erik
//                      Rigtorp, with the threads of the mpmc push
//   A push into a full ring waits for the consumer.  A pop of an empty ring
//   waits for a producer.  Each wait spins with the spin hint.  A batch op
//   counts each item of its batch.
//
// Trip
//   The main thread sends a number and waits for its answer.  The other thread
//   works on the number and sends the result back.  Its work is 1 to 32 steps of
//   a linear congruential generator, and the high bits of the number give their
//   count.  So the work starts from the number, as the answer to a request does,
//   and its length changes from trip to trip.  With a work of a fixed length, the
//   answer always meets the spin hint of the waiting side at one place.  A hint
//   takes about 29 ns on an EPYC 9754, so such a row shows the place and not the
//   ring.
//
// Lanes
//   The ring of lanes has kBenchLanes lanes of kLaneCapacity cells.  The
//   producer of slot k pushes into lane k, and a row ends each lane past its
//   producers before its threads start.  The consumer waits for the lane of
//   its turn, so each producer of a row pushes at the pace of the slowest one.
//   A row of more producers than lanes gives no row of a lanes op.
//
// Merge ring
//   The merge ring has kBenchLanes lanes of kLaneCapacity cells, as the ring
//   of lanes.  Each producer claims a lane before it counts itself ready, so
//   the claim is outside the windows, and it gives the lane back at its end.
//   A row of more producers than lanes gives no row of the op.
//
// Slow producer
//   In a row of a slow op, the producer of the last slot before the consumer
//   runs kSlowPauses spin hints before each push.  The other producers push at
//   full speed.  A row of fewer than three threads has no slow producer, and
//   gives no row.  The shared ring of the mpsc slow push takes the items of the
//   fast producers while the slow one waits.  The ring of lanes waits for the
//   slow lane, which sets the pace of the whole row (the stall of
//   fixy/concurrent/LaneRing.h).
//
// Places of the consumer
//   The consumer of an mpsc row is the thread of the last slot of the row.
//   The consumers of an mpmc row are the threads of the last half of its
//   slots, so a row of 2N threads has N producers and N consumers (the mpmc
//   rows).  Each spsc op has two rows of two threads: one with the consumer on the
//   CPU of slot 1, in the L3 group of the producer when the claim holds a
//   second core of that group, and one with the consumer on the first CPU of
//   the spread outside the L3 group of the producer.  A spread with no CPU
//   outside that group gives no row of the second place.
//
//   A row whose slots do not all share the L3 group of slot 0, as on a claim
//   that spans the groups, has ", across L3 groups" in its name and in its
//   line (last_slot_place_of).  So an spsc row of slot 1 in another group
//   does not read as a row of one L3 cache, and neither does a row of more
//   threads than the group of slot 0 holds.
//
// Threads of a row
//   A row of N threads runs the op on N threads at the same time, one thread
//   on the CPU of each slot 0 to N - 1 of the spread of the run (the spread
//   of a run of bench/bench_harness.h).  Slot 0 is the main thread, a
//   producer.  Each other slot is a worker on a std::jthread, which pins
//   itself to the CPU of its slot (the raw workers).
//
// Raw workers
//   The rows measure the bare rings of fixy/concurrent/ and their pinned
//   references.  The threads of a row share the rings of RowHome, and a
//   ring keeps plain positions that one side writes and the other reads.  No
//   type of the base states that, so no door of the base can check the
//   workers.  The rows thus keep the raw rings and raw threads as a
//   measurement, in a MEASURE region.
//
// Permissioned rows
//   The rows of the permissioned channel run each worker beside the main
//   thread through the doors of fixy/os/ThreadTasks.h, and not on a raw
//   thread.  The main thread opens the frames of its own producer end and of
//   the consumer end (the frame doors of fixy/concurrent/
//   PermissionedChannel.h), and the workers start and join in the inner body.
//   The consumer end moves into the body of its worker, and the body moves it
//   onto its own stack.  Each producer worker opens the frame of its own end
//   in its body, on its own stack.  So no end shares a line with an object of
//   the frame of the main thread.  A body borrows only the atomics of the row
//   (RowControl) and the channel, which is synchronized, as the door of the
//   thread asks.
//
//   The producer workers of a merge row share one body, and so do the workers
//   of a pool row: run_beside_each calls it with the index of each thread.  The
//   consumer of a row owns its end, and each producer worker of a lanes row
//   owns the token of its lane.  Such a worker has a body of its own in
//   run_beside.  The type of a channel holds the count of its lanes, so these
//   rows take the counts 2, 4, 8 and 16.
//
//   A record of pool lend or of merge permissioned push from before 2026-12-26
//   does not compare with a later one.  Its program had a body type for each
//   thread, and the unit was so large that GCC left calls in the measured
//   loops.  The end of a share and the pop of the consumer were such calls.  The
//   op is the same, and the later record is the better measure of it.
//
// Phases of a row
//   1. The window: each thread runs the op and counts it for kWindowNs.  The
//      row gives the items of the producers of all threads in one second, and
//      the efficiency: that throughput over the throughput of the first row
//      of the op, times the ratio of the producers.  For an mpsc op, the base
//      is the row of one producer and the consumer.  The pause check of the
//      harness reads the threads over the window.
//      The window is bench::kWindows consecutive windows of equal time, one
//      phase each (the windows of bench/bench_harness.h).  Each thread counts
//      its items in each window, and the row gives the median and the spread
//      of the throughput of the windows.  Each window has the pause check of
//      the time that the main thread lost in it.
//   2. The latency: the workers go on, and the main thread runs the op under
//      Run::measure, one op in each sample.  Its report gives p50, p99 and
//      the maximum of one op, with the wait for the consumer in it.  The
//      harness takes the cost of the clock off each sample, so an op of a
//      few nanoseconds reads at the resolution of the clock.  The JSON tail of
//      the bench gives the latency report of each row, with the count of its
//      threads and the place of its consumer in its name.
//   In each row with a consumer, the consumer keeps up with the producers, so
//   the ring is nearly empty: each pop of the consumer finds the newest items.
//   The consumer adds each item that it pops into a sum, and it stores the sum
//   at its end, so it reads each cell, as a consumer that uses its items does.
//
// Counts of threads
//   With no argument, the rows have 1, 2, 4, 8 and 16 threads, up to the
//   count of the slots.  The bench states nine cores, so loop bench gives it
//   the eight cores of one L3 group and one core of a second group.  A claim
//   that spans the groups puts its largest group first.  The rows of 1 to 8
//   threads then keep one group when that group holds eight cores, and the
//   ninth core holds the consumer of the spsc rows in another group.  Each argument is one more
//   count of threads after the rows of 1 and 2 threads, which are the bases of
//   the efficiency.  A count above the slots or above kMaxThreads ends the run.
//
// Groups of ops
//   An argument add, mpsc, spsc or mpmc selects the ops of that group: the
//   four adds, the mpsc ops, the spsc ops, or the mpmc ops.  With no such
//   argument, the run gives each group.  So two builds of one ring can run in
//   turns:
//       python3 utils/bin/loop bench --cores 9 --command -- BINARY spsc
//
// Mpmc rows
//   The rows of 2, 4, 8, 16, 32 and 64 threads give 1x1, 2x2, 4x4, 8x8, 16x16
//   and 32x32 producers and consumers.  The fan-in op on 16 threads gives
//   15x1.  A worker pool runs many workers on luks-a, so the rows of 32 and 64
//   threads are its measure.  The row of 64 threads needs 64 CPUs, so it runs
//   on a host with no other work:
//       python3 utils/bin/loop bench --cores 16 --command -- BINARY mpmc 16
//       build-bench/bench/bench_thread_scaling mpmc 32 64
//
// Commands
//   1 to 8 threads, one L3 group:   python3 utils/bin/loop bench bench_thread_scaling
//   16 threads, two L3 groups:      python3 utils/bin/loop bench --cores 16 bench_thread_scaling
//   32 threads, the shared CPUs:    python3 utils/bin/loop heavy -j 32 -- build-bench/bench/bench_thread_scaling 32
//   64 to 224 threads, on a host with no other work:
//                                   build-bench/bench/bench_thread_scaling 64 128 224
//   A run with no claim puts its threads on CPUs that other work can use,
//   so each row of that run is noisy.  The pause check reads at most
//   kPauseThreads threads of the harness.

#include <crucible/observe/HdrHistogram.h>
#include <crucible/warden/Registry.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/channels/SwmrSession.h>
#include <fixy/concurrent/LaneRing.h>
#include <fixy/concurrent/MergeRing.h>
#include <fixy/concurrent/MpmcRing.h>
#include <fixy/concurrent/MpscRing.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/SpscRing.h>
#include <fixy/concurrent/StreamRing.h>
#include <fixy/os/Args.h>
#include <fixy/os/Pages.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>
#include <foundation/Sharded.h>
#include <foundation/core/FpMode.h>
#include <foundation/core/Identity.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/FpControl.h>
#include <foundation/permissions/Permission.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <type_traits>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

// The context that starts the workers of a permissioned row: Bg for the
// threads, Alloc for their frames.
using Starter = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using Item = std::uint64_t;

// The threads of one row, at most.  The command of the owner runs 224.
constexpr std::size_t kMaxThreads = 256;
// The rows of one op, at most, and the latency reports of the 34 ops.
constexpr std::size_t kMaxRows = 16;
constexpr std::size_t kMaxReports = 34 * kMaxRows;
constexpr std::uint64_t kWindowNs = 500000000;
constexpr std::size_t kLatencySamples = 1000000;
constexpr std::size_t kLatencyWarmup = 10000;
constexpr std::size_t kLatencyMs = 1000;
// The ops of a worker between two reads of the phase, and of the main
// thread between two reads of the clock.
constexpr std::uint64_t kOpsPerCheck = 64;
constexpr std::uint64_t kOpsPerClock = 1024;
constexpr std::size_t kRingCapacity = 4096;
// The items of one batch push, and the items of one batch pop at most.
constexpr std::size_t kBatch = 16;
constexpr std::size_t kPopBatch = 64;
// The items of one batch pop of the merge ring and of its reference at most: the
// quota of a visit of a lane (fixy/concurrent/MergeRing.h).
constexpr std::size_t kMergePopBatch = 256;
// The lanes of the ring of lanes and the cells of each lane (the lanes).
constexpr ::fixy::concurrent::LaneCount kBenchLanes{16};
constexpr std::size_t kLaneCapacity = 1024;
using BenchLaneIndex = ::fixy::concurrent::LaneIndex<kBenchLanes>;
// The spin hints of the slow producer before each push (the slow producer).
constexpr std::uint32_t kSlowPauses = 64;
// The histograms of the hdr rows, with the layout of the latency histogram
// of the product, and the value of the first thread.
using BenchHistogram = ::crucible::observe::HdrHistogram<>;
using BenchShardedHistogram = ::crucible::observe::ShardedHdrHistogram<>;
constexpr std::uint64_t kFirstHdrValue = 1000;

}  // namespace

// ── The pinned references ───────────────────────────────────────────────
//
// Each reference gives try_push and try_pop in the shape of the ring that it
// measures.  The wrappers are in line in this unit, so each op of a reference
// row inlines into its loop, as the op of the ring does.  A build with no
// pinned source gives a wrapper that the rows never call, and the bench omits
// the rows of that reference.

#if defined(CRUCIBLE_BENCH_RIGTORP_SPSC)
CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[pinned-spscqueue-erik]: the pinned SPSCQueue of Erik Rigtorp is the reference of the SPSC ring")

#include <rigtorp/SPSCQueue.h>

namespace {

inline constexpr bool kHasSpscReference = true;

struct SpscReference {
    rigtorp::SPSCQueue<Item> queue{kRingCapacity};

    [[nodiscard, gnu::always_inline]] bool try_push(Item const& item) noexcept { return queue.try_push(item); }

    [[nodiscard, gnu::always_inline]] ::fixy::Option<Item> try_pop() noexcept {
        Item* const front = queue.front();
        if (front == nullptr) return ::fixy::none;
        Item const item = *front;
        queue.pop();
        return ::fixy::some(item);
    }
};

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
#else
namespace {

inline constexpr bool kHasSpscReference = false;

struct SpscReference {
    [[nodiscard]] bool try_push(Item const& /*item*/) noexcept { return true; }
    [[nodiscard]] ::fixy::Option<Item> try_pop() noexcept { return ::fixy::none; }
};

}  // namespace
#endif

#if defined(CRUCIBLE_BENCH_RIGTORP_MPMC)
CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[pinned-mpmcqueue-erik]: the pinned MPMCQueue of Erik Rigtorp is the reference of the MPSC ring and the MPMC ring")

#include <rigtorp/MPMCQueue.h>

namespace {

inline constexpr bool kHasMpmcQueueReference = true;

struct MpmcQueueReference {
    rigtorp::MPMCQueue<Item> queue{kRingCapacity};

    [[nodiscard, gnu::always_inline]] bool try_push(Item const& item) noexcept { return queue.try_push(item); }

    [[nodiscard, gnu::always_inline]] ::fixy::Option<Item> try_pop() noexcept {
        Item item = 0;
        if (!queue.try_pop(item)) return ::fixy::none;
        return ::fixy::some(item);
    }
};

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
#else
namespace {

inline constexpr bool kHasMpmcQueueReference = false;

struct MpmcQueueReference {
    [[nodiscard]] bool try_push(Item const& /*item*/) noexcept { return true; }
    [[nodiscard]] ::fixy::Option<Item> try_pop() noexcept { return ::fixy::none; }
};

}  // namespace
#endif

#if defined(CRUCIBLE_BENCH_MOODYCAMEL)
CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[pinned-concurrentqueue-cd]: the pinned ConcurrentQueue of Cameron Desrochers is the reference of the merge form")

#include <concurrentqueue.h>

#include <array>
#include <optional>

namespace {

inline constexpr bool kHasConcurrentQueueReference = true;

// The pinned ConcurrentQueue of Cameron Desrochers, the reference of the
// merge form: one sub-queue for each producer token, which the consumer
// reads in turn with its consumer token.  prepare() builds the queue only for
// a row of its op, with the blocks of kRingCapacity items for each producer
// of the row, so a push with a token never allocates, and a push into a full
// sub-queue fails as a push into a full ring does.  Each producer slot holds
// its own token, and the one consumer holds the consumer token.  The bulk
// calls take the batch of the reference, which holds the values of the batch
// of a row, and the consumer writes each bulk pop into its own cells.
struct ConcurrentQueueReference {
    std::optional<moodycamel::ConcurrentQueue<Item>> queue{};
    std::optional<moodycamel::ConsumerToken> consumer{};
    std::array<std::optional<moodycamel::ProducerToken>, kMaxThreads> producers{};
    std::array<Item, kBatch> batch{};
    std::array<Item, kMergePopBatch> popped{};

    // Builds the queue for `count` producers, a token for each producer
    // slot from 0, the token of the consumer and the batch.  The main thread
    // calls it before the workers of the row start.
    void prepare(std::size_t count) noexcept {
        queue.emplace(kRingCapacity, count, std::size_t{0});
        for (std::size_t slot = 0; slot < count && slot < kMaxThreads; ++slot) {
            producers[slot].emplace(*queue);
        }
        consumer.emplace(*queue);
        for (std::size_t index = 0; index < kBatch; ++index) {
            batch[index] = Item{index + 1};
        }
    }

    [[nodiscard, gnu::always_inline]] bool try_push(std::size_t slot, Item const& item) noexcept {
        return queue->try_enqueue(*producers[slot], item);
    }

    [[nodiscard, gnu::always_inline]] ::fixy::Option<Item> try_pop() noexcept {
        Item item = 0;
        if (!queue->try_dequeue(*consumer, item)) return ::fixy::none;
        return ::fixy::some(item);
    }

    // The bulk push of the batch with the token of the slot: all or nothing.
    [[nodiscard, gnu::always_inline]] bool try_push_batch(std::size_t slot) noexcept {
        return queue->try_enqueue_bulk(*producers[slot], batch.data(), kBatch);
    }

    // The bulk pop of up to kMergePopBatch items with the consumer token.  It adds
    // each item into sum, as the consumer of a ring of the base does, and it
    // gives the count of the items.
    [[nodiscard, gnu::always_inline]] std::size_t try_pop_batch(std::uint64_t& sum) noexcept {
        std::size_t const count = queue->try_dequeue_bulk(*consumer, popped.data(), kMergePopBatch);
        for (std::size_t index = 0; index < count; ++index) {
            sum += popped[index];
        }
        return count;
    }
};

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
#else
namespace {

inline constexpr bool kHasConcurrentQueueReference = false;

struct ConcurrentQueueReference {
    void prepare(std::size_t /*count*/) noexcept {}
    [[nodiscard]] bool try_push(std::size_t /*slot*/, Item const& /*item*/) noexcept { return true; }
    [[nodiscard]] ::fixy::Option<Item> try_pop() noexcept { return ::fixy::none; }
    [[nodiscard]] bool try_push_batch(std::size_t /*slot*/) noexcept { return true; }
    [[nodiscard]] std::size_t try_pop_batch(std::uint64_t& /*sum*/) noexcept { return 0; }
};

}  // namespace
#endif

namespace {

enum class OpKind : std::uint8_t {
    SharedAdd,
    OwnAdd,
    ShardedAdd,
    ShardedMax,
    HdrRecord,
    ShardedHdrRecord,
    PoolLend,
    PoolUpgrade,
    IdentityMint,
    FpScope,
    ClockRead,
    RegionRegister,
    MpscPush,
    MpscPackedPush,
    MpscBatchPush,
    MpscReferencePush,
    MergePermissionedPush,
    MergeReferencePush,
    MergeBatchPush,
    MergeReferenceBatchPush,
    MergePermissionedBatchPush,
    LanesPush,
    LanesPermissionedPush,
    MpscSlowPush,
    LanesSlowPush,
    SpscPush,
    SpscBatchPush,
    SpscReferencePush,
    SpscTrip,
    StreamPush,
    StreamBatchPush,
    StreamTrip,
    MpmcPush,
    MpmcPackedPush,
    MpmcBatchPush,
    MpmcFanInPush,
    MpmcReferencePush,
};

// The owner of the SPSC ring of the rows (the proofs of
// fixy/concurrent/SpscRing.h).  A row runs one producer and one consumer of
// that ring, so the bench makes the proof of each side, as the channel of a
// wire makes it for its handles.
struct SpscOwner final {
    using Ring = ::fixy::concurrent::SpscRing<Item, kRingCapacity, SpscOwner>;

    [[nodiscard]] static constexpr auto producer() noexcept { return Ring::producer_proof{}; }
    [[nodiscard]] static constexpr auto consumer() noexcept { return Ring::consumer_proof{}; }
};

// The owner of the stream ring of the rows, whose doors are those of the SPSC ring.  A wire
// channel whose tag states a stream takes this ring (fixy/concurrent/WireRing.h).
struct StreamOwner final {
    using Ring = ::fixy::concurrent::StreamRing<Item, kRingCapacity, StreamOwner>;

    [[nodiscard]] static constexpr auto producer() noexcept { return Ring::producer_proof{}; }
    [[nodiscard]] static constexpr auto consumer() noexcept { return Ring::consumer_proof{}; }
};

// The owner of the MPSC rings of the rows (the writers of
// fixy/concurrent/MpscRing.h).  A row runs one consumer of a ring, so the
// bench makes the proof of the consumer, as the channel of a merge makes it
// for its handle.
struct MpscOwner final {
    using Ring = ::fixy::concurrent::MpscRing<Item, kRingCapacity, MpscOwner>;
    using PackedRing =
        ::fixy::concurrent::MpscRing<Item, kRingCapacity, MpscOwner, ::fixy::concurrent::CellSpacing::packed>;

    [[nodiscard]] static constexpr auto consumer() noexcept { return Ring::consumer_proof{}; }
};

// The owner of the ring of lanes of the rows (the writers of
// fixy/concurrent/LaneRing.h).  Each producer of a row holds one lane, and one
// thread pops, so the bench mints the proof of a lane for the side of its
// producer, and the proof of the consumer for each pop, as the lanes channel
// mints them for its handles.
struct LanesOwner final {
    using Ring = ::fixy::concurrent::LaneRing<Item, kLaneCapacity, kBenchLanes, LanesOwner>;

    [[nodiscard]] static Ring::LaneProof lane(BenchLaneIndex lane) noexcept { return Ring::LaneProof{lane}; }
    [[nodiscard]] static Ring::ConsumerProof consumer() noexcept { return Ring::ConsumerProof{}; }
};

// The owner of the merge ring of the rows (the writers of
// fixy/concurrent/MergeRing.h).  A row runs one consumer of the ring, so the
// bench mints the proof of the consumer for each pop, as the merge channel
// mints it for its handle.  Each producer claims the lease of its lane.
struct MergeOwner final {
    using Ring =
        ::fixy::concurrent::MergeRing<Item, ::fixy::concurrent::LaneCells{kLaneCapacity}, kBenchLanes, MergeOwner>;

    [[nodiscard]] static Ring::ConsumerProof consumer() noexcept { return Ring::ConsumerProof{}; }
};

// True for an op with one consumer on the thread of a slot.
template <OpKind Kind>
inline constexpr bool kHasConsumer =
    Kind != OpKind::SharedAdd && Kind != OpKind::OwnAdd && Kind != OpKind::ShardedAdd && Kind != OpKind::ShardedMax
    && Kind != OpKind::HdrRecord && Kind != OpKind::ShardedHdrRecord && Kind != OpKind::PoolLend
    && Kind != OpKind::PoolUpgrade && Kind != OpKind::IdentityMint && Kind != OpKind::FpScope
    && Kind != OpKind::ClockRead && Kind != OpKind::RegionRegister;

// True for an op of a ring of one producer and one consumer: a single push, a batch push and a
// trip, over the SPSC ring or over the stream ring.
template <OpKind Kind>
inline constexpr bool kIsSidePush = Kind == OpKind::SpscPush || Kind == OpKind::StreamPush;
template <OpKind Kind>
inline constexpr bool kIsSideBatch = Kind == OpKind::SpscBatchPush || Kind == OpKind::StreamBatchPush;
template <OpKind Kind>
inline constexpr bool kIsTrip = Kind == OpKind::SpscTrip || Kind == OpKind::StreamTrip;

// The owner of the ring of such an op.
template <OpKind Kind>
using SideOwner =
    std::conditional_t<Kind == OpKind::StreamPush || Kind == OpKind::StreamBatchPush || Kind == OpKind::StreamTrip,
                       StreamOwner, SpscOwner>;

// True for an op of such a ring or of its reference.
template <OpKind Kind>
inline constexpr bool kIsSpsc =
    kIsSidePush<Kind> || kIsSideBatch<Kind> || kIsTrip<Kind> || Kind == OpKind::SpscReferencePush;

// True for an op of a pinned reference.
template <OpKind Kind>
inline constexpr bool kIsReference =
    Kind == OpKind::MpscReferencePush || Kind == OpKind::SpscReferencePush || Kind == OpKind::MpmcReferencePush
    || Kind == OpKind::MergeReferencePush || Kind == OpKind::MergeReferenceBatchPush;

// True for an op with as many consumers as producers (the mpmc rows).
template <OpKind Kind>
inline constexpr bool kHasHalfConsumers = Kind == OpKind::MpmcPush || Kind == OpKind::MpmcPackedPush
                                       || Kind == OpKind::MpmcBatchPush || Kind == OpKind::MpmcReferencePush;

// True for an op of the ring of lanes or of the lanes channel (the lanes).
template <OpKind Kind>
inline constexpr bool kIsLanes =
    Kind == OpKind::LanesPush || Kind == OpKind::LanesPermissionedPush || Kind == OpKind::LanesSlowPush;

// True for an op with one slow producer (the slow producer).
template <OpKind Kind>
inline constexpr bool kHasSlowProducer = Kind == OpKind::MpscSlowPush || Kind == OpKind::LanesSlowPush;

// True for an op whose producers hold a lane of the merge ring (the merge
// ring).
template <OpKind Kind>
inline constexpr bool kIsMergeRing = Kind == OpKind::MergeBatchPush;

// The items of one op.
template <OpKind Kind>
inline constexpr std::uint64_t kItemsPerOp =
    Kind == OpKind::MpscBatchPush || kIsSideBatch<Kind> || Kind == OpKind::MpmcBatchPush
            || Kind == OpKind::MergeBatchPush || Kind == OpKind::MergeReferenceBatchPush
            || Kind == OpKind::MergePermissionedBatchPush
        ? kBatch
        : 1;

// Where the consumer of a row runs (the places of the consumer).  LastSlot
// and AcrossL3 both run the consumer on the last slot of the row: AcrossL3
// names a row whose slots span the L3 groups, and its name says so.
enum class ConsumerPlace : std::uint8_t {
    LastSlot,
    OtherL3,
    AcrossL3,
};

// The phase of a row (the phases of a row).  The main thread writes it.  The
// window has one phase for each of its windows, so a worker reads the window
// in the one cell that it reads for the phase.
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
static_assert(static_cast<std::uint32_t>(Phase::Latency) - static_cast<std::uint32_t>(Phase::Window0)
                  == bench::kWindows,
              "the window of a row has one phase for each window of the harness");

using WindowIndex = ::fixy::Index<bench::kWindows>;

// The window of a phase, or none for a phase outside the window.
[[nodiscard]] ::fixy::Option<WindowIndex> window_of(Phase phase) noexcept {
    std::uint32_t const raw = static_cast<std::uint32_t>(phase);
    std::uint32_t const first = static_cast<std::uint32_t>(Phase::Window0);
    if (raw < first) return ::fixy::none;
    return WindowIndex::check(raw - first);
}

// The phase of a window.
[[nodiscard]] Phase phase_of(WindowIndex window) noexcept {
    return ::fixy::enum_at<Phase>(static_cast<std::size_t>(Phase::Window0) + window.raw())
        .expect("the phases count up from zero, and each window index names a phase");
}

// The role of the thread of a slot in a row.
enum class Role : std::uint8_t {
    Producer,
    Consumer,
};

struct ThreadCountTag final {};
using ThreadCount = ::fixy::Id<ThreadCountTag, std::uint32_t>;

// The consumers of a row: the last half of the threads of an mpmc op, the
// last thread of each other op with a consumer, and none for an add.
template <OpKind Kind>
[[nodiscard]] std::uint32_t consumers_of(ThreadCount threads) noexcept {
    if constexpr (kHasHalfConsumers<Kind>) return threads.raw() / 2;
    return kHasConsumer<Kind> ? 1 : 0;
}

// The pace of a producer (the slow producer).
enum class Pace : std::uint8_t {
    full,
    slow,
};

// The lane and the pace of one producer of a row.  Each producer holds its
// seat as a value, which the main thread gives it before its thread starts.
struct Seat {
    BenchLaneIndex lane{::fixy::index<0>()};
    Pace pace = Pace::full;
};

// The line that one thread writes: its own cell, its items in each window,
// and whether it published them.
struct alignas(64) ThreadLine {
    ::fixy::Atomic<std::uint64_t> cell{};
    ::fixy::FixedArray<::fixy::Atomic<std::uint64_t>, bench::kWindows> window_ops{};
    ::fixy::Atomic<bool> is_published{false};
    // The bytes from the flag to the end of the line, named, so the table of
    // lines holds no padding byte (PaddedListFits of foundation/core/Scalar.h).
    // The member is const, so each part of the line stays Synchronized or
    // const, and the element door of the table lends a line to a body.
    const ::fixy::FixedArray<unsigned char, 63 - (8 + bench::kWindows * 8) % 64> pad_after_is_published{};
};

struct alignas(64) PhaseLine {
    ::fixy::Atomic<Phase> phase{Phase::Wait};
};

struct alignas(64) CountLine {
    ::fixy::Atomic<std::uint64_t> value{};
};

// The part of the state of a row that holds only atomics: the phase, the
// count of the workers that wait, the shared cell and the line of each
// thread.  A body beside the caller borrows only this part (the permissioned
// rows).
struct RowControl {
    PhaseLine phase{};
    // The workers that wait for the window.
    CountLine ready{};
    CountLine shared{};
    ::fixy::FixedArray<ThreadLine, kMaxThreads> lines{};
};

// The index of the line of a slot of a row.
using LineIndex = ::fixy::Index<kMaxThreads>;

// The state that the threads of one row share.  The main thread owns it, and
// it outlives each worker of the row.  Each row builds each ring, and it uses
// the one of its op.  The state holds only rings of the base, so a frame body
// can write it.
struct RowState : RowControl {
    MpscOwner::Ring mpsc{};
    MpscOwner::PackedRing mpsc_packed{};
    ::fixy::concurrent::MpmcRing<Item, kRingCapacity> mpmc{};
    ::fixy::concurrent::MpmcRing<Item, kRingCapacity, ::fixy::concurrent::CellSpacing::packed> mpmc_packed{};
    LanesOwner::Ring lanes{};
    MergeOwner::Ring merge{};
    SpscOwner::Ring spsc{};
    // The way back of a trip.
    SpscOwner::Ring spsc_back{};
    StreamOwner::Ring stream{};
    StreamOwner::Ring stream_back{};
    // The items of each batch push.  No thread writes them after the start.
    ::fixy::FixedArray<Item, kBatch> batch{};
    // The histogram of the hdr record, whose counts are Atomic.
    BenchHistogram hdr{};
};

// The pinned references of a row, which each row builds beside its state.
// Their queues hold raw pointers, and the store check refuses a frame body
// that writes such an object.  So each op of a reference runs outside each
// frame.
struct RowReferences {
    MpmcQueueReference mpsc{};
    MpmcQueueReference mpmc{};
    SpscReference spsc{};
    // The reference of the merge form, built only for a row of its op
    // (ConcurrentQueueReference::prepare).
    ConcurrentQueueReference merge{};
};

// The state and the references of a row in one block of the heap, so an op
// of a reference reads its queue and the phase of the row from one address.
// A frame body captures only the state.
struct RowHome {
    RowState state{};
    RowReferences references{};
};

[[nodiscard]] Phase read_phase(RowControl const& control) noexcept { return control.phase.phase.load_acquire(); }

[[nodiscard]] ThreadLine const& line_of(RowControl const& control CRUCIBLE_LIFETIMEBOUND,
                                        bench::ThreadSlot slot) noexcept {
    return *control.lines.get(slot.raw()).expect("a slot of a row is below kMaxThreads");
}
void line_of(RowControl const&&, bench::ThreadSlot) =
    delete("the reference names a line of the control, and a temporary ends with the full expression");

// One push that waits while its ring is full, and that stops when the row
// stops, so no producer waits for a consumer that ended.
template <class Push>
[[gnu::always_inline]] inline void push_waiting(RowControl const& control, Push const& push) noexcept {
    while (!push()) {
        if (read_phase(control) == Phase::Stop) return;
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The ring of an op of one producer and one consumer, and the ring of the way back
// of a trip.
template <OpKind Kind>
[[nodiscard]] auto& side_ring(RowState& state CRUCIBLE_LIFETIMEBOUND) noexcept {
    if constexpr (std::is_same_v<SideOwner<Kind>, StreamOwner>) {
        return state.stream;
    } else {
        return state.spsc;
    }
}
template <OpKind Kind>
void side_ring(RowState&& state) = delete("the ring lives in the state of a row, so a temporary state has none");
template <OpKind Kind>
[[nodiscard]] auto& back_ring(RowState& state CRUCIBLE_LIFETIMEBOUND) noexcept {
    if constexpr (std::is_same_v<SideOwner<Kind>, StreamOwner>) {
        return state.stream_back;
    } else {
        return state.spsc_back;
    }
}
template <OpKind Kind>
void back_ring(RowState&& state) = delete("the ring lives in the state of a row, so a temporary state has none");

// The two positions of one thread of a trip: the producer of the ring that it
// sends into, and the consumer of the ring that brings its numbers.  number is
// the next number that the main thread sends.
template <class Owner>
struct TripSide final {
    typename Owner::Ring::ProducerPosition out;
    typename Owner::Ring::ConsumerPosition in;
    Item number = 1;
};

// The side of a ring that the thread of a producer holds in its frame for its
// row, as the end of a channel does (the positions of
// fixy/concurrent/SpscRing.h): the position of the producer of the SPSC ring, the
// two positions of a trip, the open lane of a producer of the ring of lanes, and
// no value for another op.
template <OpKind Kind>
[[nodiscard]] auto open_producer_side(RowState& state, Seat const& seat) noexcept {
    using Owner = SideOwner<Kind>;
    if constexpr (kIsSidePush<Kind> || kIsSideBatch<Kind>) {
        static_cast<void>(seat);
        return side_ring<Kind>(state).open_producer(Owner::producer());
    } else if constexpr (kIsTrip<Kind>) {
        static_cast<void>(seat);
        return TripSide<Owner>{.out = side_ring<Kind>(state).open_producer(Owner::producer()),
                               .in = back_ring<Kind>(state).open_consumer(Owner::consumer())};
    } else if constexpr (Kind == OpKind::LanesPush || Kind == OpKind::LanesSlowPush) {
        return state.lanes.open_lane(LanesOwner::lane(seat.lane));
    } else {
        static_cast<void>(state);
        static_cast<void>(seat);
        return ::fixy::Unit{};
    }
}

// The side of the consumer of an op: the position of the consumer of the SPSC
// ring, the two positions of a trip, and no value for another op.
template <OpKind Kind>
[[nodiscard]] auto open_consumer_side(RowState& state) noexcept {
    using Owner = SideOwner<Kind>;
    if constexpr (kIsSidePush<Kind> || kIsSideBatch<Kind>) {
        return side_ring<Kind>(state).open_consumer(Owner::consumer());
    } else if constexpr (kIsTrip<Kind>) {
        return TripSide<Owner>{.out = back_ring<Kind>(state).open_producer(Owner::producer()),
                               .in = side_ring<Kind>(state).open_consumer(Owner::consumer())};
    } else {
        static_cast<void>(state);
        return ::fixy::Unit{};
    }
}

// One trip of the main thread: it sends its number and waits for the answer, which
// is its next number (the trip).
template <OpKind Kind>
[[gnu::always_inline]] inline void make_trip(RowState& state, TripSide<SideOwner<Kind>>& side) noexcept {
    using Owner = SideOwner<Kind>;
    push_waiting(state, [&state, &side]() noexcept {
        return side_ring<Kind>(state).try_push_proven(Owner::producer(), side.out, side.number);
    });
    while (true) {
        for (Item const answer : back_ring<Kind>(state).try_pop_proven(Owner::consumer(), side.in)) {
            side.number = answer;
            return;
        }
        if (read_phase(state) == Phase::Stop) return;
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The answer of the other thread to one number, or false when none waits (the
// trip).
template <OpKind Kind>
[[gnu::always_inline]] inline bool answer_trip(RowState& state, TripSide<SideOwner<Kind>>& side) noexcept {
    using Owner = SideOwner<Kind>;
    for (Item const question : side_ring<Kind>(state).try_pop_proven(Owner::consumer(), side.in)) {
        Item number = question;
        for (std::uint64_t left = (question >> 59) + 1; left != 0; --left)
            number = number * 6364136223846793005U + 1442695040888963407U;
        push_waiting(state, [&state, &side, number]() noexcept {
            return back_ring<Kind>(state).try_push_proven(Owner::producer(), side.out, number);
        });
        return true;
    }
    return false;
}

// The batch push of a ring of one producer, which can take a part of the batch: it
// pushes the rest until the whole batch went in, or the row stops.
template <OpKind Kind>
[[gnu::always_inline]] inline void push_side_batch(RowState& state,
                                                   typename SideOwner<Kind>::Ring::ProducerPosition& own) noexcept {
    std::size_t pushed = 0;
    while (pushed < kBatch) {
        std::size_t const taken = side_ring<Kind>(state).try_push_batch_proven(
            SideOwner<Kind>::producer(), own,
            state.batch.view().window(pushed, kBatch - pushed).expect("the rest of a batch lies inside it"));
        pushed += taken;
        if (taken != 0) continue;
        if (read_phase(state) == Phase::Stop) return;
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The lease of a lane of the merge ring of a row, for one producer (the merge
// ring).  A row has at most one producer for each lane, so the claim finds a
// free lane.  Which lane it takes depends on the schedule, so the claim takes
// the tag of Nondet.
[[nodiscard]] MergeOwner::Ring::LaneLease claim_merge_lane(RowState& state) noexcept {
    return state.merge.claim_lane(eff::testing::test().nondet)
        .expect("a row of the merge ring has a lane for each producer");
}

// The batch push of a producer of the merge ring into the lane of its lease.
// Each push of the lease takes what the lane has room for and keeps the rest,
// so the op pushes until the whole batch went in, or the row stops.
[[gnu::always_inline]] inline void push_merge_batch(RowState& state, MergeOwner::Ring::LaneLease& lease) noexcept {
    ::fixy::View<Item const> rest = state.batch.view();
    push_waiting(state, [&lease, &rest]() noexcept {
        static_cast<void>(lease.try_push_batch(rest));
        return rest.size() == 0;
    });
}

// The delay of the slow producer before each push (the slow producer).
[[gnu::always_inline]] inline void wait_for_pace(Seat const& seat) noexcept {
    if (seat.pace == Pace::full) return;
    for (std::uint32_t pause = 0; pause < kSlowPauses; ++pause) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The seat of the producer of a slot of a row: lane k for the producer of slot
// k of a lanes op (the lanes), and the slow pace for the last producer of a
// slow op (the slow producer).  A row of a lanes op has at most kBenchLanes
// producers.
template <OpKind Kind>
[[nodiscard]] Seat seat_of(bench::ThreadSlot slot, ThreadCount threads) noexcept {
    Seat seat{};
    if constexpr (kIsLanes<Kind>) {
        seat.lane = BenchLaneIndex::check(slot.raw()).expect("a row of a lanes op has a lane for each producer");
    }
    if constexpr (kHasSlowProducer<Kind>) {
        std::uint32_t const producers = threads.raw() - 1;
        seat.pace = slot.raw() + 1 == producers ? Pace::slow : Pace::full;
    } else {
        static_cast<void>(threads);
    }
    return seat;
}

// The cells of the sharded rows, built at their first use.
[[nodiscard]] ::foundation::ShardedTally const& sharded_tally() noexcept {
    static ::foundation::ShardedTally const tally{};
    return tally;
}
[[nodiscard]] ::foundation::ShardedMonotonic const& sharded_monotonic() noexcept {
    static ::foundation::ShardedMonotonic const monotonic{};
    return monotonic;
}
[[nodiscard]] BenchShardedHistogram const& sharded_histogram() noexcept {
    static BenchShardedHistogram const histogram =
        ::crucible::observe::reserve_sharded_hdr_histogram<>().expect("the host reserves the shards of the bench");
    return histogram;
}

// The value that the thread of the seat records in each hdr row.
[[nodiscard]] BenchHistogram::value_type hdr_value_of(Seat const& seat) noexcept {
    return BenchHistogram::checked_value(kFirstHdrValue + seat.lane.raw());
}

// The slot of the line of a thread: the place of a LineIndex, or the constant
// place of the line of the main thread.
[[nodiscard]] constexpr std::size_t slot_of_line(LineIndex line) noexcept { return line.raw(); }
template <std::size_t Place>
[[nodiscard]] constexpr std::size_t slot_of_line(::fixy::StaticIndex<Place> /*line*/) noexcept {
    return Place;
}

// One op of a producer (the ops).  Only the own add writes the line of the
// thread, so only its arm opens the frame of the line.  The line is a
// LineIndex, or a constant index for the main thread.  side is the side of the
// ring that the thread holds (open_producer_side).  A reference op runs outside
// each frame (RowReferences).
template <OpKind Kind, class Line, class Side>
[[gnu::always_inline]] inline void run_op(RowHome& home, Line line, Seat const& seat,
                                          [[maybe_unused]] Side& side) noexcept {
    static_assert(!kIsMergeRing<Kind>, "a producer of the merge ring pushes through its lease (push_merge_batch)");
    RowState& state = home.state;
    if constexpr (Kind == OpKind::SharedAdd) {
        static_cast<void>(state.shared.value.fetch_add_acq_rel(1));
    } else if constexpr (Kind == OpKind::OwnAdd) {
        // Each thread writes only the line of its own slot, and each field of a line is an Atomic.
        state.lines.with_element(line, [] [[gnu::always_inline]] (ThreadLine & own) noexcept {
            static_cast<void>(own.cell.fetch_add_acq_rel(1));
        });
    } else if constexpr (Kind == OpKind::ShardedAdd) {
        sharded_tally().add(1);
    } else if constexpr (Kind == OpKind::ShardedMax) {
        // An add stores the maximum each time, also when it does not grow,
        // so a constant value of the thread measures each add.
        sharded_monotonic().add(std::uint64_t{seat.lane.raw()} + 1);
    } else if constexpr (Kind == OpKind::HdrRecord) {
        state.hdr.record(hdr_value_of(seat));
    } else if constexpr (Kind == OpKind::ShardedHdrRecord) {
        sharded_histogram().record(hdr_value_of(seat));
    } else if constexpr (Kind == OpKind::IdentityMint) {
        static_cast<void>(::foundation::core::mint_identity());
    } else if constexpr (Kind == OpKind::FpScope) {
        ::foundation::os::with_fp_scope<::foundation::core::kFpModeIeee>(
            [](::foundation::os::FpScope<::foundation::core::kFpModeIeee> const& scope) noexcept {
                bench::do_not_optimize(scope.epoch());
            });
    } else if constexpr (Kind == OpKind::ClockRead) {
        // A reader stays on the thread that mints it, so each op mints the
        // reader of its thread.  The mint builds a key and a floor of zero.
        ::fixy::BgObserveCtx const observe{eff::testing::bg()};
        auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(observe);
        bench::do_not_optimize(clock.read(eff::extract_bare_from_ctx<eff::Effect::Nondet>(observe))
                                   .expect("the monotonic clock gives a reading")
                                   .peek());
    } else if constexpr (Kind == OpKind::RegionRegister) {
        // The region is on the stack of the thread, so each thread fills and
        // empties a slot of its own range, as an owner of a ring does at its
        // construction and at its end.
        ::fixy::FixedArray<std::byte, 64> const region{};
        for (crucible::warden::HotRegionKey const key :
             crucible::warden::register_hot_region(::fixy::pages::storage_of(region.view())).ok()) {
            crucible::warden::unregister_hot_region(key);
        }
    } else if constexpr (Kind == OpKind::MpscPush) {
        push_waiting(state, [&state]() noexcept { return state.mpsc.try_push(Item{1}); });
    } else if constexpr (Kind == OpKind::LanesPush) {
        push_waiting(state, [&state, &side]() noexcept { return state.lanes.try_push(side, Item{1}); });
    } else if constexpr (Kind == OpKind::MpscSlowPush) {
        wait_for_pace(seat);
        push_waiting(state, [&state]() noexcept { return state.mpsc.try_push(Item{1}); });
    } else if constexpr (Kind == OpKind::LanesSlowPush) {
        wait_for_pace(seat);
        push_waiting(state, [&state, &side]() noexcept { return state.lanes.try_push(side, Item{1}); });
    } else if constexpr (Kind == OpKind::MpscPackedPush) {
        push_waiting(state, [&state]() noexcept { return state.mpsc_packed.try_push(Item{1}); });
    } else if constexpr (Kind == OpKind::MpmcPush || Kind == OpKind::MpmcFanInPush) {
        push_waiting(state, [&state]() noexcept { return state.mpmc.try_push(Item{1}); });
    } else if constexpr (Kind == OpKind::MpmcPackedPush) {
        push_waiting(state, [&state]() noexcept { return state.mpmc_packed.try_push(Item{1}); });
    } else if constexpr (Kind == OpKind::MpmcBatchPush) {
        // The batch of the MPMC ring is all or nothing.
        push_waiting(state, [&state]() noexcept { return state.mpmc.try_push_batch(state.batch.view()) == kBatch; });
    } else if constexpr (Kind == OpKind::MpmcReferencePush) {
        push_waiting(state, [&home]() noexcept { return home.references.mpmc.try_push(Item{1}); });
    } else if constexpr (Kind == OpKind::MpscBatchPush) {
        // The batch of the MPSC ring is all or nothing.
        push_waiting(state, [&state]() noexcept { return state.mpsc.try_push_batch(state.batch.view()) == kBatch; });
    } else if constexpr (Kind == OpKind::MpscReferencePush) {
        push_waiting(state, [&home]() noexcept { return home.references.mpsc.try_push(Item{1}); });
    } else if constexpr (Kind == OpKind::MergeReferencePush) {
        // Each producer pushes with the token of its own slot.
        push_waiting(state,
                     [&home, line]() noexcept { return home.references.merge.try_push(slot_of_line(line), Item{1}); });
    } else if constexpr (Kind == OpKind::MergeReferenceBatchPush) {
        // Each producer pushes the batch with the token of its own slot.  The
        // bulk push is all or nothing.
        push_waiting(state,
                     [&home, line]() noexcept { return home.references.merge.try_push_batch(slot_of_line(line)); });
    } else if constexpr (kIsSidePush<Kind>) {
        push_waiting(state, [&state, &side]() noexcept {
            return side_ring<Kind>(state).try_push_proven(SideOwner<Kind>::producer(), side, Item{1});
        });
    } else if constexpr (kIsSideBatch<Kind>) {
        push_side_batch<Kind>(state, side);
    } else if constexpr (kIsTrip<Kind>) {
        make_trip<Kind>(state, side);
    } else {
        push_waiting(state, [&home]() noexcept { return home.references.spsc.try_push(Item{1}); });
    }
}

// The loop of a producer worker: the items of each window, which it
// publishes, then the ops of the latency phase until the stop.  A run of
// kOpsPerCheck ops counts in the window of the phase that the worker read
// before it.
// The op is a call of the thread, so a worker that owns the end of a channel
// runs the same loop.  The loop runs outside the frame of the line, and a
// frame of the line publishes the counts.
template <OpKind Kind, class Op>
void run_producer_loop(RowControl& control, Op const& op, LineIndex line) noexcept {
    static_cast<void>(control.ready.value.fetch_add_acq_rel(1));
    while (read_phase(control) == Phase::Wait)
        CRUCIBLE_SPIN_PAUSE;
    ::fixy::FixedArray<std::uint64_t, bench::kWindows> ops{};
    for (::fixy::Option<WindowIndex> window = window_of(read_phase(control)); window.is_some();
         window = window_of(read_phase(control))) {
        for (std::uint64_t count = 0; count < kOpsPerCheck; ++count)
            op();
        for (WindowIndex const index : window)
            ops.set(index, ops.at(index) + kOpsPerCheck * kItemsPerOp<Kind>);
    }
    // Each thread writes only the line of its own slot, and each field of a line is an Atomic.
    control.lines.with_element(line, [&ops](ThreadLine& own) noexcept {
        for (WindowIndex const index : ops.indices()) {
            std::uint64_t const value = ops.at(index);
            // The main thread reads this Atomic only after is_published, and no other thread writes it.
            own.window_ops.with_element(
                index, [value](::fixy::Atomic<std::uint64_t>& cell) noexcept { cell.store_release(value); });
        }
        own.is_published.store_release(true);
    });
    while (read_phase(control) != Phase::Stop) {
        for (std::uint64_t count = 0; count < kOpsPerCheck; ++count)
            op();
    }
}

// A producer of the merge ring claims its lane before the loop counts it
// ready, so the claim is outside the windows, and the lane goes back at the
// end of the loop (the merge ring).
template <OpKind Kind>
void run_producer(RowHome& home, LineIndex line, Seat const& seat) noexcept {
    if constexpr (kIsMergeRing<Kind>) {
        static_cast<void>(seat);
        MergeOwner::Ring::LaneLease lease = claim_merge_lane(home.state);
        run_producer_loop<Kind>(
            home.state, [&home, &lease] [[gnu::always_inline]] () noexcept { push_merge_batch(home.state, lease); },
            line);
        std::move(lease).release();
    } else {
        auto side = open_producer_side<Kind>(home.state, seat);
        run_producer_loop<Kind>(
            home.state,
            [&home, line, &seat, &side] [[gnu::always_inline]] () noexcept { run_op<Kind>(home, line, seat, side); },
            line);
    }
}

// The sum of the items that a pop took: one item, or each item of a batch.
// The consumer adds each popped item into its sum, so the read of each cell
// stays in the code, as in a consumer that uses its items.
[[gnu::always_inline]] inline std::uint64_t sum_of(::fixy::Option<Item> item) noexcept {
    return std::move(item).value_or(Item{0});
}

[[gnu::always_inline]] inline std::uint64_t sum_of(::fixy::View<Item const> out, std::size_t count) noexcept {
    std::uint64_t sum = 0;
    for (Item const item : out.window(0, count).expect("a batch pop gives at most the count of its View"))
        sum += item;
    return sum;
}

// One pop of the consumer of an op: true when it took an item.  It adds
// the items that it took into sum.  side is the side of the ring that the
// consumer holds (open_consumer_side).
template <OpKind Kind, class Side, class Items>
[[gnu::always_inline]] inline bool pop_once(RowState& state, [[maybe_unused]] Side& side, [[maybe_unused]] Items& out,
                                            std::uint64_t& sum) noexcept {
    // A pop of an MPSC ring is a merge of the producers, so it takes Nondet.
    [[maybe_unused]] eff::cap::Nondet const merge = eff::testing::test().nondet;
    auto const take_one = [&sum](::fixy::Option<Item> item) noexcept {
        bool const has_item = item.is_some();
        sum += sum_of(std::move(item));
        return has_item;
    };
    [[maybe_unused]] auto const take_batch = [&sum, &out](std::size_t count) noexcept {
        sum += sum_of(out.view(), count);
        return count != 0;
    };
    if constexpr (Kind == OpKind::MpscPush || Kind == OpKind::MpscSlowPush) {
        return take_one(state.mpsc.try_pop(MpscOwner::consumer(), merge));
    } else if constexpr (Kind == OpKind::LanesPush || Kind == OpKind::LanesSlowPush) {
        // The pop of the ring of lanes is in the order of its lanes, so it
        // takes no tag of Nondet.
        return take_one(state.lanes.try_pop(LanesOwner::consumer()));
    } else if constexpr (Kind == OpKind::MpscPackedPush) {
        return take_one(state.mpsc_packed.try_pop(MpscOwner::consumer(), merge));
    } else if constexpr (Kind == OpKind::MpmcPush || Kind == OpKind::MpmcFanInPush) {
        return take_one(state.mpmc.try_pop(merge));
    } else if constexpr (Kind == OpKind::MpmcPackedPush) {
        return take_one(state.mpmc_packed.try_pop(merge));
    } else if constexpr (Kind == OpKind::MpmcBatchPush) {
        auto [count, back] = ::fixy::reborrow(std::move(out), [&state, merge](auto lent) noexcept {
            return state.mpmc.try_pop_batch(merge, std::move(lent));
        });
        out = std::move(back);
        return take_batch(count);
    } else if constexpr (Kind == OpKind::MpscBatchPush) {
        auto [count, back] = ::fixy::reborrow(std::move(out), [&state, merge](auto lent) noexcept {
            return state.mpsc.try_pop_batch(MpscOwner::consumer(), merge, std::move(lent));
        });
        out = std::move(back);
        return take_batch(count);
    } else if constexpr (Kind == OpKind::MergeBatchPush) {
        auto [count, back] = ::fixy::reborrow(std::move(out), [&state, merge](auto lent) noexcept {
            return state.merge.try_pop_batch(MergeOwner::consumer(), merge, std::move(lent));
        });
        out = std::move(back);
        return take_batch(count);
    } else if constexpr (kIsSidePush<Kind>) {
        return take_one(side_ring<Kind>(state).try_pop_proven(SideOwner<Kind>::consumer(), side));
    } else if constexpr (kIsTrip<Kind>) {
        return answer_trip<Kind>(state, side);
    } else if constexpr (kIsSideBatch<Kind>) {
        auto [count, back] = ::fixy::reborrow(std::move(out), [&state, &side](auto lent) noexcept {
            return side_ring<Kind>(state).try_pop_batch_proven(SideOwner<Kind>::consumer(), side, std::move(lent));
        });
        out = std::move(back);
        return take_batch(count);
    } else {
        // An op with no ring has no consumer, and its rows start none.
        static_cast<void>(state);
        return false;
    }
}

// One pop of the consumer of a reference op, with the rule of pop_once.
template <OpKind Kind>
[[gnu::always_inline]] inline bool pop_reference(RowReferences& references, std::uint64_t& sum) noexcept {
    auto const take_one = [&sum](::fixy::Option<Item> item) noexcept {
        bool const has_item = item.is_some();
        sum += sum_of(std::move(item));
        return has_item;
    };
    if constexpr (Kind == OpKind::MpscReferencePush) {
        return take_one(references.mpsc.try_pop());
    } else if constexpr (Kind == OpKind::MergeReferencePush) {
        return take_one(references.merge.try_pop());
    } else if constexpr (Kind == OpKind::MergeReferenceBatchPush) {
        return references.merge.try_pop_batch(sum) != 0;
    } else if constexpr (Kind == OpKind::MpmcReferencePush) {
        return take_one(references.mpmc.try_pop());
    } else {
        return take_one(references.spsc.try_pop());
    }
}

// The loop of the consumer of an op: it pops until the stop, and it counts
// no item of the window.  It gives the sum of its items, and the caller
// stores the sum into its line, so no read of a cell is dead code.  The
// caller publishes its line before the loop, so the publish comes before the
// count of the ready threads.
// The pop is a call of the thread, as the op of run_producer_loop is.  The
// loop gives the pop its source on each call, so a pop of the end of a channel
// holds no borrow of the end.
template <class Pop, class Source, class Items>
[[nodiscard]] std::uint64_t run_consumer_loop(RowControl& control, Pop const& pop, Source& source,
                                              Items&& items) noexcept {
    std::uint64_t sum = 0;
    static_cast<void>(control.ready.value.fetch_add_acq_rel(1));
    while (read_phase(control) != Phase::Stop) {
        for (std::uint64_t count = 0; count < kOpsPerCheck; ++count) {
            if (!pop(source, items, sum)) CRUCIBLE_SPIN_PAUSE;
        }
    }
    return sum;
}

// The consumer of an op.  The pop of a ring of the base runs in the frame of
// the buffer of a batch pop.  The pop of a reference takes one item, and it
// runs outside each frame (RowReferences).
template <OpKind Kind>
void run_consumer(RowHome& home, LineIndex line) noexcept {
    RowState& state = home.state;
    // Each thread writes only the line of its own slot, and each field of a line is an Atomic.
    state.lines.with_element(line, [](ThreadLine& own) noexcept { own.is_published.store_release(true); });
    std::uint64_t item_sum = 0;
    if constexpr (kIsReference<Kind>) {
        item_sum = run_consumer_loop(
            state,
            [] [[gnu::always_inline]] (RowReferences & from, ::fixy::View<Item> /*items*/,
                                       std::uint64_t& sum) noexcept { return pop_reference<Kind>(from, sum); },
            home.references, ::fixy::View<Item>{});
    } else {
        constexpr std::size_t run_items = Kind == OpKind::MergeBatchPush ? kMergePopBatch : kPopBatch;
        auto out = ::fixy::mint_keyed(::fixy::fixed_array_owner<Item, run_items>);
        item_sum = out.with_mut([&state](auto run) noexcept {
            auto side = open_consumer_side<Kind>(state);
            return run_consumer_loop(
                state,
                [&side] [[gnu::always_inline]] (RowState & from, auto& items, std::uint64_t& sum) noexcept {
                    return pop_once<Kind>(from, side, items, sum);
                },
                state, run);
        });
    }
    state.lines.with_element(line, [item_sum](ThreadLine& own) noexcept { own.cell.store_release(item_sum); });
}

// What the window of the main thread measured: its items, its wall time and
// the time that it lost in each window, and the pause of the whole window.
struct Window {
    ::fixy::FixedArray<std::uint64_t, bench::kWindows> ops{};
    ::fixy::FixedArray<std::uint64_t, bench::kWindows> wall_ns{};
    ::fixy::FixedArray<std::uint64_t, bench::kWindows> lost_ns{};
    bench::Pause pause{};
};

// The window of the main thread on the CPU of slot 0 (the phases of a row).
// It starts each window, runs the op for its part of kWindowNs, and then
// starts the latency phase.  The check of each window reads two clocks and no
// file of procfs, so it does not change the basis of the pause of the whole
// window (the windows of bench/bench_harness.h).
template <OpKind Kind, class Op>
[[nodiscard]] Window run_window_loop(RowControl& control, Op const& op, ::fixy::CpuIndex cpu) noexcept {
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
        std::uint64_t ops = 0;
        while (end - start < kWindowNs / bench::kWindows) {
            for (std::uint64_t count = 0; count < kOpsPerClock; ++count)
                op();
            ops += kOpsPerClock * kItemsPerOp<Kind>;
            end = now();
        }
        bench::WindowClock const window_end = bench::detail::read_window_clock();
        std::uint64_t const wall_ns = end - start;
        std::uint64_t const lost_ns =
            bench::detail::lost_between(::fixy::side_as<bench::side::ReadingBefore>(window_clock),
                                        ::fixy::side_as<bench::side::ReadingAfter>(window_end));
        window.ops.set(index, ops);
        window.wall_ns.set(index, wall_ns);
        window.lost_ns.set(index, lost_ns);
        window_clock = window_end;
        start = end;
    }
    control.phase.phase.store_release(Phase::Latency);
    auto const after = bench::detail::read_pause_after(pause_files);
    window.pause = bench::detail::pause_between(before, after);
    return window;
}

template <OpKind Kind>
[[nodiscard]] Window run_window(RowHome& home, LineIndex line, Seat const& seat, ::fixy::CpuIndex cpu) noexcept {
    auto side = open_producer_side<Kind>(home.state, seat);
    return run_window_loop<Kind>(
        home.state,
        [&home, line, &seat, &side] [[gnu::always_inline]] () noexcept { run_op<Kind>(home, line, seat, side); }, cpu);
}

// The result of one row.
struct RowResult {
    ThreadCount threads{1};
    ConsumerPlace place = ConsumerPlace::LastSlot;
    // The items of the producers in one second, in hundredths of a million.
    std::uint64_t centi_mops = 0;
    // The throughput of the producers in each window, in millions of items in
    // one second, summed up by its median and its spread, and the count of
    // the windows in which the main thread lost more than the bound of the
    // pause check (the windows of bench/bench_harness.h).
    bench::WindowSpread windows{};
    std::size_t paused_windows = 0;
    bench::Pause window_pause{};
    bench::Report latency{};
};

// The name of an op.
template <OpKind Kind>
[[nodiscard]] ::fixy::TextView name_of() noexcept {
    if constexpr (Kind == OpKind::SharedAdd) return ::fixy::TextView{"shared add"};
    if constexpr (Kind == OpKind::OwnAdd) return ::fixy::TextView{"own add"};
    if constexpr (Kind == OpKind::ShardedAdd) return ::fixy::TextView{"sharded add"};
    if constexpr (Kind == OpKind::ShardedMax) return ::fixy::TextView{"sharded max"};
    if constexpr (Kind == OpKind::HdrRecord) return ::fixy::TextView{"hdr record"};
    if constexpr (Kind == OpKind::ShardedHdrRecord) return ::fixy::TextView{"sharded hdr record"};
    if constexpr (Kind == OpKind::PoolLend) return ::fixy::TextView{"pool lend"};
    if constexpr (Kind == OpKind::PoolUpgrade) return ::fixy::TextView{"pool upgrade"};
    if constexpr (Kind == OpKind::IdentityMint) return ::fixy::TextView{"identity mint"};
    if constexpr (Kind == OpKind::FpScope) return ::fixy::TextView{"fp scope"};
    if constexpr (Kind == OpKind::ClockRead) return ::fixy::TextView{"clock read"};
    if constexpr (Kind == OpKind::RegionRegister) return ::fixy::TextView{"region register"};
    if constexpr (Kind == OpKind::MpscPush) return ::fixy::TextView{"mpsc push"};
    if constexpr (Kind == OpKind::MpscPackedPush) return ::fixy::TextView{"mpsc packed push"};
    if constexpr (Kind == OpKind::MpscBatchPush) return ::fixy::TextView{"mpsc batch push"};
    if constexpr (Kind == OpKind::MpscReferencePush) return ::fixy::TextView{"mpsc reference push"};
    if constexpr (Kind == OpKind::MergePermissionedPush) return ::fixy::TextView{"merge permissioned push"};
    if constexpr (Kind == OpKind::MergeReferencePush) return ::fixy::TextView{"merge reference push"};
    if constexpr (Kind == OpKind::MergeBatchPush) return ::fixy::TextView{"merge batch push"};
    if constexpr (Kind == OpKind::MergeReferenceBatchPush) return ::fixy::TextView{"merge reference batch push"};
    if constexpr (Kind == OpKind::MergePermissionedBatchPush) return ::fixy::TextView{"merge permissioned batch push"};
    if constexpr (Kind == OpKind::LanesPush) return ::fixy::TextView{"lanes push"};
    if constexpr (Kind == OpKind::LanesPermissionedPush) return ::fixy::TextView{"lanes permissioned push"};
    if constexpr (Kind == OpKind::MpscSlowPush) return ::fixy::TextView{"mpsc slow push"};
    if constexpr (Kind == OpKind::LanesSlowPush) return ::fixy::TextView{"lanes slow push"};
    if constexpr (Kind == OpKind::SpscPush) return ::fixy::TextView{"spsc push"};
    if constexpr (Kind == OpKind::SpscBatchPush) return ::fixy::TextView{"spsc batch push"};
    if constexpr (Kind == OpKind::SpscTrip) return ::fixy::TextView{"spsc trip"};
    if constexpr (Kind == OpKind::StreamPush) return ::fixy::TextView{"stream push"};
    if constexpr (Kind == OpKind::StreamBatchPush) return ::fixy::TextView{"stream batch push"};
    if constexpr (Kind == OpKind::StreamTrip) return ::fixy::TextView{"stream trip"};
    if constexpr (Kind == OpKind::MpmcPush) return ::fixy::TextView{"mpmc push"};
    if constexpr (Kind == OpKind::MpmcPackedPush) return ::fixy::TextView{"mpmc packed push"};
    if constexpr (Kind == OpKind::MpmcBatchPush) return ::fixy::TextView{"mpmc batch push"};
    if constexpr (Kind == OpKind::MpmcFanInPush) return ::fixy::TextView{"mpmc fan-in push"};
    if constexpr (Kind == OpKind::MpmcReferencePush) return ::fixy::TextView{"mpmc reference push"};
    return ::fixy::TextView{"spsc reference push"};
}

// The words of the place of the consumer of a row, in the name of its report
// and in its line.
[[nodiscard]] ::fixy::TextView place_words_of(ConsumerPlace place) noexcept {
    if (place == ConsumerPlace::OtherL3) return ::fixy::TextView{", consumer in another L3"};
    if (place == ConsumerPlace::AcrossL3) return ::fixy::TextView{", across L3 groups"};
    return ::fixy::TextView{};
}

// The name of the latency report of an op in a row, with the count of the
// threads of the row and the place of its consumer, such as
// "spsc push [latency of one op, 2 threads, consumer in another L3]".  Each
// row gives a report, so each report of the JSON tail has a name of its own.
template <OpKind Kind>
[[nodiscard]] bench::Run run_of(ThreadCount threads, ConsumerPlace place) {
    ::fixy::TextView const where = place_words_of(place);
    ::fixy::FixedText<96> name{};
    static_cast<void>(
        ::fixy::format(name, "{} [latency of one op, {} threads{}]", name_of<Kind>(), threads.raw(), where)
            .expect("the name of a latency report fits in 96 characters"));
    return bench::Run{name};
}

// The first CPU of the spread outside the L3 group of the CPU of slot 0, or
// none when sysfs gives no group or the spread holds no such CPU.
// Complexity: linear in the slots of the spread.
[[nodiscard]] ::fixy::Option<::fixy::CpuIndex> other_l3_cpu_of(bench::Spread const& spread) noexcept {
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

// The place of a row of `threads` threads whose consumer runs on its last
// slot: LastSlot when each slot of the row is in the L3 group of the CPU of
// slot 0, and AcrossL3 when a slot of the row is outside that group, as on a
// claim that spans the groups.  A spread with no group in sysfs gives
// LastSlot.  Complexity: linear in the slots of the row.
[[nodiscard]] ConsumerPlace last_slot_place_of(bench::Spread const& spread, ThreadCount threads) noexcept {
    CRUCIBLE_LET_ELSE(main_cpu, spread.of_slot(bench::kMeasuringSlot), ConsumerPlace::LastSlot);
    ::fixy::AffinityMask const group = bench::read_l3_group(main_cpu);
    if (group.is_empty()) return ConsumerPlace::LastSlot;
    for (std::uint32_t slot = 1; slot < threads.raw() && slot < spread.count(); ++slot) {
        for (::fixy::CpuIndex const cpu : spread.of_slot(bench::ThreadSlot{slot})) {
            if (!group.holds(cpu)) return ConsumerPlace::AcrossL3;
        }
    }
    return ConsumerPlace::LastSlot;
}

// The CPU of a slot of a row.  The consumer of a row of the place OtherL3
// runs on the CPU that other_l3_cpu_of gives.
[[nodiscard]] ::fixy::CpuIndex cpu_of_slot(bench::Spread const& spread, bench::ThreadSlot slot, Role role,
                                           ConsumerPlace place) noexcept {
    if (role == Role::Consumer && place == ConsumerPlace::OtherL3) {
        return other_l3_cpu_of(spread).expect("a row of a consumer in another L3 group has such a CPU");
    }
    return spread.of_slot(slot).expect("a row has at most the slots of the spread");
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[rows-bare-rings]: the rows of the bare rings run their workers on std::jthread")
namespace {

// The workers of one row, one std::jthread for each slot from slot 1 on (the
// raw workers).  A worker pins itself to the CPU of its slot before it runs,
// and keeps the pin for its life, so it restores no affinity.  The join waits
// for each worker, and the end of the row calls it after the stop.
class RawWorkers {
public:
    template <OpKind Kind>
    void start(RowHome& home, bench::Spread const& spread, ThreadCount threads, ConsumerPlace place) {
        std::uint32_t const first_consumer_slot = threads.raw() - consumers_of<Kind>(threads);
        for (std::uint32_t slot = 1; slot < threads.raw(); ++slot) {
            Role const role = slot >= first_consumer_slot ? Role::Consumer : Role::Producer;
            LineIndex const line_index = LineIndex::check(slot).expect("a slot of a row is below kMaxThreads");
            ::fixy::CpuIndex const cpu = cpu_of_slot(spread, bench::ThreadSlot{slot}, role, place);
            Seat const seat = role == Role::Producer ? seat_of<Kind>(bench::ThreadSlot{slot}, threads) : Seat{};
            // Each worker writes only the line of its own slot, through the frames of its loop.
            threads_[slot] = std::jthread{[&home, line_index, role, cpu, seat]() noexcept {
                bench::pin_calling_thread_to(cpu).expect("the pin of a worker to the CPU of its slot");
                if (role == Role::Consumer) {
                    run_consumer<Kind>(home, line_index);
                } else {
                    run_producer<Kind>(home, line_index, seat);
                }
            }};
        }
    }

    void join() noexcept {
        for (std::jthread& thread : threads_) {
            if (thread.joinable()) thread.join();
        }
    }

private:
    std::array<std::jthread, kMaxThreads> threads_{};
};

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// The window and the latency of the main thread, and the result of the row.
// It stops the row at its end, so each worker ends its loop.  The caller then
// joins the workers.  The main thread runs its op while it waits for the
// counts of a worker.  A producer worker publishes its counts only after its
// last batch of kOpsPerCheck ops.  In a lanes op, that batch can wait for room
// until the consumer takes the next item of the lane of the main thread (the
// stall of fixy/concurrent/LaneRing.h), so a main thread that waits with no
// push holds the row for ever.
template <OpKind Kind, class Op>
[[nodiscard]] RowResult finish_row(RowControl& control, ThreadCount threads, ConsumerPlace place,
                                   ::fixy::CpuIndex main_cpu, Op const& op) {
    Window const window = run_window_loop<Kind>(control, op, main_cpu);
    ::fixy::FixedArray<std::uint64_t, bench::kWindows> ops = window.ops;
    for (std::uint32_t slot = 1; slot < threads.raw(); ++slot) {
        ThreadLine const& line = line_of(control, bench::ThreadSlot{slot});
        while (!line.is_published.load_acquire())
            op();
        for (WindowIndex const index : ops.indices()) {
            std::uint64_t const added = line.window_ops.at(index).load_acquire();
            ops.set(index, ops.at(index) + added);
        }
    }

    std::uint64_t all_ops = 0;
    std::uint64_t all_wall_ns = 0;
    ::fixy::FixedArray<double, bench::kWindows> window_mops{};
    for (WindowIndex const index : ops.indices()) {
        std::uint64_t const wall_ns = window.wall_ns.at(index);
        all_ops += ops.at(index);
        all_wall_ns += wall_ns;
        double const mops =
            wall_ns == 0 ? 0.0 : static_cast<double>(ops.at(index)) * 1000.0 / static_cast<double>(wall_ns);
        window_mops.set(index, mops);
    }

    RowResult result{.threads = threads,
                     .place = place,
                     .centi_mops = all_wall_ns == 0 ? 0 : all_ops * 100000 / all_wall_ns,
                     .windows = bench::spread_of_windows(window_mops.view()),
                     .paused_windows = bench::detail::paused_windows_of(window.lost_ns.view(), window.pause.basis),
                     .window_pause = window.pause};
    result.latency = run_of<Kind>(threads, place)
                         .core(main_cpu)
                         .batch(1)
                         .samples(kLatencySamples)
                         .warmup(kLatencyWarmup)
                         .max_wall_ms(kLatencyMs)
                         .measure([&op] { op(); });
    if (threads.raw() <= 16) bench::print_thread_cpus("the row");
    control.phase.phase.store_release(Phase::Stop);
    return result;
}

// The end of each lane of a lanes op past the producers of the row, so the
// turn of the consumer holds only the lanes of the producers (the lanes).  The
// main thread runs it before the workers start.  Complexity: linear in the
// lanes.
template <OpKind Kind>
void end_lanes_past_the_producers(RowState& state, ThreadCount threads) noexcept {
    if constexpr (kIsLanes<Kind>) {
        std::uint32_t const producers = threads.raw() - 1;
        for (BenchLaneIndex const lane : ::fixy::IndexRange<static_cast<std::size_t>(kBenchLanes)>{}) {
            if (lane.raw() >= producers) state.lanes.end_lane(LanesOwner::lane(lane));
        }
    }
}

// Runs one row of an op on the first threads.count slots of the spread.  The
// state of a row holds each ring, more than half a megabyte, so it lives on the
// heap and not on the stack of the main thread.  The row runs in the frame of
// its Box, and each worker joins in the body.  The result owns its reports, so
// it is no result of a frame: the body moves it into result.
template <OpKind Kind>
[[nodiscard]] RowResult run_row(bench::Spread const& spread, ThreadCount threads, ConsumerPlace place) {
    ::fixy::Box<RowHome> boxed = ::fixy::mint_box<RowHome>(eff::testing::test().alloc);
    RowResult result{};
    boxed = ::fixy::with_mut(std::move(boxed), [&spread, threads, place, &result](RowHome& home) noexcept {
        RowState& state = home.state;
        for (::fixy::Index<kBatch> const index : state.batch.indices())
            state.batch.set(index, Item{index.raw() + 1});
        end_lanes_past_the_producers<Kind>(state, threads);
        // The producers of a merge reference row are the slots before the
        // last one, the consumer, and each gets its token before its thread
        // starts.
        if constexpr (Kind == OpKind::MergeReferencePush || Kind == OpKind::MergeReferenceBatchPush) {
            home.references.merge.prepare(threads.raw() - 1);
        }
        RawWorkers workers{};
        workers.start<Kind>(home, spread, threads, place);
        while (state.ready.value.load_acquire() + 1 < threads.raw())
            CRUCIBLE_SPIN_PAUSE;

        Seat const own_seat = seat_of<Kind>(bench::kMeasuringSlot, threads);
        ::fixy::CpuIndex const main_cpu =
            spread.of_slot(bench::kMeasuringSlot).expect("a row has the slot of the main thread");
        if constexpr (kIsMergeRing<Kind>) {
            // The main thread holds its lane until each worker has joined.
            MergeOwner::Ring::LaneLease lease = claim_merge_lane(state);
            result =
                finish_row<Kind>(state, threads, place, main_cpu, [&state, &lease] [[gnu::always_inline]] () noexcept {
                    push_merge_batch(state, lease);
                });
            workers.join();
            std::move(lease).release();
        } else {
            auto side = open_producer_side<Kind>(state, own_seat);
            result = finish_row<Kind>(
                state, threads, place, main_cpu, [&home, &own_seat, &side] [[gnu::always_inline]] () noexcept {
                    run_op<Kind>(home, ::fixy::index<bench::kMeasuringSlot.raw()>(), own_seat, side);
                });
            workers.join();
        }
    });
    return result;
}

// The tag of the root of the channel of a permissioned row.  Each row mints
// its root in its body, so the brand of the root stays in the scope that made
// it.
struct PermissionedRowTag final {};

// The form of the channel of a permissioned op.
template <OpKind Kind>
inline constexpr ::fixy::concurrent::ChannelForm kRowForm =
    Kind == OpKind::LanesPermissionedPush ? ::fixy::concurrent::ChannelForm::lanes
                                          : ::fixy::concurrent::ChannelForm::merge;

// The channel of a permissioned row of Threads threads and a root of type
// Root: a merge channel or a lanes channel, each with one lane of
// kLaneCapacity cells for each producer, so the two rows hold the same cells.
template <OpKind Kind, std::uint32_t Threads, class Root>
struct RowChannel {
    using type = ::fixy::concurrent::channel_t<Item, kLaneCapacity, Root, ::fixy::concurrent::LaneCount{Threads - 1}>;
};

// The token of the producer of a slot of a merge row: none, because the pool
// of a merge lends a share to each producer.  The producer of a slot of a
// lanes row takes the token of its lane.
struct NoSlotToken final {};

// Opens the producer frame of a slot of a permissioned row, and runs the body
// on its handle: a share that the pool of a merge lends, or the lane of the
// token of the slot of a lanes channel.  The caller writes the body at the
// call, and the frame door owns it.  No exclusive is out in the bench, so an
// empty lend ends the process.  The handle ends at the end of the frame: a
// share goes back to the pool, and the end of a lane ends the lane.
template <OpKind Kind, class Channel, class SlotToken, class Body>
void with_slot_producer(Channel& channel, SlotToken&& token, Body&& body) noexcept {
    eff::cap::Nondet const nondet = eff::testing::test().nondet;
    if constexpr (Kind == OpKind::LanesPermissionedPush) {
        static_cast<void>(channel);
        auto lent = ::fixy::concurrent::with_producer(nondet, std::move(token), std::forward<Body>(body));
        static_cast<void>(std::move(lent).expect("the channel lends the lane of a slot while no exclusive is out"));
    } else {
        static_cast<void>(token);
        auto lent = ::fixy::concurrent::with_producer(channel, nondet, std::forward<Body>(body));
        static_cast<void>(std::move(lent).expect("the channel lends a producer while no exclusive is out"));
    }
}

// The options of the worker of a slot of a permissioned row: its name and the
// CPU of the slot.
[[nodiscard]] ::fixy::thread::ThreadOptions beside_options(bench::Spread const& spread,
                                                           bench::ThreadSlot slot) noexcept {
    return ::fixy::thread::ThreadOptions{
        .name = "scaling-beside",
        .affinity = ::foundation::algebra::lattices::mask_of_cpu(
                        spread.of_slot(slot).expect("a row has at most the slots of the spread"))
                        .expect("a CPU of a spread has a mask"),
    };
}

// Runs the measure of the main thread with one worker for each body, on the
// slots from slot on, in the order of the bodies (the permissioned rows).  The
// continuation of each run_beside starts the next worker, so the measure runs
// in the continuation of the last one, and each worker joins when the call
// returns.
template <class Measure>
[[nodiscard]] RowResult run_beside_workers(bench::Spread const& /*spread*/, bench::ThreadSlot /*slot*/,
                                           Measure& measure) noexcept {
    return measure();
}

template <class Measure, class Body, class... Rest>
[[nodiscard]] RowResult run_beside_workers(bench::Spread const& spread, bench::ThreadSlot slot, Measure& measure,
                                           Body body, Rest... rest) noexcept {
    bench::ThreadSlot const next{slot.raw() + 1};
    auto values = ::fixy::thread::run_beside(Starter{eff::testing::bg()}, beside_options(spread, slot), std::move(body),
                                             [&spread, next, &measure, ... moved = std::move(rest)]() mutable noexcept {
                                                 return run_beside_workers(spread, next, measure, std::move(moved)...);
                                             })
                      .expect("the thread door starts a worker of a row");
    return std::move(values.at(::foundation::core::index<1>()));
}

// The workers of run_counted_workers, at most: a row of 16 threads has 15
// threads beside the main thread.
constexpr std::size_t kMaxCountedWorkers = 15;

// Runs the measure of the main thread beside count workers on the slots from
// slot 1 on.  Each worker calls the one shared worker with the line of its
// slot, so the count of the threads is no count of types.  A type for each
// thread of each row makes the compile of this unit minutes longer.  The spread
// does not give its CPUs in ascending order, so each worker pins itself to the
// CPU of its slot before it runs.
template <class Worker, class Measure>
[[nodiscard]] RowResult run_counted_workers(bench::Spread const& spread, std::uint32_t count, Worker const& worker,
                                            Measure& measure) noexcept {
    ::fixy::FixedList<::fixy::CpuIndex, kMaxCountedWorkers> cpus{};
    for (std::uint32_t slot = 1; slot <= count; ++slot) {
        static_cast<void>(
            cpus.append(spread.of_slot(bench::ThreadSlot{slot}).expect("a row has at most the slots of the spread"))
                .expect("a counted row has at most kMaxCountedWorkers workers"));
    }
    return ::fixy::thread::run_beside_each(
               Starter{eff::testing::bg()}, ::fixy::thread::ThreadOptions{.name = "scaling-beside"},
               ::fixy::thread::BesideCount<kMaxCountedWorkers>::check(count).expect(
                   "a counted row has at most kMaxCountedWorkers workers"),
               [cpus, worker](::fixy::thread::BesideIndex index) noexcept {
                   bench::pin_calling_thread_to(*cpus.get(index.raw()).expect("each worker has a CPU"))
                       .expect("the pin of a worker to the CPU of its slot");
                   worker(LineIndex::check(index.raw() + 1).expect("a slot of a row is below kMaxThreads"));
               },
               [&measure]() noexcept { return measure(); })
        .expect("the thread door starts the workers of a row");
}

// The items of each batch push of a permissioned row.  No thread writes them.
constexpr ::fixy::FixedArray<Item, kBatch> kPermissionedBatch{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

// One push of a producer end of a permissioned row, which waits while its lane
// is full: one item, or a whole batch.  Each batch push drops the items that
// went in from the rest, so the op pushes until the rest is empty.
template <OpKind Kind, class Producer>
[[gnu::always_inline]] inline void push_permissioned(RowControl const& control, Producer& end) noexcept {
    if constexpr (Kind == OpKind::MergePermissionedBatchPush) {
        ::fixy::View<Item const> rest = kPermissionedBatch.view();
        push_waiting(control, [&end, &rest]() noexcept {
            static_cast<void>(end.try_push_batch(rest));
            return rest.size() == 0;
        });
    } else {
        push_waiting(control, [&end]() noexcept { return end.try_push(Item{1}); });
    }
}

// Opens the frame of the producer end of a worker of a permissioned row on the
// stack of the worker, and pushes into the end until the row stops.  The lend
// comes before the worker counts itself ready, so it is outside the windows.
// The end goes back to the pool of the channel at the end of its frame, and the
// end of a lane ends the lane.
template <OpKind Kind, class Channel, class SlotToken>
void run_permissioned_pusher(RowControl& control, Channel& channel, SlotToken&& token, LineIndex line) noexcept {
    with_slot_producer<Kind>(channel, std::forward<SlotToken>(token), [&control, line](auto end) noexcept {
        // Each worker writes only the line of its own slot, through the frame of its loop.
        run_producer_loop<Kind>(
            control, [&control, &end] [[gnu::always_inline]] () noexcept { push_permissioned<Kind>(control, end); },
            line);
    });
}

// The body of the producer worker of the slot Slot of a lanes row, which owns
// the token of its lane.
template <OpKind Kind, std::size_t Slot, class Channel, class SlotToken>
[[nodiscard]] auto make_beside_pusher(RowControl& control, Channel& channel, SlotToken token) noexcept {
    return [&control, &channel, token = std::move(token)]() mutable noexcept {
        run_permissioned_pusher<Kind>(control, channel, std::move(token), LineIndex{::fixy::index<Slot>()});
    };
}

// One pop of the consumer end of a permissioned row: the pop of a merge takes
// the tag of Nondet, and the pop of a lanes channel, which is in the order of
// its lanes, takes no tag.  It adds the item that it took into sum.  The batch
// receive of a merge adds the items in their cells.
template <OpKind Kind, class Consumer>
[[gnu::always_inline]] inline bool pop_permissioned(Consumer& from, std::uint64_t& sum) noexcept {
    if constexpr (Kind == OpKind::MergePermissionedBatchPush) {
        return from
            .try_receive_batch(eff::testing::test().nondet,
                               [&sum] [[gnu::always_inline]] (::fixy::View<Item const> items) noexcept {
                                   sum += sum_of(items, items.size());
                               })
            .is_ok();
    } else if constexpr (Kind == OpKind::LanesPermissionedPush) {
        ::fixy::Option<Item> item = from.try_pop();
        bool const has_item = item.is_some();
        sum += sum_of(std::move(item));
        return has_item;
    } else {
        ::fixy::Option<Item> item = from.try_pop(eff::testing::test().nondet);
        bool const has_item = item.is_some();
        sum += sum_of(std::move(item));
        return has_item;
    }
}

// The body of the consumer worker of the last slot of a permissioned row: it
// moves its end onto its own stack and pops until the row stops.
template <OpKind Kind, std::uint32_t Threads, class Consumer>
[[nodiscard]] auto make_beside_popper(RowControl& control, Consumer&& consumer) noexcept {
    return [&control, owned = std::move(consumer)]() mutable noexcept {
        auto end = std::move(owned);
        // The consumer writes only the line of its own slot, and each field of a line is an Atomic.
        // The loop borrows the end as its source, so no body holds the end, and the end drops after the loop.
        control.lines.with_element(::fixy::index<Threads - 1>(),
                                   [](ThreadLine& line) noexcept { line.is_published.store_release(true); });
        std::uint64_t const item_sum = run_consumer_loop(
            control,
            [] [[gnu::always_inline]] (auto& from, ::fixy::View<Item> /*out*/, std::uint64_t& sum) noexcept {
                return pop_permissioned<Kind>(from, sum);
            },
            end, ::fixy::View<Item>{});
        control.lines.with_element(::fixy::index<Threads - 1>(),
                                   [item_sum](ThreadLine& line) noexcept { line.cell.store_release(item_sum); });
        ::foundation::linear::drop(std::move(end));
    };
}

// One row of a permissioned channel with Threads threads: the main thread and
// the workers of slots 1 to Threads - 2 push, each through a producer handle
// that the pool lends, and the worker of the last slot pops through the
// consumer handle.  The producer of slot k of a lanes channel pushes into
// lane k.  Each worker owns its end in its own frame, so no end shares a line
// with an object that the main thread writes.  The channel of a row lives in
// the frame of the row, and the row is not inline, so the stack holds the
// channel of one row at a time and not the channels of each count of threads.
//
// The frame of the producer of the main thread opens first, and the consumer
// frame opens in its body, so each end of the main thread lives until each
// worker has joined.  The workers start and join in the inner body.  A report
// owns its samples, so the row is no result of a frame: the inner body moves
// it into result.
template <OpKind Kind, std::uint32_t Threads, std::size_t... Producers, class Channel, class ConsumerToken,
          class MainToken, class... WorkerTokens>
[[nodiscard]] RowResult
run_permissioned_row_on(bench::Spread const& spread, std::index_sequence<Producers...> /*pushers*/, Channel& channel,
                        ConsumerToken consumer_perm, MainToken main_token, WorkerTokens... worker_tokens) {
    RowControl control{};
    ::fixy::CpuIndex const main_cpu =
        spread.of_slot(bench::kMeasuringSlot).expect("a row has the slot of the main thread");
    ConsumerPlace const place = last_slot_place_of(spread, ThreadCount{Threads});
    RowResult result{};
    with_slot_producer<Kind>(
        channel, std::move(main_token),
        [&control, &spread, &channel, &result, main_cpu, place, consumer_perm = std::move(consumer_perm),
         ... worker_tokens = std::move(worker_tokens)](auto producer) mutable noexcept {
            ::fixy::concurrent::with_consumer(
                channel, std::move(consumer_perm),
                [&control, &spread, &channel, &result, &producer, main_cpu, place,
                 ... worker_tokens = std::move(worker_tokens)](auto consumer) mutable noexcept {
                    auto push = [&control, &producer] [[gnu::always_inline]] () noexcept {
                        push_permissioned<Kind>(control, producer);
                    };
                    auto measure = [&control, &push, main_cpu, place]() noexcept {
                        while (control.ready.value.load_acquire() + 1 < Threads)
                            CRUCIBLE_SPIN_PAUSE;
                        return finish_row<Kind>(control, ThreadCount{Threads}, place, main_cpu, push);
                    };
                    if constexpr (Kind == OpKind::LanesPermissionedPush) {
                        result = run_beside_workers(
                            spread, bench::ThreadSlot{1}, measure,
                            make_beside_pusher<Kind, Producers + 1>(control, channel, std::move(worker_tokens))...,
                            make_beside_popper<Kind, Threads>(control, std::move(consumer)));
                    } else {
                        auto measure_beside_pushers = [&control, &spread, &channel, &measure]() noexcept {
                            return run_counted_workers(
                                spread, Threads - 2,
                                [&control, &channel](LineIndex line) noexcept {
                                    run_permissioned_pusher<Kind>(control, channel, NoSlotToken{}, line);
                                },
                                measure);
                        };
                        result = run_beside_workers(spread, bench::ThreadSlot{Threads - 1}, measure_beside_pushers,
                                                    make_beside_popper<Kind, Threads>(control, std::move(consumer)));
                    }
                });
        });
    return result;
}

// The channel of the row and the token of each producer: the lanes channel and
// the first set of its tokens, one for each producer slot, or the merge
// channel and no token.
template <OpKind Kind, std::uint32_t Threads, std::size_t... Producers>
[[nodiscard, gnu::noinline]] RowResult run_permissioned_row(bench::Spread const& spread,
                                                            std::index_sequence<Producers...> pushers) {
    auto root =
        perm::mint_permission_root<::fixy::concurrent::channel_tag::Whole<kRowForm<Kind>, PermissionedRowTag>>();
    using Channel = typename RowChannel<Kind, Threads, decltype(root)>::type;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<typename Channel::producer_tag, typename Channel::consumer_tag>(std::move(root));
    if constexpr (Kind == OpKind::LanesPermissionedPush) {
        auto parts = ::fixy::concurrent::mint_lanes_channel<Channel>(std::move(producer_root));
        auto [main_token, ... worker_tokens] = parts.take_lanes().expect("the first take gives the first set");
        return run_permissioned_row_on<Kind, Threads>(spread, pushers, parts.channel(), std::move(consumer_perm),
                                                      std::move(main_token), std::move(worker_tokens)...);
    } else {
        Channel channel{std::move(producer_root)};
        return run_permissioned_row_on<Kind, Threads>(spread, pushers, channel, std::move(consumer_perm),
                                                      NoSlotToken{});
    }
}

// The indexes of the producer workers of a lanes row of Threads threads.  The
// producers of a merge row share one body, so that row has no such index.
template <OpKind Kind, std::uint32_t Threads>
using PusherIndexes = std::make_index_sequence<Kind == OpKind::LanesPermissionedPush ? Threads - 2 : 0>;

// The permissioned row of a count of threads, or no row for a count that the
// bench builds no row of.  The type of the channel of a row holds the count of
// its lanes, so the rows take the counts 2, 4, 8 and 16.
template <OpKind Kind>
[[nodiscard]] ::fixy::Option<RowResult> run_permissioned_row_of(bench::Spread const& spread,
                                                                ThreadCount threads) noexcept {
    if (threads.raw() > spread.count()) return ::fixy::none;
    switch (threads.raw()) {
        case 2:
            return ::fixy::some(run_permissioned_row<Kind, 2>(spread, PusherIndexes<Kind, 2>{}));
        case 4:
            return ::fixy::some(run_permissioned_row<Kind, 4>(spread, PusherIndexes<Kind, 4>{}));
        case 8:
            return ::fixy::some(run_permissioned_row<Kind, 8>(spread, PusherIndexes<Kind, 8>{}));
        case 16:
            return ::fixy::some(run_permissioned_row<Kind, 16>(spread, PusherIndexes<Kind, 16>{}));
        default:
            return ::fixy::none;
    }
}

// The tags of the session of the pool rows.  Their effect rows are empty, so
// a context that holds Nondet opens a reader frame.
struct PoolRowWriterTag final {
    using permission_row = eff::Row<>;
};
struct PoolRowReaderTag final {
    using permission_row = eff::Row<>;
};

// The brand of the writer root of the session, which no pool row mints.
struct PoolRowWriterBrand final {};

// The session of a pool row over the brand of its reader root: its reader
// frame is a lend of its reader pool and the end of the share, and the
// withdraw of its reader root is the upgrade of that pool.
template <class ReaderBrand>
using PoolRowSession = ::fixy::channels::swmr_session::SwmrSession<Item, PoolRowWriterTag, PoolRowReaderTag,
                                                                   ReaderBrand, PoolRowWriterBrand>;

// One op of a pool row: a reader frame of the session with an empty body, or
// the withdraw of the reader root and its deposit when the withdraw gives it.
template <OpKind Kind, class Session>
[[gnu::always_inline]] inline void run_pool_op(Session& session) noexcept {
    ::fixy::TestRunnerCtx const reader{eff::testing::test()};
    if constexpr (Kind == OpKind::PoolLend) {
        auto const read = ::fixy::channels::swmr_session::with_reader(reader, session, [](auto /*handle*/) noexcept {});
        static_cast<void>(read.is_some());
    } else {
        auto root = session.try_withdraw_reader_root(reader);
        if (root.is_some()) session.deposit_reader_root(std::move(root).expect("the test above found the root"));
    }
}

// One pool row: the main thread and a worker on each other slot of the row run
// the op on one session, which lives in the frame of the row.  The row mints
// the reader root in its frame, so the brand of the root stays in the scope
// that made it.  The session states synchronized{}, so each worker borrows it.
template <OpKind Kind>
[[nodiscard, gnu::noinline]] RowResult run_pool_row(bench::Spread const& spread, ThreadCount threads) {
    RowControl control{};
    auto root = perm::mint_permission_root<PoolRowReaderTag>();
    PoolRowSession<::foundation::brand::brand_of_t<decltype(root)>> session{std::move(root), Item{0}};
    ::fixy::CpuIndex const main_cpu =
        spread.of_slot(bench::kMeasuringSlot).expect("a row has the slot of the main thread");
    ConsumerPlace const place = last_slot_place_of(spread, threads);
    auto op = [&session] [[gnu::always_inline]] () noexcept { run_pool_op<Kind>(session); };
    auto measure = [&control, &op, main_cpu, place, threads]() noexcept {
        while (control.ready.value.load_acquire() + 1 < threads.raw())
            CRUCIBLE_SPIN_PAUSE;
        return finish_row<Kind>(control, threads, place, main_cpu, op);
    };
    // Each worker runs the op until the row stops.
    return run_counted_workers(
        spread, threads.raw() - 1,
        [&control, &session](LineIndex line) noexcept {
            run_producer_loop<Kind>(
                control, [&session] [[gnu::always_inline]] () noexcept { run_pool_op<Kind>(session); }, line);
        },
        measure);
}

// The pool row of a count of threads, or no row for a count other than 1, 2, 4,
// 8 and 16.
template <OpKind Kind>
[[nodiscard]] ::fixy::Option<RowResult> run_pool_row_of(bench::Spread const& spread, ThreadCount threads) noexcept {
    if (threads.raw() > spread.count()) return ::fixy::none;
    switch (threads.raw()) {
        case 1:
        case 2:
        case 4:
        case 8:
        case 16:
            return ::fixy::some(run_pool_row<Kind>(spread, threads));
        default:
            return ::fixy::none;
    }
}

// The producers of a row: each thread, but the consumers.
template <OpKind Kind>
[[nodiscard]] std::uint64_t producers_of(ThreadCount threads) noexcept {
    return threads.raw() - consumers_of<Kind>(threads);
}

// The row that the efficiency of each row of an op compares with: its
// producers and its throughput in hundredths of a million items in a second.
struct EfficiencyBase {
    std::uint64_t producers = 1;
    std::uint64_t centi_mops = 0;
};

// Prints one row: its threads, the place of its consumer, its throughput, its
// efficiency over the base times the ratio of the producers, the median and
// the spread of the throughput of its windows, its pause, and the report of
// its latency.  The ratios print with two decimals, and the spread with one.
// A pause of the whole window or of one window over the bound makes the row
// not valid.
template <OpKind Kind>
void print_row(RowResult const& row, EfficiencyBase const& base) noexcept {
    std::uint64_t const ideal = base.centi_mops * producers_of<Kind>(row.threads) / base.producers;
    std::uint64_t const efficiency = ideal == 0 ? 0 : row.centi_mops * 100 / ideal;
    auto const median = static_cast<std::uint64_t>(row.windows.median * 100.0 + 0.5);
    auto const spread = static_cast<std::uint64_t>(row.windows.spread * 1000.0 + 0.5);
    bool const is_paused = row.window_pause.is_over_bound() || row.paused_windows > 0;
    ::fixy::TextView const where = place_words_of(row.place);
    bench::print("  {} threads{}: {}.{}{} Mops/s, efficiency {}.{}{}", row.threads.raw(), where, row.centi_mops / 100,
                 row.centi_mops % 100 / 10, row.centi_mops % 10, efficiency / 100, efficiency % 100 / 10,
                 efficiency % 10);
    bench::print(", {} windows: median {}.{}{} Mops/s, spread {}.{}%", row.windows.windows, median / 100,
                 median % 100 / 10, median % 10, spread / 10, spread % 10);
    bench::print(", window pause {} us, other thread delay {} us, {} paused windows{}\n",
                 row.window_pause.own_ns() / 1000, row.window_pause.other.run_delay_ns / 1000, row.paused_windows,
                 is_paused ? ::fixy::TextView{"  NOT VALID"} : ::fixy::TextView{});
    row.latency.print_text();
}

// The rows of one op: one row for each count of threads, or the two rows of
// the two places of an spsc op.  Then the line of each row.  The first row is
// the base of the efficiency.  The latency report of each row goes to
// reports, for the JSON tail of the bench.
template <OpKind Kind>
void run_op_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, ::fixy::TextView title,
                 ::fixy::FixedList<bench::Report, kMaxReports>& reports) {
    bench::print("\n=== {} ===\n", title);
    ::fixy::FixedList<RowResult, kMaxRows> rows{};
    if constexpr (kIsSpsc<Kind>) {
        if (spread.count() < 2) return;
        static_cast<void>(rows.append(run_row<Kind>(spread, ThreadCount{2}, last_slot_place_of(spread, ThreadCount{2})))
                              .expect("an op has at most kMaxRows rows"));
        if (other_l3_cpu_of(spread).is_some()) {
            static_cast<void>(rows.append(run_row<Kind>(spread, ThreadCount{2}, ConsumerPlace::OtherL3))
                                  .expect("an op has at most kMaxRows rows"));
        }
    } else if constexpr (Kind == OpKind::MergePermissionedPush || Kind == OpKind::LanesPermissionedPush
                         || Kind == OpKind::MergePermissionedBatchPush) {
        for (ThreadCount const threads : counts) {
            ::fixy::Option<RowResult> row = run_permissioned_row_of<Kind>(spread, threads);
            if (row.is_none()) continue;
            static_cast<void>(rows.append(std::move(row).expect("the test above found a row"))
                                  .expect("an op has at most kMaxRows rows"));
        }
    } else if constexpr (Kind == OpKind::PoolLend || Kind == OpKind::PoolUpgrade) {
        for (ThreadCount const threads : counts) {
            ::fixy::Option<RowResult> row = run_pool_row_of<Kind>(spread, threads);
            if (row.is_none()) continue;
            static_cast<void>(rows.append(std::move(row).expect("the test above found a row"))
                                  .expect("an op has at most kMaxRows rows"));
        }
    } else {
        for (ThreadCount const threads : counts) {
            // A row of an op with a consumer needs a producer beside its
            // consumers, and a consumer beside its producers.
            if (producers_of<Kind>(threads) == 0) continue;
            if (kHasConsumer<Kind> && consumers_of<Kind>(threads) == 0) continue;
            // A lanes op and an op of the merge ring have a lane for each
            // producer (the lanes and the merge ring), and a slow op has a
            // slow producer beside the main thread (the slow producer).
            if ((kIsLanes<Kind> || kIsMergeRing<Kind>)
                && producers_of<Kind>(threads) > static_cast<std::uint64_t>(kBenchLanes))
                continue;
            if (kHasSlowProducer<Kind> && producers_of<Kind>(threads) < 2) continue;
            static_cast<void>(rows.append(run_row<Kind>(spread, threads, last_slot_place_of(spread, threads)))
                                  .expect("an op has at most kMaxRows rows"));
        }
    }
    if (rows.size() == 0) return;
    RowResult const& first = *rows.get(0).expect("the test above found a row");
    EfficiencyBase const base{.producers = producers_of<Kind>(first.threads), .centi_mops = first.centi_mops};
    for (RowResult const& row : rows) {
        print_row<Kind>(row, base);
    }
    std::move(rows).drain([&reports](RowResult&& row) noexcept { bench::add_report(reports, std::move(row.latency)); });
}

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

// The latency reports of each row of a run.
using Reports = ::fixy::FixedList<bench::Report, kMaxReports>;

void run_groups(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts,
                ::fixy::FixedArray<bool, kGroupCount> const& groups, Reports& reports) noexcept;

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

// The rows of each group of ops that the arguments name.
void run_groups(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts,
                ::fixy::FixedArray<bool, kGroupCount> const& groups, Reports& reports) noexcept {
    auto const has_group = [&groups](OpGroup group) noexcept {
        return *groups.get(static_cast<std::size_t>(group)).expect("a group is below the count of the groups");
    };
    if (has_group(OpGroup::Add)) {
        run_op_rows<OpKind::SharedAdd>(spread, counts, "shared add: one cell for all threads", reports);
        run_op_rows<OpKind::OwnAdd>(spread, counts, "own add: one cell on its own line for each thread", reports);
        run_op_rows<OpKind::ShardedAdd>(spread, counts, "sharded add: the shard of the thread of a ShardedTally",
                                        reports);
        run_op_rows<OpKind::ShardedMax>(spread, counts, "sharded max: the shard of the thread of a ShardedMonotonic",
                                        reports);
        run_op_rows<OpKind::HdrRecord>(spread, counts, "hdr record: one HdrHistogram for all threads", reports);
        run_op_rows<OpKind::ShardedHdrRecord>(
            spread, counts, "sharded hdr record: the shard of the thread of a ShardedHdrHistogram", reports);
        run_op_rows<OpKind::PoolLend>(spread, counts, "pool lend: a share of one SharedPermissionPool and its end",
                                      reports);
        run_op_rows<OpKind::PoolUpgrade>(spread, counts, "pool upgrade: the exclusive of that pool and its deposit",
                                         reports);
        run_op_rows<OpKind::IdentityMint>(spread, counts, "identity mint: the next id of the process", reports);
        run_op_rows<OpKind::FpScope>(spread, counts, "fp scope: an FP scope in the mode of the register", reports);
        run_op_rows<OpKind::ClockRead>(spread, counts, "clock read: the mint and one read of a monotonic clock",
                                       reports);
        run_op_rows<OpKind::RegionRegister>(spread, counts, "region register: a registration and its withdrawal",
                                            reports);
    }
    if (has_group(OpGroup::Mpsc)) {
        run_op_rows<OpKind::MpscPush>(spread, counts, "mpsc push: the last thread is the one consumer", reports);
        run_op_rows<OpKind::MpscPackedPush>(spread, counts,
                                            "mpsc packed push: the ring with packed cells, one consumer", reports);
        run_op_rows<OpKind::MergePermissionedPush>(
            spread, counts, "merge permissioned push: the merge channel, a lane and each end in the body of its worker",
            reports);
        if (kHasConcurrentQueueReference) {
            run_op_rows<OpKind::MergeReferencePush>(
                spread, counts,
                "merge reference push: the pinned ConcurrentQueue of Cameron Desrochers, a token for each producer",
                reports);
        }
        run_op_rows<OpKind::MpscBatchPush>(spread, counts, "mpsc batch push: batches of 16, and batch pops of up to 64",
                                           reports);
        run_op_rows<OpKind::MergeBatchPush>(
            spread, counts,
            "merge batch push: a lane of the merge ring for each producer, batches of 16, batch pops of up to 256",
            reports);
        run_op_rows<OpKind::MergePermissionedBatchPush>(
            spread, counts, "merge permissioned batch push: the merge channel, batches of 16, a receive in place",
            reports);
        if (kHasConcurrentQueueReference) {
            run_op_rows<OpKind::MergeReferenceBatchPush>(
                spread, counts,
                "merge reference batch push: the bulk calls of the pinned ConcurrentQueue, a token for each producer",
                reports);
        }
        if (kHasMpmcQueueReference) {
            run_op_rows<OpKind::MpscReferencePush>(
                spread, counts, "mpsc reference push: the pinned MPMCQueue of Erik Rigtorp", reports);
        }
        run_op_rows<OpKind::LanesPush>(
            spread, counts, "lanes push: one SPSC lane for each producer, read in the order of the lanes", reports);
        run_op_rows<OpKind::LanesPermissionedPush>(
            spread, counts, "lanes permissioned push: the lanes channel, each end in the body of its worker", reports);
        run_op_rows<OpKind::MpscSlowPush>(spread, counts, "mpsc slow push: the mpsc push with one slow producer",
                                          reports);
        run_op_rows<OpKind::LanesSlowPush>(spread, counts, "lanes slow push: the lanes push with one slow producer",
                                           reports);
    }
    if (has_group(OpGroup::Spsc)) {
        run_op_rows<OpKind::SpscPush>(spread, counts,
                                      "spsc push: the main thread produces, with the proof of each side", reports);
        run_op_rows<OpKind::SpscBatchPush>(spread, counts, "spsc batch push: batches of 16, and batch pops of up to 64",
                                           reports);
        if (kHasSpscReference) {
            run_op_rows<OpKind::SpscReferencePush>(
                spread, counts, "spsc reference push: the pinned SPSCQueue of Erik Rigtorp", reports);
        }
        run_op_rows<OpKind::SpscTrip>(
            spread, counts, "spsc trip: one number to the other thread and its answer back, with work between",
            reports);
        run_op_rows<OpKind::StreamPush>(spread, counts, "stream push: the spsc push over lines of items", reports);
        run_op_rows<OpKind::StreamBatchPush>(spread, counts,
                                             "stream batch push: the spsc batch push over lines of items", reports);
        run_op_rows<OpKind::StreamTrip>(spread, counts, "stream trip: the spsc trip over lines of items", reports);
    }
    if (has_group(OpGroup::Mpmc)) {
        run_op_rows<OpKind::MpmcPush>(
            spread, counts, "mpmc push: the first half of the threads produce, the last half consume", reports);
        run_op_rows<OpKind::MpmcPackedPush>(
            spread, counts, "mpmc packed push: the ring with packed cells, half of the threads consume", reports);
        run_op_rows<OpKind::MpmcBatchPush>(
            spread, counts, "mpmc batch push: batches of 16, batch pops of up to 64, half of the threads consume",
            reports);
        run_op_rows<OpKind::MpmcFanInPush>(
            spread, counts, "mpmc fan-in push: the MPMC ring with the last thread the one consumer", reports);
        if (kHasMpmcQueueReference) {
            run_op_rows<OpKind::MpmcReferencePush>(
                spread, counts,
                "mpmc reference push: the pinned MPMCQueue of Erik Rigtorp, half of the threads consume", reports);
        }
    }
}

}  // namespace

int main() { return run_bench(::fixy::os::args()); }
