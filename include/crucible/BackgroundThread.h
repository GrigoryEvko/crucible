#pragma once

// The background thread of the Vigil: it drains the trace ring, finds the
// iteration boundaries, builds a trace graph for each iteration and
// publishes a region with its memory plan.
//
// The class, its payload types and the owner mailbox are here.  The thread,
// the channels, the four pipeline stages, the trace graph build and the
// memory plan are cold or background code, so they are in
// src/BackgroundThread.cpp.  Each translation unit that includes this header
// then compiles no part of the pipeline and no channel type.

#include <atomic>
#include <cstdint>
#include <type_traits>

#include <crucible/BackgroundPipelineState.h>
#include <crucible/CopiedFloors.h>
#include <crucible/CopyNotice.h>
#include <crucible/IterationDetector.h>
#include <crucible/MarkQueue.h>
#include <crucible/MetaLog.h>
#include <crucible/MerkleDag.h>
#include <crucible/RegionBase.h>
#include <crucible/RoomWait.h>
#include <crucible/RowsInFlight.h>
#include <crucible/TraceGraph.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/EpochArena.h>
#include <fixy/Mutation.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/HandleTraits.h>
#include <fixy/concurrent/StageCpus.h>
#include <fixy/concurrent/StageShape.h>
#include <fixy/handle/OneShotFlag.h>
#include <fixy/handle/Published.h>
#include <fixy/handle/ProofCell.h>
#include <fixy/handle/PublishCommit.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/StartReport.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Closure.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/core/UniqueValue.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/reflect/Mix.h>

namespace crucible {

// The literal of the spin of a wait, such as 10_us.
using ::fixy::concurrent::operator""_us;

// The limits of the memory of a background pipeline.  The owner gives them at
// construction, and they stay for the life of the pipeline.  Vigil::Config
// holds one, with these defaults.
//
//   scratch_retained  the bytes that can hold a frame in the scratch arena
//                     of the build stage when an epoch ends.  The end of an epoch
//                     gives back the frames of the pages past it that the
//                     epoch touched, with one call of the kernel
//                     (EpochArena::set_retained_limit)
//   region_store      the count of regions that the region store holds.  A
//                     publish into a full store sweeps the store one time
//                     more.  When no slot is free after that sweep, the publish
//                     discards its region and counts it
//                     (regions_dropped_full).  A store of zero regions discards
//                     each region
//   uncompiled_queue  the count of published regions that the uncompiled
//                     queue keeps.  A push into a full queue drops the oldest
//                     region.  A queue of zero regions keeps none and only
//                     counts
//
// With the default limits, the holders of the regions name at most 4 + 4 +
// 12 + 3 regions: the uncompiled queue, the transaction log of a Vigil, the
// leases of its foreground, and then the last published region, the base of
// the build stage and the handed region.  The store of 128 regions keeps a
// margin above that count.
struct PipelineLimits {
    static constexpr uint32_t DEFAULT_REGION_STORE = 128;
    // Each region of the queue keeps its whole arena, about 1,000 bytes for a usual op.  While
    // the queue fills, each build writes into pages that the process never had, and their
    // faults take more than half of the time of the build.  After that, a build gets the pages
    // of the region that left.  With a queue of 64 regions, a program with a new iteration of
    // 60,000 ops each 60 ms outran the build stage before the queue was full.  With 4, a build
    // took 23 ms in place of 62, and the program lost no op.
    static constexpr uint32_t DEFAULT_UNCOMPILED_QUEUE = 4;

    ::fixy::Quantity<::fixy::unit::Byte, size_t> scratch_retained{
        ::fixy::EpochArena<TraceScratch::Arena>::default_retained_bytes_limit};
    ::fixy::Quantity<::fixy::unit::Element, uint32_t> region_store{DEFAULT_REGION_STORE};
    ::fixy::Quantity<::fixy::unit::Element, uint32_t> uncompiled_queue{DEFAULT_UNCOMPILED_QUEUE};
};

// Why a flush gives no Unit (BackgroundThread::flush).
enum class FlushRefusal : uint8_t {
    // No pipeline thread runs, and the pipeline did not process each op that
    // the ring held at the call.  The rest of the ops stay in the ring, and a
    // later start of the pipeline reads them.
    pipeline_stopped,
    // The caller is a child of a fork, and the pipeline runs only in the parent.
    // The child has a copy of the ring, and no thread of the child reads the ops
    // of that copy.
    forked_child,
    // The host refused the pipeline the memory for one op of the ring, or for the marker
    // that counts some ops.  The ops stay where they are, and the pipeline tries again,
    // so a later flush completes when the host has memory.
    no_memory,
};

// The result of a flush: Unit when the pipeline processed each op that the
// ring held at the call.
using FlushResult = ::fixy::Result<::fixy::Unit, FlushRefusal>;

// The policy of a job of run_on_publish_stage (the closure of a job of
// BackgroundThread): the caller waits while the job runs on the thread of the
// publish stage, and the door calls the job one time.  The door asks the store
// gate in an assertion.
inline constexpr ::foundation::closure::DoorPolicy publish_job_policy{
    ::foundation::closure::Crossing::SoleThread, ::foundation::closure::QttGrade::One,
    ::foundation::closure::BodyStores::AskedByTheDoor};

namespace detail {

// True when an object of the type reaches one of the classes: through a Ref, a
// reference, a pointer or a part of a class, such as a reference to a handle
// of a thread or to a holder of it.  A class that the walk cannot read counts
// as a reach, so each door that reads the answer fails closed.  It stands
// outside BackgroundThread, whose transfer check reads each member template as
// a door.
template <std::meta::info... Classes>
[[nodiscard]] consteval bool reaches_one_of(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    return refl::any_component_satisfies<[](refl::TypeNode node) consteval {
        const std::meta::info bare = refl::bare_type(node.type);
        return ((bare == Classes) || ...) || refl::holds_unreadable_state(node);
    },
                                         refl::SpecializationRead::Instantiating>(type);
}

// The work of the publish stage on the memory of the metadata log
// (crucible/LogRest.h).
enum class LogWork : uint8_t;

}  // namespace detail

// The classes below hold the state and the messages of the pipeline.  Each one
// owns its storage, and none borrows a part of a BackgroundThread.  They stand
// outside that class, so the check of its doors reads only the nested classes
// that can write it (the nested classes of foundation/Transfer.h).

// The kinds of a reset of the recorded op stream, in the order of what the detect
// stage drops.
enum class StreamReset : uint8_t {
    // The detector keeps its ops and its history.  A rollback or a load.
    mark = 0,
    // No iteration reaches over the point, and no period breaks
    // (IterationDetector::note_gap).  A divergence of an op that reads another
    // storage than its region does: the ops before the point are ops of a program
    // with other storages and with the same period.
    gap = 1,
    // The detect stage drops its ops, and the detector refutes the period of the
    // region.  A divergence of an op that the guard refused.
    restart = 2,
};

// A point of the recorded op stream, and the kind of the reset at it.  The
// point is the count of ops that the producer put into the trace ring before
// it.  A reset applies at its point, so each op belongs to one side of it.
// Each region cut before the point is stale, and the kind tells what the detect
// stage does with its ops and with the iteration detector.
//
// One word holds the two: four times the count, plus the kind.  So the points
// order by the count, and at one count the kind that drops more comes last.
// The count stays below 2^62, which a stream of one op in each nanosecond
// reaches after 146 years.
class StreamPoint {
public:
    constexpr StreamPoint() noexcept = default;

    [[nodiscard]] static constexpr StreamPoint at(uint64_t ops_before, StreamReset kind) noexcept {
        return StreamPoint{(ops_before << 2) | uint64_t{::fixy::bit_cast<uint8_t>(kind)}};
    }
    [[nodiscard]] static constexpr StreamPoint restart_at(uint64_t ops_before) noexcept {
        return at(ops_before, StreamReset::restart);
    }
    [[nodiscard]] static constexpr StreamPoint gap_at(uint64_t ops_before) noexcept {
        return at(ops_before, StreamReset::gap);
    }
    [[nodiscard]] static constexpr StreamPoint mark_at(uint64_t ops_before) noexcept {
        return at(ops_before, StreamReset::mark);
    }

    [[nodiscard]] constexpr uint64_t ops_before() const noexcept { return word_ >> 2; }
    // The word comes only from at(), so its low bits hold a kind.
    [[nodiscard]] constexpr StreamReset kind() const noexcept {
        return (word_ & 2) != 0 ? StreamReset::restart : ((word_ & 1) != 0 ? StreamReset::gap : StreamReset::mark);
    }

    auto operator<=>(const StreamPoint&) const = default;

private:
    explicit constexpr StreamPoint(uint64_t word) noexcept : word_{word} {}

    uint64_t word_ = 0;
};

// The records of an op that the detect stage holds, in one word: the position of
// the op in the stream of records of the log, and whether its entry names its
// records there.  The entry of an op with no tensor names none, and so does the
// entry of an op whose records the log refused.  The position is then the cursor
// of the stream (DetectState::meta_cursor), so each held op has one.
class HeldRecords {
public:
    constexpr HeldRecords() noexcept = default;

    [[nodiscard]] static constexpr HeldRecords named_at(MetaIndex start) noexcept { return HeldRecords{start, 1}; }
    [[nodiscard]] static constexpr HeldRecords unnamed_at(MetaIndex cursor) noexcept { return HeldRecords{cursor, 0}; }

    // The position of the op in the stream of records.
    [[nodiscard]] constexpr MetaIndex record_start() const noexcept { return MetaIndex{word_ >> 1}; }
    // The index that the entry names, or the index none.
    [[nodiscard]] constexpr MetaIndex meta_start() const noexcept {
        return (word_ & 1) != 0 ? record_start() : MetaIndex::none();
    }

private:
    // The log gives no position at or past 2^63.  A raw entry of the ring can
    // name one, and the shift would lose its top bit, so the check stays.
    constexpr HeldRecords(MetaIndex position, uint64_t is_named) noexcept : word_{(position.raw() << 1) | is_named} {
        CRUCIBLE_PRE(position.raw() >> 63 == 0);
    }

    uint64_t word_ = 0;
};

// The ordinal of a tail in the queue of the held tails (PendingOps): the count of
// the tails before it, modulo 2^31.
enum class TailOrdinal : uint32_t {
};
inline constexpr uint32_t kTailOrdinals = uint32_t{1} << 31;

[[nodiscard]] constexpr TailOrdinal tail_ordinal_of(uint64_t position) noexcept {
    return TailOrdinal{::fixy::wrapping_narrow<uint32_t>(position) & (kTailOrdinals - 1)};
}

// The count of the tails from the ordinal earlier up to the ordinal later, modulo
// 2^31.  It is exact while fewer than 2^31 tails lie between the two.  The detect
// stage holds this bound: an op has at most one tail, and after each op the stage
// drops the ops past IterationDetector::MAX_HELD_OPS (drop_unclaimable_ops).  The
// check file of this header proves that this count of ops is below 2^31.
[[nodiscard]] constexpr uint32_t count_tails_between(TailOrdinal earlier, TailOrdinal later) noexcept {
    return ::fixy::wrapping_sub(::fixy::bit_cast<uint32_t>(later), ::fixy::bit_cast<uint32_t>(earlier))
         & (kTailOrdinals - 1);
}

// The place of a held op among the held tails, in one word: the ordinal of its
// tail, or the ordinal of the next tail for an op with no tail.
class HeldTail {
public:
    constexpr HeldTail() noexcept = default;

    // position is the position of the tail in the queue of the held tails.
    [[nodiscard]] static constexpr HeldTail at(uint64_t position) noexcept { return HeldTail{position, 1}; }
    [[nodiscard]] static constexpr HeldTail before(uint64_t position) noexcept { return HeldTail{position, 0}; }

    [[nodiscard]] constexpr TailOrdinal ordinal() const noexcept { return TailOrdinal{word_ >> 1}; }
    [[nodiscard]] constexpr bool has_tail() const noexcept { return (word_ & 1) != 0; }

private:
    constexpr HeldTail(uint64_t position, uint32_t is_own) noexcept
        : word_{(::fixy::bit_cast<uint32_t>(tail_ordinal_of(position)) << 1) | is_own} {}

    uint32_t word_ = 0;
};

// A part of the state of a pipeline that one stage owns, such as the state of
// the detect stage of BackgroundThread.  Its fields are private, and the class
// names no friend, so code reaches them only through open and read, which take
// the proof of the stage.  So a member of the owner that writes a field of the
// stage with no proof of the stage does not compile.  The fields live for the
// time of the class, and a reference of open or read lives for the time of the
// call of the stage that gave its proof.
template <class Proof, class Fields>
class StageState {
public:
    // The fields of a stage have a default value, or they take the memory that the owner
    // of the stage took from the host first.
    StageState() noexcept : fields_{} {}
    explicit StageState(TraceScratch::Backing&& backing) noexcept : fields_{std::move(backing)} {}

    [[nodiscard]] Fields& open(Proof const& /*stage*/) noexcept { return fields_; }
    [[nodiscard]] Fields const& read(Proof const& /*stage*/) const noexcept { return fields_; }

private:
    Fields fields_{};
};

// The columns of a run of ops, one row for each op: the ring entry, the
// metadata start, the scope hash, the callsite hash, the depth and the tail
// (OpTail of crucible/ScalarTail.h).  The trace build reads their view, with
// the view of the tails that the column names.
using TraceOpColumns = ::fixy::HeapColumns<TraceRing::Entry, MetaIndex, ScopeHash, CallsiteHash, OpDepth, OpTail>;
using TraceOpView = ::fixy::ColumnsView<TraceRing::Entry, MetaIndex, ScopeHash, CallsiteHash, OpDepth, OpTail>;

// What the trace build reads of a run of ops: the columns of the ops, and the tail
// of each op that has one, in the order of the ops.  The column of the tails names
// the tail of an op by its index in tails.
struct GatheredOps {
    TraceOpColumns ops{};
    ::fixy::HeapColumnsOf<::fixy::HandedOn, ScalarTail> tails{};
};

// The ops that the detect stage holds, from the oldest op that a future
// iteration can hold to the newest op, each with its tail.  They lie in three
// queues of chunks that never move (ChunkQueue of foundation/core/ChunkQueue.h):
//   ops       one row of 94 bytes for each op
//   tails     one row of 8 bytes for each tail: the position of its first scalar
//   scalars   one row of 10 bytes for each scalar of a tail: its value and its mark
//
// Each door moves an op together with its tail: a push adds the two, and a drop, a
// clear, a cut and a gather take the two away.  So the queues hold the tails of the
// held ops and no other one, and no caller names a tail.
//
// No op copies the ops before it.  A push makes at most one chunk in each queue,
// and so does the cut of an iteration, which also makes the directories of the
// three queues that it gives.  The detect stage drops each op that
// IterationDetector::oldest_claimable() passes, so after each op it holds at most
// IterationDetector::MAX_HELD_OPS ops.
//
// The cut of an iteration moves the chunks of its ops to the build stage
// (FrontBlocks::cut), and the build stage makes the columns of the trace build from
// them (try_gather).  Each of the two objects has one stage as its one user.  No door
// runs on the record path or on the replay path.
class PendingOps {
    // The rows of one chunk: 23.5 KiB of ops, 2 KiB of tails or 2.5 KiB of scalars.
    static constexpr size_t CHUNK_ROWS = 256;
    using Ops =
        ::fixy::ChunkQueue<CHUNK_ROWS, TraceRing::Entry, HeldRecords, HeldTail, ScopeHash, CallsiteHash, OpDepth>;
    using Tails = ::fixy::ChunkQueue<CHUNK_ROWS, uint64_t>;
    using Scalars = ::fixy::ChunkQueue<CHUNK_ROWS, int64_t, TailMark>;

public:
    // The blocks of a cut of the oldest ops (try_take_front_blocks), which borrow the held ops.
    class [[nodiscard]] FrontBlocks final {
    public:
        // The ops before the cut with their tails, which leave the held ops.  Their chunks
        // move, and the rows after them in the last chunk of a queue go to one new chunk.
        // Complexity: O(the chunks of the ops and of their tails).
        [[nodiscard]] PendingOps cut() && noexcept;

    private:
        friend class PendingOps;

        explicit FrontBlocks(Ops::FrontBlocks&& ops, Tails::FrontBlocks&& tails,
                             Scalars::FrontBlocks&& scalars) noexcept
            : ops_{std::move(ops)}, tails_{std::move(tails)}, scalars_{std::move(scalars)} {}

        Ops::FrontBlocks ops_;
        Tails::FrontBlocks tails_;
        Scalars::FrontBlocks scalars_;
    };

    // The empty ops.  They hold no storage before the first push.
    PendingOps() noexcept = default;

    // Adds the newest op, which has no tail.  When the heap refuses a chunk, the held ops
    // stay as they were.  Complexity: O(1), and one chunk for each CHUNK_ROWS ops.
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
    try_push(::foundation::effects::Alloc alloc, TraceRing::Entry const& entry, HeldRecords records,
             ScopeHash scope_hash, CallsiteHash callsite_hash, OpDepth depth) noexcept {
        return ops_.try_append(alloc, entry, records, HeldTail::before(tails_.end()), scope_hash, callsite_hash, depth);
    }

    // Adds the newest op with its tail.  It keeps the scalars of the tail and not
    // its position in the trace ring.  The op has its row only with its whole tail, so
    // when the heap refuses a chunk, each held op ends with its tail.  Complexity: O(the
    // scalars of the tail), and one chunk for each CHUNK_ROWS rows of a queue.
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
    try_push_tailed(::foundation::effects::Alloc alloc, TraceRing::Entry const& entry, HeldRecords records,
                    ScopeHash scope_hash, CallsiteHash callsite_hash, OpDepth depth, ScalarTail const& tail) noexcept {
        const HeldTail place = HeldTail::at(tails_.end());
        ::fixy::Result<::fixy::Unit, ::fixy::AllocError> pushed = try_append_tail_(alloc, tail);
        if (pushed.is_ok()) [[likely]]
            pushed = ops_.try_append(alloc, entry, records, place, scope_hash, callsite_hash, depth);
        if (pushed.is_err()) [[unlikely]]
            clear();
        return pushed;
    }

    // Drops the count oldest ops with their tails.  A count past size() drops each
    // op.  Complexity: one free for each chunk that ends there.
    void drop_oldest(uint64_t count) noexcept {
        ops_.drop_before(ops_.first() + ::fixy::min(count, size()));
        if (tails_.size() != 0) drop_tails_before_(tail_position_(ops_.first()));
    }

    // Drops each op and frees each chunk.
    void clear() noexcept {
        ops_.clear();
        tails_.clear();
        scalars_.clear();
    }

    [[nodiscard]] uint64_t size() const noexcept { return ops_.size(); }

    // The most bytes of the heap of at most ops held ops (foundation/alloc/Demand.h).  Each op
    // has at most one tail, and a tail has at most kScalarTailCapacity scalars.
    [[nodiscard]] static consteval ::fixy::ByteCount most_heap_bytes(::fixy::ElementCount ops) noexcept {
        const ::fixy::ElementCount scalars{::fixy::strict_mul(ops.raw(), std::size_t{kScalarTailCapacity})};
        return ::fixy::ByteCount{
            ::fixy::strict_add(::fixy::strict_add(Ops::most_heap_bytes(ops).raw(), Tails::most_heap_bytes(ops).raw()),
                               Scalars::most_heap_bytes(scalars).raw())};
    }

    // The same for some values of this class that hold at most ops held ops together.
    [[nodiscard]] static consteval ::fixy::ByteCount most_shared_heap_bytes(::fixy::ElementCount ops,
                                                                            ::fixy::ElementCount values) noexcept {
        const ::fixy::ElementCount scalars{::fixy::strict_mul(ops.raw(), std::size_t{kScalarTailCapacity})};
        return ::fixy::ByteCount{
            ::fixy::strict_add(::fixy::strict_add(Ops::most_shared_heap_bytes(ops, values).raw(),
                                                  Tails::most_shared_heap_bytes(ops, values).raw()),
                               Scalars::most_shared_heap_bytes(scalars, values).raw())};
    }

    // The position in the stream of records of the op at index, counted from the
    // oldest held op.  The index is below size().
    [[nodiscard]] MetaIndex record_start(uint64_t index) const noexcept {
        return ops_.read<RECORDS>(ops_.first() + index).record_start();
    }

    // A copy of the facts of one held op.
    struct HeldOp {
        TraceRing::Entry entry{};
        // The position of its first record, or none for an op with no tensor.
        MetaIndex meta_start = MetaIndex::none();
        ScopeHash scope_hash{};
        CallsiteHash callsite_hash{};
        OpDepth depth{};
        bool has_tail = false;
    };

    // The facts of at most ops held ops as a part that holds contents (foundation/alloc/PlaceFacts.h).
    // One stage adds the newest op and takes the oldest ones away, and the chunks grow with the ops.
    using value_type = HeldOp;
    using place_size = ::fixy::ElementCount;
    [[nodiscard]] static constexpr ::foundation::alloc::PlaceFacts place_facts_of(::fixy::ElementCount ops) noexcept {
        return ::foundation::alloc::PlaceFacts{
            .places = ops,
            .order = ::foundation::alloc::EndOrder::first_in_first_out,
            .when_full = ::foundation::alloc::FullAnswer::grows,
        };
    }

    // The op at index, counted from the oldest held op.  The index is below size().  The
    // columns of try_gather() hold the same facts, and this read needs no copy of them.  O(1).
    [[nodiscard]] HeldOp read_op(uint64_t index) const noexcept {
        const uint64_t position = ops_.first() + index;
        return HeldOp{.entry = ops_.read<ENTRY>(position),
                      .meta_start = ops_.read<RECORDS>(position).meta_start(),
                      .scope_hash = ops_.read<SCOPE_HASH>(position),
                      .callsite_hash = ops_.read<CALLSITE_HASH>(position),
                      .depth = ops_.read<DEPTH>(position),
                      .has_tail = ops_.read<TAIL>(position).has_tail()};
    }

    // The tail of the op at index, which has one (HeldOp::has_tail).  O(the scalars of the
    // tail).
    [[nodiscard]] ScalarTail read_tail_of(uint64_t index) const noexcept {
        return read_tail_(tail_position_(ops_.first() + index));
    }

    // The counts of the held tails, of their scalars and of the chunks of the
    // three queues, for the tests.
    [[nodiscard]] uint64_t tail_count() const noexcept { return tails_.size(); }
    [[nodiscard]] uint64_t scalar_count() const noexcept { return scalars_.size(); }
    [[nodiscard]] uint64_t chunk_count() const noexcept {
        return ops_.chunk_count() + tails_.chunk_count() + scalars_.chunk_count();
    }

    // The blocks that the cut of the count oldest ops with their tails needs, as the blocks
    // of a ChunkQueue: a directory for each of the three queues, and one chunk for the rows
    // after the cut in the last chunk of a queue.  The count is at most size().  No op moves
    // before the cut, so when the heap refuses one of the blocks, each op stays here.
    // Complexity: at most one chunk and one directory for each queue.
    [[nodiscard]] static ::fixy::Result<FrontBlocks, ::fixy::AllocError>
    try_take_front_blocks(PendingOps& self CRUCIBLE_LIFETIMEBOUND, ::foundation::effects::Alloc alloc,
                          uint64_t count) noexcept;
    static void try_take_front_blocks(PendingOps&&, ::foundation::effects::Alloc, uint64_t) =
        delete("the blocks of a cut borrow the held ops, and temporary ones end with the statement");

    // The columns and the tails of the ops for the trace build.  It leaves no op
    // here: each chunk ends when its rows stand in the result.  So only the rows of
    // one run, CHUNK_ROWS ops or CHUNK_ROWS tails with their scalars, and the rest
    // of their chunks take memory two times.  The position in the trace ring of each
    // tail is zero, because the build does not read it.  When the heap refuses a
    // column, the ops end with their chunks, because the work of the ops gives no
    // region then.  Complexity: O(size() and the scalars), and one allocation for
    // each column.
    [[nodiscard]] ::fixy::Result<GatheredOps, ::fixy::AllocError>
    try_gather(::foundation::effects::Alloc alloc) noexcept;

private:
    // The columns of an op, and of a scalar.
    static constexpr size_t ENTRY = 0;
    static constexpr size_t RECORDS = 1;
    static constexpr size_t TAIL = 2;
    static constexpr size_t SCOPE_HASH = 3;
    static constexpr size_t CALLSITE_HASH = 4;
    static constexpr size_t DEPTH = 5;
    static constexpr size_t VALUE = 0;
    static constexpr size_t MARK = 1;

    // The rows of the three cuts of the blocks.
    explicit PendingOps(FrontBlocks&& blocks) noexcept
        : ops_{std::move(blocks.ops_).cut()},
          tails_{std::move(blocks.tails_).cut()},
          scalars_{std::move(blocks.scalars_).cut()} {}

    // Adds the rows of the newest tail.  After a refusal the queues can hold a part of it, and the
    // caller clears them (try_push_tailed).  The body is in src/PendingOps.cpp.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError> try_append_tail_(::foundation::effects::Alloc alloc,
                                                                                    ScalarTail const& tail) noexcept;

    // The body of try_gather, which leaves the rows that it did not reach.
    [[nodiscard]] ::fixy::Result<GatheredOps, ::fixy::AllocError>
    try_fill_columns_(::foundation::effects::Alloc alloc) noexcept;

    // The position of the first tail of the ops from position on, which is a held
    // op or the end of the ops.  O(1).
    [[nodiscard]] uint64_t tail_position_(uint64_t position) const noexcept {
        if (position == ops_.end() || tails_.size() == 0) return tails_.end();
        const uint64_t first = tails_.first();
        return first + count_tails_between(tail_ordinal_of(first), ops_.read<TAIL>(position).ordinal());
    }

    // The position of the first scalar of the tails from position on, which is a
    // held tail or the end of the tails.  A cut whose tails are all empty takes no
    // scalar, so its queue of the scalars is a new one that ends at 0 (the front of a
    // queue of foundation/core/ChunkQueue.h).  The rows of its tails still hold the
    // position of the earlier queue, and the smaller one of the two is the end.  O(1).
    [[nodiscard]] uint64_t scalar_position_(uint64_t position) const noexcept {
        if (position == tails_.end()) return scalars_.end();
        return ::fixy::min(tails_.read<0>(position), scalars_.end());
    }

    // The tail at a position that the queue holds.  O(the scalars of the tail).
    [[nodiscard]] ScalarTail read_tail_(uint64_t position) const noexcept {
        ScalarTail tail{};
        const uint64_t end = scalar_position_(position + 1);
        for (uint64_t scalar = scalar_position_(position); scalar != end; ++scalar)
            tail.append_marked(scalars_.read<VALUE>(scalar), scalars_.read<MARK>(scalar));
        return tail;
    }

    // Drops each tail before position with its scalars.
    void drop_tails_before_(uint64_t position) noexcept {
        scalars_.drop_before(scalar_position_(position));
        tails_.drop_before(position);
    }

    Ops ops_{};
    Tails tails_{};
    Scalars scalars_{};
};

// The parts of one built region, each a run of the exact count in the arena of
// the region.  The build stage makes them, a message moves them to the publish
// stage, and the publish stage gives them to the region store, or frees them
// when it discards the region.  The payload walk of the pipeline channels
// reads each member (fixy/concurrent/PayloadRow.h).
//
// The runs are the runs of a parcel (foundation/core/ArenaFrame.h).  A frame
// on the arena of the region made them and sealed them with the arena, so
// each run is in that arena.  The ops point into the other runs: the tensor
// metadata, the scalars, the producer of each input, and the slot ids of the
// inputs and the outputs.  The slots are the slots of the memory plan.  The
// node of the region and its plan take the runs of the ops and of the slots.
//
// A region moves between threads (foundation/Transfer.h).  Each op points into
// the runs of its own region, which move with it, and no object outside the
// region points into them.  So the region states the property that the
// pointers of its ops hide.  The walk of the transfer properties reads a Link,
// a Ref or an ArenaRun of the DAG family in an element of the parcel as a
// borrow, also when its target is in the arena of the parcel.  A walk that
// reads such a slot of a frame as a part of the parcel replaces this mark.
//
// The arena is on the heap, so a move of the region moves no run.  The parcel
// is private, because an assignment to it would free the storage that the ops
// still name.  The region gives Views of const of its runs, and it moves only
// as a whole.  A region with a parcel comes only from the Parts of a build,
// which hold their parcel by value, and only the publish stage writes the ops
// and the slots of a region, in a frame on the parcel.  The default region
// holds no parcel, and so does a region that a move took the parts of.
class[[= ::foundation::transfer::sendable{}]] BuiltRegion {
public:
    // The arena of the region and its runs: the ops, the tensor metadata, the
    // scalars, the sources, the slot ids, the slots and the scalar tails, in
    // this order.
    using Parcel = ::foundation::core::ArenaParcel<DagArena, TraceEntry, TensorMeta, int64_t, StorageSource, SlotId,
                                                   TensorSlot, ScalarTailSlot>;
    // The seal of the runs of a parcel, which a frame of the brand Fresh gives.
    template <class Fresh>
    using Seal = ::foundation::core::ArenaSeal<DagArena, Fresh, TraceEntry, TensorMeta, int64_t, StorageSource, SlotId,
                                               TensorSlot, ScalarTailSlot>;

    BuiltRegion() noexcept = default;

    // A move takes the parcel, and leaves the source with no parcel, so each
    // View of a moved-from region is empty.  The move of an owning Option
    // leaves its source empty, so the defaulted moves take the parcel and run
    // no code of a caller beyond the move of the parcel (MoveRunsCode).
    BuiltRegion(BuiltRegion&&) noexcept = default;
    BuiltRegion& operator=(BuiltRegion&&) noexcept = default;
    BuiltRegion(BuiltRegion const&) = delete("a region owns its arena alone: a copy would free the runs two times");
    BuiltRegion&
    operator=(BuiltRegion const&) = delete("a region owns its arena alone: a copy would free the runs two times");
    ~BuiltRegion() = default;

