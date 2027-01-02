// The compile-time checks of crucible/BackgroundThread.h.

#include <crucible/BackgroundThread.h>

#include <foundation/Transfer.h>
#include <foundation/alloc/Demand.h>
#include <foundation/core/EndOrder.h>
#include <foundation/core/LendTable.h>

#include <type_traits>
#include <utility>

namespace crucible {

// The end of thread_ joins the pipeline thread, which uses each other member.
static_assert(::foundation::core::check_end_order<BackgroundThread>());
static_assert(::foundation::core::check_end_order<StartedBackgroundThread>());

namespace {

// The brand of a handle that no frame gives.
struct ProbeScope final {};

using ProbeStopped = BackgroundThread::Stopped<ProbeScope>;
using ProbeRunning = BackgroundThread::Running<ProbeScope>;

// True when the proof of a stage is empty and no code outside the class makes
// one: it has no public default constructor, no copy and no move.  It is not
// trivially copyable, so no bit_cast makes one, and not implicit-lifetime, so
// no lifetime start over bytes makes one.
template <class Proof>
[[nodiscard]] consteval bool is_sealed_stage_proof() noexcept {
    return std::is_empty_v<Proof> && !std::is_default_constructible_v<Proof> && !std::is_copy_constructible_v<Proof>
        && !std::is_move_constructible_v<Proof> && !std::is_trivially_copyable_v<Proof>
        && !std::is_implicit_lifetime_v<Proof>;
}

}  // namespace

// The count of the tails from the ordinal of a position to the ordinal of the
// position that comes count tails later.
[[nodiscard]] consteval bool counts_tails_from(uint64_t position, uint64_t count) noexcept {
    return count_tails_between(tail_ordinal_of(position), tail_ordinal_of(position + count)) == count;
}

// The count is exact for each distance below 2^31: no tail, one tail, the largest
// distance, and the distances whose ordinals pass the wrap.  A distance of 2^31 reads
// as zero, so the bound is 2^31 - 1.
inline constexpr uint64_t kLargestTailDistance = kTailOrdinals - 1;
static_assert(counts_tails_from(0, 0) && counts_tails_from(0, 1) && counts_tails_from(0, kLargestTailDistance));
static_assert(counts_tails_from(kLargestTailDistance, 0) && counts_tails_from(kLargestTailDistance, 1)
              && counts_tails_from(kLargestTailDistance, kLargestTailDistance));
static_assert(counts_tails_from(uint64_t{kTailOrdinals} - 3, 3) && counts_tails_from(uint64_t{kTailOrdinals} - 3, 7)
              && counts_tails_from(uint64_t{kTailOrdinals} + 5, kLargestTailDistance));
static_assert(counts_tails_from((uint64_t{1} << 40) - 1, 2) && counts_tails_from(~uint64_t{0} - 9, 4));
static_assert(!counts_tails_from(0, kTailOrdinals) && !counts_tails_from(12, kTailOrdinals));

// The detect stage holds at most MAX_HELD_OPS ops and the op that it reads, and an op
// has at most one tail, so each distance between two held tails is below the bound.
static_assert(uint64_t{IterationDetector::MAX_HELD_OPS} + 1 <= kLargestTailDistance);

// The place of a held op among the tails keeps the ordinal and the bit of its own
// tail, on both sides of the wrap.
static_assert(sizeof(HeldTail) == sizeof(uint32_t) && std::is_trivially_copyable_v<HeldTail>);
static_assert(HeldTail::at(kTailOrdinals - 1).has_tail() && !HeldTail::before(kTailOrdinals - 1).has_tail());
static_assert(HeldTail::at(kTailOrdinals - 1).ordinal() == tail_ordinal_of(kLargestTailDistance)
              && HeldTail::before(kTailOrdinals).ordinal() == tail_ordinal_of(0)
              && HeldTail::at(uint64_t{kTailOrdinals} + 6).ordinal() == tail_ordinal_of(6));

// The records of a held op are one word.  It keeps the position of the op, and the
// index of its entry, or the index none.
static_assert(sizeof(HeldRecords) == sizeof(uint64_t) && std::is_trivially_copyable_v<HeldRecords>);
static_assert(HeldRecords::named_at(MetaIndex{77}).record_start() == MetaIndex{77}
              && HeldRecords::named_at(MetaIndex{77}).meta_start() == MetaIndex{77});
static_assert(HeldRecords::unnamed_at(MetaIndex{77}).record_start() == MetaIndex{77}
              && !HeldRecords::unnamed_at(MetaIndex{77}).meta_start().is_valid());
static_assert(HeldRecords::named_at(MetaIndex{(uint64_t{1} << 63) - 1}).meta_start()
              == MetaIndex{(uint64_t{1} << 63) - 1});

// A held op takes 94 bytes, and a scalar of a tail 10 (PendingOps).
static_assert(sizeof(TraceRing::Entry) + sizeof(HeldRecords) + sizeof(HeldTail) + sizeof(ScopeHash)
                  + sizeof(CallsiteHash) + sizeof(OpDepth)
              == 94);
static_assert(sizeof(int64_t) + sizeof(TailMark) == 10);

// The proof of each stage of the pipeline (BackgroundThread::StageProof).
static_assert(is_sealed_stage_proof<BackgroundThread::DrainStage>()
              && is_sealed_stage_proof<BackgroundThread::DetectStage>()
              && is_sealed_stage_proof<BackgroundThread::BuildStage>()
              && is_sealed_stage_proof<BackgroundThread::PublishStage>());

// The pipeline thread captures this, and a copy or a move would leave it
// behind.  So a BackgroundThread has no copy and no move.
static_assert(!__is_constructible(BackgroundThread, BackgroundThread const&)
              && !__is_constructible(BackgroundThread, BackgroundThread&&));
static_assert(!__is_assignable(BackgroundThread&, BackgroundThread const&)
              && !__is_assignable(BackgroundThread&, BackgroundThread&&));

// Each BackgroundThread holds the consumer side of a trace ring and of a
// metadata log from its construction, so no constructor builds one with no
// side, and the stages read the two with no test.  Its constructor takes the
// key of the frame door and of the holder, so no code makes a thread with no
// handle, and no code outside them builds a key.  It also takes the memory of its
// scratch and the note of its owner, so no code makes a thread whose refused memory
// nobody hears of.
static_assert(__is_constructible(BackgroundThread, BackgroundThreadKey const&, ::foundation::effects::Alloc,
                                 BackgroundThread::TraceRingSide&, BackgroundThread::MetaLogSide&,
                                 BackgroundThread::Setup const&, TraceScratch::Backing, ::fixy::TakeNote&));
static_assert(!__is_constructible(BackgroundThread, BackgroundThreadKey const&, ::foundation::effects::Alloc,
                                  BackgroundThread::Setup const&, TraceScratch::Backing, ::fixy::TakeNote&));
static_assert(!__is_constructible(BackgroundThread, ::foundation::effects::Alloc, BackgroundThread::TraceRingSide&,
                                  BackgroundThread::MetaLogSide&, BackgroundThread::Setup const&, TraceScratch::Backing,
                                  ::fixy::TakeNote&));
static_assert(!__is_constructible(BackgroundThread, BackgroundThreadKey const&, ::foundation::effects::Alloc,
                                  BackgroundThread::TraceRingSide&, BackgroundThread::MetaLogSide&,
                                  BackgroundThread::Setup const&, ::fixy::TakeNote&));
static_assert(!__is_constructible(BackgroundThread, BackgroundThreadKey const&, ::foundation::effects::Alloc,
                                  BackgroundThread::TraceRingSide&, BackgroundThread::MetaLogSide&,
                                  BackgroundThread::Setup const&, TraceScratch::Backing));
static_assert(!__is_constructible(BackgroundThreadKey)
              && !__is_constructible(BackgroundThreadKey, BackgroundThreadKey const&)
              && !__is_trivially_copyable(BackgroundThreadKey));

// Each thread has one handle.  A handle moves and does not copy, and an
// assignment would lose one.  It stays on the thread of its frame, and no two
// threads read it.
static_assert(__is_constructible(ProbeStopped, ProbeStopped&&)
              && !__is_constructible(ProbeStopped, ProbeStopped const&));
static_assert(__is_constructible(ProbeRunning, ProbeRunning&&)
              && !__is_constructible(ProbeRunning, ProbeRunning const&));
static_assert(!__is_assignable(ProbeStopped&, ProbeStopped&&) && !__is_assignable(ProbeRunning&, ProbeRunning&&));
static_assert(!__is_constructible(ProbeStopped, BackgroundThread&)
              && !__is_constructible(ProbeRunning, BackgroundThread&));
static_assert(!::foundation::transfer::Sendable<ProbeStopped> && !::foundation::transfer::Shareable<ProbeStopped>);
static_assert(!::foundation::transfer::Sendable<ProbeRunning> && !::foundation::transfer::Shareable<ProbeRunning>);

// The holder keeps the one handle of its thread, so it does not move, and no
// two threads share it.  Each other thread has the thread itself as const.
static_assert(!__is_constructible(StartedBackgroundThread, StartedBackgroundThread&&)
              && !__is_constructible(StartedBackgroundThread, StartedBackgroundThread const&));
static_assert(!::foundation::transfer::Shareable<StartedBackgroundThread>);
static_assert(::foundation::transfer::Shareable<BackgroundThread>);

// The class states synchronized{}.  Each door that writes plain state takes the
// proof of a stage, or it is a door of a handle or of the holder, so the check
// of the statement finds no door with no proof (foundation/Transfer.h).
static_assert(::foundation::transfer::Synchronized<BackgroundThread>);

// The publish stage and the readers of the totals use the cell of the count
// at the same time.  Each bump and each relaxed peek takes the proof of the
// publish stage, which no other thread holds.
static_assert(::foundation::transfer::Synchronized<BackgroundThread::TotalProcessedCell>);

// The move of the memory of a published region runs no code of a caller, so the
// region store counts no lend of a value.  The end of the parcel releases its
// arena, so the end of a region runs such code.
static_assert(!::foundation::core::MoveRunsCode<BackgroundThread::RegionMemory>
              && ::foundation::core::EndRunsCode<BackgroundThread::RegionMemory>);
static_assert(!::foundation::core::MoveRunsCode<BuiltRegion> && ::foundation::core::EndRunsCode<BuiltRegion>);
static_assert(!::foundation::core::MoveRunsCode<QueuedRegion> && !::foundation::core::EndRunsCode<QueuedRegion>);

// The packing takes the parcel out of the parts of a region and builds the parts again.  The
// compiler refuses parts that do not state whether each storage key has one slot (SlotKeys of
// crucible/RegionBase.h).
template <class Parts>
concept BuildsWithSlotKeys = requires(BuiltRegion::Parcel parcel, SlotKeys slot_keys) {
    Parts{.parcel = std::move(parcel),
          .content_hash = ContentHash{},
          .numerics = kDefaultNumerics,
          .slot_keys = slot_keys};
};
template <class Parts>
concept BuildsWithNoSlotKeys = requires(BuiltRegion::Parcel parcel) {
    Parts{.parcel = std::move(parcel), .content_hash = ContentHash{}, .numerics = kDefaultNumerics};
};
static_assert(BuildsWithSlotKeys<BuiltRegion::Parts> && !BuildsWithNoSlotKeys<BuiltRegion::Parts>);

// The lend row of the background thread (foundation/core/LendTable.h).  It
// gives a reference to the queue of the published regions out of a call, and
// the view of a job of its publish stage gives the link of a region of the
// store through keep_region, beside publish_region, whose sweep frees each
// region that no mark names.  A kept region stays only until a later write of
// the holders of the foreground does not name it, so the row is open, and the
// kind stale-borrow of the plugin holds the route.
template <class Thread>
concept GivesStoreParts = requires(Thread& thread, typename Thread::PublishStageView& view,
                                   BackgroundThread::PublishStage const& stage, BackgroundThread::RegionKey key) {
    thread.uncompiled_regions();
    view.uncompiled_regions();
    view.keep_region(stage, key);
};
static_assert(!::foundation::core::GivesBorrowOut<BackgroundThread> && GivesStoreParts<BackgroundThread>);
static_assert(::foundation::core::holds_row<BackgroundThread>(::foundation::core::LendClass::gives_out,
                                                              ::foundation::core::StorageMark::bare,
                                                              ::foundation::core::LendStep::flow_kind,
                                                              ::foundation::core::LendRule::open));

// A stage that keeps a batch ahead of its push has one message more in hand, also with no Box
// around it.  So the count of the messages of the pipeline cannot stay the same.
namespace {
struct HandOfOneBatch final {
    ::fixy::Option<::fixy::Box<BgTraceBatch>> made{};
};
struct HandWithABatchAhead final {
    ::fixy::Option<::fixy::Box<BgTraceBatch>> made{};
    ::fixy::Option<BgTraceBatch> ahead{};
};
}  // namespace
static_assert(::foundation::alloc::count_slots_of<::fixy::Box<BgTraceBatch>, HandOfOneBatch>().raw() == 1);
static_assert(::foundation::alloc::count_slots_of<::fixy::Box<BgTraceBatch>, HandWithABatchAhead>().raw() == 2);

// The runs of a region have one element of each type of its parcel for a record or for an op, so a
// run that a later change adds makes the two counts different.
static_assert(BuiltRegion::RECORD_BYTES + BuiltRegion::MOST_OP_BYTES - (kScalarSlots - 1) * sizeof(int64_t)
                  - (kScalarTailCapacity - 1) * sizeof(ScalarTailSlot)
              == []<class Brand, class... Elements>(
                     std::type_identity<::foundation::core::ArenaParcel<Brand, Elements...>>) consteval {
                     return (sizeof(Elements) + ...);
                 }(std::type_identity<BuiltRegion::Parcel>{}));
// The facts of the held ops for a count of ops.  The queues grow with the ops, so no op gets lost.
static_assert(::foundation::alloc::StatesPlacesOfSize<PendingOps> && !::foundation::alloc::StatesPlaces<PendingOps>);
static_assert(PendingOps::place_facts_of(::fixy::ElementCount{size_t{7}})
              == ::foundation::alloc::PlaceFacts{.places = ::fixy::ElementCount{size_t{7}},
                                                 .order = ::foundation::alloc::EndOrder::first_in_first_out,
                                                 .when_full = ::foundation::alloc::FullAnswer::grows});
// The regions that wait hold at most the records of one log of the default budget: 176 MiB of records, and
// the other bytes of their rows, less than one and a half times that.
static_assert(size_t{RegionRowLimit::kSharedRows} * sizeof(TensorMeta) == size_t{176} << 20);
static_assert([] consteval {
    size_t const bytes = BuiltRegion::most_arena_bytes(::fixy::ElementCount{size_t{RegionRowLimit::kSharedRows}},
                                                       ::fixy::ElementCount{size_t{67}})
                             .raw();
    return bytes > size_t{176} << 20 && bytes < size_t{440} << 20;
}());

}  // namespace crucible