    [[nodiscard]] ::fixy::View<TraceEntry const> ops() const noexcept { return run_view_<kOps, TraceEntry>(); }
    [[nodiscard]] ::fixy::View<TensorMeta const> metas() const noexcept { return run_view_<kMetas, TensorMeta>(); }
    [[nodiscard]] ::fixy::View<int64_t const> scalars() const noexcept { return run_view_<kScalars, int64_t>(); }
    [[nodiscard]] ::fixy::View<StorageSource const> sources() const noexcept {
        return run_view_<kSources, StorageSource>();
    }
    [[nodiscard]] ::fixy::View<SlotId const> slot_ids() const noexcept { return run_view_<kSlotIds, SlotId>(); }
    [[nodiscard]] ::fixy::View<TensorSlot const> slots() const noexcept { return run_view_<kSlots, TensorSlot>(); }
    [[nodiscard]] ContentHash content_hash() const noexcept { return content_hash_; }
    [[nodiscard]] FoldableNumericsHash numerics() const noexcept { return numerics_; }

    // The bytes of each block of the arena of the region, or zero bytes for a
    // region with no parcel.
    [[nodiscard]] ::fixy::Quantity<::fixy::unit::Byte, size_t> arena_bytes() const noexcept {
        return parcel_.match(
            [](Parcel const& parcel) noexcept {
                return ::fixy::Quantity<::fixy::unit::Byte, size_t>{parcel.retained_bytes()};
            },
            []() noexcept { return ::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{0}}; });
    }

    // The parts of one build: the parcel of the region, and the hashes of its
    // ops.  The parcel is a value, so the parts of each build hold one, and
    // the publish stage takes the parcel with no test.  The parts move between
    // threads as the region does, for the reason of the region above.
    struct[[= ::foundation::transfer::sendable{}]] Parts {
        Parcel parcel;
        ContentHash content_hash{};
        FoldableNumericsHash numerics = kDefaultNumerics;
        // The packing takes the parcel out and builds the parts again, so it states this fact too.
        SlotKeys slot_keys;
        ::fixy::FixedArray<uint8_t, 7> pad{};

        // The ops of the parcel, as the region of the parts gives them.
        [[nodiscard]] ::fixy::View<TraceEntry const> ops() const noexcept { return parcel.template view<kOps>(); }

        // The base of a compare with a later iteration.  The arena of the parcel is on the
        // heap, so the runs of the base stay where they are when the parts move.
        // The body is in src/BackgroundThreadEqualIteration.cpp.
        [[nodiscard]] RegionBase base() const noexcept;
    };

    // The bytes of the first block of the arena of each region past the bytes of its runs: at most the
    // alignment of the first element of each run, and what the make of the RegionNode and of the
    // MemoryPlan takes.  The region has a slot for its kernel, so its make takes the entry of the slot too.
    static constexpr size_t FIXED_BYTES = alignof(TraceEntry) + alignof(TensorMeta) + alignof(int64_t)
                                        + alignof(StorageSource) + alignof(SlotId) + alignof(TensorSlot)
                                        + alignof(ScalarTailSlot) + ::fixy::most_bytes_of_make<RegionNode>.raw()
                                        + ::fixy::most_bytes_of_make<MemoryPlan>.raw();
    // The bytes of the runs for a record: its copy, its source, its slot id and at most one slot.
    static constexpr size_t RECORD_BYTES =
        sizeof(TensorMeta) + sizeof(StorageSource) + sizeof(SlotId) + sizeof(TensorSlot);
    // The most bytes of the runs for an op, past those of its records: its entry, its scalars and its tail.
    static constexpr size_t MOST_OP_BYTES =
        sizeof(TraceEntry) + kScalarSlots * sizeof(int64_t) + kScalarTailCapacity * sizeof(ScalarTailSlot);

    // The most bytes of the heap of the arenas of some regions that have at most rows rows together
    // (RegionRowLimit::rows_of).  An op has at least kUsualRecords rows, so the rows bound the ops too.
    // Each record of a region is a row, so the bytes depend on no limit of the records of one op.
    [[nodiscard]] static constexpr ::fixy::ByteCount most_arena_bytes(::fixy::ElementCount rows,
                                                                      ::fixy::ElementCount regions) noexcept {
        using ::foundation::alloc::block_bytes;
        const size_t ops = rows.raw() / kUsualRecords;
        const size_t of_rows =
            ::fixy::strict_add(::fixy::strict_mul(rows.raw(), RECORD_BYTES), ::fixy::strict_mul(ops, MOST_OP_BYTES));
        const size_t of_each = FIXED_BYTES + block_bytes(::fixy::ByteCount{sizeof(::fixy::BumpArena<DagArena>)}).raw();
        return ::foundation::alloc::shared_block_bytes(
            ::fixy::ByteCount{::fixy::strict_add(of_rows, ::fixy::strict_mul(regions.raw(), of_each))}, regions);
    }

    // The region of the parts of a build, which holds their parcel.
    explicit BuiltRegion(Parts&& parts) noexcept
        : parcel_{::fixy::Option<Parcel>::some(std::move(parts.parcel))},
          content_hash_{parts.content_hash},
          numerics_{parts.numerics} {}

private:
    friend struct BackgroundThread;

    // The position of each run in the parcel.
    static constexpr size_t kOps = 0;
    static constexpr size_t kMetas = 1;
    static constexpr size_t kScalars = 2;
    static constexpr size_t kSources = 3;
    static constexpr size_t kSlotIds = 4;
    static constexpr size_t kSlots = 5;

    // The elements of run Run of the parcel, or no element for a region with
    // no parcel.
    template <size_t Run, class Element>
    [[nodiscard]] ::fixy::View<Element const> run_view_() const noexcept {
        return parcel_.match([](Parcel const& parcel) noexcept { return parcel.template view<Run>(); },
                             []() noexcept { return ::fixy::View<Element const>{}; });
    }

    // The parcel of the runs: one in the region of a build, and none in the
    // default region.
    ::fixy::Option<Parcel> parcel_{};
    ContentHash content_hash_{};
    // The numerics hash that the content hash folds.  The default region holds
    // the default numerics.
    FoldableNumericsHash numerics_ = kDefaultNumerics;
};

// A build: the trace graph, in the epoch of the scratch arena that the caller
// gave, and the parts of its region.  The graph dies with the epoch.  The
// build states the brand of the epoch, so it is a carrier of the brand, as the
// graph is.  The region does not depend on the graph.
struct BuiltTrace {
    using brand_type = TraceGraph::brand_type;
    TraceGraphRef graph;
    BuiltRegion::Parts region;
};

// What the packing of a memory plan gives beside the offsets of the slots: the
// bytes of the pool, the count of the external slots, and the device of the
// slots.  The device is the one of the first internal slot off the CPU, or the
// CPU.
struct PlanFigures {
    uint64_t pool_bytes = 0;
    uint32_t num_external = 0;
    DeviceType device_type = DeviceType::CPU;
    int8_t device_idx = -1;
    ::fixy::FixedArray<uint8_t, 2> pad{};
};

// How PlannedRegion::pack and BackgroundThread::compute_memory_plan run the
// packing: in one step, or in a step for each slot.  The two give the same
// offsets (src/PlanPacking.h).
enum class PackingSteps : uint8_t {
    whole,
    one_slot,
};

// A built region after its packing.  With figures, each internal slot of the
// region holds its offset, and the publish makes the memory plan from the
// figures in constant time.  With no figures, the region has no slot, or the
// planner refused its slots, and it gets no plan.
//
// Only the last step of a packing makes one (RegionPacker of src/PlanPacking.h).
// So no code publishes a region whose packing is not finished, and the figures
// are the ones of the slots beside them: no code puts them beside the parcel of
// a second region.
class PlannedRegion {
public:
    // Packs the slots of a built region.  A refused plan gives no figures, so
    // the region stays on eager.  Complexity: the one of
    // BackgroundThread::compute_memory_plan.
    [[nodiscard]] static PlannedRegion pack(::foundation::effects::Alloc a, BuiltRegion::Parts built,
                                            PackingSteps steps = PackingSteps::whole) noexcept;

    // Takes the region apart into its parts and the figures of its slots, for
    // the publish that makes its node.
    [[nodiscard]] ::fixy::Record<BuiltRegion::Parts, ::fixy::Option<PlanFigures>> open() && noexcept {
        return {std::move(parts_), figures_};
    }

    PlannedRegion(PlannedRegion&&) noexcept = default;
    PlannedRegion& operator=(PlannedRegion&&) noexcept = default;
    PlannedRegion(PlannedRegion const&) = delete("a region owns its arena alone: a copy would free the runs two times");
    PlannedRegion&
    operator=(PlannedRegion const&) = delete("a region owns its arena alone: a copy would free the runs two times");
    ~PlannedRegion() = default;

private:
    friend struct RegionPacker;

    explicit PlannedRegion(BuiltRegion::Parts&& parts, ::fixy::Option<PlanFigures> const& figures) noexcept
        : parts_{std::move(parts)}, figures_{figures} {}

    BuiltRegion::Parts parts_;
    ::fixy::Option<PlanFigures> figures_{};
};

// The slots of the region store of a pipeline, as the domain of their keys
// (BackgroundThread::RegionKey).
struct RegionStoreSlots final {};

// One push into the uncompiled queue, or none: the node of the region, and the
// count of the pushes before it.  Only UncompiledRegionQueue::push builds one
// with a node, no code copies it, and a move leaves the source with none.  So
// one push gives one QueuedRegion.  The memory of a published region holds the
// QueuedRegion of that region in place of a link to its node.  So each region
// of the store came from one push, and its count is the count that the push
// gave.  The node is a UniqueValue, so the defaulted moves leave the source
// with none and run no code of a caller (MoveRunsCode).
class QueuedRegion {
public:
    QueuedRegion() noexcept = default;
    QueuedRegion(QueuedRegion&&) noexcept = default;
    QueuedRegion& operator=(QueuedRegion&&) noexcept = default;
    QueuedRegion(QueuedRegion const&) = delete("one push gives one QueuedRegion");
    QueuedRegion& operator=(QueuedRegion const&) = delete("one push gives one QueuedRegion");
    ~QueuedRegion() = default;

    // The node of the region, in the arena of the region, or none.
    [[nodiscard]] RegionLink node() const noexcept { return node_.value(); }

private:
    template <class Stage, class Key>
    friend class UncompiledRegionQueue;
    explicit QueuedRegion(DagRef<RegionNode> node, uint64_t pushes_before) noexcept
        : node_{RegionLink::some(node)}, pushes_before_{pushes_before} {}

    ::foundation::core::UniqueValue<RegionLink> node_{};
    uint64_t pushes_before_ = 0;
};

// What one push into the uncompiled queue gives: the push of the region, and
// the key of the region that the push took out of the queue, or none.
template <class Key>
struct QueuePush {
    QueuedRegion queued{};
    ::fixy::Option<Key> pushed_out{};
};

// Whether the key of a region is in the list of the next sweep of the region
// store.  The flag keeps one entry for each region.
enum class SweepListing : uint8_t {
    unlisted,
    listed,
};

// The memory of one published region: its parts, its push into the
// uncompiled queue, its record, and the state of its sweep.  The publish stage
// makes the node in the arena of the parts, and the MemoryPlan there too when
// the region has slots.  Only a publish builds one, in the slot of the store
// whose key the record holds (insert_with_key of foundation/core/SlotMap.h).
//
// The node and the plan live in the arena of the parts and point into its
// runs.  The region store is private, and the publish stage is its one owner.
// A remove from the store ends the memory as a whole, so the link of the node
// ends with the arena.  The parts are one BuiltRegion, so no code assigns one
// buffer of them.
//
// Record is the record of the region, BackgroundThread::StoredRegion, which
// holds the key of the slot.  The key names the member tag of the store, which
// nests in BackgroundThread, so the memory takes the record as a parameter and
// stands outside that class (the classes above BackgroundThread).
template <class Record>
struct RegionMemoryOf {
    // The left generation of a region that is the last published region or the
    // handed region.
    static constexpr uint64_t NOT_LEFT = UINT64_MAX;

    BuiltRegion parts{};
    // The push of the region, which holds the link of its RegionNode.
    QueuedRegion queued{};
    // The record of the region, which each publication names and which the owner can
    // give to its foreground.
    Record stored;
    // The foreground generation at the first sweep that found the region
    // neither the last published region nor the handed region, or NOT_LEFT.
    uint64_t left_generation = NOT_LEFT;
    // A publish lists the key of its region for the next sweep.
    SweepListing listing = SweepListing::listed;
};

// Regions that have been published but not compiled.  This is the hand-off
// point a compiler backend attaches to, and until one exists nothing reads it.
//
// It is a bounded ring rather than a growing list for that reason: an unread
// list gains one pointer per published region and is never reclaimed, so it
// grows for the whole life of the process.  Bounding it keeps the hand-off
// point while making the retention constant.
//
// The default bound is a few regions (PipelineLimits), because each one keeps its whole
// memory.  A backend further behind than that is not catching up, and the regions it
// missed describe shapes the model has already moved past.  An iteration that is equal to
// the one before it adds no entry.
//
// The publish stage is the sole writer, and push takes its proof, the Stage.
// Each thread can read total(), size() and capacity().  at() and holds() read
// what the publish stage writes, so they take the proof of the publish stage.
// The region store keeps each region that the queue holds, so the queue keeps
// at most capacity() regions alive.
//
// No door takes a region out.  The queue holds the region of a push until
// capacity() more pushes came after it, and the count of the pushes goes on
// after a stop and a start.  So the count that a push gives tells when its
// region left the queue (holds), with no walk of the entries.  The push that
// takes a region out gives the key of that region, one time for each region.
//
// An entry holds the key of its region in the region store, and no link of
// the region.  The store owns the region, so a key of a region that the store
// released gives no value at a lookup.
template <class Stage, class Key>
class UncompiledRegionQueue {
public:
    // A queue that keeps the capacity newest regions, in entries that the
    // allocation capability allocates.  A capacity of zero keeps no region, and
    // push then only counts.  The note keeps a refusal of the host, and the queue
    // then has no entry.
    UncompiledRegionQueue(::foundation::effects::Alloc allocation,
                          ::fixy::Quantity<::fixy::unit::Element, uint32_t> capacity, ::fixy::TakeNote& note) noexcept
        : entries_{
              ::fixy::mint_heap_array(allocation, ::fixy::HeapCount<Entry>::of_width(capacity.raw()), Entry{}, note)} {}

    // Adds the region, which the region store holds under key.  It gives the
    // push of the region, and the key of the region that the entry held
    // before, which left the queue.  A queue of no entry takes no region out:
    // it held none.  Complexity: O(1).
    [[nodiscard]] QueuePush<Key> push(Stage const& stage, DagRef<RegionNode> region, Key key) noexcept {
        auto const proof = stage.template prove_sole_writer<TotalWriter>();
        const uint64_t pushes_before = total_.peek_relaxed(proof);
        const uint64_t capacity = entries_.size();
        ::fixy::Option<Key> pushed_out{};
        if (capacity != 0) {
            // The exchange takes the entry by value and calls no body.
            pushed_out = entries_.exchange(pushes_before % capacity, Entry{.key = ::fixy::some(key)}).key;
        }
        total_.advance_sole_writer_by_proof_from(proof, pushes_before, pushes_before + 1u);
        return QueuePush<Key>{.queued = QueuedRegion{region, pushes_before}, .pushed_out = pushed_out};
    }

    // True while the queue holds the region of the push: fewer than capacity()
    // pushes came after it.  No queue holds the region of no push.
    // Complexity: O(1).
    [[nodiscard]] bool holds(Stage const& stage, QueuedRegion const& queued) const noexcept {
        if (queued.node().is_none()) return false;
        const uint64_t pushes_after =
            total_.peek_relaxed(stage.template prove_sole_writer<TotalWriter>()) - queued.pushes_before_ - 1u;
        return pushes_after < entries_.size();
    }

    // Every region ever published, including the ones the bound dropped.
    // total() - size() is how many were dropped.
    [[nodiscard]] uint64_t total() const noexcept { return total_.get(); }

    // The count of regions that the queue keeps at most.
    [[nodiscard]] uint32_t capacity() const noexcept {
        return ::fixy::narrow<uint32_t>(entries_.size()).expect("the capacity came from a uint32_t");
    }

    [[nodiscard]] uint32_t size() const noexcept {
        const uint64_t seen = total_.get();
        return (seen < capacity()) ? static_cast<uint32_t>(seen) : capacity();
    }

    // The key of a region of the queue: age 0 is the most recently published
    // region.  The bound is size() rather than the capacity so that a fresh
    // queue cannot hand back the empty key a never-written entry still holds.
    // The clause is the in-body macro because its predicate reaches a member
    // through `this`, which a plain pre() skips when the compiler folds this
    // body.  The publish stage writes the entries with no order, so the read
    // takes the proof of the publish stage: a job of run_on_publish_stage
    // holds it, and so does its caller while no publish stage runs.  The
    // region of the key comes from the store through the view of the job
    // (PublishStageView::with_region for a read in the job, and
    // PublishStageView::keep_region for a link).
    [[nodiscard]] Key at(Stage const& /*stage*/, uint32_t age) const noexcept {
        CRUCIBLE_PRE(age < size());
        const uint64_t seen = total_.get();
        const uint64_t capacity = entries_.size();
        const ::fixy::Option<Key> key = entries_.get((seen + capacity - 1u - age) % capacity)
                                            .expect("a count modulo the capacity is below it")
                                            ->key;
        return ::fixy::Option<Key>{key}.expect("each entry below the count of the pushes holds the key of its push");
    }

private:
    // One region of the queue: the key of the region in the region store, or
    // none in an entry that no push wrote.
    struct Entry {
        ::fixy::Option<Key> key{};
    };

    ::fixy::HeapArray<Entry, ::fixy::WithHolder> entries_;
    // The publish stage is the one writer of the count (the writer of a counter
    // of fixy/Mutation.h).  The token of the stage makes the proof, and one
    // thread at a time holds the token, so push and holds read the count with
    // relaxed order, and push publishes it with a plain release store.
    struct TotalWriter final {};
    ::fixy::AtomicMonotonic<uint64_t, ::fixy::SoleWriterProof<Stage, TotalWriter>> total_ =
        ::fixy::mint_atomic_monotonic<uint64_t, ::fixy::SoleWriterProof<Stage, TotalWriter>>(0);
};

// The ops of one pop of the drain stage, one row for each op
// (TraceRing::try_pop_columns).  The columns hold exactly the popped rows, so a
// batch takes the memory of its ops, and no row of it is without a value.  The
// detect stage holds the Box of a batch as a const object, which lends no
// writer, and reads the rows.
struct BgTraceBatch {
    // The most ops of one pop, which the drain stage asks for (BackgroundThread::BATCH_SIZE).
    static constexpr ::fixy::ElementCount most_rows{std::size_t{4096}};

    TraceRing::OpColumns ops{};
};

// The work of one iteration, from the detect stage to the build stage.
struct BgBuildWork {
    // The most ops of one iteration.  The cut of the detect stage proves it
    // (try_prepare_iteration_build_work).
    static constexpr ::fixy::ElementCount most_rows{std::size_t{IterationDetector::MAX_PERIOD}};

    // The works in flight share one limit on their ops, and the bytes of some works follow from
    // their held ops (the shared limit of foundation/alloc/Demand.h).
    using shares_limit_of = WorkRowLimit;
    [[nodiscard]] static consteval ::fixy::ByteCount most_shared_heap_bytes(::fixy::ElementCount rows,
                                                                            ::fixy::ElementCount works) noexcept {
        return PendingOps::most_shared_heap_bytes(rows, works);
    }

    // A message is a commit marker alone, or an iteration with the marker of the
    // batches in front of it (BgGraphCommit).
    bool commit_only = false;
    // The ops of the batches that the marker counts, or 0 on an iteration with no
    // marker in front.
    uint32_t commit_count = 0;
    // The marks that the detect stage looked at behind these batches (BgGraphCommit).
    uint64_t looked_marks = 0;
    // The point of the last reset before the cut of this work.  Meaningless on
    // a commit-only marker, which is never dropped.
    StreamPoint reset_point{};
    // The numerics of the stream at the cut, which the build folds into the
    // region.  Meaningless on a commit-only marker, which holds the default
    // numerics.
    FoldableNumericsHash numerics = kDefaultNumerics;
    // The floor of the log: the oldest record that this work or a later one can hold
    // (DetectState::meta_floor when the detect stage made the message).  On an iteration
    // it is the first record of its own ops, because the detect stage reads it before
    // the cut.  The build stage stores it when it receives the message (CopiedFloors).
    MetaIndex meta_floor = MetaIndex{0};
    // The first tail of the log that the detect stage did not read
    // (DetectState::tail_cursor).  No work holds a tail in the log.
    TailRecord tail_floor{};
    // The floor behind an iteration: the oldest record that a later work can hold.  The next
    // message carries it again as its meta_floor, or a later one.  The build stage stores it
    // when it is through with the records of the iteration (CopyNotice).  Meaningless on a
    // commit-only marker.
    MetaIndex floor_behind = MetaIndex{0};
    // The held ops of the iteration with their tails, in the chunks that the detect
    // stage filled.  The build stage makes the columns of the trace build from them
    // (PendingOps::try_gather).  An iteration has at most
    // IterationDetector::MAX_PERIOD ops.  A commit-only marker holds no op.
    PendingOps ops{};
    // The model whose forward the iteration is (IterationDetector::end_forward).
    IterationDetector::ForwardOwner forward{};
    // A commit marker goes on in the block of its work, so a work has the size of
    // a message to the publish stage.
    ::fixy::FixedArray<uint8_t, 12> pad{};

    // The records of the held ops of an iteration, with those of its newest op: the records in
    // the stream from the start of its oldest op up to the floor behind it.  O(1).
    [[nodiscard]] uint64_t record_count() const noexcept {
        return ops.size() == 0 ? 0 : floor_behind.raw() - ops.record_start(0).raw();
    }
};

// Lifetime: a Box owns each message.  The producing stage owns the Box until
// its push, the channel holds the object after it, and the Box of the pop of
// the consuming stage ends the object once it is handled.  A region message
// owns the parts of its region, so the region memory moves with it.  A commit
// marker keeps one block from the detect stage to the publish stage: the build
// stage ends the marker that it received and builds the next one in its storage.
//
// Three shapes flow through the channel (BgGraphPublish::payload):
//   BuiltRegion::Parts   the region of an iteration, to pack and to publish
//   BgGraphCommit        a marker that carries the count of some ops
//   RepeatedRegion       an iteration that is equal to the last region in front of it in the
//                        channel (crucible/RegionBase.h).  The publish stage publishes that
//                        region again, with the reset point and the forward of the message
//
// The marker has to travel through the publish stage so that total_processed
// advances only after every region ahead of it has been published.  Bumping
// the counter at the build stage instead races the publish stage: a flush can
// return while a region is still queued, and the caller then observes a
// compiled mode with no pending region, or an active region whose plan is not
// finished.
//
// The release floors of the metadata log travel with a message only to the build
// stage.  That stage stores the floors of each message that it receives, because it
// copied the records of each work in front of the message.  The publish stage reads
// them at each turn of its loop (crucible/CopiedFloors.h).  So the regions that wait
// for that stage hold no record of the log back.
//
// One marker can count some batches.  A batch can hold one op, so with one marker
// for each batch, the markers of 64 ops would fill the channel of the build stage
// while it builds one long work, and the detect stage would then wait with an empty
// hand.  So the detect stage sends a marker only when the build stage has few
// messages left (can_marker_go of src/BackgroundThread.cpp).  Else it keeps the count
// of the ops, and the next batches join it.  Three rules hold for a kept count:
//   - The marker takes its floors when it goes, and not when a batch joins.  So its
//     floors belong to its place in the channel.
//   - No marker passes a work.  An iteration carries the kept count, with the floors
//     of the moment before its cut, and the build stage sends that marker on before it
//     builds the iteration.  So the count and the floors of the batches in front of a
//     cut do not wait for its build.
//   - A flush ends.  While the detect stage keeps a count, it parks on a word that
//     the drain stage and the build stage notify (detect_park_), and it sends the
//     marker when the build stage has few messages left, or at the end of its input.
//
// The host can refuse the message of a marker.  The detect stage then keeps the count,
// tells each flush that waits (FlushRefusal::no_memory), and tries again after a rest or
// with the next batch.  At the end of a run the count waits for the next run
// (DetectState::left_marker).
struct BgGraphCommit {
    // The marks of the front end that the detect stage looked at behind the ops, as the count of all marks
    // up to there.  The region of the last forward follows from the mark of its exit and not from an op.  So a
    // flush after an exit waits for a marker behind the look at it (BackgroundThread::flush).
    uint64_t looked_marks = 0;
    uint32_t commit_count = 0;
    uint32_t pad = 0;

    // The marker of two runs of batches that follow each other.
    [[nodiscard]] constexpr BgGraphCommit joined_with(BgGraphCommit const& later) const noexcept {
        return BgGraphCommit{.looked_marks = ::fixy::max(looked_marks, later.looked_marks),
                             .commit_count = ::fixy::strict_add(commit_count, later.commit_count)};
    }
};

// The payload of an iteration that is equal to the last region of the build stage.
struct RepeatedRegion final {};

// A message to the publish stage: the parts of a region, or a commit marker.
// A message of a region holds the parts of its build, which hold their parcel.
struct BgGraphPublish {
    // The regions that wait share one limit on their rows (the shared limit of foundation/alloc/Demand.h).
    using shares_limit_of = RegionRowLimit;
    [[nodiscard]] static consteval ::fixy::ByteCount most_shared_heap_bytes(::fixy::ElementCount rows,
                                                                            ::fixy::ElementCount messages) noexcept {
        return BuiltRegion::most_arena_bytes(rows, messages);
    }

    ::fixy::OneOf<BuiltRegion::Parts, BgGraphCommit, RepeatedRegion> payload;
    // Carried through from the BgBuildWork this came from, so a reset that
    // lands while the build stage is mid-graph is still caught here, one stage
    // later.
    StreamPoint reset_point{};
    // The model of the BgBuildWork this came from.
    IterationDetector::ForwardOwner forward{};
    // The rows of a region in front of the publish stage (RegionRowLimit::rows_of).
    // A commit marker holds 0.
    uint32_t rows = 0;
};

// The key that a BackgroundThread takes at its construction (the definition
// below).
class BackgroundThreadKey;

// The brand of the pipeline thread of a BackgroundThread.  The entry of that
// thread mints its context through the background door, and no other thread
// does.
struct PipelineThread final {};

// The context of the pipeline thread: the row of fixy::BgLoadCtx and the brand
// PipelineThread.
using PipelineCtx = ::foundation::effects::child_context_t<::fixy::BgLoadCtx, PipelineThread>;

// The brands of the four stage threads of the pipeline, one for each stage
// (the context of a stage in fixy/concurrent/StageShape.h).  The detect stage waits for the
// room of its works, and the build stage for the room of its regions (RowsInFlight).
struct DrainStage final {};
struct DetectStage final {
    using waits_on = ::fixy::concurrent::CellNames<WorkRowLimit>;
};
struct BuildStage final {
    using waits_on = ::fixy::concurrent::CellNames<RegionRowLimit>;
};
struct MakeRegionStage final {};

// The context of the thread of the stage of the tag Tag.
template <class Tag>
using PipelineStageCtx = ::fixy::concurrent::stage_context_t<PipelineCtx, Tag>;

// The context of the publish stage, which makes and publishes each region.
// The region callback and each door of the publication take it, so no link of
// the publication holds a bare background source.
using MakeRegionCtx = PipelineStageCtx<MakeRegionStage>;

// Drains the ring buffer, detects iteration boundaries and builds a trace
// graph per iteration.
//
// Scratch buffers (PtrMap, SlotInfo, Edge) are allocated once and reused, so
// the drain path performs no per-call allocation.
//
// The foreground thread and the stages of the pipeline share one object of
// this class, each stage through a Ref of its input (foundation/Transfer.h).
// Each data member that is not private is a cell or a counter that two
// threads can write, and the walk checks it.  Each private member is an
// atomic, a ring of one producer and one consumer, a field of one stage
// alone, a Ref to a side that the constructor writes, or a field that a start
// writes before the pipeline thread starts, as the comment of the member
// tells.  The fields of the detect stage and of the build stage are a
// StageState, which opens only with the proof of its stage.  A job of the
// publish stage gets the PublishStageView, not the
// class.  So the class states that two threads can write it at the same
// time.
//
// Owner of a thread
//   A BackgroundThread stands in a frame (with_background_thread) or in a
//   holder (StartedBackgroundThread).  The frame gives its body a Stopped
//   handle, and the two handles are a typestate: start() of a Stopped handle
//   gives a Running handle, and stop() of a Running handle gives a Stopped
//   handle.  Each door that writes or reads plain state from outside the
//   pipeline is a door of a handle or of the holder:
//     - Stopped: start, set_numerics, rearm_stop, run_in_row,
//       run_in_row_beside, with_trace_build_state, and the reads numerics,
//       plan_target, detector_history_count, pending_op_count and
//       build_scratch_retained_bytes.  No pipeline runs while a Stopped handle
//       lives, apart from the run of its own door run_in_row, so a door of it
//       needs no check of the run state.
//     - Running: stop.
//     - Stopped, Running and the holder: run_on_publish_stage.
//   A handle is a token of this class that does not copy, and it names the
//   thread of its frame.  Its type holds the scope brand of the frame, so no
//   handle outlives its thread.  It stays on its own thread, so no two threads
//   call a door of it.  A body, a job and a continuation of a handle reach no
//   BackgroundThread through a capture, so no door of a handle opens inside
//   another one.
//
// Shared reference
//   Each other thread has a reference to const alone.  These are its doors,
//   and each one reads and writes atomic cells and words that only the
//   constructor writes:
//     works_built, uncompiled_regions (total, size and
//     capacity), flush, count_processed_ring_ops, request_restart,
//     request_mark, request_numerics, requested_reset, applied_reset and
//     scratch_retained_limit
//   The public cells are iterations_completed, detector_snapshot,
//   total_processed and stop_requested.  A reference to const reads the first
//   three, and it can signal stop_requested.  The doors of the publish stage
//   take its proof, such as at() of the uncompiled queue, keep_region,
//   with_region, publish_region and release_meta_log_part.  compute_memory_plan is static and takes no
//   BackgroundThread, so it is no door.
struct[[= ::foundation::transfer::synchronized{}]] BackgroundThread {
    // A vendor-encoded hardware identity measured by the startup calibration
    // pass, not synthesized or defaulted.  Zero marks the pre-init state.
    using DeviceCapability = ::fixy::Tagged<uint64_t, ::fixy::tags::source::Meridian>;

    // The tag of each of the four stages of the pipeline.
    struct DrainTag {};
    struct DetectTag {};
    struct BuildTag {};
    struct PublishTag {};

    // The names of the threads of the pipeline: the pipeline thread, and its
    // four stages in the order of the pipeline.  A trace and a list of the
    // threads of the process show these names.  A name holds 15 characters at
    // most, so the stage of the publish is crucible-pub.
    static constexpr ::fixy::thread::ThreadName pipeline_thread_name{"crucible-pipe"};
    static constexpr ::fixy::thread::ThreadName drain_thread_name{"crucible-drain"};
    static constexpr ::fixy::thread::ThreadName detect_thread_name{"crucible-detect"};
    static constexpr ::fixy::thread::ThreadName build_thread_name{"crucible-build"};
    static constexpr ::fixy::thread::ThreadName publish_thread_name{"crucible-pub"};

    // The proof of a stage (its definition below), and its four instances.
    template <class Tag>
    class StageProof;
    using DrainStage = StageProof<DrainTag>;
    using DetectStage = StageProof<DetectTag>;
    using BuildStage = StageProof<BuildTag>;
    using PublishStage = StageProof<PublishTag>;

    // The handles of the owner of the thread, and the device of its plans (the
    // definitions below).
    template <::foundation::brand::IsBrand Scope>
    class Stopped;
    template <::foundation::brand::IsBrand Scope>
    class Running;
    struct PlanTarget;

    // The consumer side of the trace ring, which the drain stage opens with
    // its proof, and the consumer side of the metadata log, which the publish
    // stage opens with its proof (the held split of
    // fixy/concurrent/SpscEnds.h).  The holder of a held split of each brand
    // whose consumer proof is that stage gives such a side.
    using TraceRingSide =
        ::fixy::concurrent::SpscHeldSide<TraceRing, ::fixy::concurrent::SpscSide::consumer, DrainStage>;
    using MetaLogSide = ::fixy::concurrent::SpscHeldSide<MetaLog, ::fixy::concurrent::SpscSide::consumer, PublishStage>;

    // The member tag of the region store (region_store_), the one member of
    // the map type.  It is the brand of the store, so a key of a different
    // map type does not compile against the store.
    struct[[= ::foundation::brand::arena_member_brand{}]] RegionStoreMember final {};

    // The key of a region in the region store: the identity of the store, the
    // index of the slot and its generation.  A lookup of the key of a region
    // that the store released gives no value.  The publish stage owns the
    // store, so only a door that takes its proof looks a key up.
    using RegionKey = ::fixy::SlotKey<RegionStoreSlots, RegionStoreMember>;

    // The word of a key of a region: the index of its slot and its generation,
    // with no identity of the store.  A thread that does not own the store,
    // such as the foreground, names a region of the store by its word, and
    // the sweep compares the word of each key with the words that the owner
    // holds.
    using RegionWord = RegionKey::word_type;

    // A region of the store: its key and its node.  Only a publish builds one, so the
    // record names a region.  The region store holds the record with its region, so the
    // address of the record lives as long as the region.  No code writes the record or its
    // region after that, so the record names a const region, and a reader on another thread
    // reads the two at any time.
    struct StoredRegion {
        RegionKey key;
        DagRef<RegionNode const> region;
    };

    // One publication, which the region callback gets for the time of its call.  A region has
    // one publication for each iteration that it stands for: the one of its build, and one
    // for each later iteration that is equal to it (publish_again_).  The reset point and the
    // forward belong to the iteration and not to the region, so a reader that needs them
    // after the call copies them.
    struct PublishedRegion {
        RegionKey key;
        DagRef<RegionNode const> region;
        // The record of the region in the store.
        ::fixy::Ref<StoredRegion const> stored;
        // The point of the last reset that the detect stage applied before the first op of
        // the iteration.
        StreamPoint reset_point{};
        // The model whose forward the iteration is (BgBuildWork::forward).
        IterationDetector::ForwardOwner forward{};
    };

private:
    // The consumer sides of the trace ring and of the metadata log.  The
    // constructor sets the two, and no code changes them.  The holder of the
    // two splits keeps them alive while this object lives (the order rule of
    // the constructor).  The drain stage opens the side of the ring, the
    // publish stage opens the side of the log, and the build stage and a
    // flush read the owner of each side through a const frame.
    ::fixy::Ref<TraceRingSide> const ring_;
    ::fixy::Ref<MetaLogSide> const meta_log_;

    // A start writes the four before it starts the pipeline thread.
    int32_t rank_ = -1;
    int32_t world_size_ = 0;
    DeviceCapability device_capability_{};
    // The CPU of the thread that started the pipeline, the producer of the
    // ring, as the start read it, or the empty mask when the kernel gave no
    // CPU.  No stage pins to it, because a stage that wakes on the CPU of the
    // producer takes its time from each op that the producer records.
    ::foundation::algebra::lattices::AffinityMask producer_cpus_{};
    // The claim of the CPU of the producer in the table of claimed CPUs of the
    // process, from a start to its stop.  The producer spins on the hot path,
    // so a pool that claims its cores (claim_pool_cores of
    // fixy/concurrent/WorkerPlan.h) keeps off the core of this CPU.  The claim
    // of no CPU when the start read no CPU or another claim held the CPU.
    ::fixy::concurrent::CpuSetClaim producer_claim_ = ::fixy::concurrent::CpuSetClaim::none();

    // True when the pipeline has a reserved core of the process for each
    // stage, beside the producer (has_reserved_core_for_each_stage of
    // fixy/concurrent/Pipeline.h), so an idle stage spins before it parks.
    // When it is false, a stage can share a CPU with another
    // thread or another process, and an idle stage parks with no spin.  The
    // pipeline thread writes it before it starts the stage threads, and each
    // stage thread reads it.
    ::fixy::Atomic<bool> can_stages_spin_{false};

    // True when the pipeline can have a core for each stage, beside the producer,
    // that other processes can use too (has_core_for_each_stage of
    // fixy/concurrent/Pipeline.h).  When it is false, the publish stage makes no page
    // of the metadata log beside a large build, because it would take the time of the
    // build stage (crucible/LogRest.h).  The pipeline thread writes it before it
    // starts the stage threads, and each stage thread reads it.
    ::fixy::Atomic<bool> has_core_for_each_stage_{false};

    // The budget of the spin of the drain stage that a test fixed
    // (Stopped::fix_drain_budget), or none: the drain then takes the budget
    // of the record path (drain_budget_of of src/BackgroundThread.cpp).  The
    // owner writes it while no pipeline runs, and the drain stage reads it at
    // its start, after the start of its thread.
    ::fixy::Option<::foundation::os::WaitBudget> drain_budget_{};

    // The rest of the drain stage that a test fixed (Stopped::fix_drain_rest), or none: a stage
    // with a CPU of its own then rests for kDrainRest (src/BackgroundThread.cpp).  The owner writes
    // it as drain_budget_.
    using DrainRest = ::fixy::Quantity<::fixy::unit::Nanosecond, uint64_t>;
    ::fixy::Option<DrainRest> drain_rest_{};

    // The parks of the drain stage that a record ended (drain_record_wakes).
    // The drain stage is the one writer.
    ::fixy::AtomicMonotonic<uint64_t> drain_record_wakes_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);

    // The tail of the ring at the construction: the count of the ops that
    // the ring gave to an earlier consumer, such as an earlier
    // BackgroundThread.  total_processed counts only the ops of this object,
    // so a flush adds this base (count_processed_ring_ops).  Only the
    // constructor writes it, while no consumer of the ring runs, so each thread
    // reads it.
    uint64_t const ring_base_ = 0;

public:
    // Proof that the caller is the stage of Tag and owns the state of that
    // stage.  The proof of the drain stage opens the consumer side of the
    // trace ring, and only the drain stage builds one, for the frame of each
    // pop.  The proof of the detect stage and of the build stage opens the
    // state of that stage (detect_state_ and build_state_).  The proof of the
    // publish stage opens the state that the region callback writes.
    //
    // Only this class builds one, and it builds a fresh one for each call
    // that runs on the owning thread: the function of a stage, the region
    // callback, and each job that run_on_publish_stage posts.  While no
    // pipeline runs, a handle of the owner builds one for its caller, who then
    // owns the state of the stage.  The callee takes a reference to a
    // temporary that its call builds, so the proof dies when the call
    // returns.  A callee that keeps the address of its proof then keeps an
    // invalid pointer, and no later use of it is legal C++.  While no
    // publish stage runs, run_on_publish_stage builds one for its caller,
    // who then owns that state.  The class cannot be
    // copied or moved, so a thread cannot pass it to another thread by
    // value, and it is not trivially copyable and not an implicit-lifetime
    // type, so no bit_cast and no lifetime start over bytes can make one.
    //
    // This is the ownership half of concurrent separation logic (O'Hearn,
    // Resources, Concurrency and Local Reasoning, 2007).  One thread owns
    // the resource, the frame rule keeps every other thread out of it, and
    // ownership moves by a message to the owner, never by sharing.
    //
    // The proof belongs to the thread that owns the state, so it states
    // thread_bound{}, and no two threads read one proof, so it states
    // not_shareable{} (foundation/Transfer.h).  No checked door then carries
    // a proof, or a reference to one, to another thread.  The check file of
    // this header states the facts of each instance.
    template <class Tag>
    class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] StageProof {
        StageProof() noexcept {}
        friend struct BackgroundThread;

    public:
        // The publish stage writes a region for the last time before it makes
        // the region visible, so its proof mints a Published region
        // (fixy/handle/Published.h) that names a region no code writes.  The
        // proof of each other stage publishes no type.
        using published_type = std::conditional_t<std::is_same_v<Tag, PublishTag>, RegionNode, void>;

        StageProof(const StageProof&) = delete("the proof of a stage stays on the thread of its stage");
        StageProof(StageProof&&) = delete("the proof of a stage stays on the thread of its stage");
        StageProof& operator=(const StageProof&) = delete("the proof of a stage stays on the thread of its stage");
        StageProof& operator=(StageProof&&) = delete("the proof of a stage stays on the thread of its stage");
        // User-provided, because GCC counts a class whose copy and move are
        // all deleted as trivially copyable.  A destructor that is not
        // trivial takes the class out of trivially copyable and out of
        // implicit-lifetime, and costs nothing: the body is empty.
        ~StageProof() {}

        // The proof that the holder of this token is the one writer of the
        // counters of the stage in the role Role (the proof of the one writer
        // of foundation/SoleWriterProof.h), such as the count of the
        // uncompiled queue for the publish stage.  Only the token makes it, so
        // a counter keyed by the token takes no write from a thread with no
        // token.  One thread at a time holds the token of a stage: the loop of
        // the stage, or a job of the owner mailbox.  A job runs on the publish
        // stage, or on its caller only after the swap of the mailbox from the
        // mark closed to the mark runs_inline (acq_rel), and the caller stores
        // the mark closed with release order after the job.  The stage opens
        // the mailbox only from the mark closed.  So each handoff of the token is an
        // acquire and release pair, and each write of the last holder happens
        // before each read of the next one.  The proof costs no instruction.
        template <class Role>
        [[nodiscard]] ::foundation::SoleWriterProof<StageProof, Role> prove_sole_writer() const noexcept {
            return ::foundation::SoleWriterProof<StageProof, Role>{};
        }
    };

    // The call of the callback of each published region.
    //
    // The noexcept is load-bearing.  The callback runs on the publish stage
    // in the middle of a publication, so an exception out of it would leave
    // the transaction commit and the mode state half done.  Nothing in the
    // tree throws, and the rule artifact-symbols refuses an artifact that
    // references __cxa_throw.  The noexcept also puts the rule in the type:
    // a callable that is not noexcept does not fit a CallRef of a noexcept
    // signature.
    //
    // The callback receives the context of the publish stage, the thread that
    // runs it.  A callee that acts under a background context narrows that
    // one, and never builds its own.  It also receives the publish-stage
    // proof, which is what lets it write state that the publish stage owns.
    // The publication lives for the time of the call, and its record of the region
    // lives in the region store.
    using RegionReadyCall =
        ::fixy::CallRef<void(MakeRegionCtx const&, PublishStage const&, PublishedRegion const&) noexcept>;

    // The regions that the owner of the pipeline holds, for one sweep of the
    // region store (RegionMarksCall).
    //
    // Rule of a release.  With a foreground, the sweep releases a region only
    // when no holder names it and the marks come from a write of the holders
    // after the sweep that found the region out of the view of the foreground.
    // That write names each region that the foreground can still read.  So two
    // things let a region go: a mark, which records the generation of the last
    // write, and later marks of a later generation.
    //
    // Marks that the owner reads while its foreground writes its holders name
    // no holder of the foreground (Foreground::Writing).  The sweep then marks
    // no region and releases none.  A mark that does not come now comes at a
    // later sweep, with a generation that is the same or later, and a release
    // that does not come now needs the same rule at a later sweep.  So each of
    // the two is later than with a finished write, and never earlier.
    //
    // An owner builds the marks in one designated initializer.  Each list
    // comes from a list of a capacity of at most CAP, such as the words of one
    // read of the holders, through widen_list, so the bound is in the type and
    // no list can drop a word.  An owner with a second source of holders
    // appends its words, and it handles the refusal of a full list.
    struct RegionMarks {
        static constexpr uint32_t CAP = 32;

        // What the marks tell of the foreground of the owner.
        enum class Foreground : uint8_t {
            // The owner has no foreground.  Only held, kept and handed name
            // regions that the owner can read.
            Absent,
            // The foreground wrote its holders during the read.  The marks
            // name no holder of it.
            Writing,
            // The marks name each holder of the write foreground_generation.
            Read,
        };

        // The words of the regions that the owner holds.  The sweep looks for
        // a region that left the queue in this order, so an owner names the
        // holders of its foreground first, which can hold a region for a long
        // time.  A word holds the generation of its slot, so the word of a
        // released region names no later region of the same slot.
        ::fixy::FixedList<RegionWord, CAP> held{};
        // The keys of the regions that the owner keeps on the publish stage,
        // such as the regions of its transaction log, which a rollback can
        // make active again.
        ::fixy::FixedList<RegionKey, CAP> kept{};
        // The key of the region that the owner can still give to its
        // foreground, such as the region in a publication slot.  The store
        // keeps it as it keeps the last published region, also while the
        // foreground writes.
        ::fixy::Option<RegionKey> handed{};
        Foreground foreground = Foreground::Absent;
        uint64_t foreground_generation = 0;
    };

    // The call that gives the regions that the owner holds.  The publish stage
    // calls it for each sweep of the region store, after the callback of the
    // published region, and one more time before a publish into a full store
    // gives up.  It runs with the proof of the publish stage, on the thread
    // that holds that stage, and a pipeline that runs no thread calls it on the
    // thread of the job.
    //
    // The call takes no lock and waits for nothing, so the publish stage never
    // waits on the foreground.  Each word of the foreground that it reads is an
    // atomic.  An owner whose foreground writes its holders at the time of the
    // call gives Foreground::Writing.
    using RegionMarksCall = ::fixy::CallRef<RegionMarks(PublishStage const&) noexcept>;

    // The parts of a BackgroundThread that its owner chooses: the callback of
    // each published region, or none, the marks call, or none, and the limits.
    // The two calls outlive the BackgroundThread (region_ready_).
    struct Setup {
        ::fixy::Option<::fixy::Ref<RegionReadyCall const>> on_region_ready{};
        ::fixy::Option<::fixy::Ref<RegionMarksCall const>> region_marks{};
        PipelineLimits limits{};

        // A CallRef hides what its callable writes, so no door of this record can run one.  The
        // constructor of a BackgroundThread reads the record one time.
        Setup& operator=(Setup const&) = delete("a setup names the calls of one holder: build a new setup");
    };

private:
    // The callback and the marks call, borrowed from the holder of this
    // BackgroundThread.  For a holder that gives none, each names a constant of
    // static storage (kIgnoreRegions and kNoRegionMarks of
    // src/BackgroundThread.cpp), so no member of this object is borrowed here.
    //
    // The holder keeps each CallRef and its callable alive while the pipeline
    // thread runs.  stop() and the destructor join the pipeline thread, and
    // only that thread makes the two calls, so no call comes after the join.
    // Vigil declares region_ready_ and region_marks_ before bg_, and bg_ is its
    // last member.  So bg_ ends first, and its destructor joins the pipeline
    // thread before the two members and the rest of the Vigil end.  A test
    // declares its CallRef and the object of the CallRef before the frame of
    // its BackgroundThread, for the same reason.
    //
    // Own cache line: background-only state, apart from the words of the
    // start and the constructor before it, which each thread reads.
    alignas(64)::fixy::Ref<RegionReadyCall const> region_ready_;
    ::fixy::Ref<RegionMarksCall const> region_marks_;

public:
    // The call of a job: the job takes the publish-stage proof of the call.
    using OwnerJobCall = ::fixy::CallRef<void(PublishStage const&) noexcept>;

    // A job that a caller hands to the owner of the publish-stage state.
    // It lives on the caller's stack, and the caller waits on done, so the
    // record outlives every read the publish stage makes of it.  The call
    // borrows the job of the caller, which lives in the same frame.  The
    // mailbox holds a const borrow of the job, and the thread that runs the
    // job writes done through it, so done is mutable.  Each write of done is
    // atomic.  A job states the brand of each job of the mailbox, so a link of
    // a job names an object of this class (MarkedLink of
    // foundation/core/MarkedLink.h).  A CallRef has no empty value, so each
    // job holds the call of its caller, and no OwnerJob is built with no call.
    struct OwnerJobBrand {};
    struct OwnerJob {
        using brand_type = OwnerJobBrand;
        OwnerJobCall call;
        mutable ::fixy::Atomic<bool> done{};
    };

    class PublishStageView;

    // A job of run_on_publish_stage.  A job that gives a value gives one that
    // the door can build empty and then assign, such as an Option.
    //
    // The door refuses a job that stores a borrow outside the call, as a door
    // of a frame refuses such a body (StoresNoBorrowOutside of
    // foundation/core/CaptureStore.h), after the closure check and the reach
    // walk, so a job that they refuse gives their one error.  The reach walk
    // and the closure check hold the other store routes of a job: a capture
    // that reaches the thread or its view, and a write of a capture through a
    // borrow that is not const of a type that is not Sendable.
    template <typename Job>
    static constexpr bool is_publish_stage_job_v =
        std::is_nothrow_invocable_v<Job&, PublishStageView&, PublishStage const&>
        && (std::is_void_v<std::invoke_result_t<Job&, PublishStageView&, PublishStage const&>>
            || std::is_nothrow_default_constructible_v<
                std::invoke_result_t<Job&, PublishStageView&, PublishStage const&>>);

private:
    // True when an object of the type reaches a BackgroundThread, or a class
    // that the walk cannot read (detail::reaches_one_of).
    [[nodiscard]] static consteval bool reaches_background_thread_(std::meta::info type) {
        return detail::reaches_one_of<^^BackgroundThread>(type);
    }

    // The door run_on_publish_stage of the handles and of the holder.  It runs
    // job on the thread that owns the publish-stage state, and gives back the
    // value of the job when it has run.  While the publish stage runs, that
    // thread is the publish stage, which runs the job between two messages
    // or between two steps of a packing.  So a region that the pipeline cut
    // before the job can be in hand and not published, and a job that must
    // hold it back sets a mark (request_mark).  While no publish stage runs,
    // the state has no other writer, and the caller runs the job itself.
    // Either way, the job and the region callback never overlap.
    //
    // The job takes a PublishStageView of this BackgroundThread and the
    // PublishStage token as its parameters.  The token is the proof of the
    // fields of the publish stage.  The view gives only the doors of the
    // publish stage, and the door builds it on the thread that owns those
    // fields.  A job captures no `this` and no BackgroundThread: the door
    // refuses each capture that reaches a BackgroundThread, so a job captures
    // no handle either.  So through the view a job reaches no state of another
    // stage, and it opens no door of a handle.
    //
    // Closure of a job.  The door checks the closure of the job under
    // publish_job_policy (foundation/Closure.h).  The caller waits while the
    // job runs, so the job is the one user of each borrow that it captures.
    // Each value that the job holds crosses to the thread of the stage, so it
    // is Sendable, and a capture of `this` of an owner, a plain address,
    // refuses.  The value of the job crosses back to the caller, so it is
    // Sendable too.
    //
    // Life of a region.  The job of a rollback gives the restored region
    // to the foreground as a Published region, which holds no claim on the
    // memory of the region.  No sweep frees the region between the end of
    // the job and the write of the holders of the foreground, by this order:
    //   - The job calls keep_region, which marks the region NOT_LEFT.
    //   - sweep_regions_ only records the generation of the foreground for a
    //     region that it finds NOT_LEFT, and it frees a region only at a later
    //     generation of the foreground, which a later write of the holders of
    //     the foreground gives.
    //   - The foreground writes no holder between the end of the job and
    //     adopt_region_, and adopt_region_ takes the lease of the region
    //     before it changes any other holder (crucible/HeldRegions.h).  So
    //     the first write of the holders after the job names the word of the
    //     region.
    //   - The log also holds the region for two more publications: begin_tx
    //     keeps the slot of the active transaction and of the rollback target.
    //
    // Cold path.  The caller spins while the publish stage finishes its turn:
    // a publication, or one step of a packing (kPackingStep and the sorts of
    // src/PlanPacking.h).  It does not wait for a whole packing.  A thread
    // that holds the stage already, in a region callback or in a job, must
    // not call this: it would wait on itself, so the check ends the process in
    // each build.
    template <typename Job>
        requires is_publish_stage_job_v<Job>
    std::invoke_result_t<Job&, PublishStageView&, PublishStage const&> run_on_publish_stage_(Job&& job) noexcept {
        using Value = std::invoke_result_t<Job&, PublishStageView&, PublishStage const&>;
        constexpr ::foundation::closure::ClosureVerdict verdict = ::foundation::closure::check_closure(
            ^^std::remove_cvref_t<Job>, publish_job_policy, "run_on_publish_stage");
        static_assert(verdict.is_admitted(), verdict);
        static_assert(std::is_void_v<Value> || ::foundation::transfer::Sendable<Value>,
                      "run_on_publish_stage: the value of the job crosses from the thread of the publish stage to the "
                      "caller, so it is Sendable");
        // A job that the closure check refuses gives that one error.
        static_assert(!verdict.is_admitted() || !reaches_background_thread_(^^std::remove_cvref_t<Job>),
                      "run_on_publish_stage: a capture of the job reaches a BackgroundThread, such as a Ref, a "
                      "reference or a pointer of it.  The job then reaches the state of each stage.  Capture no "
                      "BackgroundThread: the PublishStageView of the job gives the doors of the publish stage");
        static_assert(!verdict.is_admitted() || reaches_background_thread_(^^std::remove_cvref_t<Job>)
                          || ::foundation::core::StoresNoBorrowOutside<Job>,
                      "run_on_publish_stage: " CRUCIBLE_STORING_BODY_REFUSAL);
        if constexpr (std::is_void_v<Value>) {
            auto with_owner = [&job, this](PublishStage const& stage) noexcept {
                PublishStageView view{*this};
                job(view, stage);
            };
            post_owner_job_(with_owner);
        } else {
            Value value{};
            auto with_owner = [&job, &value, this](PublishStage const& stage) noexcept {
                PublishStageView view{*this};
                value = job(view, stage);
            };
            post_owner_job_(with_owner);
            return value;
        }
    }

    // Posts the call to the mailbox of the publish stage and waits for it, or
    // runs it on the caller while no publish stage runs.
    //
    // In a child of a fork the stage of the parent does not run, so a job for it
    // ends the process.  A caller that can go on with no job asks
    // has_pipeline_in_parent first, as Vigil::rollback does.  A pipeline that the
    // parent stopped before the fork left its state whole, so the job then runs on
    // its caller, also in the child.
    //
    // A thread that holds the stage would wait on itself here, so the check
    // ends the process.  Only the private region callback of the Vigil
    // (Vigil::on_region_ready) can reach this door on the stage, through bg_.
    // A job captures no handle.  A region callback of a frame reaches no
    // handle: the type of the handle holds the scope brand of the frame, and a
    // CallRef refuses a callable that holds such a brand.
    template <typename Call>
    void post_owner_job_(Call& call) noexcept {
        CRUCIBLE_FATAL_INVARIANT(!holds_stage_on_this_thread_());
        OwnerJob request{.call = OwnerJobCall{call}};
        // The stage takes the link and clears the mailbox before it sets done
        // (serve_owner_mailbox_), or it swaps the mailbox for the closed mark
        // first (close_owner_mailbox_).  So the door of the posted link finds
        // no link of request in the mailbox after the wait.  The wait reads
        // only the cell done, so it reaches no borrow of the request.  The
        // post calls the wait after it stores the link, so the wait first
        // wakes a parked publish stage (publish_park_).
        ::fixy::Atomic<bool> const& done = request.done;
        ::fixy::concurrent::ParkWord const& publish_park = publish_park_;
        auto const wait_for_done = [&done, &publish_park] noexcept {
            publish_park.notify();
            while (!done.load_acquire()) {
                CRUCIBLE_SPIN_PAUSE;
            }
        };
        while (true) {
            const JobLink seen = owner_mailbox_.load_acquire();
            // In a child of a fork, a job runs only when the parent ran no pipeline and
            // the mailbox is closed.  Each other word waits for a stage or for a caller
            // that runs in the parent.  The stage opens the mailbox some time after the
            // start, so the word alone would give two answers for one program.
            const bool is_closed = seen == JobLink::mark(MailboxMark::closed);
            if (has_pipeline_in_parent() || (!is_closed && is_copy_in_a_child_())) [[unlikely]] {
                refuse_job_in_a_child_();
            }
            if (seen.is_empty()) {
                if (::fixy::post_and_wait(owner_mailbox_, ::fixy::none, request, wait_for_done).is_ok()) {
                    return;
                }
                continue;
            }
            if (is_closed) {
                if (owner_mailbox_.cas_acq_rel(seen, JobLink::mark(MailboxMark::runs_inline)).is_ok()) {
                    const StageHolder held_before = stage_held_by_this_thread_();
                    stage_held_by_this_thread_() = stage_holder_();
                    request.call(PublishStage{});
                    stage_held_by_this_thread_() = held_before;
                    owner_mailbox_.store_release(JobLink::mark(MailboxMark::closed));
                    return;
                }
                continue;
            }
            // Another job is in flight, on the publish stage or inline.
            CRUCIBLE_SPIN_PAUSE;
        }
    }

    // The place of the reader of the queue of the marks (ResetCells), which the detect
    // stage owns.
    struct MarkCursor {
        MarkPlace place{};
        // The forwards that can give a region, up to the last mark: the ones whose exit
        // the detector got with its entry, and the ones that count as lost.
        uint64_t forwards = 0;
    };

    // The state of the detect stage, and its doors.  The detect stage owns it:
    // only a holder of the proof of the detect stage reaches it
    // (detect_state_), and each door takes that proof too.  The bodies of the
    // doors are in src/BackgroundThread.cpp.
    struct DetectState {
        // The iteration detector, which the detect stage writes with no order.
        IterationDetector detector{};

        // The ops that the detect stage holds.
        PendingOps pending_ops{};

        // The position in the stream of records after the records of the
        // last op that the detect stage read with a metadata index.  The
        // first start sets it to the tail of the metadata log.
        MetaIndex meta_cursor = MetaIndex{0};

        // The numerics of the ops that the detect stage reads: the hash of
        // the start, until the detect stage applies a reset after a change of
        // the numerics (request_numerics).  Each work item carries the hash of
        // its cut, and the build folds it into the region.
        FoldableNumericsHash stream_numerics = kDefaultNumerics;

        // The count of ops that the detect stage read.
        uint64_t stream_ops = 0;

        // The place of the detect stage in the queue of the marks
        // (ResetCells::give_due_marks).
        MarkCursor marks{};

        // The count of ops in the history of the detector (Stopped).
        [[nodiscard]] uint64_t history_count(DetectStage const& /*stage*/) const noexcept {
            return detector.pos_ - detector.base_;
        }

        // The records of the op that the detect stage reads, from its metadata
        // index: they start at the index when it is valid, else at the cursor.  A
        // valid index moves the cursor past the records of the op.  A valid
        // index before the cursor ends the process, because a later release
        // would then pass the records of that op before its build copies them.
        //
        // The record path reserves the slot of the ring before the log takes the
        // records of an op (try_record of crucible/ValidatedOp.h), so a full ring
        // refuses the op before the log takes its records.  Only an append to the log
        // alone, such as in a test, leaves records that no op names.  A later valid
        // index is then past the cursor, and the records between the two are dead.  The
        // floor passes them with the next op.
        [[nodiscard]] HeldRecords take_records(DetectStage const& stage, TraceRing::Entry const& entry,
                                               MetaIndex meta_start) noexcept;

        // The oldest record that a later work can hold: the position of the
        // oldest held op, or the cursor when the detect stage holds no op.
        [[nodiscard]] MetaIndex meta_floor(DetectStage const& /*stage*/) const noexcept {
            return pending_ops.size() == 0 ? meta_cursor : pending_ops.record_start(0);
        }

        // The position in the trace ring of the next op that the detect stage
        // reads, and the index of the next tail of the log that no op took.
        // The first start sets the two from the ring and the log, as it sets
        // meta_cursor.  Each held op keeps a copy of its tail, so the log can
        // release each tail before the cursor.
        TracePosition trace_cursor{};
        TailRecord tail_cursor{};

        // The tail of the op at trace_cursor, or no value for an op with no
        // tail, and the move of the two cursors past it.  The record path
        // publishes the tail of an op before its entry (try_record_tailed of
        // crucible/ValidatedOp.h), so the tail of each op that the stage reads
        // is in the log.  The next tail belongs to this op when its position is
        // the position of the op, and to a later op when its position is past
        // it.  A tail of an earlier position names an op that the stage read
        // with no tail, so the pairing of each later op slips: the process ends
        // in each build.  Complexity: O(1), one load of the head of the tails.
        [[nodiscard]] ::fixy::Option<ScalarTail> take_tail(DetectStage const& stage, MetaLogConsumerView log) noexcept;

        // The tail of the op at position, when the next tail of the log belongs to it (take_tail).
        [[nodiscard]] ::fixy::Option<ScalarTail> take_tail_at(DetectStage const& stage, MetaLogConsumerView log,
                                                              uint64_t position) noexcept;

        // Reads an op that an iteration can hold: moves the cursors past its
        // records and its tail, and holds the op with a copy of its tail.  When the heap
        // refuses a chunk, the cursors are past the op, and the stage lost it
        // (lose_held_ops).  The body is in line in the unit of the stage
        // (src/BackgroundThread.cpp), so the loop of the stage makes no call for an op with no
        // tail, and its test of the result folds away.  Complexity: O(the scalars of the tail),
        // and at most one chunk for each queue of the held ops.
        [[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
        try_hold_op(DetectStage const& stage, ::foundation::effects::Alloc alloc, MetaLogConsumerView log,
                    TraceRing::Entry const& entry, MetaIndex meta_start, ScopeHash scope_hash,
                    CallsiteHash callsite_hash, OpDepth depth) noexcept;

        // The heap refused a chunk for the op that the stage read, in the held ops or in the
        // detector.  So the stream has a gap there, as at an op that the recording refused
        // (IterationDetector::note_gap): no iteration reaches over the lost op, and each held
        // op ends with its memory.  A later iteration gives the region.
        void lose_held_ops(DetectStage const& stage) noexcept;

        // The count of the blocks that the heap refused the stage: one for each call of
        // lose_held_ops, and one for each work of an iteration that the stage gave up.
        uint64_t refused_blocks = 0;

        // The marker that the heap refused at the end of the last run of the pipeline, or
        // none.  The next run begins with it, so each op that the stage read still counts.
        ::fixy::Option<BgGraphCommit> left_marker{};

        // Makes a commit marker: a work item that carries only the counts of
        // some batches (BgGraphCommit) and the release floor after them.
        // The Box takes the allocation capability of the detect stage.
        [[nodiscard]] ::fixy::Result<::fixy::Box<BgBuildWork>, ::fixy::AllocError>
        try_make_commit_work(DetectStage const& stage, ::foundation::effects::Alloc alloc, BgGraphCommit commit) const;

        // The ops of the work that a cut with ops_past ops after it gives.  The detect
        // stage waits for the room of these rows before the cut (RowsInFlight).
        // Complexity: O(1).
        [[nodiscard]] uint32_t count_rows_of_cut(DetectStage const& stage, uint32_t ops_past) const noexcept;

        // The detect stage calls this at each iteration boundary that the
        // detector reports.  It drops the held ops before the iteration,
        // moves the chunks of the completed iteration into a work item with the
        // point of the last applied reset, and keeps the last ops_past ops,
        // which begin the next iteration: K for a boundary that check()
        // reports, and 0 for the exit of a forward.  The iteration has one op or more.  The
        // work item and its buffers take the allocation capability of the detect stage.
        // The work carries in_front, the marker that the stage keeps.  When the heap refuses
        // a block, the ops of the iteration stay held, and the stage gives them up
        // (give_up_cut).  The op of a boundary makes at
        // most two chunks in each of the three queues of the held ops: the chunk
        // that its push opens, and the chunk of the rows that stay
        // (PendingOps::try_take_front_blocks).  It reads no row of the iteration.  Its cost
        // grows by the move of one pointer for each chunk: 256 ops, 256 tails or 256
        // scalars of the tails.
        [[nodiscard]] ::fixy::Result<::fixy::Box<BgBuildWork>, ::fixy::AllocError>
        try_prepare_iteration_build_work(DetectStage const& stage, ::foundation::effects::Alloc alloc,
                                         StreamPoint reset_point, uint32_t ops_past, BgGraphCommit in_front);

        // Reads an op between two forwards, which is part of no iteration
        // (IterationDetector::is_between_forwards): moves the cursors past its
        // records and its tail, and holds nothing of it.
        void skip_op(DetectStage const& stage, MetaLogConsumerView log, TraceRing::Entry const& entry,
                     MetaIndex meta_start) noexcept;

        // The records of the log from the floor of the stage up to its cursor.  The log
        // keeps them for the stage, also when each other stage is through with its work.
        // O(1).
        [[nodiscard]] uint64_t held_records(DetectStage const& stage) const noexcept {
            return ::fixy::strict_sub(meta_cursor.raw(), meta_floor(stage).raw());
        }

        // The most records that the stage holds.  They leave room in the log for the
        // records of one op.  So the record path always finds room for its next op when the
        // pipeline is through with each op before it, and a wait for that room ends.  The
        // log counts its room from the oldest held record to the newest one, so the
        // bound follows from its capacity alone.
        [[nodiscard]] static uint64_t most_held_records(MetaLogConsumerView log) noexcept {
            return most_records_of_an_iteration(log->capacity());
        }

        // The detect stage calls this after each op.  It drops the held ops
        // before IterationDetector::oldest_claimable(), because no future
        // work can hold them.  Then it lets go of more ops while the held records pass
        // most_held_records (drop_ops_past_the_log).
        void drop_unclaimable_ops(DetectStage const& stage, MetaLogConsumerView log) noexcept;

        // Drops the oldest held ops until at most most_records records stay.  Each drop goes
        // to the next mark, where a later iteration starts, and with no later mark it takes
        // the older half of the ops.  So an iteration that the log can hold stays whole
        // where a mark tells its start.  The log also gets much room at one time, and
        // the program does not wait for each op of an iteration that never fits.
        // Complexity: at most MARKS_HELD drops of each kind of mark, and then O(log ops) drops.
        void drop_ops_past_the_log(DetectStage const& stage, uint64_t most_records) noexcept;

        // The ops from first up to last, as absolute indexes of the detector: the held ops whose
        // records passed the bound at the newest drop of drop_ops_past_the_log.
        struct PastTheLog final {
            uint64_t first = 0;
            uint64_t last = 0;
        };
        PastTheLog past_the_log{};

        // True when the log cannot hold the records of the iteration that the detector reports, with
        // ops_past ops after it: the iteration has each op of past_the_log.  An iteration can also
        // lose its first ops together with older ones, because no mark told the stage its
        // start.  That one can fit, and then the next one gives its region.  O(1).
        [[nodiscard]] bool is_iteration_past_the_log(DetectStage const& stage, uint32_t ops_past) const noexcept;

        // Drops the held ops of an iteration that gives no work, up to the last ops_past ops,
        // which begin the next iteration.
        void give_up_cut(DetectStage const& stage, uint32_t ops_past) noexcept;
    };

    // The state of the detect stage (DetectState).
    StageState<DetectStage, DetectState> detect_{};

    // The state of the detect stage, for the holder of its proof.
    [[nodiscard]] DetectState& detect_state_(DetectStage const& stage) noexcept { return detect_.open(stage); }
    [[nodiscard]] DetectState const& detect_state_(DetectStage const& stage) const noexcept {
        return detect_.read(stage);
    }

    // The numerics hash of the run at its start: the hash of the default
    // policy until the owner sets one before start.
    FoldableNumericsHash numerics_ = kDefaultNumerics;

public:
    // Own cache line: the background writes it, the foreground reads it for
    // diagnostics.  Sharing a line with the held ops above would invalidate
    // the foreground's copy on each push.  The foreground reads it while the
    // detect stage writes it, so the counter is atomic.
    alignas(64)::fixy::AtomicMonotonic<uint32_t> iterations_completed = ::fixy::mint_atomic_monotonic<uint32_t>(0);

    // The count of the boundaries that each source of the iteration detector
    // gave (IterationDetector::BoundarySource).  The detect stage writes each
    // count, and any thread reads it.  Each count is a monotonic counter on
    // its own cache line.
    class BoundarySources {
        // The count of the source.  The definition comes before each use,
        // because its type is deduced.
        template <class Self>
        [[nodiscard]] static auto& count_of_(Self& self, IterationDetector::BoundarySource source) noexcept {
            if (source == IterationDetector::BoundarySource::iteration_mark) return self.iteration_marks_;
            if (source == IterationDetector::BoundarySource::forward_mark) return self.forward_marks_;
            return self.periodicity_;
        }

    public:
        // One more boundary of the source.  The detect stage calls it.
        void bump(IterationDetector::BoundarySource source) noexcept { (void)count_of_(*this, source).bump(); }

        // The count of the boundaries of the source, with an acquire read.
        [[nodiscard]] uint32_t of(IterationDetector::BoundarySource source) const noexcept {
            return count_of_(*this, source).get();
        }

        // One more boundary whose iteration gives no region, because the metadata log cannot
        // hold its records (DetectState::drop_unclaimable_ops).  The detect stage calls it.
        void bump_past_the_log() noexcept { (void)past_the_log_.bump(); }

        // The count of these boundaries, with an acquire read.
        [[nodiscard]] uint32_t past_the_log() const noexcept { return past_the_log_.get(); }

    private:
        using Count = ::fixy::AtomicMonotonic<uint32_t>;
        Count periodicity_ = ::fixy::mint_atomic_monotonic<uint32_t>(0);
        Count forward_marks_ = ::fixy::mint_atomic_monotonic<uint32_t>(0);
        Count iteration_marks_ = ::fixy::mint_atomic_monotonic<uint32_t>(0);
        Count past_the_log_ = ::fixy::mint_atomic_monotonic<uint32_t>(0);
    };
    BoundarySources boundary_sources{};

    // True while the detector holds an accepted period.
    enum class DetectorPeriod : uint32_t {
        Searching = 0,
        Confirmed = 1,
    };

    // The count of iteration boundaries that the detector reported, and the
    // state of its period.  The count goes back to zero at a restart of the
    // detector.
    struct DetectorSnapshot {
        uint32_t boundaries = 0;
        DetectorPeriod period = DetectorPeriod::Searching;
    };

    // The snapshot of the detector after the last batch of the detect stage.
    // The detect stage writes the detector with no order, so no other thread
    // reads the detector while the pipeline runs.  It is the one writer of
    // this cell, and it stores the snapshot after the last reset of each
    // batch and before the commit marker of the batch.  So after a flush, the
    // snapshot covers each op that the ring held at the call of the flush.
    alignas(64)::fixy::Atomic<DetectorSnapshot> detector_snapshot{};

    // The count of work items that the build stage built into a graph.  It
    // skips each work cut before the requested reset, and each work that the
    // build refused (works_refused).  The foreground reads the count for
    // diagnostics.
    [[nodiscard]] uint64_t works_built() const noexcept { return works_built_.get(); }

    // The works that got no build, because their iteration is equal to the last built region
    // (crucible/RegionBase.h).
    [[nodiscard]] uint64_t works_repeated() const noexcept { return works_repeated_.get(); }

    // The packings that the publish stage gave up because the heap refused their memory.  The
    // stage keeps the parts of such a region, and the next iteration that is equal to it packs
    // them again.
    [[nodiscard]] uint64_t packings_refused() const noexcept { return packings_refused_.get(); }

    // A part of the pipeline that holds messages.
    enum class MessagePart : uint8_t {
        // The ops from the record path to the drain stage.
        trace_ring = 0,
        // The batches from the drain stage to the detect stage.
        trace_batches = 1,
        // The works from the detect stage to the build stage.
        build_works = 2,
        // The columns that the build stage gathers from the rows of one work.  They stand
        // beside the rows until the last one is gathered.
        gathered_ops = 3,
        // The regions from the build stage to the publish stage.
        built_regions = 4,
        // The region that the publish stage took out of its message, to pack and to publish it.
        packed_region = 5,
        // The ops that the detect stage holds for a later iteration.
        held_ops = 6,
        // The fingerprints of the ops in the history of the detector.
        op_history = 7,
        // The windows of that history in the table of the detector.
        window_table = 8,
        // The records and the tails in the metadata log, which its budget bounds.
        metadata_log = 9,
        // The published regions in the region store, which PipelineLimits::region_store bounds.
        stored_regions = 10,
        // The bytes of the epoch of one build, which the budget of its arena bounds.
        build_scratch = 11,
        // The storages of one build in its map, at most one for each record of the log.
        storage_map = 12,
    };
    // The most messages of a part, and the most memory of them (bound_part of
    // foundation/alloc/Demand.h).
    struct PartRow {
        MessagePart part = MessagePart::trace_ring;
        ::foundation::alloc::PartBound bound{};
    };
    // The parts of the pipeline whose contents have a bound, in the order of the enumerators, for a
    // program with this budget of its metadata log and these limits.  The compiler makes each number
    // from the types of the channel, of the message and of what the two stages have in hand.  The
    // log, the packed region, the region store and the map of a build take their sizes from the two
    // arguments.  All rows can be full at one time, so their sum is a bound too.
    //
    // A region holds the records of its iteration, and the log bounds these.  The row of the regions
    // that wait states the bound for a log of the largest budget.  With the log of the default budget,
    // they hold at most RegionRowLimit::kSharedRows rows.  The arrays of the packing stand in no row,
    // because no type states their most bytes.  The tensor pool is no part of the pipeline
    // (PoolAllocator::most_memory_of).
    [[nodiscard]] static ::fixy::FixedArray<PartRow, 13> list_bounded_parts(::fixy::ByteCount log_budget,
                                                                            PipelineLimits const& limits) noexcept;

private:
    // The bound of the arena of a build.  The body stands beside the budget of the arena, in
    // src/BackgroundThreadTraceBuild.cpp.
    [[nodiscard]] static ::foundation::alloc::PartBound bound_build_scratch_() noexcept;

    // The build stage is the one writer of the two.
    ::fixy::AtomicMonotonic<uint64_t> works_built_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    ::fixy::AtomicMonotonic<uint64_t> works_repeated_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    // The publish stage is the one writer.
    ::fixy::AtomicMonotonic<uint64_t> packings_refused_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);

    // True after the line of tell_refused_memory_.  Each stage can write it.
    ::fixy::Atomic<bool> has_told_refused_memory_{false};

    // Writes one line on the error output at the first refused block that costs a region or some
    // ops, or that stops the drain stage, and nothing at each later one.  Without the line, a
    // program that stays on eager would not show why.  A refused purger and a refused compare
    // cost no region, so they write no line.
    void tell_refused_memory_() noexcept;

    // The count of the refusals after which some ops do not go on: the host refused the drain
    // stage the memory for one op, or the detect stage the message of a marker.  Each of the two
    // stages adds to it, and a wait of the program reads it (flush, wait_for_room).
    ::fixy::Atomic<uint64_t> intake_refusals_{0};

    // Ends each wait of the program for the ops in front of the publish stage, because the host
    // refused the memory for the next one.  A later wait asks the stages again.  The stage of the
    // context calls it after each such refusal.
    template <class Ctx>
    void end_waits_at_refusal_(Ctx const& ctx) noexcept;

    // The retained limit of the scratch arena of the build stage.  Only the
    // constructor writes it, so each thread reads it.
    ::fixy::Quantity<::fixy::unit::Byte, size_t> const scratch_retained_limit_;

public:
    // The memory of one published region (RegionMemoryOf).
    using RegionMemory = RegionMemoryOf<StoredRegion>;

private:
    // The memory of each live region, in a SlotMap of PipelineLimits::region_store
    // slots, which the constructor allocates.  The owner thread of the store
    // is the publish stage: the store is in a ProofCell (fixy/handle/ProofCell.h),
    // and each door of the cell takes the PublishStage proof, so only the
    // publish stage reads and writes it.  So the borrow matches of the sums
    // in the store take the plain lend steps of one thread.  The sweep after
    // each publish releases each region that no holder names.  A foreground
    // that writes no holders keeps its regions, so the store can become full.
    // A publish into a full store sweeps it one time more, with fresh marks.
    // When no slot is free after that sweep, the publish discards its region
    // and counts it in regions_dropped_full_.  Each later publish does the same
    // sweep, so it has the same chance to free a slot.  A key of a region that
    // the sweep released gives no value at a lookup, so no holder of a key
    // reads freed memory.
    // The map goes into its cell by a move, so its word is HandedOn.
    using RegionStore = ::fixy::SlotMap<RegionMemory, RegionStoreSlots, RegionStoreMember, uint32_t, ::fixy::HandedOn>;
    ::fixy::handle::ProofCell<RegionStore, PublishStage> region_store_;
    // The key of the last published region, or none before the first publish.
    ::fixy::Option<RegionKey> last_published_{};
    // The key of the region that the build stage can compare an iteration with
    // (crucible/RegionBase.h), or none.  The sweep keeps that region.  It is the last
    // published region, unless a job of the owner published another one.
    ::fixy::Option<RegionKey> base_region_{};
    uint64_t regions_dropped_full_ = 0;

    // The keys of the regions that the next sweep reads (the keys of a sweep,
    // in the comment of sweep_regions_), in the order of their appends: the
    // first swept_count_ entries hold a key, and the others hold none.  A
    // region has one entry at most (RegionMemory::listing), so the list holds
    // at most the count of the slots of the store, which the constructor
    // allocates.
    ::fixy::HeapArray<::fixy::Option<RegionKey>, ::fixy::WithHolder> swept_keys_;
    uint32_t swept_count_ = 0;

    // What a sweep does with one region (find_sweep_step_).
    enum class SweepStep : uint8_t {
        Keep,  // the last published region, the base of the build stage or the handed region
        Wait,  // a holder names the region, or the region waits for a write of the foreground
        MarkLeft,  // the first sweep that found the region out of the view of the foreground
        Settle,  // the queue holds the region, so nothing changes before it leaves the queue
        Release,  // no holder names the region
    };

    // True when each slot of the store holds a region.
    [[nodiscard]] bool is_store_full_(PublishStage const& stage) const noexcept {
        return region_store_.with(
            stage, [](RegionStore const& store) noexcept { return store.size() == store.capacity().raw(); });
    }

    // Releases each region of the store that no holder names, on the
    // publish stage after each publish, and one time more before a publish
    // into a full store.  The body tells the rule.  It allocates nothing.
    void sweep_regions_(PublishStage const& stage, RegionMarks const& marks) noexcept;

    // Sweeps the region of one listed key.  True when the next sweep must read
    // the region too.
    [[nodiscard]] bool sweep_key_(PublishStage const& stage, RegionMarks const& marks, RegionKey key) noexcept;

    // The step of the region of a key, from its memory, the key of the last
    // published region and the queue of the regions that wait for a compile.
    // The function reads no other part of the thread, so the body of the sweep
    // calls it with no reach of the store.  Complexity: O(M) for M marks, which
    // are at most 2 * RegionMarks::CAP.
    [[nodiscard]] static SweepStep
    find_sweep_step_(PublishStage const& stage, RegionMarks const& marks, RegionKey key, RegionMemory const& memory,
                     ::fixy::Option<RegionKey> const& last_published, ::fixy::Option<RegionKey> const& base,
                     UncompiledRegionQueue<PublishStage, RegionKey> const& uncompiled) noexcept;

    // Lists the key of a region for the next sweep, unless the list holds it.
    // A key of a region that the store released lists nothing.
    void list_for_sweep_(PublishStage const& stage, RegionKey key) noexcept;

    // Puts a key after the last listed key.  The region of the key is listed.
    void append_swept_key_(RegionKey key) noexcept;

public:
    // The queue of the published regions, for a read.  Only the publish stage
    // pushes.
    using UncompiledRegions = UncompiledRegionQueue<PublishStage, RegionKey>;
    [[nodiscard]] UncompiledRegions const& uncompiled_regions() const noexcept { return uncompiled_regions_; }

private:
    UncompiledRegions uncompiled_regions_;

public:
    // Signals the stop of the run of the pipeline, and wakes the parked drain
    // stage, so it reads the signal at once.  The drain stage then closes its
    // output, and each close wakes the stage after it, up to the publish
    // stage (the notify of the build stage after its close).  A shared
    // reference can signal it, and two threads can (the doors of a
    // synchronized class of foundation/Transfer.h).
    void signal_stop() const noexcept {
        stop_requested.signal();
        ring_->with_owner([](TraceRing const& ring) noexcept { ring.wake_consumer(); });
        drain_rest_park_.notify();
    }

private:
    // A one-way signal for a single run of the pipeline.  A start re-arms it
    // before it starts the next run.  Only signal_stop signals it, so each
    // signal wakes the parked drain stage.  It is mutable, because a shared
    // reference can signal it.
    alignas(64) mutable ::fixy::handle::OneShotFlag stop_requested;

    // The count of the asks of the drain stage.  The stage waits for a run of
    // ops while ops come (DrainWait of src/BackgroundThread.cpp).
    // A caller that cannot wait, such as the exit of a forward or a flush,
    // adds one ask after it published its ops and its mark.  The stage reads
    // the count before each pop, so a pop after an ask takes each op that the
    // ring held at the ask, and the stage sends a batch for each ask that it
    // reads, also one with no op.  The count is mutable, because a shared
    // reference can ask, and two threads can.
    mutable ::fixy::Atomic<uint64_t> drain_asks_{0};

    // Asks the drain stage for the ops of the ring, and ends its park on the ring.
    // A stage that rests (drain_rest_park_) reads the ask after its rest.
    // Complexity: one atomic add, one fence and one load, and one futex wake when
    // the stage parks on the ring.
    void ask_drain_() const noexcept {
        static_cast<void>(drain_asks_.fetch_add_acq_rel(1));
        ring_->with_owner([](TraceRing const& ring) noexcept { ring.wake_consumer(); });
    }

    // The word on which the drain stage rests after a pop of few ops, with a short deadline
    // (kDrainRest of src/BackgroundThread.cpp), and after a refusal of memory, with a longer one
    // (kRefusalRest).  Only a flush, a wait for room and a stop notify it, because their
    // callers wait for the stage.  The exit of a forward does not, so it makes no call of the kernel
    // for a stage that rests.  Each rest ends at its deadline, and the stage then reads the asks.
    // The word takes a fence on both sides, as publish_park_ does.
    alignas(64)::fixy::concurrent::ParkWord drain_rest_park_;

    // The word on which the publish stage parks with no deadline
    // (fixy/concurrent/ParkWord.h).  The build stage notifies it after each
    // push into the channel of the publish stage and after its close, the drain
    // stage after it told of a producer that needs pages (log_tells_), and the
    // post of an owner job after the post.  The word takes the
    // key of the word of the trace ring, which the creator of the ring
    // minted in a context that may use the futex.  So the word is
    // built before any thread of the pipeline starts, it does not change for
    // the life of this object, and a pipeline that starts again parks on the
    // same word.  No notifier records an op, so the word takes a fence on
    // both sides and not the fence of the ring (the order of the two sides of
    // fixy/concurrent/ParkWord.h).  An idle stage then wakes with one call of
    // the kernel, and no CPU of a compute thread gets an interrupt.
    alignas(64)::fixy::concurrent::ParkWord publish_park_;

    // The word on which the detect stage parks while it keeps the count of a marker
    // or a work with no room (BgGraphCommit, RowsInFlight).  It then waits for more
    // than its input.  The drain stage notifies the word after each push and after its
    // close, and the build stage after each receive and after it gives rows back.  A
    // detect stage that keeps nothing parks on the channel of its input, so an idle
    // pipeline has no more wakes for this word.  A stage whose marker got no memory parks
    // here with a deadline (kRefusalRest of src/BackgroundThread.cpp).  The build stage ends only after the
    // detect stage closed the channel between them, so its own end wakes nobody here.
    // The word takes a fence on both sides, as publish_park_ does.
    alignas(64)::fixy::concurrent::ParkWord detect_park_;

    // The word on which the build stage parks while the regions in front of the publish
    // stage leave no room for its next one (RegionRowLimit).  The publish stage notifies
    // it after it gives rows back.  The build stage then has a work in hand, so it waits
    // for nothing else.  The word takes a fence on both sides, as publish_park_ does.
    alignas(64)::fixy::concurrent::ParkWord build_park_;

    // The op rows of the works between the detect stage and the build stage, and those of
    // the regions between the build stage and the publish stage.
    RowsInFlight<DetectStage, BuildStage, WorkRowLimit> rows_in_flight_{};
    RowsInFlight<BuildStage, PublishStage, RegionRowLimit> region_rows_{};

    // The records and the tails of the log that the build stage copied.  The first floors
    // release nothing.
    CopiedFloors<BuildStage, MetaIndex, TailRecord> copied_floors_{MetaIndex{0}, TailRecord{0}};

    // True while the build stage makes a large region.  No message reaches the
    // publish stage then, and the program can record all the time.  So the metadata
    // log does not come to its rest up to the end of the build, and a publish stage
    // with no core of its own makes no page of the log (crucible/LogRest.h).  The build
    // stage is the one writer.
    ::fixy::Atomic<bool> has_large_build_{false};

    // The count of the times that the drain stage told the publish stage of a producer that needs
    // segments of the metadata log.  A burst after a pause reaches the publish stage as a message
    // only after some hundred microseconds, because each stage between them sleeps.  A producer
    // with no pause fills some segments in that time.  So the drain stage tells the publish stage
    // itself, and it notifies publish_park_ after it.  It tells at the first ops after a rest, and
    // after each quarter of the ready segments when the log wants pages (MetaLog::wants_pages).  It
    // follows the producer by the ops that it pops, and it pops none while it waits for the detect
    // stage.  So it then tells after each millisecond in which the log wants pages.  The drain stage
    // is the one writer.
    ::fixy::Atomic<uint64_t> log_tells_{0};

    // Takes the stop signal down for the next run (Stopped).  It reads the
    // owner of the pipeline thread, which a start and a stop write.  So no
    // shared reference calls it.
    void rearm_stop_() noexcept { stop_requested.reset_in_quiescent_context(thread_.quiescence(*this)); }

    // The pipeline: the types of its four channels and the four stage
    // functions.  src/BackgroundThread.cpp defines it, so no other translation
    // unit compiles a channel type.  The class is nested, so its stage
    // functions reach the private state of the thread that they serve.  The
    // class holds no data.  Its data is pipeline_state_, a complete type in
    // each unit (crucible/BackgroundPipelineState.h).
    struct Pipeline;
    detail::BackgroundPipelineState pipeline_state_{};

public:
    // Total entries fully processed.  Each write takes the proof of the one
    // writer that the PublishStage token makes for PublishStageTag, so only
    // the publishing stage can advance it: a bump from an earlier stage races
    // the publish callback, and that stage holds no such proof.
    //
    // The foreground must see every prior background write when its acquire
    // load sees the count.  The release store of bump_by supplies that order.
    struct PublishStageTag {};
    using TotalProcessedCell = ::fixy::handle::PublishCommitCell<PublishStageTag, PublishStage>;
    TotalProcessedCell total_processed;

    // The wait of a flush: a spin of 10 microseconds, and then a park on the
    // event count of the processed ops.  The context of the caller owns
    // Block and Nondet, so a context of the hot path cannot flush.
    using FlushPolicy = ::fixy::concurrent::SpinFor<10_us>;

    // Waits until the pipeline has fully processed each op that the ring held
    // at the call, or until no pipeline thread runs.  Fully processed means
    // drained, given to the detector and carried through the publish stage,
    // the publication of each region included.  The release and acquire on
    // total_processed make each write of the pipeline before the count
    // visible to the caller.
    //
    // The flush also covers each exit of a forward that the producer noted before the
    // call (note_exit).  The region of the last forward follows from its exit, which has
    // no op after it, and the count of the ops does not show it.  So the flush waits for
    // settled_marks_ too: the marks that the detect stage looked at in front of a marker
    // that the publish stage counted.  The detect stage looks at the marks at the end of
    // each batch, and the ask of the flush brings a batch, also one with no op.  An exit
    // that the stage cannot take, because the ring refused an op in front of it, counts as
    // looked at.  So the wait ends for each order of the marks.
    //
    // The first flush also waits for the first fill of the metadata log
    // (has_first_fill_), when the ring took an op since the construction.  On a
    // host with small pages the publish stage makes a segment in more time than a
    // burst of the producer needs for it, so the lead must stand before the burst
    // after the flush.  That takes about 11 ms there, and no time with huge pages.
    // The fill ends one time in the life of the object, so no later flush waits
    // for it, also after a rest.
    //
    // A pipeline that stops before it reaches the count leaves the rest of the
    // ops in the ring, and the flush then gives pipeline_stopped with no wait.
    // The pipeline thread stores the stop after its last count, so a caller
    // that reads the stop reads each count before it.  A BackgroundThread
    // that never started gives Unit when its ring took no op after the
    // construction, and pipeline_stopped when the ring took one.
    //
    // The host can refuse the pipeline the memory for the next op, or for the marker that
    // counts the ops (intake_refusals_).  The flush then gives no_memory after the first such
    // refusal behind the call, and it does not wait for the memory.  Each flush asks the
    // stages for a new try, so no refusal stays from one flush to the next.
    //
    // A child of a fork has a copy of the counts and of the run state, and the
    // threads that write them run only in the parent.  So the flush of a child
    // gives forked_child with no wait when its copy of the ring holds an op that
    // the pipeline did not process, and else Unit.
    //
    // Before each test of its wait, the flush lowers the target of the flushes
    // (flush_target_) to its own target, and then it reads the count.  The
    // publish stage reads the target after each count, and it notifies the
    // event count only when its count reaches the target.  It then raises the
    // target to kNoFlushTarget before the notify, so a flush that the notify
    // wakes lowers it again.  Each side runs a sequentially consistent fence
    // between its write and its read, so either the flush reads the count, or
    // the publish stage reads the target.  So a flush over many batches pays
    // one wake, and no wake is lost.  A flush whose ops are processed, and that
    // waits for an exit alone, can wake at each marker in front of the one that
    // looked at the exit.  The pipeline thread notifies the event
    // count after the stop (the protocol of fixy/concurrent/EventCount.h).  A
    // region callback or a job of the publish stage must not flush: it would
    // wait on its own stage, so the check ends the process in each build.
    //
    // The head of the ring counts each op that the ring ever took, and the
    // flush compares it with count_processed_ring_ops, so a BackgroundThread
    // that runs on a ring that an earlier consumer used waits only for the
    // ops that it took itself.
    //
    // The flush reads atomic cells and parks on the event count, which two
    // threads can write, so it is const (the doors of a synchronized class of
    // foundation/Transfer.h).
    template <class Ctx>
        requires ::fixy::concurrent::CtxFitsWaitPolicy<Ctx, FlushPolicy>
    [[nodiscard]] FlushResult flush(Ctx const& ctx) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(!holds_stage_on_this_thread_());
        const uint64_t target_produced =
            ring_->with_owner([](TraceRing const& ring) noexcept { return ring.total_produced(); });
        // The copies in a child do not change, so the child waits for none of them, also not for the
        // first fill.
        if (has_pipeline_in_parent()) [[unlikely]] {
            if (count_processed_ring_ops() >= target_produced) return ::fixy::Unit{};
            return ::fixy::err(FlushRefusal::forked_child);
        }
        // The test captures the cells that it reads and not this object, which
        // holds borrows (StoresNoBorrowOutside of
        // foundation/core/CaptureStore.h).
        const uint64_t target_marks = reset_.last_needed_mark();
        const uint64_t refusals_before = intake_refusals_.load_acquire();
        const auto is_settled = [&asked = flush_target_, &processed = total_processed, &settled = settled_marks_,
                                 &run = pipeline_run_, &has_fill = has_first_fill_, &refusals = intake_refusals_,
                                 base = ring_base_, target_produced, target_marks, refusals_before]() noexcept {
            if (asked.load_acquire() > target_produced) {
                static_cast<void>(asked.fetch_min_acq_rel(target_produced));
            }
            ::fixy::fence_seq_cst();
            const bool is_filled = target_produced == base || has_fill.load_acquire();
            const bool is_processed =
                base + processed.load_acquire() >= target_produced && settled.load_acquire() >= target_marks;
            return (is_filled && is_processed) || run.load_acquire() != PipelineRun::running
                || refusals.load_acquire() != refusals_before;
        };
        const auto is_processed = [this, target_produced, target_marks]() noexcept {
            return count_processed_ring_ops() >= target_produced && settled_marks_.load_acquire() >= target_marks;
        };
        // The drain stage can wait for more ops or rest, so the flush asks it for
        // the ops that the ring holds, and it ends the rest.
        if (!is_processed()) {
            ask_drain_();
            drain_rest_park_.notify();
        }
        ::fixy::concurrent::wait_for<FlushPolicy>(ctx, processed_events_, is_settled);
        if (is_processed()) return ::fixy::Unit{};
        return ::fixy::err(pipeline_run_.load_acquire() == PipelineRun::running ? FlushRefusal::no_memory
                                                                                : FlushRefusal::pipeline_stopped);
    }

    // Waits until the full buffer has room for an op with that many records, or until the
    // deadline (crucible/RoomWait.h).  Only the producer of the ring calls it, after a refused
    // record and outside of the frame of its ends.  The wait spins for some microseconds and
    // then sleeps, so the CPU of the caller is free for the stages.  A region callback and a
    // job of the publish stage record no op, so the wait never stands on its own stage.
    //
    // A wait for records also ends when the pipeline is through with each op, and then the log
    // has room for one op.  So the caller records the op again after has_room.
    //
    // A refusal of memory ends the wait as it ends a flush (intake_refusals_).
    //
    // The body stands here, as the one of flush.  A caller on the record path keeps borrows of
    // its Vigil over the wait, and a function with no body in its unit could end them.
    [[nodiscard]] CRUCIBLE_COLD RoomEnd wait_for_room(::fixy::InitLoadCtx const& waiter, FullBuffer full,
                                                      uint32_t records,
                                                      ::fixy::futex::Deadline const& deadline) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(!holds_stage_on_this_thread_());
        // The threads that give room back run only in the parent of a fork.
        if (is_copy_in_a_child_() || pipeline_run_.load_acquire() != PipelineRun::running) return RoomEnd::no_pipeline;
        const auto ring = ring_->owner_view();
        const MetaLogConsumerView log = meta_log_->owner_view();
        // Only the calling thread moves the heads, so the needed room stays the same for the
        // whole wait.
        const NeededRoom needed = needed_room_of_(full, records, *ring, *log, reset_);
        const uint64_t produced = ring->total_produced();
        const uint64_t refusals_before = intake_refusals_.load_acquire();
        // The drain stage can wait for more ops or rest, as at a flush.
        ask_drain_();
        drain_rest_park_.notify();
        // The test captures the cells that it reads and not this object, as the test of a flush.
        const auto is_over = [&room = room_, &run = pipeline_run_, &refusals = intake_refusals_, needed, produced,
                              refusals_before]() noexcept {
            room.ask(needed.count, needed.next_position(room.told(needed.count)), produced);
            const uint64_t told = room.told(needed.count);
            return told >= needed.wanted || (told >= needed.floor && room.told(RoomCount::processed_ops) >= produced)
                || run.load_acquire() != PipelineRun::running || refusals.load_acquire() != refusals_before;
        };
        const ::fixy::concurrent::EventWaitEnd end = room_.wait<FlushPolicy>(waiter, is_over, deadline);
        const uint64_t given = given_position_of_(needed.count, *ring, *log, reset_);
        const bool needs_only_the_floor =
            needed.count == RoomCount::forward_marks && given >= needed.floor && count_processed_ring_ops() >= produced;
        if (given >= needed.least || needs_only_the_floor) return RoomEnd::has_room;
        if (end == ::fixy::concurrent::EventWaitEnd::deadline_passed) return RoomEnd::limit_passed;
        return pipeline_run_.load_acquire() == PipelineRun::running ? RoomEnd::no_memory : RoomEnd::no_pipeline;
    }

    // The most records of an iteration that gives a region, for a log of this capacity
    // (DetectState::most_held_records).
    [[nodiscard]] static constexpr uint64_t most_records_of_an_iteration(uint64_t log_capacity) noexcept {
        return ::fixy::saturating_sub(log_capacity, uint64_t{kMaxOpRecords});
    }

    // The records of wide ops after which the producer asks the drain stage for the ops of the
    // ring (Vigil::note_wide_records_): an eighth of the smallest log.
    static constexpr uint64_t kRecordsOfAnAsk = MetaLog::MIN_CAPACITY / 8;

    // What the producer gave to the three buffers of the recording, or what one iteration needs
    // of them.
    struct BufferUse {
        uint64_t ops = 0;
        uint64_t records = 0;
        uint64_t tails = 0;
    };

    // The sum of what the producer gave so far, with each op that a full buffer refused.  So the growth
    // over an iteration is the size of the iteration, also when it lost an op.
    [[nodiscard]] BufferUse buffer_use() const noexcept {
        const auto ring = ring_->owner_view();
        const MetaLogConsumerView log = meta_log_->owner_view();
        return BufferUse{.ops = ring->total_produced() + ring->drops() + log->refused_ops() + log->refused_tails(),
                         .records = log->total_produced().raw() + log->refused_records(),
                         .tails = ::fixy::bit_cast<uint64_t>(log->tails_produced()) + log->refused_tails()};
    }

    // One part in so many of a buffer can wait for a pipeline that keeps pace with the program.
    static constexpr uint64_t KEPT_PACE_PART = 8;
    // The iterations of a program that repeats one iteration, which the log must hold at one time so that
    // the pipeline gets on.  The detect stage finds the first boundary at an op of the third one, because a
    // boundary needs two equal iterations before it, and the stage holds these two up to then.
    static constexpr uint64_t ITERATIONS_HELD = 3;

    // The room of the three buffers for an iteration of that size (crucible/RoomWait.h).  Only the
    // producer calls it, and only the producer takes room, so the answer whole stays true while the
    // iteration comes.  A segment of the log is no second limit.  The log has more segments than its records
    // can fill and the keeper can hold, so the writer gets one each time (foundation/alloc/SegmentTurns.h).
    //
    // A buffer with less room gives an answer for itself, and the smallest answer counts:
    //   - The ring and the tails are empty when the pipeline is through with each op.  So an iteration
    //     that one of them can hold waits for that.  A larger one never has its room, and it goes at the
    //     pace of the stages while the buffer is almost empty (KEPT_PACE_PART).
    //   - The log still holds the records of some iterations then, because the detect stage waits for an
    //     op that ends them.  A program that repeats an iteration of at most one part in ITERATIONS_HELD
    //     of the log finds its room at the latest then.  Each other one can only go at the pace of the
    //     stages: a larger iteration while they are at most one iteration behind, and an iteration of a
    //     program that repeats nothing when they are through with each op.
    [[nodiscard]] IterationRoom room_for_iteration(BufferUse const& needed) const noexcept {
        const auto ring = ring_->owner_view();
        const MetaLogConsumerView log = meta_log_->owner_view();
        // The publish stage gives the records back before it counts the ops, so the count comes first here.
        const uint64_t open_ops = ::fixy::saturating_sub(ring->total_produced(), count_processed_ring_ops());
        const uint64_t waiting_ops = ring->size().peek();
        const uint64_t waiting_records = log->size().peek();
        const uint64_t waiting_tails = ::fixy::strict_sub(::fixy::bit_cast<uint64_t>(log->tails_produced()),
                                                          ::fixy::bit_cast<uint64_t>(log->tails_released()));
        const auto room_of = [](uint64_t places, uint64_t capacity, uint64_t waiting, bool can_pace) noexcept {
            if (places <= capacity - waiting) return IterationRoom::whole;
            return can_pace ? IterationRoom::at_pace : IterationRoom::none;
        };
        const auto room_of_lap = [&room_of](uint64_t places, uint64_t capacity, uint64_t waiting) noexcept {
            return room_of(places, capacity, waiting, places > capacity && waiting <= capacity / KEPT_PACE_PART);
        };
        const bool is_large = needed.records > log->capacity() / ITERATIONS_HELD;
        const IterationRoom slots = room_of_lap(needed.ops, TraceRing::CAPACITY, waiting_ops);
        const IterationRoom tails = room_of_lap(needed.tails, MetaLog::TAIL_CAPACITY, waiting_tails);
        const IterationRoom records = room_of(needed.records, log->capacity(), waiting_records,
                                              open_ops == 0 || (is_large && open_ops <= needed.ops));
        const auto has = [slots, tails, records](IterationRoom room) noexcept {
            return slots == room || tails == room || records == room;
        };
        if (has(IterationRoom::none)) return IterationRoom::none;
        return has(IterationRoom::at_pace) ? IterationRoom::at_pace : IterationRoom::whole;
    }

    // True when the marks of the next forwards of the producer go over no mark that a region
    // needs.  An entry asks before its mark, for its own exit too, and it asks for more marks
    // than a nest of forwards has.  So only an exit whose forward wrote no entry has to ask.
    //
    // The queue can be full of marks of forwards with no recorded op, such as the ones that a
    // compiled region replays.  The detect stage takes them at a later op, and no region needs
    // them, so the producer can write over them.  That holds when the pipeline is through with each
    // op and when the stage read the last exit that can give a region.  The stage reads
    // the entry of a forward with its first op, but the exit comes after the last op.
    [[nodiscard]] bool has_mark_room() const noexcept {
        if (reset_.has_mark_room()) [[likely]]
            return true;
        if (reset_.taken_marks() < reset_.last_needed_mark()) return false;
        const uint64_t produced =
            ring_->with_owner([](TraceRing const& ring) noexcept { return ring.total_produced(); });
        return count_processed_ring_ops() >= produced;
    }

private:
    class ResetCells;

    // The room for one more op with that many records in a full buffer, or for the marks of the
    // next forwards.
    [[nodiscard]] static NeededRoom needed_room_of_(FullBuffer full, uint32_t records, TraceRing const& ring,
                                                    MetaLog const& log, ResetCells const& reset) noexcept {
        switch (full) {
            case FullBuffer::trace_ring:
                return NeededRoom::of(RoomCount::ring_slots, ring.total_produced(), TraceRing::CAPACITY, 1,
                                      RecordRoom::kOps);
            case FullBuffer::log_records:
                return NeededRoom::of(RoomCount::log_records, log.total_produced().raw(), log.capacity(), records,
                                      RecordRoom::kRecords);
            case FullBuffer::log_tails:
                return NeededRoom::of(RoomCount::log_tails, ::fixy::bit_cast<uint64_t>(log.tails_produced()),
                                      MetaLog::TAIL_CAPACITY, 1, RecordRoom::kOps);
            case FullBuffer::forward_marks:
                return reset.needed_mark_room();
            default:
                ::fixy::unreachable();
        }
    }

    // The position up to which a stage gave the places of the count back.
    [[nodiscard]] static uint64_t given_position_of_(RoomCount count, TraceRing const& ring, MetaLog const& log,
                                                     ResetCells const& reset) noexcept {
        switch (count) {
            case RoomCount::ring_slots:
                return ring.total_consumed();
            case RoomCount::log_records:
                return log.total_released().raw();
            case RoomCount::log_tails:
                return ::fixy::bit_cast<uint64_t>(log.tails_released());
            case RoomCount::forward_marks:
                return reset.taken_marks();
            case RoomCount::processed_ops:
            default:
                ::fixy::unreachable();
        }
    }

public:
    // The counts of the room that the stages gave back and of the ops that they are through
    // with, as one sum.  It grows with each move of a stage, so two equal sums tell that no
    // stage moved between them.
    [[nodiscard]] uint64_t count_given_room() const noexcept {
        const uint64_t slots = ring_->with_owner([](TraceRing const& ring) noexcept { return ring.total_consumed(); });
        const uint64_t places = meta_log_->with_owner([](MetaLog const& log) noexcept {
            return ::fixy::wrapping_add(log.total_released().raw(), ::fixy::bit_cast<uint64_t>(log.tails_released()));
        });
        const uint64_t worked = ::fixy::wrapping_add(reset_.taken_marks(), total_processed.load_acquire());
        return ::fixy::wrapping_add(::fixy::wrapping_add(slots, places), worked);
    }

    // True in a child of a fork whose parent ran the pipeline at the fork.  No
    // thread of the child runs a stage, so no op of its copy of the ring is
    // processed, and no region comes.  Two acquire loads at most.
    [[nodiscard]] bool has_pipeline_in_parent() const noexcept {
        return pipeline_run_.load_acquire() == PipelineRun::running && is_copy_in_a_child_();
    }

    // The count of the ops of the ring that no pipeline has to process any
    // more: the ops that the ring gave to a consumer before the construction
    // of this object, and each op that the pipeline of this object processed
    // since.  A reader compares it with the head of the ring.  The acquire
    // load of total_processed orders each write of the pipeline before it.
    [[nodiscard]] uint64_t count_processed_ring_ops() const noexcept {
        return ring_base_ + total_processed.load_acquire();
    }

    // The parks of the drain stage that a record ended.  Each one cost the
    // record that reached the position of the park one futex wake on the
    // record path (TraceRing::commit_columns_), so the count over the ops of
    // the ring is the count of the wakes of the record path for each op.  A
    // park that an ask or a stop ended counts none.  The count depends on the
    // schedule of the threads, so the read takes the bare tag of Nondet.
    [[nodiscard]] uint64_t drain_record_wakes(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        return drain_record_wakes_.get();
    }

    // The parks of the publish stage that waited, modulo 2^32, for a test
    // (count_sleeps of fixy/concurrent/ParkWord.h).  Each one makes one call of
    // the kernel.  The count depends on the schedule of the threads, so the
    // read takes the bare tag of Nondet.
    [[nodiscard]] uint32_t publish_sleeps(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        return publish_park_.count_sleeps();
    }

    // The parks of the detect stage that waited while it kept a marker or a work, as
    // publish_sleeps.
    [[nodiscard]] uint32_t detect_sleeps(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        return detect_park_.count_sleeps();
    }

    // The rests of the drain stage, as publish_sleeps.
    [[nodiscard]] uint32_t drain_rests(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        return drain_rest_park_.count_sleeps();
    }

    // The parks of the build stage that waited for the rows of a region, as publish_sleeps.
    [[nodiscard]] uint32_t build_sleeps(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        return build_park_.count_sleeps();
    }

    // The reset.  When compiled replay diverges, the producer requests a
    // restart at the point of the divergence, before it puts the next op
    // into the ring.  The detect stage applies the reset when its count of
    // ops reaches that point, and not when it first reads the request.  The
    // detect stage can still hold ops recorded before the divergence, and
    // two periods of such ops make a region of the shape that diverged.  At
    // the point, the detect stage clears its held ops and restarts the
    // detector, which keeps the periods that broke.  A rollback or a load
    // requests a mark, which the detect stage applies at its point too.
    //
    // Each work item carries the point of the last reset that the detect
    // stage applied before its cut, and each region carries the point of
    // its work.  A region whose point is not the requested point holds ops
    // recorded before the last reset.  The publish stage discards it.  A
    // region that the publish stage gave out just before a request is stale
    // too, so the producer also compares the point of each region that it
    // takes.  Commit markers carry no region, and no reset drops them.
    //
    // The producer requests each reset, on its own thread or in a job on the
    // publish stage that it waits for.  It requests with acquire and release
    // order before it puts the op at the point, so the detect stage reads
    // the request before it reads that op, and it never passes an unapplied
    // point.  The points come from a monotonic counter, so a request never
    // moves the point back.  A newer request replaces an older one that the
    // detect stage did not reach.  Two divergences with no op between them
    // request one point.
    //
    // The three requests write only atomic cells, which two threads can
    // write, so they are const (the doors of a synchronized class of
    // foundation/Transfer.h).
    //
    // A restart names the op at which the foreground left the region, by its
    // schema hash and its shape hash.  The key of the op goes out with
    // release order before the point, and the detect stage reads it after it
    // reads the point with acquire order.  So it reads the key of this
    // request or of a newer one.  A newer request replaces this one, as its
    // point does, and the detect stage applies the newer point after it.
    void request_restart(uint64_t ops_before, SchemaHash divergent_schema, ShapeHash divergent_shape) const noexcept {
        reset_.request_restart(ops_before, divergent_schema, divergent_shape);
    }

    // A mark that replaced an unapplied restart would lose the restart, so
    // the request is then a restart at the point of the mark.  The restart
    // also clears the ops between the two points.  A restart that the detect
    // stage applies after this read only makes the second restart one that a
    // mark would have done.  A mark writes no key, so such a restart reads
    // the key of the restart that it replaces.  The same holds for a gap: a mark
    // keeps an unapplied gap, and a gap keeps an unapplied restart.
    void request_mark(uint64_t ops_before) const noexcept { reset_.request_mark(ops_before); }
    void request_gap(uint64_t ops_before) const noexcept { reset_.request_gap(ops_before); }

    // A change of the numerics of the run at a point, such as a change of
    // the eager word of the front end.  The op stream does not change with
    // the numerics, so the request is a mark: each region cut before the
    // point is stale, and the detector keeps its ops and its periods.  A
    // restart would refute the period of the region that replayed, and the
    // same loop would then get no region under the new numerics.  Each work
    // that the detect stage cuts after the point carries the new hash.
    //
    // The hash goes out with release order before the point, and the detect
    // stage reads it after it reads the point, so it reads the hash of this
    // request or of a newer one.  A newer request has a point that is not
    // before this one, so each region cut between the two points is stale,
    // and no region gives out an old point with a newer hash.
    void request_numerics(uint64_t ops_before, FoldableNumericsHash numerics) const noexcept {
        reset_.request_numerics(ops_before, numerics);
    }

    // A mark of the front end at a stream point: the count of the ops that
    // the producer put into the trace ring before the marked op.  The mark
    // goes into the queue of the marks (ResetCells), and the detect stage
    // gives it to the detector when the op at its point is the next op
    // (IterationDetector::note_mark).  So the detector places each mark at
    // its op, also when the detect stage runs far behind the producer.  The
    // detector cuts the iterations at the marks, or takes the phase of a
    // period from them.  A mark is no reset: the detector keeps its ops and
    // its history.
    void note_mark(IterationDetector::MarkKind kind, uint64_t ops_before) const noexcept {
        reset_.note_mark(kind, ops_before);
    }

    // The exit of a forward at a stream point: the count of the ops that the
    // producer put into the trace ring before the exit.  It goes through the
    // same queue, so the detector gets the entries and the exits in the order
    // of the program (IterationDetector::end_forward).  The detect stage takes
    // an exit at the end of a batch of ops, and the exit of a whole forward
    // that recorded an op asks the drain stage for its ops.  The stage then
    // sends a batch at once, also one with no op, when it took the last op of
    // the forward before the exit.  So the region of a forward waits for no op
    // after it.  A flush after the exit covers the region too.
    //
    // No other exit can give a region, so it asks for nothing and pays no
    // wake: a forward with no recorded op is one that a compiled region
    // replayed, and a forward that is not whole raised an error, left its
    // replay in the middle, or lost an op.
    //
    // The whole body stands in the caller.  Some hundred ops come between two exits,
    // so the code of a call would be cold at each one.
    CRUCIBLE_INLINE void note_exit(IterationDetector::ForwardEnd end, uint64_t ops_before) const noexcept {
        reset_.note_exit(end, ops_before);
        if (can_give_region_(end)) ask_drain_();
    }

    // The forwards that gave no region because the queue of the marks lost their entry or their
    // exit.  A mark never waits for the detect stage.  So a producer that does not ask for room
    // (has_mark_room), or whose setting permits no pause, writes over marks that the stage did
    // not read when it runs hundreds of forwards while that stage is behind (ResetCells).  Only
    // a whole forward with a recorded op counts, because no other one can give a region.  The
    // detect stage counts them at the next entry that it reads.  So after a flush that follows
    // a later op, the count covers each forward before that op.
    [[nodiscard]] uint64_t lost_forwards() const noexcept { return reset_.lost_forwards(); }

    // Asks the drain stage from the producer thread, in two cases.  The ask costs one futex
    // wake when the drain stage parks.
    //   - An op that a full tail ring refused, when the trace ring holds no op.  The detect
    //     stage holds the ops before the gap, and their records stay in the metadata log
    //     until the stage reads the gap (IterationDetector::note_gap).  With no op in the
    //     trace ring, no later batch brings the gap there.
    //   - Wide ops with kRecordsOfAnAsk records together.
    void ask_drain_for_producer() const noexcept { ask_drain_(); }

    // The asks that the drain stage got: one for each flush that waits, for each exit of a forward
    // that can give a region, for each wait for room, and for each ask of the producer above.
    [[nodiscard]] uint64_t drain_asks() const noexcept { return drain_asks_.load_acquire(); }

    [[nodiscard]] StreamPoint requested_reset() const noexcept { return reset_.requested(); }

    // The op of the last restart request.
    [[nodiscard]] IterationDetector::OpKey requested_divergent_op() const noexcept { return reset_.divergent_op(); }

    // The point of the last reset that the detect stage applied.
    [[nodiscard]] StreamPoint applied_reset() const noexcept { return reset_.applied(); }

private:
    // True for the exit of a forward that can give a region: a whole one with a recorded op.
    [[nodiscard]] static bool can_give_region_(IterationDetector::ForwardEnd const& end) noexcept {
        return end.is_whole && end.length != 0;
    }

    // The due marks that a read of the queue of the marks takes
    // (ResetCells::give_due_marks).
    enum class DueMarks : uint8_t {
        all,
        exits,
    };

    // The cells of the reset protocol, and the doors of the protocol.  Each
    // cell has one writer:
    //   - requested_: the point of the last request.  The producer writes it
    //     through the three requests, on its own thread or in a job on the
    //     publish stage that it waits for.
    //   - numerics_: the numerics of the last request_numerics, or of
    //     set_numerics.  The producer writes it, or the caller of a Stopped
    //     handle while no pipeline runs.
    //   - divergent_op_: the op of the last restart request.  The producer
    //     writes it.
    //   - marks_: the marks of the front end, each with its stream point and its
    //     kind (crucible/MarkQueue.h).  The producer writes them, and the detect
    //     stage reads them before each op.
    //   - forwards_ended_: the exits of the forwards that can give a region.
    //     The producer writes it, and each entry carries it.
    //   - lost_forwards_: the count of lost_forwards.  The detect stage writes
    //     it.
    //   - applied_: the point of the last reset that the detect stage applied.
    //     The detect stage writes it (the writer of a counter of
    //     fixy/Mutation.h), with the proof that its stage token makes.
    // The detect stage reads the three cells of the request and writes the
    // applied point in apply_due.  It gives the cells to the frames of a batch
    // as an argument, and no other part of the thread, because the thread holds
    // erased callables, which no gate of a frame reads through.
    class ResetCells {
    public:
        // The three requests of BackgroundThread.  They write only atomic
        // cells, which two threads can write, so they are const.
        void request_restart(uint64_t ops_before, SchemaHash divergent_schema,
                             ShapeHash divergent_shape) const noexcept {
            divergent_op_.store_release(IterationDetector::OpKey::of(divergent_schema, divergent_shape));
            (void)requested_.try_advance(StreamPoint::restart_at(ops_before));
        }
        void request_mark(uint64_t ops_before) const noexcept { request_at_least_(ops_before, StreamReset::mark); }
        void request_gap(uint64_t ops_before) const noexcept { request_at_least_(ops_before, StreamReset::gap); }
        void request_numerics(uint64_t ops_before, FoldableNumericsHash numerics) const noexcept {
            set_numerics(numerics);
            request_mark(ops_before);
        }
        // The numerics of the stream with no point, for set_numerics_ of a
        // Stopped handle.
        void set_numerics(FoldableNumericsHash numerics) const noexcept { numerics_.store_release(numerics.value()); }

        // Writes the mark of an entry (MarkQueue::write).  The second word holds the
        // count of the forwards before it that can give a region, so the detect stage
        // finds each one whose marks are gone.  An entry also looks early how far the
        // stage is, so an exit seldom does.
        void note_mark(IterationDetector::MarkKind kind, uint64_t ops_before) const noexcept {
            marks_.look_early();
            marks_.write({.point = (ops_before << 2) | uint64_t{::fixy::bit_cast<uint8_t>(kind)},
                          .end = forwards_ended_.load_acquire()});
        }

        // Writes the mark of an exit (MarkQueue::write).  The second word holds the
        // end of the forward, so an exit names its forward with no other mark.
        CRUCIBLE_INLINE void note_exit(IterationDetector::ForwardEnd end, uint64_t ops_before) const noexcept {
            const uint64_t model = ::fixy::bit_cast<uint8_t>(end.model);
            const uint64_t use = ::fixy::bit_cast<uint16_t>(end.use);
            marks_.write(
                {.point = (ops_before << 2) | kExitBit,
                 .end = uint64_t{end.length} | (model << 32) | (uint64_t{end.is_whole ? 1u : 0u} << 40) | (use << 48)});
            if (!can_give_region_(end)) return;
            forwards_ended_.store_release(forwards_ended_.load_acquire() + 1);
            last_needed_mark_.store_release(marks_.written());
        }

        [[nodiscard]] uint64_t lost_forwards() const noexcept { return lost_forwards_.get(); }

        // The room for the marks of the next forwards (has_mark_room), and the count of the
        // marks that the detect stage is through with.
        [[nodiscard]] bool has_mark_room() const noexcept { return marks_.has_room(MARKS_ASKED); }
        [[nodiscard]] NeededRoom needed_mark_room() const noexcept {
            // The program can write the oldest slot at any time, so one slot counts for nothing.
            return NeededRoom::of(RoomCount::forward_marks, marks_.written(), MARKS_QUEUED - 1, MARKS_ASKED,
                                  RecordRoom::kMarks)
                .with_floor(last_needed_mark());
        }
        [[nodiscard]] uint64_t taken_marks() const noexcept { return marks_.taken(); }
        // The count of the marks that the producer wrote.
        [[nodiscard]] uint64_t written_marks() const noexcept { return marks_.written(); }
        // The count of the marks up to the last exit that can give a region.
        [[nodiscard]] uint64_t last_needed_mark() const noexcept { return last_needed_mark_.load_acquire(); }

        // Gives the marks of the queue from the cursor whose point is at most
        // next_op to the detector, in the order of the marks, and moves the
        // cursor past them.  A mark past next_op stays for a later op, so the detector
        // gets each mark when the op at its point is the next op.  Gives true
        // when one of them is the exit of a forward that is an iteration.  Such
        // a forward has an op, so at most one ends at one point.  With
        // DueMarks::exits the walk stops at the first entry: a reset at the
        // point of an entry comes before the entry, so the entry waits for its
        // op.
        //
        // O(the marks it gives).
        [[nodiscard]] bool give_due_marks(MarkCursor& cursor, uint64_t next_op, IterationDetector& detector,
                                          DueMarks due) const noexcept {
            bool has_iteration = false;
            marks_.walk(cursor.place, [this, &cursor, &detector, &has_iteration, next_op,
                                       due](MarkWords const& mark, bool is_after_loss) noexcept {
                const bool is_exit = (mark.point & kExitBit) != 0;
                if ((mark.point >> 2) > next_op || (due == DueMarks::exits && !is_exit)) return false;
                if (give_mark_(mark, is_after_loss, cursor.forwards, next_op, detector)) has_iteration = true;
                return true;
            });
            return has_iteration;
        }

        [[nodiscard]] StreamPoint requested() const noexcept { return requested_.get(); }
        [[nodiscard]] IterationDetector::OpKey divergent_op() const noexcept { return divergent_op_.load_acquire(); }
        [[nodiscard]] StreamPoint applied() const noexcept { return applied_.get(); }

        // The applied point, as its one writer reads it: the detect stage, with
        // the proof that its token makes.  Each other thread reads applied().
        [[nodiscard]] StreamPoint applied_by_detect_stage(DetectStage const& stage) const noexcept {
            return applied_.peek_relaxed(stage.prove_sole_writer<AppliedWriter>());
        }

        // Applies the requested reset to the state of the detect stage when the
        // count of ops that the stage read is at its point.  The detect stage
        // calls it before each op and after each batch, with its token and its
        // state.
        void apply_due(DetectStage const& stage, DetectState& detect) noexcept;

    private:
        // Requests a reset of the kind, or of the kind of the last request when that one
        // drops more and the detect stage did not apply it yet.
        void request_at_least_(uint64_t ops_before, StreamReset kind) const noexcept {
            const StreamPoint last = requested_.get();
            const bool keeps_last = applied_.get() != last && last.kind() > kind;
            (void)requested_.try_advance(StreamPoint::at(ops_before, keeps_last ? last.kind() : kind));
        }

        // Gives one mark to the detector.  The second word of an entry tells how many
        // forwards a loss before it took: the forwards before the entry, less the ones
        // that the cursor counted.  Gives true when the mark is the exit of an iteration.
        [[nodiscard]] bool give_mark_(MarkWords const& mark, bool is_after_loss, uint64_t& forwards, uint64_t next_op,
                                      IterationDetector& detector) const noexcept {
            if ((mark.point & kExitBit) != 0) {
                // An exit after a loss has no entry, so the detector refuses it, and the
                // next entry counts its forward as lost.
                const IterationDetector::ForwardEnd end = end_of_(mark.end);
                if (!is_after_loss && can_give_region_(end)) ++forwards;
                return detector.end_forward(end);
            }
            if (mark.end != forwards) [[unlikely]] {
                (void)lost_forwards_.bump_by(mark.end - forwards);
                forwards = mark.end;
            }
            detector.note_mark(::fixy::enum_from_field<IterationDetector::MarkKind, 1>(mark.point), next_op,
                               mark.point >> 2);
            return false;
        }

        // The cells of the request are mutable, because the const requests
        // write them, and two threads can write each one.
        mutable ::fixy::AtomicMonotonic<StreamPoint> requested_ =
            ::fixy::mint_atomic_monotonic<StreamPoint>(StreamPoint{});
        // Each store writes the hash of a FoldableNumericsHash.  The cell holds
        // the bare hash, because the base Atomic has no word for a Refined of a
        // trivially copyable value.  So the detect stage mints the hash again
        // with the checked mint, one time for each reset that it applies.
        mutable ::fixy::Atomic<NumericsHash> numerics_{kDefaultNumerics.value()};
        mutable ::fixy::Atomic<IterationDetector::OpKey> divergent_op_{IterationDetector::OpKey{}};
        // The near slots of the marks (crucible/MarkQueue.h).  A usual program never
        // leaves them.  They fill 1 KiB, and an exit thus touches the same page each
        // time.  The first touch of a cold page takes up to 1 us, and 10 to 20 us
        // after the NUMA balancing of the kernel took the page away.
        static constexpr uint32_t NEAR_MARKS = 32;

        // The queue of the marks, for a producer that is NEAR_MARKS marks or more
        // ahead.  A forward gives two marks, so the queue holds the marks of 1,024
        // forwards that the detect stage did not reach.
        //
        // That count comes from the rest of the drain stage (kDrainRest of
        // src/BackgroundThread.cpp).  The stage rests for 30 us, and the kernel
        // ends a sleep up to 50 us late.  A forward with one op takes at least
        // 0.14 us at these doors, so at most 572 forwards come in one rest.
        // The next power of two leaves 63 us for the way of the ops to the
        // detect stage.
        static constexpr uint32_t MARKS_QUEUED = 2048;
        // The marks that an entry asks room for: its own mark, the one of its exit, and the
        // ones of the forwards inside of it.
        static constexpr uint32_t MARKS_ASKED = 32;

        // The two words of one mark (MarkWords).  The point stands in the high bits
        // of the first word, bit 1 is set for an exit, and bit 0 is the kind of an
        // entry.  The second word of an entry is the count of forwards_ended_.
        // The second word holds the end of a forward for an exit: its
        // length in the low 32 bits, the number of its model in the next 8
        // bits, whether it is whole in the bit after them, and the use of the
        // number in the high 16 bits.
        static constexpr uint64_t kExitBit = 2;

        [[nodiscard]] static IterationDetector::ForwardEnd end_of_(uint64_t word) noexcept {
            return IterationDetector::ForwardEnd{
                .length = ::fixy::wrapping_narrow<uint32_t>(word),
                .model = IterationDetector::ModelNumber{::fixy::wrapping_narrow<uint8_t>(word >> 32)},
                .is_whole = ((word >> 40) & 1) != 0,
                .use = IterationDetector::ModelUse{::fixy::wrapping_narrow<uint16_t>(word >> 48)}};
        }

        mutable ::fixy::AtomicMonotonic<uint64_t> lost_forwards_ = ::fixy::mint_atomic_monotonic<uint64_t>(uint64_t{0});
        // The producer writes the count beside the near slots of the marks, so an exit
        // touches neighbor lines.
        alignas(64) mutable ::fixy::Atomic<uint64_t> forwards_ended_{0};
        mutable ::fixy::Atomic<uint64_t> last_needed_mark_{0};
        MarkQueue<NEAR_MARKS, MARKS_QUEUED> marks_{};
        struct AppliedWriter final {};
        ::fixy::AtomicMonotonic<StreamPoint, ::fixy::SoleWriterProof<DetectStage, AppliedWriter>> applied_ =
            ::fixy::mint_atomic_monotonic<StreamPoint, ::fixy::SoleWriterProof<DetectStage, AppliedWriter>>(
                StreamPoint{});
    };
    ResetCells reset_{};

    // The two marks of the mailbox of the publish-stage state.
    enum class MailboxMark : uint8_t {
        closed,  // no publish stage runs, so a caller may own the state
        runs_inline,  // a caller runs a job while no publish stage runs
    };

    // The mailbox of the publish-stage state.  It holds one of four values:
    //   the mark closed        no publish stage runs, so a caller may own the state
    //   the mark runs_inline   a caller runs a job while no publish stage runs
    //   empty                  the publish stage runs and no job waits
    //   a job                  the publish stage runs, and this job waits for it
    // The publish stage opens it as its first act and closes it as its last,
    // so a job posted while the stage runs runs on the stage, and any other
    // job runs on its caller.  The stage waits to open while a caller runs a
    // job inline.  No job is claimed twice, because each side claims it by
    // one compare-and-swap on this word.  A job lives in the frame of its
    // caller, and the mailbox holds it on the brand of a job (OwnerJobBrand).
    using JobLink = ::fixy::MarkedLink<OwnerJob, MailboxMark>;

    alignas(64)::fixy::Atomic<JobLink> owner_mailbox_{JobLink::mark(MailboxMark::closed)};

    // A mark in the mailbox while the stage runs.  The stage opened the
    // mailbox, and only the stage closes it, so a mark there means a second
    // stage or a caller that runs inline beside the stage.  The state would
    // then have two owners, so the process ends.
    [[noreturn]] CRUCIBLE_COLD static void refuse_mark_beside_the_stage_(MailboxMark /*marked*/) noexcept {
        ::fixy::fatal("the owner mailbox holds a mark while the publish stage runs: the state has two owners");
    }

    // An open mailbox when a stage opens it.  Only the stage opens the
    // mailbox, so the empty word or a job there means a second stage.
    [[noreturn]] CRUCIBLE_COLD static void refuse_second_stage_() noexcept {
        ::fixy::fatal("the owner mailbox is open when the publish stage opens it: a second stage runs");
    }

    // One acquire load when no job waits, which is the common case.
    // The parameter proves that the caller is the stage.  The job gets a
    // proof of its own.
    void serve_owner_mailbox_(PublishStage const&) noexcept {
        owner_mailbox_.load_acquire().match([] noexcept {},
                                            [this](JobLink::LinkRef served) noexcept {
                                                served->call(PublishStage{});
                                                owner_mailbox_.store_release(JobLink{});
                                                // The caller returns once it reads done, and its record dies
                                                // with its stack frame, so nothing reads the record after
                                                // this store.
                                                served->done.store_release(true);
                                            },
                                            [](MailboxMark marked) noexcept { refuse_mark_beside_the_stage_(marked); });
    }

    // Whether the owner mailbox holds a posted job, with an acquire read, so
    // a park of the stage reads a job that a post stored before its notify.
    // The test of the park captures the mailbox and not the owner, which holds
    // borrows (ParkKeepsNoBorrow of fixy/concurrent/ParkWord.h).
    [[nodiscard]] static bool has_owner_job_(PublishStage const&, ::fixy::Atomic<JobLink> const& mailbox) noexcept {
        return mailbox.load_acquire().match([] noexcept { return false; },
                                            [](JobLink::LinkRef) noexcept { return true; },
                                            [](MailboxMark) noexcept { return false; });
    }

    void close_owner_mailbox_(PublishStage const&) noexcept {
        owner_mailbox_.exchange_acq_rel(JobLink::mark(MailboxMark::closed))
            .match([] noexcept {},
                   [](JobLink::LinkRef served) noexcept {
                       served->call(PublishStage{});
                       served->done.store_release(true);
                   },
                   [](MailboxMark marked) noexcept { refuse_mark_beside_the_stage_(marked); });
    }

    void open_owner_mailbox_() noexcept {
        enum class OpenStep : uint8_t {
            Opened,
            Wait,
        };
        while (owner_mailbox_.cas_acq_rel(JobLink::mark(MailboxMark::closed), JobLink{})
                   .match([](::fixy::Unit /*swapped*/) noexcept { return OpenStep::Opened; },
                          [](::fixy::CasRefusal<JobLink> refused) noexcept {
                              // The stage waits while a caller runs a job
                              // inline.  The empty word or a job means a
                              // second stage runs, and the state would then
                              // have two owners.
                              return refused.observed.match(
                                  [] noexcept -> OpenStep { refuse_second_stage_(); },
                                  [](JobLink::LinkRef /*job*/) noexcept -> OpenStep { refuse_second_stage_(); },
                                  [](MailboxMark /*marked*/) noexcept { return OpenStep::Wait; });
                          })
               == OpenStep::Wait) {
            CRUCIBLE_SPIN_PAUSE;
        }
    }

    // The holder of a stage: the address key of a background thread, or no
    // value.  The key only compares for identity, and it reaches no object.
    // So a key that a thread keeps past the end of its background thread
    // reads nothing.
    using StageHolder = ::fixy::Option<::fixy::AddressKey>;

    // The key of this background thread as the holder of its stage.
    [[nodiscard]] StageHolder stage_holder_() const noexcept {
        return StageHolder::some(::fixy::mint_address_key(this));
    }

    // True when this thread holds the stage of this background thread.
    [[nodiscard]] bool holds_stage_on_this_thread_() const noexcept {
        return stage_held_by_this_thread_() == stage_holder_();
    }

    // The key of the background thread whose stage this thread holds, or no
    // value.  Only the checks of run_on_publish_stage and of flush read it, on
    // the cold path.  It is one object for each thread of the
    // process, so each shared library reads the same copy on a thread.  It is
    // a static local of its function, so it is no member, and no splice of a
    // member reaches it.  The initial-exec model of CRUCIBLE_THREAD_CELL makes
    // each access one load relative to the thread pointer, with no call of
    // __tls_get_addr.
    CRUCIBLE_PROCESS_WIDE [[nodiscard]] static StageHolder& stage_held_by_this_thread_() noexcept {
        CRUCIBLE_THREAD_CELL static thread_local constinit StageHolder held{};
        return held;
    }

    // The publish stage holds the mailbox open for as long as this scope
    // lives, so every way out of the stage closes it.  A mailbox left open
    // would make each later job wait for a stage that no longer runs.  The
    // proof that the constructor takes shows that the stage opens the
    // scope, and the scope keeps no reference to it.
    class OwnerMailboxScope {
    public:
        OwnerMailboxScope(BackgroundThread& owner, PublishStage const&) noexcept
            : owner_{owner}, held_before_{stage_held_by_this_thread_()} {
            owner_.open_owner_mailbox_();
            stage_held_by_this_thread_() = owner_.stage_holder_();
        }
        ~OwnerMailboxScope() {
            stage_held_by_this_thread_() = held_before_;
            owner_.close_owner_mailbox_(PublishStage{});
        }
        OwnerMailboxScope(const OwnerMailboxScope&) = delete("the scope closes the mailbox once");
        OwnerMailboxScope& operator=(const OwnerMailboxScope&) = delete("the scope closes the mailbox once");

    private:
        BackgroundThread& owner_;
        StageHolder held_before_;
    };

public:
    static constexpr uint32_t BATCH_SIZE{BgTraceBatch::most_rows.raw()};

    // The payloads below are plain data.  A stage reaches the thread it
    // serves through its input end (StageInput), so no payload points back
    // at the owner, and the effect row of each payload is read off data
    // alone.

    struct BgPipelineDone {};
    // The go signal of the drain stage.  run() pushes it once, before the
    // stages start.
    struct BgPipelineStart {};

public:
    // The one release of the metadata log.  The publish stage calls it at each
    // turn of its loop with the floor that the build stage stored
    // (crucible/CopiedFloors.h).  It moves the tail toward the floor when the
    // floor is past the tail, which gives the records before the new tail back to
    // the foreground.  One call ends at most one segment of the log, and it gives
    // the position up to which the records are free.  The caller calls again until
    // that is the floor.  A floor at or before the tail
    // changes nothing, and a floor past the head ends the process.  The proof
    // shows that the caller is the publish stage, the one writer of the tail.
    [[nodiscard]] MetaIndex release_meta_log_part(PublishStage const& stage, MetaIndex meta_floor)
        CRUCIBLE_NO_THREAD_SAFETY;

    // The one release of the tails of the log (crucible/ScalarTail.h), with
    // the rule of release_meta_log_part, but in one call.  The publish stage calls it after the release
    // of the records.
    void release_tails(PublishStage const& stage, TailRecord tail_floor) CRUCIBLE_NO_THREAD_SAFETY;

    // One step of the work on the memory of the metadata log (crucible/LogRest.h), and the
    // work that is left.  The publish stage takes a message between two steps.  A step of an
    // idle stage is for at most one segment, so a message and a stop wait for no more.  While
    // the stage has other work, the step makes some segments (MetaLog::provision_beside), it
    // wants fewer ready ones, and the work stays.  The proof shows that the caller is the
    // publish stage, the thread of the consumer end.
    [[nodiscard]] detail::LogWork step_meta_log(PublishStage const& stage, detail::LogWork work, ProvisionerLoad load)
        CRUCIBLE_NO_THREAD_SAFETY;

    // Makes the RegionNode of the region and its MemoryPlan from the figures of
    // the packing, publishes the region and gives its memory to the region
    // store.  The context of the publish stage allocates the node and the plan,
    // and is handed to the region callback, which runs on the same thread.
    // After the callback, the sweep releases each region that no holder names.
    // The publication carries reset_point and forward, the point and the model of
    // its work.  A full store takes no region, and the call then gives the region
    // back, with its offsets.
    [[nodiscard]] ::fixy::Option<PlannedRegion> publish_region(MakeRegionCtx const& ctx, PublishStage const& stage,
                                                               PlannedRegion planned, StreamPoint reset_point,
                                                               IterationDetector::ForwardOwner forward)
        CRUCIBLE_NO_THREAD_SAFETY;

private:
    // Publishes the base region one time more, for an iteration that is equal to it
    // (crucible/RegionBase.h).  The region keeps its slot, its key and its
    // place in the queue, so the store and the queue do not grow.  Complexity: the
    // callback and the sweep.
    void publish_again_(MakeRegionCtx const& ctx, PublishStage const& stage, StreamPoint reset_point,
                        IterationDetector::ForwardOwner forward) noexcept CRUCIBLE_NO_THREAD_SAFETY;

    // Gives the region of a key to the owner of the pipeline, and sweeps the store
    // after that.
    void give_to_owner_(MakeRegionCtx const& ctx, PublishStage const& stage, RegionKey key, StreamPoint reset_point,
                        IterationDetector::ForwardOwner forward) noexcept CRUCIBLE_NO_THREAD_SAFETY;

    // Makes room in a full store with one sweep and fresh marks.  False when the
    // sweep frees no slot, and the caller then discards its region.
    // Complexity: O(1) with a free slot, and else the sweep (sweep_regions_).
    [[nodiscard]] bool has_room_after_sweep_(PublishStage const& stage) CRUCIBLE_NO_THREAD_SAFETY;

    // The start of a Stopped handle or of a holder.  It seals the global schema
    // and kernel tables, and starts the pipeline thread on the ring and the
    // metadata log of the constructor.  The thread runs the pipeline under the
    // background context, which it takes from the door.
    //
    // Sealing the global registration tables here turns "all registrations
    // complete before the background thread starts" into a load-bearing
    // rule: a late registration is rejected by the table contract instead of
    // racing the lookups this thread performs.
    // The init context is the authority to start the thread.  The caller holds
    // the one Stopped handle of this object, so no pipeline runs.
    //
    // A start after a stop continues the stream of the last pipeline.  The
    // ring keeps the ops that the last pipeline did not read, and the detect
    // stage keeps its held ops, its detector and its cursor of the log.  Each
    // start reads the two sides of the constructor, so no start can name a
    // different side.
    //
    // A stop gives no side back, because this object holds the Refs to the two
    // sides for its whole life.  So after a stop no caller has the consumer
    // end that a reset of the ring or of the log takes.  Such a reset would
    // also break this object, because ring_base_, total_processed, the cursor
    // of the log and the held ops count from the first op of the stream.
    //
    // The start makes five threads: this call starts the pipeline thread, and
    // the pipeline thread starts one for each stage.  The host can refuse each
    // of them, such as with no thread left.  So the call waits for the report of
    // the pipeline thread (start_report_).  After a refusal it
    // gives the error number, no thread of the pipeline runs, and the claim of
    // the CPU of the producer is back.  A later start then works.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> start_(::fixy::InitLoadCtx const& startup,
                                                                               PlanTarget const& target)
        CRUCIBLE_NO_THREAD_SAFETY;

    // Sets the numerics hash of the start of the run, which the build folds
    // into each region until a request_numerics (Stopped).  The start of the
    // pipeline thread orders the write before each read of the pipeline.
    void set_numerics_(FoldableNumericsHash numerics) noexcept CRUCIBLE_NO_THREAD_SAFETY;

    // The stop of a Running handle.  It signals the drain stage to stop and
    // joins the pipeline thread, through request_stop_ and the join of
    // thread_.  The end of this object does the same when the thread still
    // runs.  The pipeline joins its stage threads before the thread ends.  The
    // signal wakes a parked drain stage (signal_stop), so the stage reads it
    // at once.
    void stop_() CRUCIBLE_NO_THREAD_SAFETY;

public:
    ~BackgroundThread() CRUCIBLE_NO_THREAD_SAFETY;

    // src/BackgroundThread.cpp defines it, where the pipeline is a complete
    // type.  Only a frame door and a holder have the key of the first parameter
    // (BackgroundThreadKey).  The caller gives the allocation capability of its
    // context, and the pipeline takes its storage through it.  The object keeps
    // a Ref to the consumer side of the trace ring and a Ref to the consumer
    // side of the metadata log, and each run of the pipeline reads the two.  No
    // consumer of the ring runs at the construction.  The limits of the setup
    // size the region store and the uncompiled queue, and set the retained
    // limit of the two scratch arenas.
    //
    // The order rule: the two sides, the callback and the marks call outlive
    // this object.  A frame door takes them as arguments, so they outlive the
    // frame.  A holder is the last member of its owner.  The end of this object
    // joins the pipeline thread, so no stage reads a side after the end of its
    // split.  The Vigil holds ring_, meta_log_, region_ready_ and region_marks_
    // before bg_.
    //
    // The scratch is the memory of the arena of the build stage, which the caller
    // took first (try_back_scratch).  The note keeps a refusal of the host to give
    // the memory of a table.  After a refusal, each later table asks the host for
    // nothing.  No pipeline can run on a thread with such a note.
    BackgroundThread(BackgroundThreadKey const& key, ::foundation::effects::Alloc allocation, TraceRingSide& ring_side,
                     MetaLogSide& meta_log_side, Setup const& setup, TraceScratch::Backing&& scratch,
                     ::fixy::TakeNote& note);

    // The memory of the scratch of one background thread, or the refusal of the host:
    // about 1 GiB of address space, with 1 MiB of it committed.
    [[nodiscard]] static ::fixy::Result<TraceScratch::Backing, ::foundation::os::Errno> try_back_scratch() noexcept {
        return TraceScratch::try_back(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 20});
    }
    BackgroundThread(const BackgroundThread&) =
        delete("BackgroundThread owns the pipeline thread, and its Refs name the one consumer of each side");
    BackgroundThread& operator=(const BackgroundThread&) =
        delete("BackgroundThread owns the pipeline thread, and its Refs name the one consumer of each side");
    BackgroundThread(BackgroundThread&&) =
        delete("the pipeline thread reaches this object and its Refs to the two sides at one address");
    BackgroundThread& operator=(BackgroundThread&&) =
        delete("the pipeline thread reaches this object and its Refs to the two sides at one address");

    // The retained limit of the scratch arena of the build stage
    // (PipelineLimits::scratch_retained).
    [[nodiscard]] ::fixy::Quantity<::fixy::unit::Byte, size_t> scratch_retained_limit() const noexcept {
        return scratch_retained_limit_;
    }

    // The doors of the publish stage, which a job of run_on_publish_stage
    // gets in place of the BackgroundThread.  Only that door builds a view,
    // on the thread that owns the state of the publish stage, and the view
    // lives for the call of the job.  A job then reaches no state of another
    // stage.  The view stays on that thread, so it is a proof of the stage.
    // The doors of the region store and of the scratch arena of the stage are
    // doors of the view alone.  The other four doors call a body of the class
    // that a second caller shares.
    class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] PublishStageView {
    public:
        PublishStageView(const PublishStageView&) = delete("a view lives for the call of one job");
        PublishStageView& operator=(const PublishStageView&) = delete("a view lives for the call of one job");
        PublishStageView(PublishStageView&&) = delete("a view lives for the call of one job");
        PublishStageView& operator=(PublishStageView&&) = delete("a view lives for the call of one job");
        ~PublishStageView() = default;

        void request_mark(uint64_t ops_before) noexcept { owner_.request_mark(ops_before); }

        // Marks a region that the owner gives to its foreground outside the
        // publication slot, such as the region of a rollback, and gives its
        // link, or none when the store released it.  The store then releases
        // the region only after a later write of the foreground holders that
        // does not name it.  It is the one door that gives the link of a
        // region of the store, so each link that leaves a job names a region
        // that the store keeps.  A key of a region that the store released
        // changes nothing.
        ConstRegionLink keep_region(PublishStage const& stage, RegionKey key) noexcept;

        // keep_region of the last published region, or none before the first
        // publish.
        ConstRegionLink keep_active_region(PublishStage const& stage) noexcept;

        // True when the store holds the region of a key.  The publish stage
        // owns the store.  Complexity: two compares.
        [[nodiscard]] bool holds_region(PublishStage const& stage, RegionKey key) const noexcept;

        // Lends the region of a key to body, and gives the result of body, or
        // none when the store released the region.  The body passes the gates
        // of a frame body and gives a result that holds no borrow
        // (RegionReadBody), so no link of the region leaves the call.  A link
        // that leaves the publish stage comes from keep_region.  Complexity:
        // two compares and the body.
        template <class Body>
            requires RegionReadBody<Body>
        [[nodiscard]] RegionReadAnswer<Body> with_region(PublishStage const& stage, RegionKey key,
                                                         Body&& body) const noexcept {
            BackgroundThread const& owner = owner_;
            return owner.region_store_.with(stage, [key, &body](RegionStore const& store) noexcept {
                const auto memory = store.get(key);
                return memory.match(
                    [&body](auto const& found) noexcept {
                        return answer_region_read(*found->stored.region, static_cast<Body&&>(body));
                    },
                    []() noexcept { return RegionReadAnswer<Body>{}; });
            });
        }
        template <class Body>
            requires(!RegionReadBody<Body>)
        void with_region(PublishStage const&, RegionKey, Body&&) const =
            delete("a body of with_region reads the region in the call: it throws nothing, its result holds no "
                   "borrow, and it stores no borrow outside, so no link of the region leaves the call.  Take a link "
                   "that leaves the job with keep_region, which keeps the region in the store");
        // with_region of the last published region, or none before the first
        // publish.
        template <class Body>
            requires RegionReadBody<Body>
        [[nodiscard]] RegionReadAnswer<Body> with_active_region(PublishStage const& stage, Body&& body) const noexcept {
            // The arm reaches the owner, so the match reads a copy of the key.
            return ::fixy::Option<RegionKey>{owner_.last_published_}.match(
                [this, &stage, &body](RegionKey last) noexcept {
                    return with_region(stage, last, static_cast<Body&&>(body));
                },
                []() noexcept { return RegionReadAnswer<Body>{}; });
        }
        template <class Body>
            requires(!RegionReadBody<Body>)
        void with_active_region(PublishStage const&, Body&&) const =
            delete("a body of with_active_region reads the region in the call: it throws nothing, its result holds "
                   "no borrow, and it stores no borrow outside, so no link of the region leaves the call.  Take a "
                   "link that leaves the job with keep_active_region, which keeps the region in the store");

        // The count of regions in the store, and the count of published
        // regions that a full store discarded.  The publish stage owns the
        // store.
        [[nodiscard]] uint32_t region_count(PublishStage const& stage) const noexcept;
        [[nodiscard]] uint64_t regions_dropped_full(PublishStage const& /*stage*/) const noexcept {
            return owner_.regions_dropped_full_;
        }

        // The generation at which the region of the key left the view of the
        // foreground (RegionMemory::NOT_LEFT when it did not), or none when
        // the store released the region.  The publish stage owns the store.
        [[nodiscard]] ::fixy::Option<uint64_t> left_generation_of(PublishStage const& stage,
                                                                  RegionKey key) const noexcept;

        // The bytes of the blocks of the arenas of the regions in the store:
        // the runs, the node and the plan of each region.  The publish stage
        // owns the store.  Complexity: O(S) for S used slots of the store.
        [[nodiscard]] ::fixy::Quantity<::fixy::unit::Byte, size_t>
        region_bytes(PublishStage const& stage) const noexcept;

        // Publishes the region, or gives it back when the store is full.
        [[nodiscard]] ::fixy::Option<PlannedRegion> publish_region(MakeRegionCtx const& ctx, PublishStage const& stage,
                                                                   PlannedRegion planned, StreamPoint reset_point,
                                                                   IterationDetector::ForwardOwner forward)
            CRUCIBLE_NO_THREAD_SAFETY {
            return owner_.publish_region(ctx, stage, std::move(planned), reset_point, forward);
        }

        void release_meta_log(PublishStage const& stage, MetaIndex meta_floor) CRUCIBLE_NO_THREAD_SAFETY {
            while (owner_.release_meta_log_part(stage, meta_floor) != meta_floor) {}
        }

        [[nodiscard]] UncompiledRegions const& uncompiled_regions() const noexcept {
            return owner_.uncompiled_regions();
        }

    private:
        friend struct BackgroundThread;
        explicit PublishStageView(BackgroundThread& owner) noexcept : owner_{owner} {}

        BackgroundThread& owner_;
    };

    // The bounds of the capacity of the pointer map.  The map doubles when half
    // of its slots hold an entry, so an insert always finds an empty slot.
    // Each entry comes from one metadata record of the work, and the records of
    // a work are a run of the metadata log, at most MetaLog::MAX_CAPACITY
    // records.  So the map never needs more than MAX_PTR_MAP_CAP slots.
    static constexpr uint32_t MIN_PTR_MAP_CAP = 1024;
    static constexpr uint32_t MAX_PTR_MAP_CAP = 2 * MetaLog::MAX_CAPACITY;

    // Open-addressing map from the storage of a tensor to the last op that
    // wrote it, the output port of that op, the slot of the storage and the
    // last op that read it.  A slot counts as empty when slot.gen differs
    // from map_gen_, so bumping map_gen_ clears the whole table in constant
    // time and only the wrap-around every 255 calls needs a real memset.
    //
    // The key is the storage_key of a tensor: the address of the first byte
    // of its storage, which a foreign allocator gave, and the generation of
    // its allocation.  The views of one storage at each offset give one key.
    // The map reads the key only for a hash and an equality, never as an
    // offset into an internal pool.
    using PtrMapKey = StorageKey;

    struct PtrSlot {
        PtrMapKey key{};
        // The source of a tensor that is on the storage next: the last output
        // that wrote it, or its number when no op wrote it.
        StorageSource source{};
        SlotId slot_id;
        // The last op that read the storage as an input.
        OpIndex reader;
        uint8_t gen = 0;
        ::fixy::FixedArray<uint8_t, 3> pad{};
    };

    // Two slots on each cache line of 64 bytes.
    static_assert(sizeof(PtrSlot) == 32, "PtrSlot holds the key of 16 bytes and 16 bytes of the build");
    static_assert(sizeof(PtrMapKey) == 16, "a StorageKey holds the address word and the generation");

    // The fields are the fields of TensorSlot from nbytes to is_external, in
    // the same order.  The slot build of build_trace_from copies each field
    // into its TensorSlot.
    struct SlotInfo {
        uint64_t nbytes = 0;
        OpIndex birth_op;
        OpIndex death_op;
        ScalarType dtype = ScalarType::Undefined;
        DeviceType device_type = DeviceType::CPU;
        int8_t device_idx = -1;
        Layout layout = Layout::Strided;
        bool is_external = false;
        ::fixy::FixedArray<uint8_t, 3> pad{};
    };

    static_assert(sizeof(SlotInfo) == 24, "SlotInfo: matches TensorSlot bulk region");

    // The probe key of an entry of the map, or no entry.  The mask of the
    // map wraps the key, so at_masked reads the entry and with_masked writes
    // it in place.
    using PtrSlotPosition = ::fixy::Option<uint64_t>;

    // slot is the probe key of the entry.  old_source and old_slot carry the
    // displaced entry and are meaningful only when was_alias is true.
    struct InsertResult {
        uint64_t slot = 0;
        bool was_alias = false;
        StorageSource old_source{};
        SlotId old_slot;
    };

    // The state of the trace build that outlives one build: the pointer map
    // of the build stage, its generation and its capacity, and the cap of the
    // slots of one build.  The build stage is its one writer, or the body of a
    // frame of with_trace_build_state.  It holds no arena, so the body of an
    // epoch of the build scratch can capture it by a reference that is not
    // const.
    class TraceBuildState {
    public:
        TraceBuildState(TraceBuildState const&) = delete("the state of the trace build has one owner");
        TraceBuildState& operator=(TraceBuildState const&) = delete("the state of the trace build has one owner");
        TraceBuildState(TraceBuildState&&) = delete("the build stage holds the state of the trace build in place");
        TraceBuildState& operator=(TraceBuildState&&) = delete("the build stage holds the state of the trace build "
                                                               "in place");
        ~TraceBuildState() = default;

    private:
        friend struct BackgroundThread;
        // The bench of the phases of a build (bench/bench_phases.cpp) times
        // each phase against the state that its frame gives, so it reads the
        // state through this class, which it defines.
        friend struct BuildScratchOfBench;

        TraceBuildState() noexcept = default;

        // Empties the map for the next build, or gives the error of the heap for the first
        // slots of a map that has none.  O(1), and the slots of the map one time in 255
        // builds.
        [[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
        start_map(::foundation::effects::Alloc a) noexcept;

        // Puts a storage that the map does not hold into it
        // (ptr_map_insert), and doubles the map first when half of its slots
        // hold an entry.  A probe key of an entry holds until the next call.
        // O(1) amortized.
        //
        // When the heap refuses the larger map, the map takes no later storage of this
        // build, and the result names a slot that holds no entry of the storage.  The
        // caller goes on and asks has_lost_a_storage at its end, so the insert has no
        // test for a refusal on its way.  The map keeps half of its slots empty then
        // too, so each probe ends.
        [[nodiscard]] InsertResult insert_storage(::foundation::effects::Alloc a, PtrMapKey key, StorageSource source,
                                                  SlotId slot_id) noexcept;

        // True when the heap refused the memory of a storage since start_map.  The
        // answers of the map are wrong then, so the caller gives its result up.
        [[nodiscard]] bool has_lost_a_storage() const noexcept { return map_refusal_.is_some(); }

        // Doubles the slots of the map, or gives it its first ones, and puts
        // each entry of the running build into the new slots.  The map never
        // shrinks, so a loop of equal builds grows it only in its first build.
        // A refusal of the heap leaves the map as it was, and it holds for the
        // rest of the build, so the build asks the heap one time.  Linear in the
        // slots.
        [[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
        grow_map(::foundation::effects::Alloc a) noexcept;

        // The brand of the map.
        struct ScratchMapBrand final {};

        // The map of the build stage, which is its one user.  The map has a
        // power-of-two capacity, so its mask wraps each probe.  The slots and
        // the edges of one build are runs of the build scratch.  The map is
        // a holder of a MaskedArray (foundation/core/Keyed.h): it holds the
        // array and the one key of its frames.  It lends a slot in place
        // through its element door, and the gate of that door refuses a body
        // that reaches the map, so no body of a slot replaces the map under
        // it.
        ::foundation::core::Keyed<::foundation::core::MaskedArray<PtrSlot>, ScratchMapBrand> scratch_map_{};
        // The storages that the running build put into the map.
        uint32_t map_entries_ = 0;
        uint8_t map_gen_ = 0;
        // The reason of the heap for the refused growth of the running build, or none.
        ::fixy::Option<::fixy::AllocError> map_refusal_{};
    };

private:
    // The state of the build stage.  The build stage owns it: only a holder of
    // the proof of the build stage reaches it (build_state_).
    struct BuildState {
        explicit BuildState(TraceScratch::Backing&& backing) noexcept : scratch{std::move(backing)} {}

        // The arena of the trace graph and its CSR arrays.  An epoch covers
        // one work item: the build stage ends it after it moves the parts of
        // the region into the message.  The owner of the thread takes its memory
        // first (try_back_scratch).  The constructor of BackgroundThread sets its
        // retained limit (PipelineLimits::scratch_retained).
        TraceScratch scratch;

        // The state of the trace build.
        TraceBuildState trace{};

        // The last region that the stage built, or no base (crucible/RegionBase.h).
        RegionBase base{};
    };

    // True when the iteration of the work is equal to the base of the build stage
    // (crucible/RegionBase.h), so its region is the last region that the stage sent.  The
    // compare reads the held ops in their chunks and the records in the log, and it copies
    // none of them.  It runs in an epoch of the build scratch, and it uses the map of the build
    // only when a storage moved.  Complexity: O(the ops, their records and the slots), and it
    // ends soon after the first difference.  The body is in
    // src/BackgroundThreadEqualIteration.cpp.
    [[nodiscard]] static bool equals_base_(BuildState& build, MetaLogConsumerView meta_log,
                                           ::foundation::effects::Alloc a, BgBuildWork const& work) noexcept
        CRUCIBLE_NO_THREAD_SAFETY;
    // The base of the region of a message, or no base for a message with no region.
    [[nodiscard]] static RegionBase base_of_message_(BgGraphPublish const& message) noexcept;
    // True when no two keys are equal.
    [[nodiscard]] static bool has_one_slot_for_each_key_(TraceBuildState& state, ::foundation::effects::Alloc a,
                                                         ::fixy::View<StorageKey const> keys) noexcept;
    // The number of the storage of a tensor with no address, where next is its place among
    // these tensors.  The map holds the numbers of the storages before it.
    [[nodiscard]] static uint32_t number_storage_(TraceBuildState& state, ::foundation::effects::Alloc a,
                                                  StorageGeneration generation, uint32_t next) noexcept;

    // The state of the build stage (BuildState).
    StageState<BuildStage, BuildState> build_;

    // The state of the build stage, for the holder of its proof.
    [[nodiscard]] BuildState& build_state_(BuildStage const& stage) noexcept { return build_.open(stage); }
    [[nodiscard]] BuildState const& build_state_(BuildStage const& stage) const noexcept { return build_.read(stage); }

public:
    // The pointer map of the trace build (the map of TraceBuildState).
    using ScratchMap =
        ::foundation::core::Keyed<::foundation::core::MaskedArray<PtrSlot>, TraceBuildState::ScratchMapBrand>;

    // The bytes of the storage of a slot that the tensor reaches: from the
    // first byte of the storage to the end of the extent of the tensor.  A
    // slot holds the largest span of the tensors in it, so the view of each
    // one fits the run of the slot.  The sum saturates.
    [[nodiscard]] static uint64_t span_bytes_of_(const TensorMeta& meta) noexcept {
        return ::fixy::saturating_add(storage_offset_bytes(meta),
                                      compute_storage_nbytes_det(external_tensor_meta(meta)).peek().value());
    }

    // The bucket of a key is the low half of the fold of the hash of its
    // address key and its generation.  The address changes from run to run,
    // so the map gives no order.
    [[nodiscard, gnu::pure]] static uint32_t hash_ptr(PtrMapKey key) noexcept {
        return static_cast<uint32_t>(::foundation::reflect::combine_ids(key.address.hash(), key.generation.raw()));
    }

    // The probe key of the entry of key in the map, or no entry when the map
    // does not hold the key.  The probes stop at the first empty slot.  GCC
    // calls it out of line at six loop sites of fill_region_runs_.  With
    // CRUCIBLE_INLINE, bench_phases gave the same build_trace time and the
    // same lookup phase within the spread, for 86 more hot instructions.
    [[nodiscard]] static PtrSlotPosition ptr_map_find(ScratchMap const& map, uint8_t gen, PtrMapKey key) noexcept {
        const uint64_t bucket_idx = hash_ptr(key);
        for (uint64_t probe = 0; probe < map.size(); probe++) {
            const PtrSlot slot = map.read_masked(bucket_idx + probe);
            if (slot.gen != gen) return ::fixy::none;
            if (slot.key == key) return ::fixy::some(bucket_idx + probe);
        }
        return ::fixy::none;
    }

    // The probes of the map start at the hash of the key, and the mask of
    // the map wraps each probe.  A full round of probes visits each slot.
    // The element door of each probe claims an empty slot or updates the
    // slot of the key in place.  A map with no slot for the key ends the
    // process: a lost entry gives a wrong graph and a wrong memory plan.  The
    // build inserts through insert_storage, which keeps half of the slots
    // empty.
    [[nodiscard]] static InsertResult ptr_map_insert(ScratchMap& map, uint8_t gen, PtrMapKey key, StorageSource source,
                                                     SlotId slot_id) {
        // The probe that places the key writes the result, and the walk
        // stops there.
        InsertResult result{};
        const uint64_t bucket_idx = hash_ptr(key);
        bool is_placed = false;
        for (uint64_t probe = 0; probe < map.size() && !is_placed; probe++) {
            const uint64_t position = bucket_idx + probe;
            is_placed = map.with_masked(position, [&](PtrSlot& slot) noexcept {
                if (slot.gen != gen) {
                    // A stale generation means the slot is empty.  Claim it.
                    slot.key = key;
                    slot.source = source;
                    slot.slot_id = slot_id;
                    slot.reader = OpIndex{};
                    slot.gen = gen;
                    result.slot = position;
                    return true;
                }
                if (slot.key != key) return false;
                result = InsertResult{.slot = position,
                                      .was_alias = !(slot.source == source),
                                      .old_source = slot.source,
                                      .old_slot = slot.slot_id};
                slot.source = source;
                // slot_id is deliberately left alone: an alias shares the
                // storage, so it shares the slot.
                return true;
            });
        }
        CRUCIBLE_FATAL_INVARIANT(is_placed);
        return result;
    }

    // A miss gives the source none and no slot.
    struct PtrLookup {
        StorageSource source{};
        SlotId slot_id;
    };

    [[nodiscard]] static PtrLookup ptr_map_lookup(ScratchMap const& map, uint8_t gen, PtrMapKey key) {
        if (key.address == ::fixy::mint_address_key(static_cast<void const*>(nullptr))) return {};
        const uint64_t bucket_idx = hash_ptr(key);
        for (uint64_t probe = 0; probe < map.size(); probe++) {
            const PtrSlot slot = map.read_masked(bucket_idx + probe);
            if (slot.gen == gen && slot.key == key) return {.source = slot.source, .slot_id = slot.slot_id};
            if (slot.gen != gen) return {};  // empty → miss
        }
        return {};
    }

public:
    // The drain loop runs in the background context, allocates region
    // memory and grows the trace buffers, and fires the region callback as
    // its only externally observable side effect.  The callback can do I/O
    // and can block, so the row keeps those two atoms.  The loop runs until
    // the stop, with no bound, so the row keeps Div.  The caller hands a
    // context whose row admits each atom, and a context that admits fewer
    // is a compile error.
    using run_required_row =
        ::foundation::effects::Row<::foundation::effects::Effect::Bg, ::foundation::effects::Effect::Alloc,
                                   ::foundation::effects::Effect::IO, ::foundation::effects::Effect::Block,
                                   ::foundation::effects::Effect::Nondet, ::foundation::effects::Effect::Div>;

    // The row is exactly the background load context's row, so the entry of
    // the pipeline thread builds that context and no wider one exists.
    static_assert(std::is_same_v<run_required_row, typename ::fixy::BgLoadCtx::row_type>,
                  "BackgroundThread::run_required_row must be exactly Row<Bg, Alloc, IO, Block, Nondet, Div>, the "
                  "row of fixy::BgLoadCtx.  Adding or removing an atom changes the context every site that runs "
                  "this thread must hand in.");

private:
    // The run of run_in_row of a Stopped handle, on the thread of the caller.
    // It returns when the publish stage gets the stop sentinel.  The drain stage
    // sends that sentinel after a signal on stop_requested.  The handle shows
    // that no other run is active.
    // A stage thread that the host refuses ends the process here.
    void run_in_row_(PipelineCtx const& ctx) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        begin_pipeline_run_();
        start_report_.rearm();
        run_pipeline_(ctx);
        end_pipeline_run_(ctx);
        start_report_.outcome().expect("the background pipeline could not start its stage threads");
    }

    // The body of a run of the pipeline, in src/BackgroundThread.cpp.  Only
    // that translation unit instantiates the stages, the channels and the
    // pipeline.  It tells start_report_ the outcome of the start of the stage
    // threads, and after a refusal it returns with no stage run.
    void run_pipeline_(PipelineCtx const& ctx) noexcept CRUCIBLE_NO_THREAD_SAFETY;

    // True when an object of the type reaches the state of the trace build or
    // a BackgroundThread, or a class that the walk cannot read
    // (detail::reaches_one_of).
    [[nodiscard]] static consteval bool reaches_build_state_(std::meta::info type) {
        return detail::reaches_one_of<^^TraceBuildState, ^^BackgroundThread>(type);
    }

public:
    static constexpr uint32_t MAX_SLOTS = 65536;

    // The reason that a build makes no region.  The build stage gives the records
    // of the work back after each refusal (CopyNotice).
    enum class BuildRefusal : uint8_t {
        // An op has tensors and no metadata index.  The foreground records
        // such an op when the metadata log is full.
        MetaLogOverflow,
        // The metadata of an op does not start where the metadata of the
        // last op with metadata ends.  The record path and the trace loader
        // give the metadata of the ops as one run in their order, so only a
        // raw append gives a gap or another order.  The region stays eager.
        MetaOutOfOrder,
        // The counts of the ops do not sum to the count of a run of the
        // region: a total of the scan wrapped, or an entry of the ring is
        // corrupt, such as a raw entry with more scalars than its five
        // slots.  The region stays eager.
        RunCountMismatch,
        // The log does not hold the run of the records of the ops: a record
        // past the head that the build read, or a record that the consumer
        // released.  The record path publishes the records of an op before
        // the op, and the publish stage releases the records of a work only
        // after the build copied them (crucible/CopyNotice.h), so only a raw
        // entry or a wrong release gives it.
        MetaRunNotPublished,
        // An entry that the trust ladder refuses: its word of the data slots
        // names a slot past the five inline slots, or the op has more inputs
        // or more outputs than a port names (kMaxOpInputs and kMaxOpOutputs of
        // crucible/ValidatedOp.h).  Only a raw entry gives it.  The region
        // stays eager.
        EntryPastTheLadder,
        // The trace has more ops than a source names (StorageSource::MOST_OPS
        // of crucible/Types.h).  An iteration has at most
        // IterationDetector::MAX_PERIOD ops, which is less, so only a trace of
        // load_trace gives it.  The region stays eager.
        OpsPastTheSources,
        // A run of the build epoch passes the budget of the build scratch
        // (TraceScratch::Arena::epoch_budget of TraceGraph.h).  The budget
        // holds each work of the record path, so only a trace of load_trace
        // with more than IterationDetector::MAX_PERIOD ops gives it.  The
        // region stays eager.
        ScratchFull,
        // The heap or the host refused a block of the build: a message, the columns
        // of the ops, the arena of the region, the pointer map or a page of the
        // scratch.  It tells nothing about the ops, so a later equal iteration gives
        // the region when the host has memory again.
        NoMemory,
    };

    // The count of the works that the build stage refused, for one kind of
    // refusal.  A refused work builds no region, and works_built does not
    // count it.  The build stage is the one writer, and the foreground reads
    // the counts for diagnostics.
    [[nodiscard]] uint64_t works_refused(BuildRefusal kind) const noexcept { return refused_count_(kind).get(); }

private:
    // The counter of one kind of refusal.
    [[nodiscard]] ::fixy::AtomicMonotonic<uint64_t> const& refused_count_(BuildRefusal kind) const noexcept {
        switch (kind) {
            case BuildRefusal::MetaLogOverflow:
                return refused_meta_log_overflow_;
            case BuildRefusal::MetaOutOfOrder:
                return refused_meta_out_of_order_;
            case BuildRefusal::RunCountMismatch:
                return refused_run_count_mismatch_;
            case BuildRefusal::MetaRunNotPublished:
                return refused_meta_run_not_published_;
            case BuildRefusal::EntryPastTheLadder:
                return refused_entry_past_the_ladder_;
            case BuildRefusal::OpsPastTheSources:
                return refused_ops_past_the_sources_;
            case BuildRefusal::ScratchFull:
                return refused_scratch_full_;
            case BuildRefusal::NoMemory:
                return refused_no_memory_;
            default:
                ::fixy::unreachable();
        }
    }

    // Counts one work that the build refused, in the counter of its kind.
    void count_refused_(BuildRefusal kind) noexcept {
        switch (kind) {
            case BuildRefusal::MetaLogOverflow:
                (void)refused_meta_log_overflow_.bump();
                return;
            case BuildRefusal::MetaOutOfOrder:
                (void)refused_meta_out_of_order_.bump();
                return;
            case BuildRefusal::RunCountMismatch:
                (void)refused_run_count_mismatch_.bump();
                return;
            case BuildRefusal::MetaRunNotPublished:
                (void)refused_meta_run_not_published_.bump();
                return;
            case BuildRefusal::EntryPastTheLadder:
                (void)refused_entry_past_the_ladder_.bump();
                return;
            case BuildRefusal::OpsPastTheSources:
                (void)refused_ops_past_the_sources_.bump();
                return;
            case BuildRefusal::ScratchFull:
                (void)refused_scratch_full_.bump();
                return;
            case BuildRefusal::NoMemory:
                (void)refused_no_memory_.bump();
                tell_refused_memory_();
                return;
            default:
                ::fixy::unreachable();
        }
    }

    // The counts of the refused works, one counter for each kind of refusal.
    // The build stage is the one writer of each count.
    ::fixy::AtomicMonotonic<uint64_t> refused_meta_log_overflow_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    ::fixy::AtomicMonotonic<uint64_t> refused_meta_out_of_order_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    ::fixy::AtomicMonotonic<uint64_t> refused_run_count_mismatch_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    ::fixy::AtomicMonotonic<uint64_t> refused_meta_run_not_published_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    ::fixy::AtomicMonotonic<uint64_t> refused_entry_past_the_ladder_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    ::fixy::AtomicMonotonic<uint64_t> refused_ops_past_the_sources_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    ::fixy::AtomicMonotonic<uint64_t> refused_scratch_full_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    ::fixy::AtomicMonotonic<uint64_t> refused_no_memory_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);

public:
    // A graph and the parts of its region, or the reason that the build
    // made none.
    using TraceBuild = ::fixy::Result<BuiltTrace, BuildRefusal>;

    // A body of with_trace_build_state.
    //
    // The door refuses a body that stores a borrow outside the call, as a door
    // of a frame refuses such a body (StoresNoBorrowOutside of
    // foundation/core/CaptureStore.h), after the reach walk, so a body that the
    // reach walk refuses gives its one error.  TraceBuildState has no public
    // part, so a stored borrow of the state names the state, and the reach
    // walk of the door refuses it.
    template <class Body>
    static constexpr bool is_trace_build_body_v =
        std::is_nothrow_invocable_v<Body&, TraceBuildState&> && ::foundation::linear::HoldsNoLinearValue<Body>;

private:
    // The door with_trace_build_state of a Stopped handle.  It calls the body
    // with the state of the trace build, for a test or a bench that builds a
    // trace with no pipeline (build_trace_from), and gives the value of the
    // body.  The handle shows that no stage writes the state.
    //
    // No reference to the state leaves the frame.  Neither a capture nor the
    // value of the body reaches the state, and neither reaches a
    // BackgroundThread.  So a body names no door of this thread and no handle,
    // and it can give the region of a build, which holds none of the state.
    template <class Body>
        requires is_trace_build_body_v<Body>
    std::invoke_result_t<Body&, TraceBuildState&> with_trace_build_state_(Body&& body) noexcept
        CRUCIBLE_NO_THREAD_SAFETY {
        using Value = std::invoke_result_t<Body&, TraceBuildState&>;
        static_assert(!reaches_build_state_(^^std::remove_cvref_t<Body>),
                      "with_trace_build_state: a capture of the body reaches the state of the trace build, a "
                      "BackgroundThread or a class that the walk cannot read.  Capture the parts that the body uses");
        static_assert(reaches_build_state_(^^std::remove_cvref_t<Body>)
                          || ::foundation::core::StoresNoBorrowOutside<Body>,
                      "with_trace_build_state: " CRUCIBLE_STORING_BODY_REFUSAL);
        static_assert(!reaches_build_state_(^^Value),
                      "with_trace_build_state: the value of the body reaches the state of the trace build, a "
                      "BackgroundThread or a class that the walk cannot read.  Give the region or a plain value");
        // No stage runs, so the caller owns the state of the build stage.
        return body(build_state_(BuildStage{}).trace);
    }

public:
    // Turns the ring entries of the ops and their tensor metadata into a CSR
    // property graph in scratch, and the parts of its region, with the state
    // of the trace build.  A test or a bench takes the state in
    // with_trace_build_state, and the build stage gives its own state on each
    // work item.  The owner of the columns of ops holds one row for each op,
    // so the six columns have one count.  The column of the tails names the
    // tail of an op in tails (GatheredOps).  The metadata start of an op is
    // MetaIndex::none() for an op with no tensor arguments.  The build reads
    // the log through the view of its consumer side, and never writes its
    // tail.  It mints the run of the records of the ops from that view
    // (mint_published_run), and refuses the work when the log does not hold
    // that run.  The graph goes into its slot, the slot of the plan of the
    // epoch of scratch (TraceGraphPlan of crucible/TraceGraph.h), and its CSR
    // arrays go into scratch.  The ops, their tensor metadata, their side
    // arrays and their slots go into the parts of the region, which own their
    // memory.  The content hash of the region folds numerics, the numerics of
    // the stream at the cut of the ops (BgBuildWork::numerics).
    //
    // The build tells the notice after each part of its copy of the records of the ops, and right
    // after the copy.  It then reads the log no more.  A build that refuses the ops before the
    // copy tells nothing.
    //
    // The build writes the memory of the region whole, right after it took the memory.  So
    // the memory gets huge pages where the host gives them, and the kernel can compact
    // memory for them on the thread of the build.  The tag Block shows that this thread can
    // wait.
    using CopyNotice = ::crucible::CopyNotice<BuildStage, MetaIndex, TailRecord>;
    [[nodiscard]] static TraceBuild
    build_trace_from(TraceBuildState& state, MetaLogConsumerView meta_log, ::foundation::effects::Alloc a,
                     ::foundation::effects::Block block, TraceScratch::Epoch& scratch, TraceGraphSlot graph_slot,
                     TraceOpView ops, ::fixy::View<const ScalarTail> tails, FoldableNumericsHash numerics,
                     CopyNotice copied = CopyNotice{}) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        return build_trace_(state, meta_log, a, block, scratch, std::move(graph_slot), ops, tails, numerics, copied);
    }

private:
    // The build of build_trace_from, which the build stage calls on its own
    // thread, in src/BackgroundThreadTraceBuild.cpp.
    [[nodiscard]] static TraceBuild build_trace_(TraceBuildState& state, MetaLogConsumerView meta_log,
                                                 ::foundation::effects::Alloc a, ::foundation::effects::Block block,
                                                 TraceScratch::Epoch& scratch, TraceGraphSlot graph_slot,
                                                 TraceOpView ops, ::fixy::View<const ScalarTail> tails,
                                                 FoldableNumericsHash numerics, CopyNotice copied) noexcept
        CRUCIBLE_NO_THREAD_SAFETY;

    // The body of build_trace_.  Each column is a fixy::BrandedView of
    // one branded scope over the rows of the ops (fixy::with_rows), so one
    // row reads each column with no check.  Only
    // src/BackgroundThreadTraceBuild.cpp instantiates it, in the noexcept
    // body of that scope.  The body is noexcept too, so a Release inline of
    // it in the body of the scope needs no terminate pad for its contract
    // checks and its arrays.
    template <class TraceColumn, class MetaColumn, class ScopeColumn, class CallsiteColumn, class DepthColumn,
              class TailColumn>
    CRUCIBLE_UNSAFE_BUFFER_USAGE [[nodiscard]] static TraceBuild
    build_trace_columns_(TraceBuildState& state, MetaLogConsumerView meta_log, ::foundation::effects::Alloc a,
                         ::foundation::effects::Block block, TraceScratch::Epoch& scratch, TraceGraphSlot graph_slot,
                         TraceColumn trace_data, MetaColumn meta_data, ScopeColumn scope_data,
                         CallsiteColumn callsite_data, DepthColumn depth_data, TailColumn tail_data,
                         ::fixy::View<const ScalarTail> tails, FoldableNumericsHash numerics,
                         CopyNotice copied) noexcept CRUCIBLE_NO_THREAD_SAFETY;

    // The totals of the scan of one build, which give the count of each run
    // of its region, and the numerics that the content hash folds.
    struct RegionTotals {
        uint32_t count = 0;
        // The run of the records of the ops, which is empty when no op has
        // records.
        PublishedRun meta_records = PublishedRun::empty();
        uint32_t total_scalars = 0;
        uint32_t total_inputs = 0;
        uint32_t total_outputs = 0;
        uint32_t slot_cap = 0;
        // The data scalars of the tails of the ops.
        uint32_t total_tail_scalars = 0;
        FoldableNumericsHash numerics = kDefaultNumerics;
    };

    // What the fill of the runs of a region gives to the graph of the build:
    // the number of edges that it wrote, the number of slots, and the content
    // hash of the ops.
    struct RegionFill {
        uint32_t num_edges = 0;
        uint32_t num_slots = 0;
        ContentHash content_hash{};
        // The fill starts with no slot, and it changes this at the first key that gets a second one.
        SlotKeys slot_keys{SlotKeys::Found::one_slot_for_each_key};
        // The refusal of the fill, or no value when it filled each run.
        ::fixy::Option<BuildRefusal> refusal{};
    };

    // The second half of build_trace_columns_, in a frame on the arena of the
    // region.  It makes each run of the region in the frame, cuts the runs by
    // the plan that the scan made, fills the runs from the columns of the
    // ops, writes the edges of the build into local_edges, and gives the seal
    // of the seven runs.  The fill reads the log through the consumer view of
    // the build, so the seal borrows no parameter.  It copies the records first, and it
    // tells the notice after each part of the copy.
    template <class Fresh, class TraceColumn, class ScopeColumn, class CallsiteColumn, class DepthColumn,
              class TailColumn, class Plan>
    CRUCIBLE_UNSAFE_BUFFER_USAGE [[nodiscard]] static BuiltRegion::Seal<Fresh>
    fill_region_runs_(DagFrame<Fresh>& frame, TraceBuildState& state, MetaLogConsumerView meta_log,
                      ::foundation::effects::Alloc a, TraceScratch::Epoch& scratch, TraceColumn trace_data,
                      ScopeColumn scope_data, CallsiteColumn callsite_data, DepthColumn depth_data,
                      TailColumn tail_data, ::fixy::View<const ScalarTail> tails, RegionTotals totals, Plan const& plan,
                      ::fixy::View<Edge> local_edges, RegionFill& fill, CopyNotice copied) noexcept
        CRUCIBLE_NO_THREAD_SAFETY;

public:
    // Why a memory plan refuses the slots of a region.  After each refusal
    // other than NoMemory, the region has no plan, and a context replays no
    // region with no plan, so the region stays on eager.
    enum class PlanRefusal : uint8_t {
        // The span of an internal slot, rounded up to the alignment of the
        // pool, does not fit in 64 bits.  A span that saturated is such a
        // span.
        SpanTooLarge,
        // A slot has an id that is not its position in the slots.  The ops
        // name a slot by its position, and the replay registers each
        // external slot under its position.
        SlotOutOfPlace,
        // The slots are more than a pool takes (PoolAllocator::kMaxNumSlots).
        // The planner refuses them before the packing takes any memory.
        SlotCountTooLarge,
        // A slot ends past the bytes that a pool takes
        // (PoolAllocator::kMaxPoolBytes).  The packing stops at that slot.
        PoolTooLarge,
        // The slots live over more ops than a plan covers (kMaxPlanOps of
        // src/PlanLives.h).  That count holds each op of a work of the record
        // path, so only a trace of load_trace with more than
        // IterationDetector::MAX_PERIOD ops gives it.
        OpCountTooLarge,
        // The heap refused the memory of the packing.  It tells nothing about the slots, so
        // the publish stage keeps the region and packs it again for the next iteration that is
        // equal to it.  Each other caller gets it as a refusal of this plan.
        NoMemory,
    };

    // The device that a memory plan is for: the rank, the size of the world
    // and the capability of the device.  A start writes the three of this
    // background thread before it starts the pipeline thread.  A plan body
    // captures this value, and not the background thread.  The value of
    // PlanTarget{} is the plan target of a background thread that never
    // started, so a test of a memory plan uses it with no background thread.
    // test_background_thread_start_stop pins the two to one value.
    struct PlanTarget {
        int32_t rank = -1;
        int32_t world_size = 0;
        DeviceCapability device_capability{};
    };

private:
    // The device of the plans of this background thread (Stopped, and the
    // publish stage).
    [[nodiscard]] PlanTarget plan_target_() const noexcept CRUCIBLE_NO_THREAD_SAFETY {
        return PlanTarget{.rank = rank_, .world_size = world_size_, .device_capability = device_capability_};
    }

    // Writes the fields of a plan for the target: each one but the slots.
    static void write_plan_fields_(MemoryPlan& plan, PlanTarget const& target, PlanFigures const& figures) noexcept;

public:
    // Gives each internal slot the lowest offset that is free over its whole
    // life, in one fixed order of the slots: the larger size first, then the
    // longer life, then the earlier birth, then the lower id.  So the same
    // slots give the same offsets.  A region with more slots than one round
    // takes them in rounds, and a slot stands above each earlier round.  Then
    // the function proves that no two slots with overlapping lives share a
    // byte, and it ends the process when the proof fails.  crucible/PlanLoad.h
    // measures how close the pool is to the least one.  Complexity: O(n^2) for
    // the n slots of a round, and linear in the count of the rounds
    // (src/BackgroundThreadMemoryPlan.cpp).  The alignment is what the GPU
    // needs for coalesced access.
    //
    // The birth_op of each internal slot is at most its death_op, and the
    // death_op is at most UINT32_MAX - 3.  The function stops the process when
    // a slot breaks this rule, because such a slot has no life in ops.  The
    // plan goes into plan_storage, a plan of a DAG arena, the arrays of the
    // packing live on the heap until its end, and the result is plan_storage,
    // or a PlanRefusal: a slot whose id is not its position, a span or an end of the
    // pool that does not fit in 64 bits, more slots or a larger pool than a
    // pool takes, or a heap with no memory for the packing.  So each plan that the planner gives passes the
    // preconditions of PoolAllocator::init on the count of the slots and the
    // bytes of the pool, and an activation of its region ends no process.  The
    // packing writes the offsets into the slots, and the plan copies the device
    // of target.  The caller stores the slots in the plan with the frame of the
    // plan (MemoryPlan::slots is a run slot of a frame).
    CRUCIBLE_UNSAFE_BUFFER_USAGE [[nodiscard]] static ::fixy::Result<DagRef<MemoryPlan>, PlanRefusal>
    compute_memory_plan(::foundation::effects::Alloc a, PlanTarget target, DagRef<MemoryPlan> plan_storage,
                        ::fixy::ArenaRun<TensorSlot, DagArena> slots,
                        PackingSteps steps = PackingSteps::whole) noexcept;

private:
    // The stop hook of the pipeline thread (the thread of an owner of
    // fixy/os/OwnedThread.h).  It signals the drain stage to stop, and it does
    // not join (signal_stop).
    void request_stop_() noexcept { signal_stop(); }

    // Whether a run of the pipeline is active, for a flush on each thread: a
    // start stores running before it starts the thread, and run_in_row stores
    // running on the thread of its caller.  Each run stores stopped after the
    // pipeline returns.  The handles of the owner show the state in their types,
    // and no door of a handle reads this cell.
    enum class PipelineRun : uint8_t {
        stopped,
        running,
    };

    // The end of a run of the pipeline.  The pipeline joined each stage, so
    // each count of total_processed comes before this release store.  The
    // notify then wakes each flush that waits.
    void end_pipeline_run_(PipelineCtx const& ctx) noexcept {
        pipeline_run_.store_release(PipelineRun::stopped);
        processed_events_.notify_all(ctx);
        room_.tell_end(ctx);
    }

    // The begin of a run of the pipeline in the calling process.
    void begin_pipeline_run_() noexcept {
        run_epoch_.store_release(::foundation::os::current_fork_epoch());
        room_.begin_run();
        pipeline_run_.store_release(PipelineRun::running);
    }

    // A start, a run of run_in_row and the end of a run write the run state, and
    // each flush reads it.  It has a line of its own, with the epoch of the run and
    // the report of the last start.
    alignas(64)::fixy::Atomic<PipelineRun> pipeline_run_{PipelineRun::stopped};

    // The epoch of the fork (foundation/os/Fork.h) of the process that built this
    // object, or of the one that began the last run.  A child of a fork has a copy
    // of each cell of this object, and no thread that writes it.  So each door that
    // waits for a stage compares this epoch with the one of its process first.
    ::fixy::Atomic<::foundation::os::ForkEpoch> run_epoch_{::foundation::os::current_fork_epoch()};

    // True in a child of a fork whose parent built this object or began its last run.
    [[nodiscard]] bool is_copy_in_a_child_() const noexcept {
        return run_epoch_.load_acquire() != ::foundation::os::current_fork_epoch();
    }

    [[noreturn]] CRUCIBLE_COLD static void refuse_job_in_a_child_() noexcept {
        ::fixy::fatal("a job of the publish stage in a child of a fork: the pipeline runs only in the parent, so no "
                      "thread of the child runs the job");
    }

    // True after the first fill of the metadata log: a step of the provisioner found the lead of the
    // log, no free segment, or a refusal of the kernel.  The publish stage is the one writer, and
    // each flush reads it.
    ::fixy::Atomic<bool> has_first_fill_{false};

    // What the pipeline thread tells the start: the thread of each stage runs, or
    // the error number of the one that the host refused (fixy/os/StartReport.h).
    ::fixy::thread::StartReport start_report_{};

    // The event count of each flush that waits.  The publish stage notifies
    // it after a count that reaches the target of the flushes, and the
    // pipeline thread after its end.  The count has a line of its own
    // (fixy/concurrent/EventCount.h).  It is mutable, because the const flush
    // parks on it, and two threads can write it.
    mutable ::fixy::concurrent::EventCount processed_events_{};

    // The room that the producer waits for (wait_for_room).  Each stage tells it the counts
    // that it moves.
    RecordRoom room_{};

    // The target of the flushes: no flush waits for a count.
    static constexpr uint64_t kNoFlushTarget = ~uint64_t{0};

    // The lowest count of processed ring ops that a flush waits for, or
    // kNoFlushTarget (the flush).  A flush lowers it, and the publish stage
    // raises it to kNoFlushTarget when its count reaches it.  It has a line of
    // its own, and it is mutable, because the const flush writes it.
    alignas(64) mutable ::fixy::Atomic<uint64_t> flush_target_{kNoFlushTarget};

    // The marks of the front end that the detect stage looked at in front of a marker that
    // the publish stage counted, as the count of all marks up to there (the flush).  The
    // region of each exit up to there is published.  The publish stage is the one writer.
    ::fixy::Atomic<uint64_t> settled_marks_{0};

    // The notifies of the flushes that the publish stage issued
    // (flush_notifies).  The publish stage is the one writer.
    ::fixy::AtomicMonotonic<uint64_t> flush_notifies_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);

    // Notifies the flushes after a count of the publish stage, when the count
    // reaches the target of the flushes (the flush): the publish stage then
    // raises the target, counts the notify and notifies the event count.  With
    // no flush that waits, the call is one fence and one load.  Before the end of
    // the first fill of the log no flush is settled, and the end of the fill
    // calls this again.
    template <class Ctx>
    void notify_settled_flushes_(Ctx const& ctx) noexcept {
        if (!has_first_fill_.load_acquire()) return;
        ::fixy::fence_seq_cst();
        if (count_processed_ring_ops() < flush_target_.load_acquire()) return;
        flush_target_.store_release(kNoFlushTarget);
        static_cast<void>(flush_notifies_.bump());
        processed_events_.notify_all(ctx);
    }

    // Ends the first fill of the metadata log, for the flushes that wait for it.  The publish
    // stage calls it when a step of the provisioner finds no work.
    template <class Ctx>
    void end_first_fill_(Ctx const& ctx) noexcept {
        if (has_first_fill_.load_acquire()) return;
        has_first_fill_.store_release(true);
        notify_settled_flushes_(ctx);
    }

public:
    // The notifies of the flushes that the publish stage issued: one each
    // time its count reached the target of the flushes (the flush), so at
    // most one for each flush.  The count depends on the schedule of the
    // threads, so the read takes the bare tag of Nondet.
    [[nodiscard]] uint64_t flush_notifies(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        return flush_notifies_.get();
    }

private:
    // The thread that runs the pipeline, while one runs.  A start gives it a
    // thread, and a stop and the end of this object call request_stop_ and
    // join it.  It is the last data member, so it ends first, and each other
    // member is alive while the thread ends.
    ::fixy::thread::OwnerThread<BackgroundThread> thread_{};
};

// The thread of one call of run_in_row_beside (the definition below).
template <::foundation::brand::IsBrand Scope, class Continuation>
class InRowRun;

// The handle of the owner of a BackgroundThread while no pipeline runs (the
// owner of a thread).  The frame door gives the first one, and stop() of a
// Running handle gives the next one.  So one handle of a thread lives at a time.
//
// A move empties the source, and each door of an empty handle ends the process
// in each build.  The rule use-after-move refuses such a call before that.
template <::foundation::brand::IsBrand Scope>
class [[nodiscard]][[= ::foundation::linear::authority{}]][[= ::foundation::transfer::thread_bound{}]]
                   [[= ::foundation::transfer::not_shareable{}]] BackgroundThread::Stopped final {
    // The thread of the handle, or none after a move.
    ::fixy::Option<::fixy::Ref<BackgroundThread>> thread_;

    explicit Stopped(BackgroundThread& thread) noexcept
        : thread_{::fixy::some(::fixy::erase_brand(::fixy::to(thread)))} {}
    friend class BackgroundThread::Running<Scope>;

    [[nodiscard]] BackgroundThread& held_() const noexcept {
        return *::fixy::Option<::fixy::Ref<BackgroundThread>>{thread_}.expect(
            "a Stopped handle that a move took opens no door");
    }

    // The run of the pipeline for InRowRun, on the thread of the context.
    template <::foundation::brand::IsBrand, class>
    friend class InRowRun;
    static void run_pipeline_(PipelineCtx const& ctx, BackgroundThread& thread) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        thread.run_in_row_(ctx);
    }

public:
    // The scope brand of the frame of the handle.
    using scope_type = Scope;

    Stopped(BackgroundThreadKey const& /*key*/, BackgroundThread& thread) noexcept : Stopped{thread} {}
    Stopped(Stopped&& other) noexcept : thread_{other.thread_.take()} {}
    Stopped(Stopped const&) = delete("a BackgroundThread has one handle, and a copy would be a second one");
    Stopped& operator=(Stopped const&) = delete("a BackgroundThread has one handle, and an assignment would lose it");
    Stopped& operator=(Stopped&&) = delete("a BackgroundThread has one handle, and an assignment would lose it");
    ~Stopped() = default;

    // Starts the pipeline thread for the device of the target (start_), and
    // gives the handle of the run.  A thread that the host refuses ends the
    // process.
    [[nodiscard]] Running<Scope> start(::fixy::InitLoadCtx const& startup, PlanTarget const& target = PlanTarget{}) && {
        return std::move(*this).try_start(startup, target).expect("the host starts the threads of the pipeline");
    }

    // As start, but a thread that the host refuses gives its error number, and
    // then no thread of the pipeline runs.
    [[nodiscard]] ::fixy::Result<Running<Scope>, ::foundation::os::Errno> try_start(::fixy::InitLoadCtx const& startup,
                                                                                    PlanTarget const& target) && {
        BackgroundThread& thread = *thread_.take().expect("a Stopped handle that a move took starts no pipeline");
        CRUCIBLE_TRY(started, thread.start_(startup, target));
        static_cast<void>(started);
        return Running<Scope>{thread};
    }

    // Sets the numerics hash of the start of the run (set_numerics_).
    void set_numerics(FoldableNumericsHash numerics) & noexcept { held_().set_numerics_(numerics); }
    [[nodiscard]] FoldableNumericsHash numerics() const noexcept { return held_().numerics_; }

    // The device of the plans of the thread.
    [[nodiscard]] PlanTarget plan_target() const noexcept { return held_().plan_target_(); }

    // Takes the stop signal down for the next run (rearm_stop_).
    void rearm_stop() & noexcept { held_().rearm_stop_(); }

    // The count of ops in the history of the detector, and the count of the ops
    // that the detect stage holds.  The ops stay after a stop, and a later start
    // reads them.  No pipeline runs while the handle lives, so the caller owns
    // the state of the detect stage and of the build stage.
    [[nodiscard]] uint64_t detector_history_count() const noexcept {
        DetectStage const stage{};
        return held_().detect_state_(stage).history_count(stage);
    }
    [[nodiscard]] uint64_t pending_op_count() const noexcept {
        return held_().detect_state_(DetectStage{}).pending_ops.size();
    }

    // The bytes that the scratch arena of the build stage keeps able to hold
    // a frame (EpochArena::retained_bytes).
    [[nodiscard]] ::fixy::Quantity<::fixy::unit::Byte, size_t> build_scratch_retained_bytes() const noexcept {
        return ::fixy::Quantity<::fixy::unit::Byte, size_t>{
            held_().build_state_(BuildStage{}).scratch.arena.retained_bytes()};
    }

    // Runs a job on the thread that owns the publish-stage state, which is the
    // caller while no pipeline runs (run_on_publish_stage_).
    template <typename Job>
        requires is_publish_stage_job_v<Job>
    std::invoke_result_t<Job&, PublishStageView&, PublishStage const&> run_on_publish_stage(Job&& job) & noexcept {
        return held_().run_on_publish_stage_(static_cast<Job&&>(job));
    }

    // Calls the body with the state of the trace build, and gives its value
    // (with_trace_build_state_).
    template <class Body>
        requires is_trace_build_body_v<Body>
    std::invoke_result_t<Body&, TraceBuildState&> with_trace_build_state(Body&& body) & noexcept {
        return held_().with_trace_build_state_(static_cast<Body&&>(body));
    }

    // Fixes the budget of the spin of the drain stage for a test, before a
    // start: the test of the wakes of the record path gives the drain a spin
    // that outlasts each gap of its producer.  The waits of the drain then have
    // no deadline, so no clock ends one: ops that wait for more ops wait for an
    // ask, such as a flush, or for a stop.  The door takes a context that
    // owns Test, so no product code shortens or lengthens the spin of the
    // drain.  Each later start keeps the budget.
    template <class Ctx>
        requires ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
    void fix_drain_budget(Ctx const& /*ctx*/, ::foundation::os::WaitBudget budget) & noexcept {
        held_().drain_budget_ = ::fixy::some(budget);
    }

    // Fixes the rest of the drain stage after a pop of few ops for a test, before a start.  The
    // stage then rests also when it shares its CPU.  A test gives a rest that is longer than its
    // run, so only a flush or a stop can end one, and no clock decides the test.  The door takes a
    // context that owns Test, as fix_drain_budget does.  Each later start keeps the rest.
    template <class Ctx>
        requires ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
    void fix_drain_rest(Ctx const& /*ctx*/, ::fixy::Quantity<::fixy::unit::Nanosecond, uint64_t> rest) & noexcept {
        held_().drain_rest_ = ::fixy::some(rest);
    }

    // Runs the pipeline on the thread of the caller (run_in_row_).  The context
    // is the evidence for the row and for the thread: a context of the
    // pipeline thread, which the entry of that thread takes from the door of
    // the background context, or which a test takes from the testing door.
    //
    // CtxAdmits holds only for a context over the background capability
    // whose row names each atom of run_required_row, so the body narrows the
    // context to PipelineCtx, the one type that run_in_row_ takes.
    template <class Ctx>
        requires ::foundation::effects::CtxAdmits<Ctx, run_required_row>
              && ::foundation::effects::CtxOfThread<Ctx, PipelineThread>
    void run_in_row(Ctx const& ctx) & noexcept CRUCIBLE_NO_THREAD_SAFETY {
        held_().run_in_row_(ctx.template in_row<run_required_row>());
    }

    // Runs the pipeline on one thread of run_beside with the options, and calls
    // the continuation on the caller with the thread that both share.  After the
    // continuation, the door signals the stop of the run and joins its thread.
    // So the handle is there after the call, and no other thread has it.  The
    // continuation captures no BackgroundThread and no handle, so no door of the
    // handle opens inside, and it stores no borrow outside the call (the stores
    // of a body of fixy/os/ThreadTasks.h).  A start that the host refuses is the
    // error.
    template <class Ctx, class Continuation>
        requires ::foundation::effects::CtxAdmits<Ctx, run_required_row> && ::fixy::thread::CtxStartsThreads<Ctx>
              && std::is_nothrow_invocable_v<Continuation&&, BackgroundThread const&>
    [[nodiscard]] auto run_in_row_beside(Ctx const& ctx, ::fixy::thread::ThreadOptions const& options,
                                         Continuation continuation) & noexcept CRUCIBLE_NO_THREAD_SAFETY {
        constexpr bool reaches_a_thread = reaches_background_thread_(^^Continuation);
        static_assert(!reaches_a_thread,
                      "run_in_row_beside: a capture of the continuation reaches a BackgroundThread, such as a handle "
                      "of it.  The continuation gets the thread that it shares with the run");
        if constexpr (reaches_a_thread) {
            // A continuation that the reach walk refuses gives that one error.
            return ::fixy::Unit{};
        } else {
            using Run = InRowRun<Scope, Continuation>;
            Run const in_row{*this};
            // The body is the entry of a pipeline thread, as the entry of start_
            // is: it takes the background context of its thread from the door, so
            // no context crosses from the caller.
            auto run = [&in_row]() noexcept {
                const PipelineCtx bg{
                    ::foundation::effects::host::BackgroundOwner::mint_background_context<PipelineThread>()};
                in_row.run_pipeline(bg);
            };
            auto beside = [&in_row, turn = typename Run::Turn{std::move(continuation)}]() mutable noexcept {
                in_row.run_continuation(std::move(turn));
            };
            return ::fixy::thread::run_beside(ctx, options, std::move(run), std::move(beside));
        }
    }
};

// The thread of one call of run_in_row_beside, which the two parts of the call
// capture by reference.  The handle opens it, no door can keep a borrow of its
// caller in the thread, and no door gives the thread out.  The compiler checks
// that (synchronized_by_proof of foundation/core/TypeParts.h).  So the store gate
// of run_beside reads no part of the thread.
template <::foundation::brand::IsBrand Scope, class Continuation>
class[[= ::foundation::transfer::synchronized{}]][[= ::foundation::core::synchronized_by_proof{}]] InRowRun final {
    BackgroundThread& thread_;

public:
    // The handle that proves the owner of the thread.  The alias ties the handle
    // to this class (the proof of a door of foundation/Transfer.h).
    using handle_type = BackgroundThread::Stopped<Scope>;

    // The one call of the continuation.  The part on the caller owns it, so the
    // store gate reads the captures of the continuation there.
    class[[= ::foundation::linear::authority{}]] Turn final {
        friend handle_type;
        friend class InRowRun;

        explicit Turn(Continuation&& continuation) noexcept : continuation_{std::move(continuation)} {}

        Continuation continuation_;

    public:
        Turn(Turn&& other) noexcept : continuation_{std::move(other.continuation_)} {}
        Turn(Turn const&) = delete("a continuation runs one time");
        Turn& operator=(Turn const&) = delete("a turn holds one continuation");
    };

    explicit InRowRun(handle_type const& handle) noexcept : thread_{handle.held_()} {}
    InRowRun(InRowRun const&) = delete("the run stays in the frame of its door");
    InRowRun& operator=(InRowRun const&) = delete("the run names one thread");

    // Runs the pipeline on the calling thread, the pipeline thread of the context.
    void run_pipeline(PipelineCtx const& ctx) const noexcept { handle_type::run_pipeline_(ctx, thread_); }

    // Calls the continuation on the caller, and then signals the stop.
    void run_continuation(Turn&& turn) const noexcept {
        std::move(turn.continuation_)(static_cast<BackgroundThread const&>(thread_));
        thread_.signal_stop();
    }
};

// The handle of the owner of a BackgroundThread while the pipeline thread runs
// (the owner of a thread).  A dropped Running handle lets the pipeline run, and
// the end of the frame joins it.  The moves are those of Stopped.
template <::foundation::brand::IsBrand Scope>
class [[nodiscard]][[= ::foundation::linear::authority{}]][[= ::foundation::transfer::thread_bound{}]]
                   [[= ::foundation::transfer::not_shareable{}]] BackgroundThread::Running final {
    ::fixy::Option<::fixy::Ref<BackgroundThread>> thread_;

    explicit Running(BackgroundThread& thread) noexcept
        : thread_{::fixy::some(::fixy::erase_brand(::fixy::to(thread)))} {}
    friend class BackgroundThread::Stopped<Scope>;

public:
    using scope_type = Scope;

    // The handle that the holder of a thread makes for one job
    // (StartedBackgroundThread).
    Running(BackgroundThreadKey const& /*key*/, BackgroundThread& thread) noexcept : Running{thread} {}
    Running(Running&& other) noexcept : thread_{other.thread_.take()} {}
    Running(Running const&) = delete("a BackgroundThread has one handle, and a copy would be a second one");
    Running& operator=(Running const&) = delete("a BackgroundThread has one handle, and an assignment would lose it");
    Running& operator=(Running&&) = delete("a BackgroundThread has one handle, and an assignment would lose it");
    ~Running() = default;

    // Stops and joins the pipeline thread (stop_), and gives the handle of the
    // stopped thread.
    [[nodiscard]] Stopped<Scope> stop() && {
        BackgroundThread& thread = *thread_.take().expect("a Running handle that a move took stops no pipeline");
        thread.stop_();
        return Stopped<Scope>{thread};
    }

    // Runs a job on the thread that owns the publish-stage state, which is the
    // publish stage while it runs (run_on_publish_stage_).
    template <typename Job>
        requires is_publish_stage_job_v<Job>
    std::invoke_result_t<Job&, PublishStageView&, PublishStage const&> run_on_publish_stage(Job&& job) & noexcept {
        return ::fixy::Option<::fixy::Ref<BackgroundThread>>{thread_}
            .expect("a Running handle that a move took opens no door")
            ->run_on_publish_stage_(static_cast<Job&&>(job));
    }
};

// A body of the frame door of a BackgroundThread: a closure that the caller
// gives up, which takes the thread by a reference to const and its Stopped
// handle by value, with no throw, and whose result names no brand of the frame
// and holds no borrow (HandleFrameLeaves of fixy/concurrent/HandleTraits.h).
template <class Body, class Scope>
concept BackgroundThreadFrameBody =
    ::fixy::concurrent::HandleFrameLeaves<Body, Scope, BackgroundThread const&, BackgroundThread::Stopped<Scope>>;

// The frame door of a BackgroundThread (the owner of a thread).  The door makes
// the thread in its frame, with the sides, the callback and the limits of the
// setup, and gives the body the thread and its Stopped handle.  The end of the
// frame joins a pipeline that still runs, and then ends the thread.  The handle
// has the scope brand of the call, so no code outside the body spells its type,
// and the rule brand-escape refuses a result and an object of static or thread
// storage duration that holds it.  So no handle outlives its thread.  The pack
// refuses each explicit argument.
template <class... Refused, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && BackgroundThreadFrameBody<Body, Scope>
auto with_background_thread(::foundation::effects::Alloc allocation, BackgroundThread::TraceRingSide& ring_side,
                            BackgroundThread::MetaLogSide& meta_log_side, BackgroundThread::Setup const& setup,
                            Body&& body) noexcept
    -> ::foundation::core::scope_result_t<
        Scope, std::invoke_result_t<Body&&, BackgroundThread const&, BackgroundThread::Stopped<Scope>>>;

// A body that the caller names keeps a second name that can call it again.
template <class... Refused, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0)
             && ::fixy::concurrent::HandleNamedFrameBody<Body, BackgroundThread const&,
                                                         BackgroundThread::Stopped<Scope>>
void with_background_thread(::foundation::effects::Alloc allocation, BackgroundThread::TraceRingSide& ring_side,
                            BackgroundThread::MetaLogSide& meta_log_side, BackgroundThread::Setup const& setup,
                            Body&& body) =
    delete("with_background_thread owns its body and calls it one time: pass the body with std::move, or write it at "
           "the call");

// The key of the frame of a BackgroundThread.  Its constructor is private, and
// its only friends are the frame door and the holder.  So only they construct a
// BackgroundThread and make the first handle of it.  It is a token: it carries an
// authority and does not copy.  Its constructor is user-provided, and its seal
// makes its assignment user-provided, so no byte route, such as std::bit_cast,
// builds a key.
class[[= ::foundation::linear::authority{}]] BackgroundThreadKey final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr BackgroundThreadKey() noexcept {}

    friend class StartedBackgroundThread;

    template <class... Refused, class Body, ::foundation::brand::IsBrand Scope>
        requires(sizeof...(Refused) == 0) && BackgroundThreadFrameBody<Body, Scope>
    friend auto with_background_thread(::foundation::effects::Alloc allocation,
                                       BackgroundThread::TraceRingSide& ring_side,
                                       BackgroundThread::MetaLogSide& meta_log_side,
                                       BackgroundThread::Setup const& setup, Body&& body) noexcept
        -> ::foundation::core::scope_result_t<
            Scope, std::invoke_result_t<Body&&, BackgroundThread const&, BackgroundThread::Stopped<Scope>>>;

public:
    BackgroundThreadKey(BackgroundThreadKey const&) = delete("the key of a BackgroundThread stays in its frame door");
    BackgroundThreadKey&
    operator=(BackgroundThreadKey const&) = delete("the key of a BackgroundThread stays in its frame door");
    ~BackgroundThreadKey() = default;
};

template <class... Refused, class Body, ::foundation::brand::IsBrand Scope>
    requires(sizeof...(Refused) == 0) && BackgroundThreadFrameBody<Body, Scope>
auto with_background_thread(::foundation::effects::Alloc allocation, BackgroundThread::TraceRingSide& ring_side,
                            BackgroundThread::MetaLogSide& meta_log_side, BackgroundThread::Setup const& setup,
                            Body&& body) noexcept
    -> ::foundation::core::scope_result_t<
        Scope, std::invoke_result_t<Body&&, BackgroundThread const&, BackgroundThread::Stopped<Scope>>> {
    BackgroundThreadKey const key{};
    ::fixy::TakeNote note{};
    BackgroundThread thread{key,
                            allocation,
                            ring_side,
                            meta_log_side,
                            setup,
                            BackgroundThread::try_back_scratch().expect(
                                "the host gives the address space of the scratch of a background thread"),
                            note};
    for (::fixy::AllocError const refusal : note.refusal())
        ::fixy::fatal("the host has no memory for the tables of a background thread: {}",
                      ::fixy::enum_name_text(refusal));
    return ::foundation::linear::call_once(static_cast<Body&&>(body), static_cast<BackgroundThread const&>(thread),
                                           BackgroundThread::Stopped<Scope>{key, thread});
}

// The holder of a BackgroundThread whose pipeline runs for the whole life of the
// holder.  The Vigil is its one user, and only the Vigil makes one.  The holder
// owns its thread, so it keeps no handle of it: a handle is a Ref of the thread,
// and a member of the holder that names a different member of it can go stale.
// The constructor makes the handles of the start and drops them, and
// run_on_publish_stage makes a handle for one job.  No code outside the holder
// gets one.  The holder does not move, and no two threads share it
// (not_shareable).  Its end joins the pipeline, so it is the last member of its
// owner.
//
// The host can refuse a thread of the pipeline.  The holder cannot move, so its
// constructor keeps the error number, and no pipeline runs then.  Only the mint of
// the Vigil reads the number, and it gives out no Vigil with a refused start.
class[[= ::foundation::transfer::not_shareable{}]] StartedBackgroundThread final {
    // The error number of a refused start.
    ::fixy::Option<::foundation::os::Errno> start_refusal_{};
    BackgroundThread thread_;

    friend class Vigil;

    // Makes the thread and starts its pipeline with the numerics and the device
    // of the target.  Each other member of the owner is complete, because the
    // holder is the last one.  The scratch is the memory of the build stage
    // (try_back_scratch).  The note is the one of the owner.  When it holds a
    // refusal, of a member of the owner or of a table of the thread, no pipeline
    // starts.
    StartedBackgroundThread(::fixy::InitLoadCtx const& startup, ::foundation::effects::Alloc allocation,
                            BackgroundThread::TraceRingSide& ring_side, BackgroundThread::MetaLogSide& meta_log_side,
                            BackgroundThread::Setup const& setup, FoldableNumericsHash numerics,
                            BackgroundThread::PlanTarget const& target, TraceScratch::Backing&& scratch,
                            ::fixy::TakeNote& note);

public:
    StartedBackgroundThread(StartedBackgroundThread const&) =
        delete("the pipeline thread reaches the thread of this holder at one address");
    StartedBackgroundThread& operator=(StartedBackgroundThread const&) =
        delete("the pipeline thread reaches the thread of this holder at one address");
    StartedBackgroundThread(StartedBackgroundThread&&) =
        delete("the pipeline thread reaches the thread of this holder at one address");
    StartedBackgroundThread& operator=(StartedBackgroundThread&&) =
        delete("the pipeline thread reaches the thread of this holder at one address");
    ~StartedBackgroundThread() = default;

    // The thread, as each other thread shares it.
    [[nodiscard]] BackgroundThread const& shared() const& noexcept { return thread_; }
    void shared() const&& = delete("the thread of a temporary holder ends with the full expression");

    // Runs a job on the publish stage, or on the caller before the stage opens
    // (run_on_publish_stage of a Running handle).
    template <typename Job>
        requires BackgroundThread::is_publish_stage_job_v<Job>
    auto run_on_publish_stage(Job&& job) & noexcept {
        // The brand of the handle, which ends with this body.
        struct JobScope final {};
        BackgroundThread::Running<JobScope> running{BackgroundThreadKey{}, thread_};
        return running.run_on_publish_stage(static_cast<Job&&>(job));
    }
};

}  // namespace crucible
